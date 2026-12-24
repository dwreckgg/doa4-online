// Host test for the 0.4.0 converter fixes (Level::kX040): the per-suit fix table (doa4_suitconv_recipe.h SuitFixes,
// FixFor) and, from Task 3 on, the oracle groups of the passes (src/doa4_suitconv_wrist/_neck/_chains/_hair.cpp).
// Linked into suitconv_convert_host_test.exe by run_suitconv_convert_test.bat; its groups run from that test's main
// through RunFixesGroups, which adds its check and failure counts to the convert test's summary line.
//
// Groups: fix_table_shape (58 rows in Suits() order, each row equal to the one written out below by design and colour, and
// the per-flag counts), fix_for_lookup (lookup by design and colour, a copied SuitRecipe finds its row, an unknown design
// gets the all-off row, and the rows where grouping by girl and by design prefix disagree), fix_for_design_colour (a design
// on two girls gets each girl's own fixes, and a colour that is not in the table none); X040 Task 3, the T1 wrist twist
// on synthetic suits (wrist::DetectT1Layout / TwistWrists): t1_layout_detect (A, B, neither, both, mixed, no type-2
// map), t1_weight_formula (byte pins from the frozen Python patch() on the same input, both layouts), t1_refusals (one
// row per refusal, each with its own reason text, files unchanged); X040 Task 4, the W sleeve / tuck / fade on synthetic
// inputs: w4_fade_width, w3_zero_tuck_signed_zero, w2_synth, w2_refusals, w2_plain_sum (final fix wave),
// w2_dot_fused; X040 Task 5: e1_palette_order
// (rule E1 in core::BuildObjects on synthetic objects) and picks_helena_bows (the head part pairs of the 58 picks rows);
// X040 Task 6, the neck seams with pins from interpreter E: neck_ring_ties, neck_round_keys, neck_interp, neck_open_loops.
// X040 Task 8, rule H3 (hair::) with pins from interpreter E: hair_argmax_tie, hair_jac_step, hair_link_groups,
// hair_link_bound_chest, hair_cloth_find, hair_rebuild_synth, hair_rebuild_variants, hair_sphere_order, hair_chain_bound, hair_refusals,
// hair_node_of, hair_o4_channel, hair_with_spares_seam.
// Its real-data groups (oracle040_e1, w2_bone_sets, trace_x040_prefix_m1, t1_refusal_convert, hair_refusal_convert) are in
// suitconv_convert_host_test.cpp, beside the oracle environment.

#include "../../src/doa4_gamefiles.h"
#include "../../src/doa4_suits_picks.h"
#include "../../src/doa4_suitconv.h"
#include "../../src/doa4_suitconv_ayanesheet.h"
#include "../../src/doa4_suitconv_bustcover.h"
#include "../../src/doa4_suitconv_catx.h"
#include "../../src/doa4_suitconv_chains.h"
#include "../../src/doa4_suitconv_cloth.h"
#include "../../src/doa4_suitconv_core.h"
#include "../../src/doa4_suitconv_gencloth.h"
#include "../../src/doa4_suitconv_hair.h"
#include "../../src/doa4_suitconv_hands.h"
#include "../../src/doa4_suitconv_inputs.h"
#include "../../src/doa4_suitconv_leisheet.h"
#include "../../src/doa4_suitconv_neck.h"
#include "../../src/doa4_suitconv_num.h"
#include "../../src/doa4_suitconv_recipe.h"
#include "../../src/doa4_suitconv_sarong.h"
#include "../../src/doa4_suitconv_sheet.h"
#include "../../src/doa4_suitconv_skirt.h"
#include "../../src/doa4_suitconv_sort.h"
#include "../../src/doa4_suitconv_tpr.h"
#include "../../src/doa4_suitconv_wrist.h"
#include "suitconv_synth.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <deque>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <tuple>
#include <vector>

using namespace doa4::suitconv;

namespace {

int g_checks = 0;
int g_failures = 0;

void Check(bool ok, const char* file, int line, const char* expr, const char* fmt = nullptr, ...) {
  ++g_checks;
  if (ok) return;
  ++g_failures;
  std::printf("FAIL %s:%d: %s", file, line, expr);
  if (fmt) {
    std::printf("  [");
    va_list ap;
    va_start(ap, fmt);
    std::vprintf(fmt, ap);
    va_end(ap);
    std::printf("]");
  }
  std::printf("\n");
}
#define CK(cond) Check((cond), __FILE__, __LINE__, #cond)
#define CKF(cond, ...) Check((cond), __FILE__, __LINE__, #cond, __VA_ARGS__)

void Group(const char* name) { std::printf("-- %s\n", name); }

bool SameStr(const char* a, const char* b) {
  if (!a || !b) return a == b;
  return std::strcmp(a, b) == 0;
}

bool SameFix(const SuitFix& a, const SuitFix& b) {
  return SameStr(a.girl, b.girl) && SameStr(a.design, b.design) && a.colour == b.colour && a.t1 == b.t1 &&
         a.wrist_w == b.wrist_w && a.holder_palette_ref == b.holder_palette_ref && a.neck == b.neck &&
         SameStr(a.port_chains, b.port_chains) && a.chain_head_on_neck == b.chain_head_on_neck &&
         a.head_fit == b.head_fit && a.chain_rest_pull == b.chain_rest_pull && a.hair_shapes == b.hair_shapes &&
         a.slim == b.slim && a.soft_hem == b.soft_hem && a.skirt_k1 == b.skirt_k1 && a.bust_cover == b.bust_cover &&
         a.sarong_s2f == b.sarong_s2f && a.sarong_helena == b.sarong_helena &&
         a.retail_sheet_lei == b.retail_sheet_lei && a.retail_sheet_ayane == b.retail_sheet_ayane &&
         a.retarget_chest_colliders == b.retarget_chest_colliders && a.port_sheets == b.port_sheets &&
         a.cull_sleeve_skin == b.cull_sleeve_skin && a.tuck_pelvis_back == b.tuck_pelvis_back &&
         a.fit_pelvis_back == b.fit_pelvis_back && a.prune_unused_textures == b.prune_unused_textures &&
         a.fit_hip_balls == b.fit_hip_balls && a.pack_large_rgba == b.pack_large_rgba;
}

constexpr T1Layout A = T1Layout::kA, B = T1Layout::kB;
constexpr NeckHead nN = NeckHead::kNone, nK = NeckHead::kKasAA, nA = NeckHead::kAyaAA;
constexpr HeadFit hN = HeadFit::kNone, hV = HeadFit::kVks, hC = HeadFit::kVcr, hO = HeadFit::kVco;

// Written out from doax2_work/oracle_058/flags.tsv (the flags that made the oracle; rows 0-33 are oracle_040's) and, for
// the layout, ledger X040-E4 (the 10 old suits where the layout-A-only T1 script raised KeyError 0x9004; of the 24 extra
// suits Lisa's 3 and Lei's 3). vls_cs_h's "36" is the live build (X040-R28). Stage 1 (X041) appends: slim (all 58),
// soft_hem / skirt_k1 / bust_cover (vks_on_o c0), sarong_s2f (vco_sk_c c0). Stage 2 (X042) appends: sarong_helena
// (vco_sk_c c0), retail_sheet_lei (vle_sk_h c0), retail_sheet_ayane (vay_sk_d c0). Columns: design, colour, t1, wrist_w,
// holder_palette_ref, neck, port_chains, chain_head_on_neck, head_fit, chain_rest_pull, hair_shapes, slim, soft_hem,
// skirt_k1, bust_cover, sarong_s2f, sarong_helena, retail_sheet_lei, retail_sheet_ayane.
const SuitFix kWant[] = {
    {"vks", "vks_ch_d", 0, A, false, false, nK, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vks", "vks_cs_a", 0, A, false, false, nK, "", true, hV, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vks", "vks_on_o", 0, A, false, false, nK, nullptr, false, hN, false, false, true, true, true, true, false, false, false, false, false, false},
    {"vks", "vks_hn_i", 0, A, false, false, nK, "", false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vay", "vay_cs_b", 0, B, false, false, nA, "36", false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vay", "vay_on_k", 0, B, false, false, nA, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vay", "vay_sk_d", 0, B, false, false, nA, nullptr, false, hN, false, false, true, false, false, false, false, false, false, true, false, false},
    {"vht", "vht_cs_f", 0, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vht", "vht_sp_h", 0, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vht", "vht_on_e", 0, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vco", "vco_cs_i", 0, A, true, true, nN, "36", false, hO, true, false, true, false, false, false, false, false, false, false, false, false},
    {"vco", "vco_sk_c", 0, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, true, true, false, false, false, false},
    {"vco", "vco_ch_f", 0, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vhe", "vhe_cm_a", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vhe", "vhe_on_d", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vhe", "vhe_sk_a", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vhe", "vhe_dl_l", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vls", "vls_cs_h", 0, B, false, false, nN, "36", false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vls", "vls_on_j", 1, B, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vls", "vls_sp_a", 0, B, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vcr", "vcr_cs_g", 0, A, false, false, nN, "36", false, hC, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vcr", "vcr_on_n", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vcr", "vcr_ch_e", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vcr", "vcr_cm_c", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vle", "vle_cs_c", 0, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false, false, false, false, false, false},
    {"vle", "vle_on_i", 2, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false, false, false, false, false, false},
    {"vle", "vle_sk_h", 0, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false, false, true, false, false, false},
    {"vle", "vle_dl_a", 0, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false, false, false, false, false, false},
    {"vtn", "vtn_cs_e", 0, A, false, false, nN, "0,1,38", false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vtn", "vtn_ch_i", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vtn", "vtn_sh_c", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vks", "vks_sp_d", 0, A, false, false, nK, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vks", "vks_ch_d", 1, A, false, false, nK, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vht", "vht_sh_g", 2, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vht", "vht_on_e", 3, A, true, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vco", "vco_sh_f", 0, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vco", "vco_ch_f", 1, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vco", "vco_ch_f", 2, A, true, true, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vhe", "vhe_on_l", 2, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vhe", "vhe_cm_a", 1, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vhe", "vhe_cs_d", 0, A, false, false, nN, "36", false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vls", "vls_tk_a", 2, B, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vls", "vls_tk_a", 1, B, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vcr", "vcr_sp_c", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vcr", "vcr_hn_c", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vle", "vle_tk_c", 1, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false, false, false, false, false, false},
    {"vle", "vle_sh_b", 1, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false, false, false, false, false, false},
    {"vle", "vle_sh_b", 2, B, false, false, nN, nullptr, false, hN, false, true, true, false, false, false, false, false, false, false, false, false},
    {"vtn", "vtn_on_y", 0, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vtn", "vtn_sp_e", 2, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
    {"vtn", "vtn_tk_b", 1, A, false, false, nN, nullptr, false, hN, false, false, true, false, false, false, false, false, false, false, false, false},
};
static_assert(std::size(kWant) == 51);  // the oracle's 58 without the seven retired 2026-12-23

void TestFixTableShape() {
  Group("fix_table_shape");
  const auto fixes = SuitFixes();
  const auto suits = Suits();
  CKF(fixes.size() == 367, "%zu rows", fixes.size());
  CKF(suits.size() == 367, "%zu suits", suits.size());
  int b = 0, wrist = 0, holder = 0, neck = 0, chains = 0, head = 0, hair = 0, on_neck = 0, rest = 0;
  int slim = 0, soft_hem = 0, skirt_k1 = 0, bust_cover = 0, sarong_s2f = 0;
  int sarong_helena = 0, retail_sheet_lei = 0, retail_sheet_ayane = 0;
  int retarget_chest_colliders = 0, port_sheets = 0, cull_sleeve_skin = 0, tuck_pelvis_back = 0, fit_pelvis_back = 0,
      prune_unused_textures = 0, fit_hip_balls = 0, pack_large_rgba = 0;
  for (size_t i = 0; i < fixes.size() && i < suits.size(); ++i) {
    CKF(SameStr(fixes[i].girl, suits[i].girl) && SameStr(fixes[i].design, suits[i].design) &&
            fixes[i].colour == suits[i].colour,
        "row %zu is %s %s %d, Suits() has %s %s %d", i, fixes[i].girl, fixes[i].design, fixes[i].colour,
        suits[i].girl, suits[i].design, suits[i].colour);
    if (i < std::size(kWant)) {
      CKF(SameFix(fixes[i], kWant[i]), "row %zu (%s) differs from the written-out row", i, kWant[i].design);
    }
    b += fixes[i].t1 == T1Layout::kB;
    wrist += fixes[i].wrist_w;
    holder += fixes[i].holder_palette_ref;
    neck += fixes[i].neck != NeckHead::kNone;
    chains += fixes[i].port_chains != nullptr;
    head += fixes[i].head_fit != HeadFit::kNone;
    hair += fixes[i].hair_shapes;
    on_neck += fixes[i].chain_head_on_neck;
    rest += fixes[i].chain_rest_pull;
    slim += fixes[i].slim;
    soft_hem += fixes[i].soft_hem;
    skirt_k1 += fixes[i].skirt_k1;
    bust_cover += fixes[i].bust_cover;
    sarong_s2f += fixes[i].sarong_s2f;
    sarong_helena += fixes[i].sarong_helena;
    retail_sheet_lei += fixes[i].retail_sheet_lei;
    retail_sheet_ayane += fixes[i].retail_sheet_ayane;
    retarget_chest_colliders += fixes[i].retarget_chest_colliders;
    port_sheets += fixes[i].port_sheets;
    cull_sleeve_skin += fixes[i].cull_sleeve_skin;
    tuck_pelvis_back += fixes[i].tuck_pelvis_back;
    fit_pelvis_back += fixes[i].fit_pelvis_back;
    prune_unused_textures += fixes[i].prune_unused_textures;
    fit_hip_balls += fixes[i].fit_hip_balls;
    pack_large_rgba += fixes[i].pack_large_rgba;
  }
  std::printf("fix_table_shape: %zu rows; layout B %d, wrist %d, holder %d, neck %d, chains %d, head_fit %d, hair %d, "
              "chain_head_on_neck %d, chain_rest_pull %d, slim %d, soft_hem %d, skirt_k1 %d, bust_cover %d, sarong_s2f %d, "
              "sarong_helena %d, retail_sheet_lei %d, retail_sheet_ayane %d, retarget_chest_colliders %d, port_sheets %d, "
              "cull_sleeve_skin %d, tuck_pelvis_back %d, fit_pelvis_back %d, prune_unused_textures %d, "
              "fit_hip_balls %d, pack_large_rgba %d\n",
              fixes.size(), b, wrist, holder, neck, chains, head, hair, on_neck, rest, slim, soft_hem, skirt_k1,
              bust_cover, sarong_s2f, sarong_helena, retail_sheet_lei, retail_sheet_ayane, retarget_chest_colliders,
              port_sheets, cull_sleeve_skin, tuck_pelvis_back, fit_pelvis_back, prune_unused_textures, fit_hip_balls,
              pack_large_rgba);
  CK(b == 117 && wrist == 92 && holder == 51 && neck == 89 && chains == 57 && head == 3 && hair == 35 && on_neck == 1 &&
     rest == 1 && slim == 367 && soft_hem == 5 && skirt_k1 == 5 && bust_cover == 5 && sarong_s2f == 4 &&
     sarong_helena == 4 && retail_sheet_lei == 3 && retail_sheet_ayane == 3 && retarget_chest_colliders == 8 &&
     port_sheets == 33 && cull_sleeve_skin == 21 && tuck_pelvis_back == 10 && fit_pelvis_back == 3 &&
     prune_unused_textures == 4 && fit_hip_balls == 15 && pack_large_rgba == 1);
  // A shared costume has its wearer's fit (the disc layout, wrists, neck, hair), as her own suits have it, and its own
  // design's cloth and skin fixes, as the girl it is named for has them.
  size_t shared = 0;
  for (const SuitFix& f : fixes) {
    if (std::string(f.design).substr(0, 3) == f.girl) continue;
    ++shared;
    const SuitFix *hers = nullptr, *owners = nullptr;
    for (const SuitFix& o : fixes) {
      if (std::string(o.design).substr(0, 3) != o.girl) continue;
      if (!hers && SameStr(o.girl, f.girl)) hers = &o;
      if (SameStr(o.design, f.design) && o.colour == f.colour) owners = &o;
    }
    CKF(hers && owners, "%s %s c%d", f.girl, f.design, f.colour);
    if (!hers || !owners) continue;
    CKF(f.t1 == hers->t1 && f.wrist_w == hers->wrist_w && f.holder_palette_ref == hers->holder_palette_ref &&
            f.neck == hers->neck && f.hair_shapes == hers->hair_shapes && f.slim == hers->slim,
        "%s %s c%d: not her own suits' fit", f.girl, f.design, f.colour);
    CKF(SameStr(f.port_chains, owners->port_chains) && f.port_sheets == owners->port_sheets &&
            f.cull_sleeve_skin == owners->cull_sleeve_skin && f.tuck_pelvis_back == owners->tuck_pelvis_back &&
            f.fit_pelvis_back == owners->fit_pelvis_back,
        "%s %s c%d: not the design's own fixes", f.girl, f.design, f.colour);
    // The shared Chinese dresses have their hip shapes fitted, but for Lisa's: Helena's hips are hers.
    const bool dress = SameStr(f.design, "vks_on_p") || SameStr(f.design, "vle_on_i");
    CKF(f.fit_hip_balls == dress && !owners->fit_hip_balls, "%s %s c%d: fit_hip_balls", f.girl, f.design, f.colour);
  }
  CKF(shared == 28, "%zu shared costumes", shared);
}

void TestFixForLookup() {
  Group("fix_for_lookup");
  const auto suits = Suits();
  const auto fixes = SuitFixes();
  for (size_t i = 0; i < suits.size() && i < fixes.size(); ++i) {
    const SuitRecipe copy = suits[i];  // a copy: the lookup is by girl, design string and colour, not by address
    CKF(SameFix(FixFor(copy), fixes[i]), "FixFor(%s %s %d)", suits[i].girl, suits[i].design, suits[i].colour);
    if (i < std::size(kWant)) {
      CKF(SameFix(FixFor(copy), kWant[i]), "FixFor legacy(%s %d)", suits[i].design, suits[i].colour);
    }
  }
  // A design not in the table (the synthetic suit's) gets the all-off row.
  SuitRecipe syn = suits[0];
  syn.design = "syn_su_a";
  const SuitFix& off = FixFor(syn);
  CK(off.t1 == T1Layout::kA && !off.wrist_w && !off.holder_palette_ref && off.neck == NeckHead::kNone &&
     off.port_chains == nullptr && !off.chain_head_on_neck && off.head_fit == HeadFit::kNone && !off.chain_rest_pull &&
     !off.hair_shapes && !off.slim && !off.soft_hem && !off.skirt_k1 && !off.bust_cover && !off.sarong_s2f &&
     !off.sarong_helena && !off.retail_sheet_lei && !off.retail_sheet_ayane && !off.retarget_chest_colliders &&
     !off.port_sheets && !off.cull_sleeve_skin && !off.tuck_pelvis_back && !off.fit_pelvis_back &&
     !off.prune_unused_textures && !off.fit_hip_balls && !off.pack_large_rgba);
  // The seven suits that stood on a second girl are gone (2026-12-23): on her they get the all-off row, not the owner's.
  const struct {
    const char *girl, *design;
    int colour;
  } gone[] = {{"vht", "vks_wi_b", 0}, {"vco", "vhe_on_c", 0}, {"vco", "vhe_on_l", 0}, {"vtn", "vls_on_b", 1},
              {"vks", "vle_hn_a", 0}, {"vls", "vay_wi_c", 1}, {"vcr", "vtn_on_m", 1}};
  for (const auto& g : gone) {
    SuitRecipe s = suits[0];
    s.girl = g.girl;
    s.design = g.design;
    s.colour = g.colour;
    CKF(SameFix(FixFor(s), off), "%s %s c%d still has a row", g.girl, g.design, g.colour);
    s.girl = std::string(g.design).substr(0, 3) == "vks"   ? "vks"
             : std::string(g.design).substr(0, 3) == "vhe" ? "vhe"
             : std::string(g.design).substr(0, 3) == "vls" ? "vls"
             : std::string(g.design).substr(0, 3) == "vle" ? "vle"
             : std::string(g.design).substr(0, 3) == "vay" ? "vay"
                                                           : "vtn";
    const SuitFix& owner = FixFor(s);
    CKF(SameStr(owner.girl, s.girl) && SameStr(owner.design, g.design) && owner.colour == g.colour, "%s c%d lost its owner's row",
        g.design, g.colour);
  }
}

// fix_for_design_colour (X040 Task 10c, Review Focus 8): the fixes are looked up by girl, design and colour. vhe_on_l c0 to c2
// are Helena's (T1 at layout A alone); vco_ch_f c0, c1 and c2 are all Kokoro's, equal but for the colour.
void TestFixForDesignColour() {
  Group("fix_for_design_colour");
  const auto find = [](const char* girl, const char* design, int colour) -> const SuitFix& {
    SuitRecipe s = Suits()[0];
    s.girl = girl;
    s.design = design;
    s.colour = colour;
    return FixFor(s);
  };
  const auto t1_a_only = [](const SuitFix& f) {
    return f.t1 == T1Layout::kA && !f.wrist_w && !f.holder_palette_ref && f.neck == NeckHead::kNone && f.port_chains == nullptr &&
           !f.chain_head_on_neck && f.head_fit == HeadFit::kNone && !f.chain_rest_pull && !f.hair_shapes;
  };
  for (int colour = 0; colour < 3; ++colour) {
    const SuitFix& f = find("vhe", "vhe_on_l", colour);
    CKF(SameStr(f.girl, "vhe") && SameStr(f.design, "vhe_on_l") && f.colour == colour && t1_a_only(f),
        "vhe_on_l c%d is Helena's (T1 at layout A alone): row '%s' '%s' %d", colour, f.girl, f.design, f.colour);
  }
  for (int colour = 0; colour < 3; ++colour) {
    const SuitFix& f = find("vco", "vco_ch_f", colour);
    CKF(SameStr(f.girl, "vco") && SameStr(f.design, "vco_ch_f") && f.colour == colour, "vco_ch_f c%d: row '%s' '%s' %d",
        colour, f.girl, f.design, f.colour);
    SuitFix same = f;
    same.colour = 0;
    CKF(SameFix(same, find("vco", "vco_ch_f", 0)), "vco_ch_f c%d equals c0 but for the colour", colour);
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// T1 wrist twist (X040 Task 3): synthetic suits built here from typed numbers (no game byte). Per side five objects
// whose index equals their node id: the forearm (two decls of different vertex counts, so the running vertex offset
// across decls matters), the hand, the upper arm (both without geometry: only their codes and node positions are read),
// the elbow skin on a node at the forearm bone's position (its vertices are copies of the forearm's 24-vertex elbow ring
// plus 6 of its own) and the band on a node at the hand bone's position (copies of the 24-vertex wrist ring plus 6). The
// forearm axis is skewed (not along x/y/z), L != 1, every node translation is non-zero; the vertices span ww = 0 and 1
// (rings, and two clipped vertices beyond them) and many interior values, none of them 0.5. Near-ring pairs: one vertex
// 5e-5 and one 2e-4 from an elbow ring vertex along +axis (the first is in the ring, the second is not), likewise toward
// -axis from a band ring vertex. The right side is not a mirror of the left (other interior values).
// The .cat's type-2 stream holds entries patch() must step over by its own length rule ((b >> 6) + 1 bytes: a 1-byte, a
// 2-byte and a 4-byte entry, and a B0 entry that the converter's ParseT2 refuses), a later duplicate 91 05 (the first
// occurrence wins) and a decoy type-2 section BEFORE the real one (the last type-2 record wins).

namespace tp = doa4::suitconv::tpr;
namespace sc = synth::conv;

struct V3 {
  double x, y, z;
};
V3 Add(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 Sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 Mul(V3 a, double k) { return {a.x * k, a.y * k, a.z * k}; }
double Len(V3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

enum class T1Cat { kA, kB, kNeither, kBoth, kMixed };
struct T1Opts {
  T1Cat cat = T1Cat::kA;
  bool drop_hand_code = false;   // no 90 05 entry (KeyError 0x9005)
  bool no_type2 = false;         // the stream sits in a type-4 section: no type-2 record
  bool align4 = false;           // the .tpr as BuildModel writes it (blob alignment 4): not patch()'s Build(1) round trip
  bool forearm_palette = false;  // the left forearm already has a palette
  bool small_elbow_ring = false; // the left elbow skin copies only 18 ring vertices: the ring holds 19 (< 20)
  bool band_is_elbow = false;    // the left band copies the ELBOW ring: s1 <= s0
  bool forearm_weights = false;  // the left forearm's decls already carry an F2 weight element
  // Fix 1 (np.clip on -0.0): the left forearm axis is (-1, -1, -1) * 0.125 (equal components, so (x, -x, 0) is exactly
  // perpendicular), its elbow ring sits behind the elbow joint (u -0.01 .. -0.03) plus 4 vertices o4 + (x, -x, 0) whose s is
  // exactly +0.0 (so s0 = +0.0), and the forearm gains a vertex AT the bone (d = +0 vector): its s is 0 * negative = -0.0,
  // so t = (-0.0 - 0.0) / span = -0.0 reaches the clip, which numpy turns into +0.0.
  bool zero_vertex = false;
  // Final fix wave (final review A M3, ledger 78): object 0 (no decls of its own) gets a copy of the left forearm's first
  // decl, so two objects draw from one vertex buffer; and the .tpr cut to its first 64 bytes (the parser throws: the
  // "malformed: " arm).
  bool shared_vb = false;
  bool truncate_tpr = false;
};
struct T1Fixture {
  std::vector<uint8_t> tpr, cat;
};

struct T1Side {
  int fa, hd, ua, el, bd;           // object index = node id
  uint8_t c_fa, c_hd, c_ua, c_nb;   // the side's codes: forearm, hand, upper arm, new bone
  V3 o4, o5, ua_pos;
  std::vector<double> interior;     // positions along the forearm (0 = elbow joint, 1 = wrist joint)
};

// The 8 radial directions (exact: 0.6 / 0.8 pairs), no trig in a fixture.
constexpr double kDirs[8][2] = {{1, 0}, {0.6, 0.8}, {0, 1}, {-0.6, 0.8}, {-1, 0}, {-0.6, -0.8}, {0, -1}, {0.6, -0.8}};

V3 F(V3 v) { return {double(float(v.x)), double(float(v.y)), double(float(v.z))}; }  // a node position as BuildModel keeps it
sc::SVert Local(V3 world, V3 node) {  // float32 local coordinates of a model-space point, relative to a node position
  return {float(world.x - node.x), float(world.y - node.y), float(world.z - node.z), 0, 0};
}

void BuildT1Side(const T1Side& sd, bool left, const T1Opts& o, std::vector<sc::SNode>& nodes, std::vector<sc::SObj>& objs) {
  const V3 o4 = F(sd.o4), o5 = F(sd.o5);
  const V3 d = Sub(o5, o4);
  const V3 a = Mul(d, 1.0 / Len(d));
  V3 e1 = Cross(a, {0, 0, 1});
  e1 = Mul(e1, 1.0 / Len(e1));
  const V3 e2 = Cross(a, e1);
  auto at = [&](double u, int k, double r) {
    return Add(Add(o4, Mul(d, u)), Add(Mul(e1, r * kDirs[k][0]), Mul(e2, r * kDirs[k][1])));
  };
  std::vector<V3> elbow, band;
  const bool zero = left && o.zero_vertex;
  for (int k = 0; k < 8; ++k)
    for (double u : zero ? std::initializer_list<double>{-0.01, -0.02, -0.03} : std::initializer_list<double>{0.06, 0.05, 0.04})
      elbow.push_back(at(u, k, 0.03));  // elbow[0]: u 0.06 (zero: -0.01), the ring's far edge
  if (zero)
    for (double x : {0.02, -0.02, 0.015, -0.015}) elbow.push_back(Add(o4, {x, -x, 0.0}));  // s exactly +0.0
  for (int k = 0; k < 8; ++k)
    for (double u : {0.94, 0.95, 0.96}) band.push_back(at(u, k, 0.027));  // band[0]: u 0.94, the ring's near edge
  std::vector<V3> d0 = elbow, d1 = band;
  d0.push_back(Add(elbow[0], Mul(a, 5e-5)));  // in the elbow ring (5e-5 < 1e-4)
  d0.push_back(Add(elbow[0], Mul(a, 2e-4)));  // not in it
  d1.push_back(Sub(band[0], Mul(a, 5e-5)));   // in the band ring
  d1.push_back(Sub(band[0], Mul(a, 2e-4)));   // not in it
  const size_t half = sd.interior.size() / 2;
  for (size_t i = 0; i < sd.interior.size(); ++i)
    (i < half ? d0 : d1).push_back(at(sd.interior[i], int(i % 8), 0.024 + 0.0015 * double(i % 5)));
  d1.push_back(at(0.02, 1, 0.03));   // before the elbow ring: clipped to 0
  d1.push_back(at(0.985, 5, 0.027)); // beyond the band ring: clipped to 1
  if (zero) d0.push_back(o4);        // at the bone: t = -0.0 (the last vertex of decl 0)

  sc::SObj fa{sd.fa, {}, {}};
  if (left && o.forearm_palette) fa.palette = {uint16_t(sd.hd), uint16_t(sd.ua)};
  for (const auto* pts : {&d0, &d1}) {
    sc::SDecl dc;
    for (const V3& p : *pts) {
      sc::SVert v = Local(p, o4);
      v.w0 = 1.0f;
      v.w1 = 0.0f;
      dc.verts.push_back(v);
    }
    dc.weights = left && o.forearm_weights;
    fa.decls.push_back(dc);
  }
  // A ring vertex's model-space position as patch() reads the forearm (float32 local + the node's float32 position),
  // so a copy on the band's node lands within float rounding (~1e-8) of it.
  auto as_read = [&](V3 p) {
    const sc::SVert v = Local(p, o4);
    return V3{double(v.x) + o4.x, double(v.y) + o4.y, double(v.z) + o4.z};
  };
  sc::SObj el{sd.el, {}, {}}, bd{sd.bd, {}, {}};
  {
    sc::SDecl dc;
    const size_t n = left && o.small_elbow_ring ? 18 : elbow.size();
    for (size_t i = 0; i < n; ++i) dc.verts.push_back(Local(elbow[i], o4));
    for (int k = 0; k < 6; ++k) dc.verts.push_back(Local(at(-0.04, k, 0.031), o4));
    el.decls.push_back(dc);
  }
  {
    sc::SDecl dc;
    const std::vector<V3>& ring = left && o.band_is_elbow ? elbow : band;
    for (const V3& p : ring) dc.verts.push_back(Local(as_read(p), o5));
    for (int k = 0; k < 6; ++k) dc.verts.push_back(Local(at(1.04, k, 0.026), o5));
    bd.decls.push_back(dc);
  }
  objs.push_back(fa);
  objs.push_back(el);
  objs.push_back(bd);
  nodes.push_back({sd.fa, float(sd.o4.x), float(sd.o4.y), float(sd.o4.z), 0});
  nodes.push_back({sd.hd, float(sd.o5.x), float(sd.o5.y), float(sd.o5.z), 0});
  nodes.push_back({sd.ua, float(sd.ua_pos.x), float(sd.ua_pos.y), float(sd.ua_pos.z), 0});
  nodes.push_back({sd.el, float(sd.o4.x), float(sd.o4.y), float(sd.o4.z), 0});
  nodes.push_back({sd.bd, float(sd.o5.x), float(sd.o5.y), float(sd.o5.z), 0});
}

T1Fixture MakeT1(const T1Opts& o) {
  const T1Side L{1, 2, 3, 4, 5, 0x04, 0x05, 0x08, 0x20, {0.21, 1.37, 0.05}, {0.43, 1.18, 0.11}, {0.05, 1.50, 0.02},
                 {0.0731, 0.1187, 0.1642, 0.2093, 0.2555, 0.3018, 0.3466, 0.3921, 0.4389, 0.4847, 0.5312, 0.5768,
                  0.6227, 0.6684, 0.7141, 0.7598, 0.8059, 0.8513, 0.8972, 0.9277, 0.1409, 0.2871, 0.4123, 0.6913}};
  const T1Side R{6, 7, 8, 9, 10, 0x0A, 0x0B, 0x0E, 0x21, {-0.23, 1.36, 0.06}, {-0.44, 1.16, 0.13}, {-0.06, 1.49, 0.03},
                 {0.0812, 0.1333, 0.1957, 0.2479, 0.3102, 0.3625, 0.4247, 0.4871, 0.5393, 0.6016, 0.6539, 0.7162,
                  0.7685, 0.8308, 0.8831, 0.9154, 0.2219, 0.5677}};
  std::vector<sc::SNode> nodes{{0, 0, 0, 0, 0}};
  std::vector<sc::SObj> objs;
  T1Side Lz = L;
  if (o.zero_vertex) Lz.o4 = {0.25, 1.5, 0.0625}, Lz.o5 = {0.125, 1.375, -0.0625};  // o5 - o4 = (-0.125, -0.125, -0.125)
  BuildT1Side(Lz, true, o, nodes, objs);
  BuildT1Side(R, false, o, nodes, objs);
  std::sort(nodes.begin() + 1, nodes.end(), [](const sc::SNode& a, const sc::SNode& b) { return a.id < b.id; });
  T1Fixture f;
  const std::vector<uint8_t> m = sc::BuildModel(nodes, objs, 11);
  f.tpr = o.align4 ? m : tp::Xpr::Parse(m).Build(1);
  if (o.shared_vb) {
    tp::Xpr x = tp::Xpr::Parse(f.tpr);
    const auto u = x.OfType(tp::MakeFourcc("USER"));
    std::vector<tp::ObjGeo> geo = tp::ParseMdlGeo(x.res[u[1]].blob);
    geo[0].decls.push_back(geo[1].decls[0]);
    x.res[u[1]].blob = tp::BuildMdlGeo(geo);
    f.tpr = x.Build(1);
  }
  if (o.truncate_tpr) f.tpr.resize(64);

  std::vector<uint8_t> s{0x10, 0x40, 0x07, 0xB0, 0x01, 0x02};  // 1-, 2- and 3-byte entries patch() steps over
  auto e3 = [&](uint8_t a, uint8_t b, int c) { s.insert(s.end(), {a, b, uint8_t(c)}); };
  for (const T1Side* sd : {&L, &R}) {
    const bool left = sd == &L;
    const bool a_op = o.cat == T1Cat::kA || o.cat == T1Cat::kBoth || (o.cat == T1Cat::kMixed && left);
    const bool b_op = o.cat == T1Cat::kB || o.cat == T1Cat::kBoth || (o.cat == T1Cat::kMixed && !left);
    if (a_op) e3(0x90, sd->c_fa, sd->fa);
    if (b_op) e3(0x91, sd->c_nb, sd->fa);
    if (!(left && o.drop_hand_code)) e3(0x90, sd->c_hd, sd->hd);
    e3(0x90, sd->c_ua, sd->ua);
    e3(0x91, sd->c_fa, sd->el);
    e3(0x91, sd->c_hd, sd->bd);
  }
  s.insert(s.end(), {0xD0, 0x00, 0x12, 0x03});  // a 4-byte entry
  e3(0x91, 0x05, 3);                            // a later 91 05: the first occurrence (the band, object 5) wins
  s.push_back(0);
  if (o.no_type2)
    f.cat = sc::BuildCat({{4, s}});
  else
    f.cat = sc::BuildCat({{2, {0x90, 0x05, 0x01, 0x00}}, {2, s}});  // the decoy type-2 section comes first
  return f;
}

std::string Sha1(const std::vector<uint8_t>& b) { return doa4::gamefiles::Sha1Hex(b.data(), b.size()); }

// The forearm object's weight words in the patched .tpr: for each decl, each vertex's F2 element (two u32: slot 0,
// slot 1). Empty when the file cannot be read that way (nothing here throws).
std::vector<uint32_t> ForearmWeights(const std::vector<uint8_t>& tpr, size_t obj) {
  std::vector<uint32_t> w;
  try {
    const tp::Xpr x = tp::Xpr::Parse(tpr);
    const auto u = x.OfType(tp::MakeFourcc("USER"));
    const auto vbr = x.OfType(tp::MakeFourcc("VBUF"));
    if (u.size() < 4) return {};
    const auto geo = tp::ParseMdlGeo(x.res[u[1]].blob);
    if (obj >= geo.size()) return {};
    const doa4::suitconv::be::Reader r(x.data);
    for (const tp::Decl& dc : geo[obj].decls) {
      int64_t off = -1;
      for (const tp::DeclElem& e : dc.elems)
        if (e.a == 0 && e.e == 1) off = e.b;
      if (off < 0 || dc.Vb() >= vbr.size()) return {};
      const auto [base, size] = tp::BufSpan(x.res[vbr[dc.Vb()]].blob);
      (void)size;
      for (uint32_t j = 0; j < dc.head[5]; ++j) {
        const int64_t p = int64_t(base) + int64_t(j) * dc.Stride() + off;
        w.push_back(r.U32(p));
        w.push_back(r.U32(p + 4));
      }
    }
  } catch (const std::exception&) {
    return {};
  }
  return w;
}

// The pins: t1_pins.py (doax2_work/oracle_040_t1ref/tools, interpreter E, the frozen snapshot's patch()) run on the
// bytes this file's MakeT1 writes when DOA4_SUITCONV_DUMP_DIR is set. The input SHA-1s are a precondition: the pins
// describe exactly these inputs.
// Run 2026-12-01 (log np_runs/x040/task3/t1_pins.log): rings 25/25 per side, s0 0.06 < s1 0.94; over the 150 vertices (46
// interior) a float32 subtraction float32(1) - float32(ww) differs from the right bytes on 18, truncation instead of
// rounding on 22, swapped slots on 150.
constexpr const char* kT1InTprA = "cc7f6f6d83396899749fe9e51cf2d4b7ad8ef06d";
constexpr const char* kT1InCatA = "607c5bff5d9002e9cee1313624280619fb6b5299";
constexpr const char* kT1InCatB = "7b605cbf712b9fccdd764d9fec70b6e4a1ad220f";
constexpr const char* kT1OutTpr = "a0cdd08ec131ff7aaa562adca7d9d6ed54107319";  // layout A and layout B give the same .tpr
constexpr const char* kT1OutCatA = "7b605cbf712b9fccdd764d9fec70b6e4a1ad220f";  // = the layout-B input .cat
// forearm object 1: (slot 0, slot 1) per vertex, decl order (78 vertices)
const uint32_t kT1LeftW[] = {
    0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u,
    0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u,
    0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u,
    0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u,
    0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u,
    0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u,
    0x3f800000u, 0x00000000u, 0x3f7fda5au, 0x3a1699d8u, 0x3f7c3c95u, 0x3c70daa8u, 0x3f6ef754u, 0x3d884563u,
    0x3f61b985u, 0x3df233d8u, 0x3f549983u, 0x3e2d99f2u, 0x3f47278eu, 0x3e6361c8u, 0x3f39ae26u, 0x3e8ca3b4u,
    0x3f2ca47eu, 0x3ea6b704u, 0x3f1f66afu, 0x3ec132a2u, 0x3f11c807u, 0x3edc6ff3u, 0x3f0473deu, 0x3ef71843u,
    0x3eedd71fu, 0x3f091471u, 0x3ed34c9cu, 0x3f1659b2u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x3a1699edu, 0x3f7fda5au,
    0x3eb89565u, 0x3f23b54eu, 0x3e9dfbfau, 0x3f310203u, 0x3e836290u, 0x3f3e4eb8u, 0x3e51924cu, 0x3f4b9b6du,
    0x3e1be845u, 0x3f5905efu, 0x3dce1dabu, 0x3f663c4bu, 0x3d4681a7u, 0x3f7397e6u, 0x3c61f426u, 0x3f7c782fu,
    0x3f688166u, 0x3dbbf4cfu, 0x3f3df551u, 0x3e84155eu, 0x3f1985c2u, 0x3eccf47bu, 0x3e90a7d2u, 0x3f37ac17u,
    0x3f800000u, 0x00000000u, 0x00000000u, 0x3f800000u,
};
// forearm object 6 (72 vertices)
const uint32_t kT1RightW[] = {
    0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u,
    0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u,
    0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u,
    0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u,
    0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u,
    0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u,
    0x3f800000u, 0x00000000u, 0x3f7fda8au, 0x3a15d68eu, 0x3f79e110u, 0x3cc3ddfcu, 0x3f6ab78eu, 0x3daa438eu,
    0x3f588eb0u, 0x3e1dc541u, 0x3f495dbbu, 0x3e5a8916u, 0x3f373c4fu, 0x3e918761u, 0x3f2803e7u, 0x3eaff832u,
    0x3f15e9efu, 0x3ed42c22u, 0x3f03c110u, 0x3ef87de0u, 0x3ee92037u, 0x3f0b6fe5u, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u,
    0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0x3f800000u,
    0x3a15d54eu, 0x3f7fda8bu, 0x3ec4dd60u, 0x3f1d9150u, 0x3ea66c90u, 0x3f2cc9b8u, 0x3e8229b9u, 0x3f3eeb24u,
    0x3e4771cfu, 0x3f4e238cu, 0x3dfdd843u, 0x3f6044f8u, 0x3d841502u, 0x3f6f7d60u, 0x3ce387b3u, 0x3f78e3c2u,
    0x3f50eec2u, 0x3e3c44f9u, 0x3ed8988cu, 0x3f13b3bau, 0x3f800000u, 0x00000000u, 0x00000000u, 0x3f800000u,
};

void DumpT1(const char* name, const T1Fixture& f) {
  const char* dir = std::getenv("DOA4_SUITCONV_DUMP_DIR");
  if (!dir || !*dir) return;
  for (const auto& [ext, b] : {std::pair{".tpr", &f.tpr}, std::pair{".cat", &f.cat}}) {
    std::ofstream out(std::filesystem::path(dir) / (std::string("t1_") + name + ext), std::ios::binary);
    out.write(reinterpret_cast<const char*>(b->data()), std::streamsize(b->size()));
  }
  std::printf("t1: dumped t1_%s.tpr/.cat to %s\n", name, dir);
}

bool Has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

void TestT1LayoutDetect() {
  Group("t1_layout_detect");
  const struct {
    T1Cat cat;
    const char* name;
    std::optional<T1Layout> want;
    const char* why;
  } rows[] = {
      {T1Cat::kA, "A (90 04 / 90 0a)", T1Layout::kA, nullptr},
      {T1Cat::kB, "B (91 20 / 91 21, no 90 04 / 90 0a)", T1Layout::kB, nullptr},
      {T1Cat::kNeither, "neither", std::nullopt, "side 0x04: neither layout"},
      {T1Cat::kBoth, "both on a side", std::nullopt, "side 0x04: both layouts"},
      {T1Cat::kMixed, "A left, B right", std::nullopt, "sides differ"},
  };
  for (const auto& r : rows) {
    T1Opts o;
    o.cat = r.cat;
    const T1Fixture f = MakeT1(o);
    std::string why;
    const auto got = wrist::DetectT1Layout(f.cat, &why);
    CKF(got == r.want, "%s: detected %d, want %d (%s)", r.name, got ? int(*got) : -1, r.want ? int(*r.want) : -1, why.c_str());
    if (r.why) CKF(Has(why, r.why), "%s: reason '%s', want '%s'", r.name, why.c_str(), r.why);
  }
  {  // no type-2 map
    T1Opts o;
    o.no_type2 = true;
    std::string why;
    CKF(!wrist::DetectT1Layout(MakeT1(o).cat, &why) && Has(why, "no type-2 map"), "no type-2: '%s'", why.c_str());
  }
}

void TestT1WeightFormula() {
  Group("t1_weight_formula");
  const T1Fixture a = MakeT1({});
  T1Opts ob;
  ob.cat = T1Cat::kB;
  const T1Fixture b = MakeT1(ob);
  DumpT1("A", a);
  DumpT1("B", b);
  CKF(Sha1(a.tpr) == kT1InTprA && Sha1(b.tpr) == kT1InTprA, "fixture .tpr %s (pinned %s)", Sha1(a.tpr).c_str(), kT1InTprA);
  CKF(Sha1(a.cat) == kT1InCatA, "fixture A .cat %s (pinned %s)", Sha1(a.cat).c_str(), kT1InCatA);
  CKF(Sha1(b.cat) == kT1InCatB, "fixture B .cat %s (pinned %s)", Sha1(b.cat).c_str(), kT1InCatB);
  {
    std::vector<uint8_t> t = a.tpr, c = a.cat;
    std::string why;
    const bool ok = wrist::TwistWrists(t, c, T1Layout::kA, &why);
    CKF(ok, "layout A refused: %s", why.c_str());
    CKF(Sha1(t) == kT1OutTpr, "A .tpr %s (pinned %s)", Sha1(t).c_str(), kT1OutTpr);
    CKF(Sha1(c) == kT1OutCatA, "A .cat %s (pinned %s)", Sha1(c).c_str(), kT1OutCatA);
    std::vector<size_t> diff;
    for (size_t i = 0; i < c.size() && i < a.cat.size(); ++i)
      if (c[i] != a.cat[i]) diff.push_back(i);
    CKF(c.size() == a.cat.size() && diff.size() == 4 && c[diff[0]] == 0x91 && c[diff[1]] == 0x20 && c[diff[2]] == 0x91 &&
            c[diff[3]] == 0x21,
        "A .cat: %zu bytes changed (want 90 04 -> 91 20, 90 0a -> 91 21)", diff.size());
    const auto wl = ForearmWeights(t, 1), wr = ForearmWeights(t, 6);
    CKF(wl.size() == std::size(kT1LeftW), "left forearm: %zu weight words, pinned %zu", wl.size(), std::size(kT1LeftW));
    CKF(wr.size() == std::size(kT1RightW), "right forearm: %zu weight words, pinned %zu", wr.size(), std::size(kT1RightW));
    int bad_l = 0, bad_r = 0;
    for (size_t i = 0; i < wl.size() && i < std::size(kT1LeftW); ++i)
      if (wl[i] != kT1LeftW[i] && bad_l++ < 3) std::printf("  left word %zu: %08x, pinned %08x\n", i, wl[i], kT1LeftW[i]);
    for (size_t i = 0; i < wr.size() && i < std::size(kT1RightW); ++i)
      if (wr[i] != kT1RightW[i] && bad_r++ < 3) std::printf("  right word %zu: %08x, pinned %08x\n", i, wr[i], kT1RightW[i]);
    CKF(bad_l == 0 && bad_r == 0, "weight words differ from the pins: left %d, right %d", bad_l, bad_r);
    std::printf("t1_weight_formula: layout A: %s; %zu + %zu weight words\n", why.c_str(), wl.size(), wr.size());
  }
  {
    std::vector<uint8_t> t = b.tpr, c = b.cat;
    std::string why;
    const bool ok = wrist::TwistWrists(t, c, T1Layout::kB, &why);
    CKF(ok, "layout B refused: %s", why.c_str());
    CKF(Sha1(t) == kT1OutTpr, "B .tpr %s (pinned %s, the same as A's)", Sha1(t).c_str(), kT1OutTpr);
    CKF(c == b.cat, "B .cat changed (layout B keeps the draw op)");
  }
}

// Fix 1 (ledger X040-R25): the vertex at the bone. The port's plain dot gives s = -0.0 there (three -0.0 products), so
// t = (-0.0 - 0.0) / span = -0.0 reaches the clip, which must give +0.0 as numpy 1.26.3's np.clip does for every t <= 0
// (interpreter E: np_runs/x040/task3/fix1/clip_zero.log). (numpy's own matmul already gives s = +0.0 there; the weight words
// are (1.0f, +0.0f) either way.) Pins from t1_pins_zero.py (the snapshot's patch() on the bytes MakeT1 writes here, log
// np_runs/x040/task3/fix1/t1_pins_zero.log).
constexpr const char* kT1ZeroInTpr = "3b5d520b2b8e712812248878c68660bb7b190c40";
constexpr const char* kT1ZeroOutTpr = "d558074ce8ee19759b9b01cfda39cc89f9283459";
constexpr size_t kT1ZeroVertex = 42;  // decl 0's last vertex: 28 ring + 2 near + 12 interior before it

void TestT1ClipNegativeZero() {
  Group("t1_clip_negative_zero");
  T1Opts oz;
  oz.zero_vertex = true;
  const T1Fixture z = MakeT1(oz);
  DumpT1("Z", z);
  CKF(Sha1(z.tpr) == kT1ZeroInTpr, "fixture Z .tpr %s (pinned %s)", Sha1(z.tpr).c_str(), kT1ZeroInTpr);
  std::vector<uint8_t> t = z.tpr, c = z.cat;
  std::string why;
  CKF(wrist::TwistWrists(t, c, T1Layout::kA, &why), "refused: %s", why.c_str());
  CKF(Sha1(t) == kT1ZeroOutTpr, "Z .tpr %s (pinned %s)", Sha1(t).c_str(), kT1ZeroOutTpr);
  const auto w = ForearmWeights(t, 1);
  const bool have = w.size() > 2 * kT1ZeroVertex + 1;
  CKF(have && w[2 * kT1ZeroVertex] == 0x3f800000u && w[2 * kT1ZeroVertex + 1] == 0x00000000u,
      "vertex at the bone: weights %08x %08x (want 3f800000 00000000: np.clip gives +0.0)", have ? w[2 * kT1ZeroVertex] : 0u,
      have ? w[2 * kT1ZeroVertex + 1] : 0u);
  std::printf("t1_clip_negative_zero: %s; vertex %zu weights %08x %08x\n", why.c_str(), kT1ZeroVertex,
              have ? w[2 * kT1ZeroVertex] : 0u, have ? w[2 * kT1ZeroVertex + 1] : 0u);
}

// Review Minor 3: the hook's route without real data: TwistPass throws ConvertError carrying "wrist twist: " + the reason,
// and leaves the files as they were.
void TestT1PassThrows() {
  Group("t1_pass_throws");
  const T1Fixture a = MakeT1({});
  std::vector<uint8_t> t = a.tpr, c = a.cat;
  SuitFix fix{"", "syn", 0, T1Layout::kB, false, false, NeckHead::kNone, nullptr, false, HeadFit::kNone, false, false,
              false, false, false, false, false, false, false, false};
  std::string what = "(no throw)";
  try {
    wrist::TwistPass(fix, t, c);
  } catch (const ConvertError& e) {
    what = e.what();
  }
  CKF(what == "wrist twist: side 0x04: layout A, the fix table says B", "what '%s'", what.c_str());
  CKF(t == a.tpr && c == a.cat, "files changed");
  fix.t1 = T1Layout::kA;
  bool threw = false;
  try {
    wrist::TwistPass(fix, t, c);
  } catch (const ConvertError&) {
    threw = true;
  }
  CKF(!threw && Sha1(t) == kT1OutTpr, "kA: threw %d, .tpr %s", int(threw), Sha1(t).c_str());
}

void TestT1Refusals() {
  Group("t1_refusals");
  const struct {
    const char* name;
    T1Opts o;
    T1Layout expect;
    const char* why;
  } rows[] = {
      {"neither layout", {T1Cat::kNeither}, T1Layout::kA, "side 0x04: neither layout"},
      {"both layouts", {T1Cat::kBoth}, T1Layout::kA, "side 0x04: both layouts"},
      {"A left, B right", {T1Cat::kMixed}, T1Layout::kA, "side 0x0a: layout B, the fix table says A"},
      {"A given kB", {T1Cat::kA}, T1Layout::kB, "side 0x04: layout A, the fix table says B"},
      {"B given kA", {T1Cat::kB}, T1Layout::kA, "side 0x04: layout B, the fix table says A"},
      {"no 90 05", {T1Cat::kA, true}, T1Layout::kA, "missing code 0x9005"},
      {"no type-2 map", {T1Cat::kA, false, true}, T1Layout::kA, "no type-2 map"},
      {"tpr not Build(1)", {T1Cat::kA, false, false, true}, T1Layout::kA, "tpr round trip"},
      {"forearm skinned", {T1Cat::kA, false, false, false, true}, T1Layout::kA, "side 0x04: forearm already skinned"},
      {"elbow ring 19", {T1Cat::kA, false, false, false, false, true}, T1Layout::kA, "side 0x04: ring counts 19/25"},
      {"band on the elbow ring", {T1Cat::kA, false, false, false, false, false, true}, T1Layout::kA,
       "side 0x04: elbow ring is not before the band ring"},
      {"weights present", {T1Cat::kA, false, false, false, false, false, false, true}, T1Layout::kA,
       "side 0x04: weights already present"},
      // final fix wave (final review A M3, ledger 78)
      {"shared vertex buffer", [] { T1Opts o; o.shared_vb = true; return o; }(), T1Layout::kA,
       "side 0x04: shared vertex buffer"},
      {"malformed .tpr", [] { T1Opts o; o.truncate_tpr = true; return o; }(), T1Layout::kA, "malformed: "},
  };
  for (const auto& r : rows) {
    const T1Fixture f = MakeT1(r.o);
    std::vector<uint8_t> t = f.tpr, c = f.cat;
    std::string why;
    const bool ok = wrist::TwistWrists(t, c, r.expect, &why);
    CKF(!ok && Has(why, r.why), "%s: %s, reason '%s', want '%s'", r.name, ok ? "accepted" : "refused", why.c_str(), r.why);
    CKF(t == f.tpr && c == f.cat, "%s: the files changed on a refusal", r.name);
  }
  std::printf("t1_refusals: %zu rows\n", std::size(rows));
}

// ---------------------------------------------------------------------------------------------------------------------
// X040 Task 4: W2 wrist sleeve, W3 zero tuck, W4 pose fade on synthetic inputs typed here. Every pinned value comes from
// the frozen snapshot's own code run on the same literals: doax2_work/oracle_040_wref/tools/w_pins.py under interpreter E
// (log np_runs/x040/task4/pins/w_pins.log, ledger X040-E45).

uint64_t Bits(double x) { return std::bit_cast<uint64_t>(x); }
std::string Hex16(double x) {
  char b[17];
  std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(Bits(x)));
  return b;
}

// w4_fade_width: the wrist_w fade divides by (45/1000 - 20/1000) computed at run time = 0.024999999999999998, not 0.025.
// (a) three x where the two divisors give different t (w_pins.py's grid search; wrist_x = 0.001), (b) the clamps, (c) the
// m1 option keeps 0.012 / 0.018 (expected t from the Python m1 formula on the same x).
void TestW4FadeWidth() {
  Group("w4_fade_width");
  const double width = hands::kWristW.fade_f1 - hands::kWristW.fade_f0;
  CKF(Bits(width) == 0x3f99999999999999ull && Bits(width) != Bits(0.025), "f1 - f0 = %s", Hex16(width).c_str());
  CK(hands::kWristW.fade_custom && !hands::kM1.fade_custom);
  const double wx = std::bit_cast<double>(0x3f50624dd2f1a9fcull);  // 0.001
  const struct {
    uint64_t x, t, t025, m1;
  } rows[] = {
      {0x3f9585f06f694468ull, 0x3f489374bc6a8101ull, 0x3f489374bc6a8100ull, 0x3fdc82d82d82d830ull},
      {0x3fa1df3b645a1cacull, 0x3fe1cccccccccccdull, 0x3fe1ccccccccccccull, 0x3ff0000000000000ull},
      {0x3fa78c7e28240b78ull, 0x3feffdf3b645a1cbull, 0x3feffdf3b645a1caull, 0x3ff0000000000000ull},
  };
  for (const auto& r : rows) {
    const double x = std::bit_cast<double>(r.x);
    const double t = hands::FadeT(x, wx, hands::kWristW), m = hands::FadeT(x, wx, hands::kM1);
    CKF(Bits(t) == r.t && r.t != r.t025, "x %016llx: t %s (want %016llx; /0.025 gives %016llx)", (unsigned long long)r.x,
        Hex16(t).c_str(), (unsigned long long)r.t, (unsigned long long)r.t025);
    CKF(Bits(m) == r.m1, "x %016llx: m1 t %s (want %016llx)", (unsigned long long)r.x, Hex16(m).c_str(),
        (unsigned long long)r.m1);
  }
  CK(Bits(hands::FadeT(0.015, wx, hands::kWristW)) == 0 && hands::FadeT(0.5, wx, hands::kWristW) == 1.0);  // clamps
  CK(Bits(hands::FadeT(0.010, wx, hands::kM1)) == 0 && hands::FadeT(0.5, wx, hands::kM1) == 1.0);
}

// Owns the parts of a synthetic object list.
struct SynthObjects {
  std::deque<core::Part> parts;
  std::vector<std::optional<core::Object>> objects;
  core::PyDict<int64_t, int64_t> chan2id;
  core::PyDict<int64_t, core::Vec3> bind4;
  core::Part& NewPart() {
    parts.emplace_back();
    core::Part& p = parts.back();
    p.raw_lens = {4};
    p.raw_stride = 4;
    return p;
  }
};
core::Bytes MeshRec(uint32_t st, uint32_t cnt) {
  core::Bytes m(0x20, 0);
  for (int i = 0; i < 4; ++i) {
    m[0x10 + i] = static_cast<uint8_t>(st >> (8 * (3 - i)));
    m[0x14 + i] = static_cast<uint8_t>(cnt >> (8 * (3 - i)));
  }
  return m;
}
void AddVert(core::Part& p, core::Vec3 pos, std::vector<std::pair<int64_t, double>> w) {
  core::Vert v;
  v.pos = pos;
  for (const auto& [b, x] : w) v.w4.Put(b, x);
  const uint32_t raw = 0xA0000000u + static_cast<uint32_t>(p.verts.size());
  for (int i = 0; i < 4; ++i) p.raws.push_back(static_cast<uint8_t>(raw >> (8 * (3 - i))));
  p.verts.push_back(v);
}
// One 0xFFFF a b c run per triangle, one mesh over the whole buffer unless the caller sets meshes.
void SetTris(core::Part& p, const std::vector<std::array<uint16_t, 3>>& tris) {
  p.ib.clear();
  for (const auto& t : tris)
    for (uint16_t i : {uint16_t(0xFFFF), t[0], t[1], t[2]}) {
      p.ib.push_back(static_cast<uint8_t>(i >> 8));
      p.ib.push_back(static_cast<uint8_t>(i & 0xFF));
    }
  p.icount = static_cast<uint32_t>(p.ib.size() / 2);
  p.meshes = {MeshRec(0, p.icount)};
}

// w3_zero_tuck_signed_zero (audit item 5): two pyramid hands, open at their base ring. Left (channel 0x900B, object 3):
// apex at x -0.05, so toward = +1; A = v1 has x -0.0 (n > 1e-6): x becomes +0.0; C = v2 has y -0.0 with centre.y - y < 0:
// y stays -0.0. Right (0x9005, object 4): apex at x +0.05, toward = -1; B = v1 has x -0.0 (n > 1e-6): -0.0 + (-1 * 0.0)
// is -0.0, the inward statement adds r[0] / n * 0.0 = +0.0: +0.0; B' = v2 has x -0.0 and y, z equal to the centre (n = 0,
// the inward statement is skipped): stays -0.0; D = v3 has y -0.0 with centre.y - y > 0: +0.0. Arm object 5 (palette
// [3, 4]) has a vertex 0.0001 from A's old position and one 0.0001 from B's: the wrist_w option must leave them alone (no
// arm tuck); the m1 option tucks them (each hand finds an arm vertex on its rim, so the arm tuck's own assert passes and
// the fixture would see an arm tuck as changed bytes, not as that assert). Every coordinate bit is pinned from _tuck_open_edge (w_pins.py).
struct W3Fixture {
  SynthObjects s;
  core::Part* arm = nullptr;
};
std::unique_ptr<W3Fixture> MakeW3() {
  auto f = std::make_unique<W3Fixture>();
  f->s.objects.resize(6);
  const struct {
    int64_t oid, code;
    double apex;
    core::Vec3 ring[4];
  } hands_[] = {{3, 0x900B, -0.05, {{-0.0, 0.125, 0.0}, {0.0, -0.0, 0.125}, {0.0, -0.25, 0.0}, {0.0, -0.125, -0.125}}},
                {4, 0x9005, 0.05, {{-0.0, 0.25, 0.0}, {-0.0, 0.125, 0.0}, {0.0, -0.0, 0.125}, {0.0, 0.125, -0.125}}}};
  for (const auto& h : hands_) {
    core::Part& p = f->s.NewPart();
    AddVert(p, {h.apex, 0.0, 0.0}, {});
    for (const auto& r : h.ring) AddVert(p, r, {});
    SetTris(p, {{0, 1, 2}, {0, 2, 3}, {0, 3, 4}, {0, 4, 1}});
    f->s.objects[static_cast<size_t>(h.oid)] = core::Object{{&p}, {}};
    f->s.chan2id.Set(h.code, h.oid);
    f->s.bind4.Set(h.oid, {0.0, 0.0, 0.0});
  }
  core::Part& a = f->s.NewPart();
  AddVert(a, {0.0001, 0.125, 0.0}, {{3, 1.0}});
  AddVert(a, {0.0001, 0.25, 0.0}, {{4, 1.0}});
  AddVert(a, {0.5, 0.5, 0.5}, {{3, 1.0}});
  SetTris(a, {});
  f->s.objects[5] = core::Object{{&a}, {3, 4}};
  f->arm = &a;
  return f;
}
void TestW3ZeroTuckSignedZero() {
  Group("w3_zero_tuck_signed_zero");
  // w_pins.py "== W3": per hand, per option, the five vertices' x y z bits
  const uint64_t want_w[2][5][3] = {
      {{0xbfa999999999999aull, 0, 0}, {0, 0x3fc0000000000000ull, 0}, {0, 0x8000000000000000ull, 0x3fc0000000000000ull},
       {0, 0xbfd0000000000000ull, 0}, {0, 0xbfc0000000000000ull, 0xbfc0000000000000ull}},
      {{0x3fa999999999999aull, 0, 0}, {0, 0x3fd0000000000000ull, 0}, {0x8000000000000000ull, 0x3fc0000000000000ull, 0},
       {0, 0, 0x3fc0000000000000ull}, {0, 0x3fc0000000000000ull, 0xbfc0000000000000ull}}};
  const uint64_t want_m1[2][5][3] = {
      {{0xbfa999999999999aull, 0, 0}, {0x3f90624dd2f1a9fcull, 0x3fbd70a3d70a3d71ull, 0},
       {0x3f90624dd2f1a9fcull, 0xbf72515fdab8464eull, 0x3fbdb5d404a8f736ull},
       {0x3f90624dd2f1a9fcull, 0xbfceb851eb851eb8ull, 0},
       {0x3f90624dd2f1a9fcull, 0xbfbedaea02547b9bull, 0xbfbdb5d404a8f736ull}},
      {{0x3fa999999999999aull, 0, 0}, {0xbf90624dd2f1a9fcull, 0x3fceb851eb851eb8ull, 0},
       {0xbf90624dd2f1a9fcull, 0x3fc0000000000000ull, 0},
       {0xbf90624dd2f1a9fcull, 0x3f7cf68d4fff04dcull, 0x3fbe30972b000fb2ull},
       {0xbf90624dd2f1a9fcull, 0x3fc0000000000000ull, 0xbfbd70a3d70a3d71ull}}};
  for (int opt = 0; opt < 2; ++opt) {
    auto f = MakeW3();
    const std::vector<core::Vert> arm_before = f->arm->verts;
    const auto& o = opt == 0 ? hands::kWristW : hands::kM1;
    bool threw = false;
    std::string what;
    try {
      const auto ho = hands::PrepHands(f->s.chan2id, f->s.objects, f->s.bind4, o);
      CK(ho.size() == 2 && ho[0].second == 3 && ho[1].second == 4);
    } catch (const std::exception& e) {
      threw = true;
      what = e.what();
    }
    CKF(!threw, "%s: PrepHands threw %s", opt == 0 ? "wrist_w" : "m1", what.c_str());
    const auto& want = opt == 0 ? want_w : want_m1;
    int bad = 0;
    for (int h = 0; h < 2; ++h) {
      const core::Part& p = *f->s.objects[h == 0 ? 3 : 4]->ps[0];
      for (int j = 0; j < 5 && j < static_cast<int>(p.verts.size()); ++j)
        for (int c = 0; c < 3; ++c)
          if (Bits(p.verts[j].pos[c]) != want[h][j][c]) {
            ++bad;
            std::printf("  %s hand %d v%d[%d]: %s, want %016llx\n", opt == 0 ? "wrist_w" : "m1", h, j, c,
                        Hex16(p.verts[j].pos[c]).c_str(), (unsigned long long)want[h][j][c]);
          }
    }
    CKF(bad == 0, "%s: %d coordinates differ from _tuck_open_edge", opt == 0 ? "wrist_w" : "m1", bad);
    bool arm_same = f->arm->verts.size() == arm_before.size();
    for (size_t j = 0; arm_same && j < arm_before.size(); ++j)
      for (int c = 0; c < 3; ++c) arm_same = arm_same && Bits(f->arm->verts[j].pos[c]) == Bits(arm_before[j].pos[c]);
    if (opt == 0) {
      CKF(arm_same, "wrist_w: the arm edge is not tucked (its bytes are equal before and after)");
    } else {
      CKF(!arm_same, "m1: the arm edge is tucked (the fixture's arm vertex is on the rim)");
    }
  }
}

// The synthetic wrist band (w_pins.py band_objects): two sides, each a band object (20 with forearm 12 / hand 14; 21 with
// 13 / 15, shifted +1.0 in y) holding one converted part of three 8-vertex rings at x 0, 0.01, 0.02 (forearm-only, a
// blended ring with two tiny extra bones 7 (1.5e-6) and 9 (1e-5), hand-only) and 32 triangles; raws = 0xA0000000 + index,
// srcv = the vertex index.
struct BandOpts {
  bool exact_axis = false;    // bind4 forearm (-0.25, 0, 0): the axis is exactly +x
  int n_dummy = 0;            // extra unused vertices at x 5.0
  bool degenerate = false;    // side 20 starts with triangle (0, 8, 24), vertex 24 a copy of vertex 0's position
  // Final fix wave (final review A M1, M3). ring1_x: the blended ring's x. At 0.004 (= FRONT 4 / 1000.0, the second
  // front ring's distance) with exact_axis, each forearm ring vertex's second front target IS a blended-ring vertex, so
  // the closest point is that vertex exactly (l1, l2 in {0, 1}) and the new vertex takes its weights unblended. far_tri: side
  // 20 starts with triangle (10, f, f + 1), f and f + 1 at about 1e80 (weights 0.5 / 0.5: on no open forearm or hand
  // edge); vertex 10's own target lands on its corner A exactly (d = 0, first triangle wins), and there d00 * d11 and
  // d01 * d01 overflow to inf, so den = inf - inf is NaN: not 0, and l1 = 0 / NaN is not finite.
  double ring1_x = 0.01;
  bool far_tri = false;  // (not `far`: windows.h defines it as a macro)
};
constexpr double kRing[8][2] = {{0.02, 0.0},   {0.014, 0.014},   {0.0, 0.02},  {-0.014, 0.014},
                                {-0.02, 0.0},  {-0.014, -0.014}, {0.0, -0.02}, {0.014, -0.014}};
std::unique_ptr<SynthObjects> MakeBand(const BandOpts& o = {}) {
  auto s = std::make_unique<SynthObjects>();
  s->objects.resize(22);
  const struct {
    int64_t bid, fa, hd;
    double dy;
  } sides[] = {{20, 12, 14, 0.0}, {21, 13, 15, 1.0}};
  for (const auto& sd : sides) {
    core::Part& p = s->NewPart();
    for (int r = 0; r < 3; ++r)
      for (int k = 0; k < 8; ++k) {
        const double x = r == 0 ? 0.0 : (r == 1 ? o.ring1_x : 0.02);
        std::vector<std::pair<int64_t, double>> w;
        if (r == 0) w = {{sd.fa, 1.0}};
        if (r == 1) w = {{sd.fa, 0.5}, {sd.hd, 0.49998}, {7, 1.5e-6}, {9, 1e-5}};
        if (r == 2) w = {{sd.hd, 1.0}};
        AddVert(p, {x, kRing[k][0] + sd.dy, kRing[k][1]}, w);
      }
    std::vector<std::array<uint16_t, 3>> tris;
    if (o.degenerate && sd.bid == 20) {
      AddVert(p, p.verts[0].pos, {{sd.fa, 1.0}});
      tris.push_back({0, 8, 24});
    }
    if (o.far_tri && sd.bid == 20) {
      const uint16_t f = static_cast<uint16_t>(p.verts.size());
      AddVert(p, {1e80, 1e80, 0.0}, {{sd.fa, 0.5}, {sd.hd, 0.5}});
      AddVert(p, {1e80, 0.0, 1e80}, {{sd.fa, 0.5}, {sd.hd, 0.5}});
      tris.push_back({10, f, static_cast<uint16_t>(f + 1)});
    }
    for (int d = 0; d < o.n_dummy; ++d) AddVert(p, {5.0, d * 0.001, 0.0}, {{sd.fa, 1.0}});
    for (uint16_t r = 0; r < 2; ++r)
      for (uint16_t k = 0; k < 8; ++k) {
        const uint16_t a = r * 8 + k, b = r * 8 + (k + 1) % 8, c = (r + 1) * 8 + k, d = (r + 1) * 8 + (k + 1) % 8;
        tris.push_back({a, b, c});
        tris.push_back({b, d, c});
      }
    SetTris(p, tris);
    p.has_srcv = true;
    p.srcv.resize(p.verts.size());
    for (size_t i = 0; i < p.srcv.size(); ++i) p.srcv[i].pos[0] = static_cast<double>(i);
    s->objects[static_cast<size_t>(sd.bid)] = core::Object{{&p}, {sd.fa, sd.hd}};
  }
  s->chan2id.Set(0x9105, 20);
  s->chan2id.Set(0x9005, 14);
  s->chan2id.Set(0x910B, 21);
  s->chan2id.Set(0x900B, 15);
  s->bind4.Set(12, o.exact_axis ? core::Vec3{-0.25, 0.0, 0.0} : core::Vec3{-0.25, 0.001, 0.0005});
  s->bind4.Set(14, {0.021, 0.0, 0.0});
  s->bind4.Set(13, o.exact_axis ? core::Vec3{-0.25, 1.0, 0.0} : core::Vec3{-0.25, 1.0 + 0.001, 0.0005});
  s->bind4.Set(15, {0.021, 1.0, 0.0});
  return s;
}
// w_pins.py canon(): the band parts after the sleeve, as text.
std::string BandCanon(const SynthObjects& s) {
  std::string out;
  for (int bid : {20, 21}) {
    const core::Part& p = *s.objects[static_cast<size_t>(bid)]->ps[0];
    out += "band " + std::to_string(bid) + " n " + std::to_string(p.verts.size()) + " icount " + std::to_string(p.icount) + "\n";
    for (size_t i = 0; i < p.verts.size(); ++i) {
      out += "v " + std::to_string(i) + " " + Hex16(p.verts[i].pos[0]) + " " + Hex16(p.verts[i].pos[1]) + " " +
             Hex16(p.verts[i].pos[2]) + " |";
      for (const auto& [b, w] : p.verts[i].w4.items()) {  // weights as float32 bits (the closed form = lstsq after it)
        char h[12];
        std::snprintf(h, sizeof h, "%08x", static_cast<unsigned>(std::bit_cast<uint32_t>(static_cast<float>(w))));
        out += " " + std::to_string(b) + ":" + h;
      }
      out += " | ";
      char h[3];
      for (int k = 0; k < p.raw_stride; ++k) {
        std::snprintf(h, sizeof h, "%02x", p.raws[i * p.raw_stride + k]);
        out += h;
      }
      out += "\n";
    }
    auto hexb = [](const core::Bytes& b) {
      std::string r;
      char h[3];
      for (uint8_t x : b) {
        std::snprintf(h, sizeof h, "%02x", x);
        r += h;
      }
      return r;
    };
    out += "ib " + hexb(p.ib) + "\n";
    out += "meshes";
    for (const auto& m : p.meshes) out += " " + hexb(m);
    out += "\nsrcv";
    for (const auto& sv : p.srcv) out += " " + std::to_string(static_cast<long long>(sv.pos[0]));
    out += "\n";
  }
  return out;
}
void DumpText(const char* name, const std::string& text) {
  const char* dir = std::getenv("DOA4_SUITCONV_DUMP_DIR");
  if (!dir) return;
  std::ofstream f(std::filesystem::path(dir) / name, std::ios::binary);
  f.write(text.data(), static_cast<std::streamsize>(text.size()));
}

// w2_synth (audit item 3 (i)): SleeveWrists on the synthetic band, both ends (HAND_END 1) and the forearm end only
// (HAND_END 0). Counts: per end 8 seam edges -> 8 ring vertices x (back, seam, nf = 2 front rings) = 32 new vertices
// and 4 * (nf + 1) * 8 = 96 new triangles (both windings). The 1e-6 filter: bone 7 (1.5e-6 on the blended ring) reaches
// every front vertex at <= 0.4 * 1.5e-6 and is dropped; bone 9 (1e-5) reaches them at >= 2e-6 and is kept, on exactly the
// front rings (16 per end). Positions (float64 bits), weights (renormalised by ww / tot; as float32 bits, since the
// closed form of lstsq equals numpy's lstsq after the float32 pack, not in every float64 bit: the first pin run compared
// float64 bits and 23 of 128 lines differed by 1-2 ulps), raws, ib, meshes and the srcv extension: the whole canonical
// text equals the Python's (its SHA-1 pinned; the C++ text goes to DOA4_SUITCONV_DUMP_DIR on a miss).
void TestW2Synth() {
  Group("w2_synth");
  const struct {
    const char* label;
    int sleeve[4];
    size_t new_per_side;
    uint32_t icount;
    const char* sha;
  } rows[] = {{"both", {3, 4, 1, 1}, 64, 128 + 2 * 96 * 4, "799cff7c1e763398dd4c5010be8eec570b2bd9d2"},
              {"forearm", {3, 4, 1, 0}, 32, 128 + 96 * 4, "d2eaf4ddd71a1dd032106e18bb87b9709386becc"}};
  for (const auto& r : rows) {
    auto s = MakeBand();
    std::string what;
    try {
      wrist::SleeveWrists(s->objects, s->chan2id, s->bind4, r.sleeve);
    } catch (const std::exception& e) {
      what = e.what();
    }
    CKF(what.empty(), "%s: SleeveWrists threw %s", r.label, what.c_str());
    int b7 = 0, b9 = 0;
    for (int bid : {20, 21}) {
      const core::Part& p = *s->objects[static_cast<size_t>(bid)]->ps[0];
      CKF(p.verts.size() == 24 + r.new_per_side && p.icount == r.icount && p.raws.size() == p.verts.size() * 4 &&
              p.srcv.size() == p.verts.size(),
          "%s band %d: %zu vertices (want %zu), icount %u (want %u)", r.label, bid, p.verts.size(), 24 + r.new_per_side,
          p.icount, r.icount);
      for (size_t i = 24; i < p.verts.size(); ++i) {
        b7 += p.verts[i].w4.Contains(7);
        b9 += p.verts[i].w4.Contains(9);
      }
    }
    CKF(b7 == 0 && b9 == static_cast<int>(r.new_per_side), "%s: bone 7 on %d new vertices (want 0), bone 9 on %d (want %zu)",
        r.label, b7, b9, r.new_per_side);
    const std::string text = BandCanon(*s);
    const std::string sha = doa4::gamefiles::Sha1Hex(reinterpret_cast<const uint8_t*>(text.data()), text.size());
    CKF(sha == r.sha, "%s: canonical text %s, Python %s", r.label, sha.c_str(), r.sha);
    if (sha != r.sha) DumpText((std::string("w2_synth_") + r.label + "_cpp.txt").c_str(), text);
  }
}

// w2_refusals: one row per refusal, each with its fixed text (wrist.h).
void TestW2Refusals() {
  Group("w2_refusals");
  using Mod = void (*)(SynthObjects&);
  struct Row {
    const char* name;
    BandOpts o;
    int hand_end;
    Mod mod;
    const char* what;
  };
  const Row rows[] = {
      {"rigid band", {}, 1, [](SynthObjects& s) { s.objects[20]->pal.clear(); }, "wrist sleeve: band 0x9105 missing or rigid"},
      {"two converted decls", {}, 1,
       [](SynthObjects& s) {
         core::Part& q = s.NewPart();
         s.objects[20]->ps.push_back(&q);
       },
       "wrist sleeve: band 0x9105: expected one converted decl, got 2"},
      {"h4", {}, 1, [](SynthObjects& s) { s.objects[20]->ps[0]->h4.emplace(); },
       "wrist sleeve: band 0x9105: part with per-vertex extras"},
      {"few cold edges", {}, 1, [](SynthObjects& s) { s.objects[20]->ps[0]->verts[0].w4.Put(14, 1e-6); },
       "wrist sleeve: band 0x9105: too few forearm-only open edges (6)"},
      {"two forearm bones", {}, 1,
       [](SynthObjects& s) {
         core::Weights w;
         w.Put(16, 1.0);
         s.objects[20]->ps[0]->verts[0].w4 = w;
       },
       "wrist sleeve: band 0x9105: expected one forearm bone, got 2"},
      {"ring on the hand side", {}, 1, [](SynthObjects& s) { s.bind4.Set(12, {0.5, 0.001, 0.0005}); },
       "wrist sleeve: band 0x9105: ring not on the forearm side"},
      {"few hot edges", {}, 1, [](SynthObjects& s) { s.objects[20]->ps[0]->verts[16].w4.Put(14, 0.99); },
       "wrist sleeve: band 0x9105: too few hand-only open edges (6)"},
      {"hand ring not at the hand", {}, 1, [](SynthObjects& s) { s.bind4.Set(14, {0.03, 0.0, 0.0}); },
       "wrist sleeve: band 0x9105: hand ring not at the hand"},
      {"no mesh at the end", {}, 0,
       [](SynthObjects& s) { s.objects[20]->ps[0]->meshes = {MeshRec(0, s.objects[20]->ps[0]->icount - 4)}; },
       "wrist sleeve: band 0x9105: no mesh ends at the index buffer end"},
      {"seam outside the last mesh", {}, 0,
       [](SynthObjects& s) {
         core::Part& p = *s.objects[20]->ps[0];
         p.meshes = {MeshRec(0, 64), MeshRec(64, p.icount - 64)};
       },
       "wrist sleeve: band 0x9105: seam triangles outside the last mesh"},
      {"65535 vertices", {false, 65535 - 24 - 32, false}, 0, nullptr, "wrist sleeve: band 0x9105: 65535 or more vertices"},
      {"no channel", {}, 1, [](SynthObjects& s) {
         core::PyDict<int64_t, int64_t> c;
         c.Set(0x9005, 14);
         c.Set(0x910B, 21);
         c.Set(0x900B, 15);
         s.chan2id = c;
       },
       "wrist sleeve: no channel 0x9105"},
      {"no bind position", {}, 1, [](SynthObjects& s) {
         core::PyDict<int64_t, core::Vec3> b;
         b.Set(12, *s.bind4.Find(12));
         b.Set(13, *s.bind4.Find(13));
         b.Set(15, *s.bind4.Find(15));
         s.bind4 = b;
       },
       "wrist sleeve: no bind position for object 14"},
      {"degenerate triangle", {true, 0, true}, 1, nullptr, "wrist sleeve: band 0x9105: degenerate triangle at the front ring"},
      // final fix wave (final review A M3, ledger 95): the three branches with no row (wrist.cpp: the hand channel's
      // KeyError, the forearm's bind4 KeyError, the non-finite l1 / l2 with den != 0). The last shares its text with the
      // den == 0 row above; the fixture's den is NaN (BandOpts::far_tri), so only the isfinite test can refuse it (shown by
      // deleting that test in a source copy: the row goes red).
      {"no hand channel", {}, 1, [](SynthObjects& s) {
         core::PyDict<int64_t, int64_t> c;
         c.Set(0x9105, 20);
         c.Set(0x910B, 21);
         c.Set(0x900B, 15);
         s.chan2id = c;
       },
       "wrist sleeve: no channel 0x9005"},
      {"no forearm bind position", {}, 1, [](SynthObjects& s) {
         core::PyDict<int64_t, core::Vec3> b;
         b.Set(13, *s.bind4.Find(13));
         b.Set(14, *s.bind4.Find(14));
         b.Set(15, *s.bind4.Find(15));
         s.bind4 = b;
       },
       "wrist sleeve: no bind position for object 12"},
      {"non-finite l (den NaN)", {true, 0, false, 0.004, true}, 0, nullptr,
       "wrist sleeve: band 0x9105: degenerate triangle at the front ring"},
  };
  int ok = 0;
  for (const Row& r : rows) {
    auto s = MakeBand(r.o);
    if (r.mod) r.mod(*s);
    const int sleeve[4] = {3, 4, 1, r.hand_end};
    const core::Part& p = *s->objects[20]->ps[0];
    const size_t n_before = p.verts.size();
    const core::Bytes ib_before = p.ib;
    std::string what = "(no throw)";
    try {
      wrist::SleeveWrists(s->objects, s->chan2id, s->bind4, sleeve);
    } catch (const std::exception& e) {
      what = e.what();
    }
    const bool unchanged = p.verts.size() == n_before && p.ib == ib_before;
    CKF(what == r.what && unchanged, "%s: '%s' (want '%s'), band 20 %s", r.name, what.c_str(), r.what,
        unchanged ? "unchanged" : "CHANGED");
    ok += what == r.what && unchanged;
  }
  // the unmodified band at 65535 - 24 - 33 extra vertices is accepted (the limit's other side)
  {
    auto s = MakeBand({false, 65535 - 24 - 33, false});
    const int sleeve[4] = {3, 4, 1, 0};
    std::string what;
    try {
      wrist::SleeveWrists(s->objects, s->chan2id, s->bind4, sleeve);
    } catch (const std::exception& e) {
      what = e.what();
    }
    CKF(what.empty() && s->objects[20]->ps[0]->verts.size() == 65534u, "65534 vertices accepted: '%s', %zu", what.c_str(),
        s->objects[20]->ps[0]->verts.size());
  }
  std::printf("w2_refusals: %d/%zu rows refused with their text, band unchanged\n", ok, std::size(rows));
}

// w2_plain_sum (final fix wave, final review A M1, ledger 94): the front-ring weights are renormalised by a PLAIN
// left-to-right sum from 0.0 (CPython's sum over numpy float64 values, which are not exact floats), not by num::PySum's
// compensated sum. Vertex 10 (side 20's blended ring at x = 0.004, exact axis) holds bones 12, 14, 9 with the third
// separating set of np_runs/x040/task4/review/sum_sep.log; the second front target of forearm vertex 2 is vertex 10
// itself, so the new vertex's weights are w / tot of exactly those three values, summed in that order. Expected float32
// bits from that log's PLAIN loop (f32(w / plain_tot)): 3ec12bd3 3e96482e 3ea88bff; its compensated sum gives 3ec12bd4
// for the first. Neither is the C++'s output.
void TestW2PlainSum() {
  Group("w2_plain_sum");
  BandOpts o;
  o.exact_axis = true;
  o.ring1_x = 0.004;
  auto s = MakeBand(o);
  core::Weights w;
  w.Put(12, 0x1.37a90342db58bp-1);
  w.Put(14, 0x1.e4ed265426eb5p-2);
  w.Put(9, 0x1.0fee7bbd8fee1p-1);
  s->objects[20]->ps[0]->verts[10].w4 = w;
  const int sleeve[4] = {3, 4, 1, 0};
  std::string what;
  try {
    wrist::SleeveWrists(s->objects, s->chan2id, s->bind4, sleeve);
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(what.empty(), "SleeveWrists threw %s", what.c_str());
  auto f32 = [](double x) { return std::bit_cast<uint32_t>(static_cast<float>(x)); };
  const core::Part& p = *s->objects[20]->ps[0];
  int plain = 0, comp = 0;
  for (size_t i = 24; i < p.verts.size(); ++i) {
    const core::Weights& v = p.verts[i].w4;
    if (!v.Contains(12) || !v.Contains(14) || !v.Contains(9) || v.items().size() != 3) continue;
    const double* a = v.Find(12);
    const double* b = v.Find(14);
    const double* c = v.Find(9);
    if (!a || !b || !c) continue;
    if (f32(*b) == 0x3e96482eu && f32(*c) == 0x3ea88bffu) {
      plain += f32(*a) == 0x3ec12bd3u;
      comp += f32(*a) == 0x3ec12bd4u;
      std::printf("   w2_plain_sum: vertex %zu weights %08x %08x %08x\n", i, f32(*a), f32(*b), f32(*c));
    }
  }
  CKF(plain == 1 && comp == 0, "new vertices with the plain sum's bits: %d (want 1), with the compensated sum's: %d (want 0)",
      plain, comp);
}

// w2_dot_fused (audit item 7): numpy's `ab @ ap` is fused (OpenBLAS ddot); a plain left-to-right dot differs on this
// (q, triangle). A = 0, B = b, C = (0, 0, -1), q.z = 0: numpy gives d1 = b @ q = +1.955e-20 (exact sign +), plain gives
// 0.0, so plain takes the `d1 <= 0 and d2 <= 0` corner (r = A) while numpy goes on to the edge projection. Pinned from
// wrist_backing._closest (w_pins.py "== DOT").
void TestW2DotFused() {
  Group("w2_dot_fused");
  const auto D = [](uint64_t u) { return std::bit_cast<double>(u); };
  const core::Vec3 b{D(0x3fa4a14e118995ddull), D(0x3fa6612c884428afull), 0.0};
  const core::Vec3 q{D(0x3f838fed594cba0eull), D(0xbf820870c1ed5c92ull), 0.0};
  const core::Vec3 r = wrist::ClosestPoint(q, {0.0, 0.0, 0.0}, b, {0.0, 0.0, -1.0});
  CKF(Bits(r[0]) == 0x3c1072be4e05ee08ull && Bits(r[1]) == 0x3c11d7d36ad468c3ull && Bits(r[2]) == 0,
      "closest %s %s %s (want 3c1072be4e05ee08 3c11d7d36ad468c3 0; plain dot gives A = 0 0 0)", Hex16(r[0]).c_str(),
      Hex16(r[1]).c_str(), Hex16(r[2]).c_str());
}

// ---- X040 Task 5: rule E1 (--holder-palette-ref) and Helena's bow picks rows ----
// e1_palette_order: core::BuildObjects on one synthetic object (owner node 3, whose parent is node 2, so parent-first puts
// 2 first) with the flag on or off, against the FROZEN snapshot's own build_objects on the same nodes / parts / reference:
// doax2_work/oracle_040_eref/tools/e1_pins.py under interpreter E (-I -B), log np_runs/x040/task5/e1_pins.log. Each row's
// expected palette and OWNER_SLOT are that log's line for the row. Rows (audit task-5-s5-audit.md item 5):
//   P1 first-seen [5, 4, 2], reference [4, 7, 2]: parent-first [2, 5, 4], E1 [4, 2, 5], "E1 before parent-first" [2, 4, 5],
//      "pal = rpal" [4, 7, 2]: four different lists, so E1 off, E1 in the wrong place and a whole-palette copy all differ.
//   P2 first-seen [2, 4], reference [4, 6] (6 not in the palette): E1 [4, 2], "pal = rpal" [4, 6].
//   N0 = P1 with the flag off. N1 reference[0] not in the palette. N2 reference[0] already first. N3 ref.info has only 3
//   entries (oid 3 past its end). N4 empty reference palette. N5 the object holds its owner (owner-slot branch, E1 never
//   applies; neck id 3 so R13 allows it). N6 one bone: [2, 2] (E1 cannot act on one bone: its reference[0] would have to be
//   in the palette and not first). N7 a native-only object: E1 acts in the branch, then the natives override restores the
//   source palette [2, 5, 4] (E1 moved after the natives override would give [4, 2, 5]).
struct E1Row {
  const char* name;
  bool flag;
  std::vector<int64_t> first_seen;              // one vertex, weights in this (dict) order
  std::optional<std::vector<uint16_t>> rpal;    // ref.info[3].palette; nullopt: ref.info has 3 entries
  std::optional<int64_t> neck;                  // NECK_ID[0]
  std::optional<std::vector<int64_t>> native;   // the native source palette (nullopt: not native)
  const char* want_pal;                         // e1_pins.log
  const char* want_owner_slot;
};

std::string JoinI(const std::vector<int64_t>& v) {
  std::string s;
  for (size_t i = 0; i < v.size(); ++i) s += (i ? "," : "") + std::to_string(v[i]);
  return s.empty() ? "-" : s;
}

void TestE1PaletteOrder() {
  Group("e1_palette_order");
  const int64_t parents[] = {-1, 0, 1, 2, 1, 0, 5, 6};  // node index = node id
  const double ident[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  std::vector<tpr::Node> nodes;
  for (int64_t i = 0; i < 8; ++i) {
    std::vector<int64_t> ch;
    for (int64_t k = 0; k < 8; ++k)
      if (parents[k] == i) ch.push_back(k);
    nodes.push_back(tpr::Node::FromFloats(ident, i, parents[i], ch));
  }
  using V = std::vector<int64_t>;
  using U = std::vector<uint16_t>;
  const E1Row rows[] = {
      {"P1", true, V{5, 4, 2}, U{4, 7, 2}, std::nullopt, std::nullopt, "4,2,5", "-"},
      {"P2", true, V{2, 4}, U{4, 6}, std::nullopt, std::nullopt, "4,2", "-"},
      {"N0", false, V{5, 4, 2}, U{4, 7, 2}, std::nullopt, std::nullopt, "2,5,4", "-"},
      {"N1", true, V{5, 4, 2}, U{6, 4, 2}, std::nullopt, std::nullopt, "2,5,4", "-"},
      {"N2", true, V{5, 4, 2}, U{2, 4, 5}, std::nullopt, std::nullopt, "2,5,4", "-"},
      {"N3", true, V{5, 4, 2}, std::nullopt, std::nullopt, std::nullopt, "2,5,4", "-"},
      {"N4", true, V{5, 4, 2}, U{}, std::nullopt, std::nullopt, "2,5,4", "-"},
      {"N5", true, V{5, 3, 4}, U{4, 2, 5}, int64_t{3}, std::nullopt, "2,5,4", "3"},
      {"N6", true, V{2}, U{4, 2}, std::nullopt, std::nullopt, "2,2", "-"},
      {"N7", true, V{5, 4, 2}, U{4, 7, 2}, std::nullopt, V{2, 5, 4}, "2,5,4", "-"},
  };
  int ok_rows = 0;
  for (const E1Row& r : rows) {
    core::Context ctx;
    ctx.neck_id = r.neck;
    core::Model ref;
    ref.info.resize(r.rpal ? 8 : 3);
    if (r.rpal) ref.info[3].palette = *r.rpal;
    core::Part p;
    p.owner = 3;
    core::Vert v;
    for (int64_t b : r.first_seen) v.w4.Put(b, 0.25);
    p.verts.push_back(v);
    if (r.native) {
      core::NativeDecl nd;
      nd.src_pal = *r.native;
      p.native = nd;
    }
    std::string pal = "(threw)", slot;
    try {
      const core::BuiltObjects bo = core::BuildObjects(ctx, {&p}, nodes, ref, r.flag);
      pal = bo.objects.size() == 8 && bo.objects[3] ? JoinI(bo.objects[3]->pal) : "(no object 3)";
      slot = JoinI(V(ctx.owner_slot.begin(), ctx.owner_slot.end()));
    } catch (const std::exception& e) {
      pal = std::string("(threw: ") + e.what() + ")";
    }
    const bool ok = pal == r.want_pal && slot == r.want_owner_slot;
    CKF(ok, "%s: palette %s owner_slot %s, the snapshot's build_objects gives %s / %s", r.name, pal.c_str(), slot.c_str(),
        r.want_pal, r.want_owner_slot);
    ok_rows += ok;
  }
  std::printf("e1_palette_order: %d/10 rows equal the snapshot's build_objects\n", ok_rows);
}

// picks_helena_bows (audit items 1, 9): Helena's two bow costumes use the bow head pairs, vhe_cm_a 585/586 and vhe_dl_l
// 589/590; vhe_on_d and vhe_sk_a keep 591/592. Every row's head part pair against this table, written from
// doax2_work/oracle_040/manifest.txt (SHA-1 83fc53c1..., columns 6-7 of its 34 suit lines, extracted by awk into
// np_runs/x040/task5/manifest_parts.txt; "-" = kNoPart) and, for the 24 extra suits, from oracle_058's manifest.txt
// (a07ebf27..., X040 Task 10c), in kRows order. Exactly four rows carry 591/592.
void TestPicksHelenaBows() {
  Group("picks_helena_bows");
  constexpr uint16_t X = doa4::suits::kNoPart;
  const struct {
    const char* design;
    uint16_t tpr, cat;
  } want[] = {
      {"vks_ch_d", 509, 510}, {"vks_cs_a", 509, 510}, {"vks_on_o", 509, 510}, {"vks_hn_i", 509, 510},
      {"vay_cs_b", 543, 544}, {"vay_on_k", 543, 544}, {"vay_sk_d", 543, 544}, {"vht_cs_f", 559, 560},
      {"vht_sp_h", 559, 560}, {"vht_on_e", 559, 560}, {"vco_cs_i", 569, 570},
      {"vco_sk_c", 569, 570}, {"vco_ch_f", 569, 570}, {"vhe_cm_a", 585, 586},
      {"vhe_on_d", 591, 592}, {"vhe_sk_a", 591, 592}, {"vhe_dl_l", 589, 590}, {"vls_cs_h", 545, 546},
      {"vls_on_j", 545, 546}, {"vls_sp_a", 545, 546}, {"vcr_cs_g", 557, 558}, {"vcr_on_n", 557, 558},
      {"vcr_ch_e", 557, 558}, {"vcr_cm_c", 557, 558}, {"vle_cs_c", 517, 518}, {"vle_on_i", 517, 518},
      {"vle_sk_h", 517, 518}, {"vle_dl_a", 517, 518}, {"vtn_cs_e", X, X},     {"vtn_ch_i", X, X},
      {"vtn_sh_c", X, X},
      {"vks_sp_d", 509, 510}, {"vks_ch_d", 509, 510}, {"vht_sh_g", 559, 560},
      {"vht_on_e", 559, 560}, {"vco_sh_f", 569, 570}, {"vco_ch_f", 569, 570},
      {"vco_ch_f", 569, 570}, {"vhe_on_l", 591, 592}, {"vhe_cm_a", 585, 586}, {"vhe_cs_d", 591, 592},
      {"vls_tk_a", 545, 546}, {"vls_tk_a", 545, 546}, {"vcr_sp_c", 557, 558},
      {"vcr_hn_c", 557, 558}, {"vle_tk_c", 517, 518}, {"vle_sh_b", 517, 518},
      {"vle_sh_b", 517, 518}, {"vtn_on_y", X, X}, {"vtn_sp_e", X, X}, {"vtn_tk_b", X, X},
  };
  const auto& rows = doa4::suits::picks::kRows;
  CKF(std::size(rows) == 367 && std::size(want) == 51, "%zu picks rows (367), %zu legacy table rows (51)",
      std::size(rows), std::size(want));
  int n591_legacy = 0, n591_all = 0, equal = 0;
  for (size_t i = 0; i < std::size(rows); ++i) {
    const auto& r = rows[i];
    const bool is591 = r.part_tpr == 591 || r.part_cat == 592;
    n591_all += is591;
    if (i < std::size(want)) {
      n591_legacy += is591;
      const bool ok = SameStr(r.design, want[i].design) && r.part_tpr == want[i].tpr && r.part_cat == want[i].cat;
      CKF(ok, "row %zu %s: head part %u/%u, the oracle manifest says %s %u/%u", i, r.design, unsigned(r.part_tpr),
          unsigned(r.part_cat), want[i].design, unsigned(want[i].tpr), unsigned(want[i].cat));
      equal += ok;
    }
    if (r.character == 7) {
      const uint16_t wt = SameStr(r.design, "vhe_cm_a") ? 585 : SameStr(r.design, "vhe_dl_l") ? 589 : 591;
      const uint16_t wc = SameStr(r.design, "vhe_cm_a") ? 586 : SameStr(r.design, "vhe_dl_l") ? 590 : 592;
      CKF(r.part_tpr == wt && r.part_cat == wc, "Helena row %zu %s: head part %u/%u, want %u/%u", i, r.design,
          unsigned(r.part_tpr), unsigned(r.part_cat), unsigned(wt), unsigned(wc));
    }
  }
  CKF(n591_legacy == 4, "%d legacy picks rows carry 591/592 (4: vhe_on_d, vhe_sk_a, vhe_on_l c2, vhe_cs_d)", n591_legacy);
  CKF(n591_all == 33, "%d Wave 1+2 picks rows carry 591/592 (want 33)", n591_all);
  std::printf("picks_helena_bows: %d/51 legacy rows' head parts equal the oracle manifest; %d/367 rows carry 591/592\n",
              equal, n591_all);
}

// ---------------------------------------------------------------- X040 Task 6: the neck seams (task-6-s5-audit.md items 4,
// 11, 14, 17). Every expected value below is interpreter E's output (Python 3.12.1, numpy 1.26.3), printed by
//   E -I -B C:/Users/fsop1/doax2_work/oracle_040_nref/tools/neck_pins.py   (log np_runs/x040/task6/neck_pins.log)
// never the C++'s. (Bits is the w4_fade_width helper above.)

double FromBits(uint64_t u) { return std::bit_cast<double>(u); }

std::vector<int64_t> StableArgsort(std::span<const double> v) {
  std::vector<int64_t> o(v.size());
  for (size_t i = 0; i < o.size(); ++i) o[i] = static_cast<int64_t>(i);
  std::stable_sort(o.begin(), o.end(), [&](int64_t a, int64_t b) { return v[size_t(a)] < v[size_t(b)]; });
  return o;
}

// (a) np.argsort of a top ring with ties: n = 24, 3 distinct values (n >= 17, where numpy's introsort and a stable sort
// differ; census logs/argsort_ties.txt). The second check is the input on which the "stable argsort" mutant differs.
void TestNeckRingTies() {
  Group("neck_ring_ties");
  static const double kTieRing[24] = {-1.25, -1.25, -1.25, -1.25, -1.25, -1.25, -1.25, -1.25, -1.25, -1.25, 0.5, -1.25,
                                      0.5, -1.25, 2.75, 2.75, -1.25, 0.5, -1.25, 2.75, 2.75, 2.75, 2.75, 0.5};
  static const int64_t kTieOrderE[24] = {0, 18, 16, 13, 9, 8, 7, 11, 5, 4, 3, 2, 1, 6, 10, 12, 17, 23, 22, 14, 15, 19, 20, 21};
  const std::vector<int64_t> want(kTieOrderE, kTieOrderE + 24);
  const std::vector<int64_t> got = neck::RingOrder(kTieRing);
  CKF(got == want, "RingOrder differs from E's np.argsort on the 24-angle tie ring (an escalation, not a re-pin)");
  const std::vector<int64_t> stable = StableArgsort(kTieRing);
  CKF(stable != want, "the fixture separates numpy's order from a stable sort");
  {
    num::ScopedArgsortForTest swap(&StableArgsort);  // the "stable vs default argsort" mutant, in process
    CKF(neck::RingOrder(kTieRing) != want, "RingOrder goes through num::NpArgsort (a stable sort swapped in changes it)");
  }
  CKF(neck::RingOrder(kTieRing) == want, "the scoped swap is undone");
}

// (b) the three key sites (audit item 14): Key4 = int(round(c * 10000)) (neck_cover.py:40 ff.), RimKey = round(ang, 3)
// (:323), PosKey = round(v, 4) (convert.py:493). Key4 rows hold c with c * 10000 == x.5 exactly (asserted); RimKey and
// PosKey rows hold values where Python's correctly rounded result differs from floor(x * 10^n + 0.5) / 10^n (there is
// no exact decimal tie in binary), plus rows where the two agree.
void TestNeckRoundKeys() {
  Group("neck_round_keys");
  struct K4 {
    uint64_t c;
    int64_t even, away;
  };
  static const K4 kKey4[] = {{0x3f0a36e2eb1c432d, 0, 1},   {0x3f30624dd2f1a9fc, 2, 3},   {0x3f36f0068db8bac7, 4, 4},
                             {0x3f3d7dbf487fcb92, 4, 5},   {0x3f454c985f06f694, 6, 7},   {0x3f4bda5119ce075f, 8, 9},
                             {0xbf0a36e2eb1c432d, 0, -1},  {0xbf30624dd2f1a9fc, -2, -3}, {0xbf3d7dbf487fcb92, -4, -5}};
  int differ = 0;
  for (const K4& k : kKey4) {
    const double c = FromBits(k.c);
    const double p = c * 10000.0;
    CKF(p == std::floor(p) + 0.5 || p == std::ceil(p) - 0.5, "c = %.17g: c*10000 = %.17g is an exact .5", c, p);
    CKF(neck::Key4(c) == k.even, "Key4(%.17g) = %lld, E %lld", c, (long long)neck::Key4(c), (long long)k.even);
    differ += k.even != k.away;
  }
  CKF(differ == 8, "%d Key4 rows where half-even and half-away-from-zero differ (8)", differ);
  struct RD {
    uint64_t x, py, naive;
  };
  static const RD kRim[] = {{0x3ff0020c49ba5e35, 0x3ff0000000000000, 0x3ff004189374bc6a},   // 1.0005 -> 1.0 (naive 1.001)
                            {0x3f589374bc6a7efa, 0x3f60624dd2f1a9fc, 0x3f60624dd2f1a9fc},   // 0.0015
                            {0x400565604189374c, 0x4005666666666666, 0x4005666666666666},   // 2.6745
                            {0xbff0020c49ba5e35, 0xbff0000000000000, 0xbff0000000000000},   // -1.0005
                            {0x3fbf9db22d0e5604, 0x3fbf7ced916872b0, 0x3fbfbe76c8b43958},   // 0.1235 -> 0.123
                            {0x400852f1a9fbe76d, 0x400853f7ced91687, 0x400853f7ced91687},   // 3.0405
                            {0x3ff3c083126e978d, 0x3ff3be76c8b43958, 0x3ff3c28f5c28f5c3},   // 1.2345 -> 1.234
                            {0xbf647ae147ae147b, 0xbf689374bc6a7efa, 0xbf60624dd2f1a9fc}};  // -0.0025 -> -0.003
  static const RD kPos[] = {{0x3f23a92a30553261, 0x3f1a36e2eb1c432d, 0x3f1a36e2eb1c432d},   // 0.00015
                            {0x3ff000346dc5d639, 0x3ff00068db8bac71, 0x3ff00068db8bac71},   // 1.00005
                            {0xbf30624dd2f1a9fc, 0xbf33a92a30553261, 0xbf2a36e2eb1c432d},   // -0.00025 -> -0.0003
                            {0x3fbf9a6b50b0f27c, 0x3fbf9db22d0e5604, 0x3fbf9db22d0e5604},   // 0.12345
                            {0x3f36f0068db8bac7, 0x3f33a92a30553261, 0x3f3a36e2eb1c432d},   // 0.00035 -> 0.0003
                            {0x4005657a786c2268, 0x400565604189374c, 0x40056594af4f0d84}};  // 2.67455 -> 2.6745
  int rim_differ = 0, pos_differ = 0;
  for (const RD& r : kRim) {
    const double x = FromBits(r.x);
    CKF(Bits(neck::RimKey(x)) == r.py, "RimKey(%.17g) = %.17g, E round(x, 3) %.17g", x, neck::RimKey(x), FromBits(r.py));
    rim_differ += r.py != r.naive;
  }
  for (const RD& r : kPos) {
    const double x = FromBits(r.x);
    CKF(Bits(neck::PosKey(x)) == r.py, "PosKey(%.17g) = %.17g, E round(x, 4) %.17g", x, neck::PosKey(x), FromBits(r.py));
    pos_differ += r.py != r.naive;
  }
  CKF(rim_differ == 4 && pos_differ == 3, "rows where round() and the naive formula differ: rim %d (4), pos %d (3)",
      rim_differ, pos_differ);
}

// (c) ring_at's np.interp on the tiled ring, at both ends (outside ra_p and on its first / last knot), on a knot,
// between knots, on and next to a tied knot pair (-1.0 twice), and across the wrap.
void TestNeckInterp() {
  Group("neck_interp");
  static const double kRa[6] = {-2.5, -1.0, -1.0, 0.3, 1.2, 2.9};
  static const double kRy[6] = {0.031, 0.027, 0.044, 0.05, 0.036, 0.029};
  static const uint64_t kAt[][2] = {
      {0xc034000000000000, 0x3f9fbe76c8b43958}, {0x4034000000000000, 0x3f9db22d0e560419},
      {0xc02190fdaa22168c, 0x3f9fbe76c8b43958}, {0x40225dca76eee359, 0x3f9db22d0e560419},
      {0x3fd3333333333333, 0x3fa999999999999a}, {0x3fe6666666666666, 0x3fa66a0a77b1b88c},
      {0xbff0000000000000, 0x3fa6872b020c49ba}, {0xbfefae147ae147ae, 0x3fa68d37ac915040},
      {0xbff028f5c28f5c29, 0x3f9bace0e5d01aa7}, {0x4008cccccccccccd, 0x3f9e28e711a1fba1},
      {0xc008cccccccccccd, 0x3f9e5a48bed052c1}, {0x400921fb54442d18, 0x3f9e4197e8392731},
      {0xc00921fb54442d18, 0x3f9e4197e8392731}, {0x400e43f6a8885a30, 0x3f9fbe76c8b43958}};
  for (const auto& r : kAt) {
    const double a = FromBits(r[0]);
    const double got = neck::RingAt(kRa, kRy, a);
    CKF(Bits(got) == r[1], "RingAt(%.17g) = %.17g (0x%016llx), E %.17g", a, got, (unsigned long long)Bits(got),
        FromBits(r[1]));
  }
}

// (d) _open_loops (audit item 11): loop start order follows the first-seen adjacency key, the walk takes the first unseen
// neighbour, a welded duplicate keeps the LAST position assigned (pos[W] = P), an interior edge (count 2) and a closed
// tetrahedron give no loop.
void TestNeckOpenLoops() {
  Group("neck_open_loops");
  static const double kLoopP[][3] = {{0.0, 0.02, 0.0},  {0.01, 0.02, 0.0},     {0.01, 0.02, 0.01}, {0.0, 0.02, 0.01},
                                     {0.05, 0.02, 0.0}, {0.06, 0.02, 0.0},     {0.055, 0.02, 0.01}, {0.06, 0.02, 1e-05},
                                     {0.1, 0.0, 0.0},   {0.11, 0.0, 0.0},      {0.1, 0.01, 0.0},   {0.1, 0.0, 0.01}};
  static const std::array<int64_t, 3> kLoopT[] = {{6, 7, 4}, {2, 3, 0}, {0, 1, 2}, {8, 9, 10}, {8, 10, 11}, {8, 11, 9},
                                                  {9, 11, 10}};
  static const uint64_t kPos[][3] = {
      {0x0000000000000000, 0x3f947ae147ae147b, 0x0000000000000000}, {0x3f847ae147ae147b, 0x3f947ae147ae147b, 0x0000000000000000},
      {0x3f847ae147ae147b, 0x3f947ae147ae147b, 0x3f847ae147ae147b}, {0x0000000000000000, 0x3f947ae147ae147b, 0x3f847ae147ae147b},
      {0x3fa999999999999a, 0x3f947ae147ae147b, 0x0000000000000000}, {0x3faeb851eb851eb8, 0x3f947ae147ae147b, 0x3ee4f8b588e368f1},
      {0x3fac28f5c28f5c29, 0x3f947ae147ae147b, 0x3f847ae147ae147b}, {0x3fb999999999999a, 0x0000000000000000, 0x0000000000000000},
      {0x3fbc28f5c28f5c29, 0x0000000000000000, 0x0000000000000000}, {0x3fb999999999999a, 0x3f847ae147ae147b, 0x0000000000000000},
      {0x3fb999999999999a, 0x0000000000000000, 0x3f847ae147ae147b}};
  std::vector<core::Vec3> P;
  for (const auto& p : kLoopP) P.push_back(core::Vec3{p[0], p[1], p[2]});
  const neck::Loops L = neck::OpenLoops(P, kLoopT);
  const std::vector<std::vector<int64_t>> want{{5, 6, 4}, {2, 3, 0, 1}};
  CKF(L.loops == want, "loops differ from E's _open_loops [[5, 6, 4], [2, 3, 0, 1]] (%zu loops)", L.loops.size());
  bool pos_ok = L.pos.size() == 11;
  for (size_t i = 0; pos_ok && i < 11; ++i)
    for (int c = 0; c < 3; ++c) pos_ok = pos_ok && Bits(L.pos[i][c]) == kPos[i][c];
  CKF(pos_ok, "welded positions equal E's pos (11 rows; row 5 is vertex 7's, the last assigned)");
}

// ---- X040 Task 7a: the chain port (chains::Prep / Build / MergeHead and their seams) on synthetic inputs ----
// Every expected value below is printed by np_runs/x040/task7/chain_pins.py: the frozen snapshot's chain_port.py (copied,
// then imported from the copy) run under interpreter E (numpy 1.26.3) on the SAME synthetic fixture that MakeChainFixture
// builds here (a synthetic DOAX2 .cat with two kind-1 chains over one rule-A1 part, no game bytes). The pins block is
// pasted from its output (np_runs/x040/task7/chain_pins.txt).
namespace chain_pins {
// chain_pins.py (np_runs/x040/task7) under E, numpy 1.26.3 ; q3 x = 0.0005 3f40624dd2f1a9fc
static constexpr double kQ3x = 0x1.0624dd2f1a9fcp-11;
// 768 bytes
static const char* const kChainCatHex =
    "000000000000000000000020000000000000000000000000000000000000000074647061636b00000000000000000000000000000000000000000000"
    "000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000200000000000060"
    "01000000000000200100000000000090ff0000000000000002005a003d4ccccd3dcccccd3e4ccccd3e99999a00000000bd800000bd80000000000000"
    "00000000bc75c28fbccccccd000000003f800000400000004040000040800000112233440000010000000190000001a0000002000000021801020304"
    "05060708aabbccdd000000000000000001005a003d4ccccd3dcccccd3e4ccccd3e99999a00000000bd800000bd8000000000000000000000bc75c28f"
    "bccccccd000000003f8000004000000040400000408000001122334400000100000002300000024000000270000002780102030405060708aabbccdd"
    "0000000000000000000300000000000000000000bd4ccccd3d23d70a0000000000000000000200003f8000003c23d70abd75c28f3cf5c28fbdcccccd"
    "3d4ccccd0004000000000000bca3d70abd8f5c293cf5c28f3d23d70a3d4ccccd02030000000000003d4ccccd000000003ca3d70a0000000000000000"
    "00ff000000000000000000000000000000000000000000000000000000000000ffff000500000000000000000000000080000000bd4ccccd00000000"
    "3f8000003c23d70abd4ccccd800000003f8000004479c00040e00000410000004110000080000000bdcccccd80000000800000004479c00800000000"
    "00000000000000000000000000000000000000000000000000000001000000208000004000000060ffffffff00000000000000000000000000000000"
    "000000000000000000000000fffe00050000000000000000000000003ca3d70a80000000000000000000000000000000bcf5c28f0000000000000000"
    "4479c0000000000000000000000000000000002000000060ffffffff0000000000000000000000000000000000000000";
// 608 bytes
static const char* const kChainSecHex =
    "01000000000000200100000000000090ff00000000000000000000000000000002005a003d4ccccd3dcccccd3e4ccccd3e99999a3a449ba6bd3ca3d7"
    "bd851eb800000000000000003dcccccdbca3d70a000000003f800000400000004040000040800000112233440000010000000190000001a0000001f0"
    "000002000000000000000000aabbccdd000000000000000001005a003d4ccccd3dcccccd3e4ccccd3e99999a3a449ba6bd3ca3d7bd851eb800000000"
    "000000003dcccccdbca3d70a000000003f80000040000000404000004080000011223344000001000000021000000220000002500000025800000000"
    "00000000aabbccdd0000000000000000000300003a83126f3c23d70abd50e5603d2740da0000000000000000000200003f8000003c343958bd79db22"
    "3cf5c28fbdc51eb93d8147ae000400003a83126fbc3851ebbd9168733cf5c28f3d2e147b3d4ccccd02030000000000003d23d70abb03126f3ca22222"
    "000000000000000000ff000000000000000000000000000000000000000000000000000000000000fffe000000000000000000000000000080000000"
    "bd4ccccd000000003f8000003c23d70abd4ccccd800000003f8000004479c00000000000000000000000000080000000bdcccccd8000000080000000"
    "4479c00000000000000000000000000001000001010000180100003001000048ffffffff000000000000000000000000fffe00000000000000000000"
    "000000003ca3d70a80000000000000000000000000000000bcf5c28f00000000000000004479c0000000000000000000000000000100001801000048"
    "ffffffff00000000";
// 608 bytes
static const char* const kChainSecNoPullHex =
    "01000000000000200100000000000090ff00000000000000000000000000000002005a003d4ccccd3dcccccd3e4ccccd3e99999a3a449ba6bd3ca3d7"
    "bd851eb80000000000000000bc75c28fbccccccd000000003f800000400000004040000040800000112233440000010000000190000001a0000001f0"
    "000002000000000000000000aabbccdd000000000000000001005a003d4ccccd3dcccccd3e4ccccd3e99999a3a449ba6bd3ca3d7bd851eb800000000"
    "00000000bc75c28fbccccccd000000003f80000040000000404000004080000011223344000001000000021000000220000002500000025800000000"
    "00000000aabbccdd0000000000000000000300003a83126f3c23d70abd50e5603d2740da0000000000000000000200003f8000003c343958bd79db22"
    "3cf5c28fbdc51eb93d8147ae000400003a83126fbc3851ebbd9168733cf5c28f3d2e147b3d4ccccd02030000000000003d23d70abb03126f3ca22222"
    "000000000000000000ff000000000000000000000000000000000000000000000000000000000000fffe000000000000000000000000000080000000"
    "bd4ccccd000000003f8000003c23d70abd4ccccd800000003f8000004479c00000000000000000000000000080000000bdcccccd8000000080000000"
    "4479c00000000000000000000000000001000001010000180100003001000048ffffffff000000000000000000000000fffe00000000000000000000"
    "000000003ca3d70a80000000000000000000000000000000bcf5c28f00000000000000004479c0000000000000000000000000000100001801000048"
    "ffffffff00000000";
// 72 bytes
static const char* const kChainHeadHex =
    "0100000000000020ff0000000000000000000000000000000000000000000000e3eaf1f8ff060d141b222930373e454c535a61686f767d848b9299a0"
    "a7aeb5bcc3cad1d8dfe6edf4";
// 64 bytes
static const char* const kChainRefCatHex =
    "00000000000000000000001000000000010000000000010001000000000001100100000000000120ff00000000000000000000000000000000000000"
    "00000000";
// 688 bytes
static const char* const kChainMergedHex =
    "0100000000000020010000000000007001000000000000e0ff00000000000000e3eaf1f8ff060d141b222930373e454c535a61686f767d848b9299a0"
    "a7aeb5bcc3cad1d8dfe6edf4000000000000000001000000000000200100000000000090ff00000000000000000000000000000002005a003d4ccccd"
    "3dcccccd3e4ccccd3e99999a3a449ba6bd3ca3d7bd851eb800000000000000003dcccccdbca3d70a000000003f800000400000004040000040800000"
    "1122334400000150000001e0000001f000000240000002500000000000000000aabbccdd000000000000000001005a003d4ccccd3dcccccd3e4ccccd"
    "3e99999a3a449ba6bd3ca3d7bd851eb800000000000000003dcccccdbca3d70a000000003f8000004000000040400000408000001122334400000150"
    "0000026000000270000002a0000002a80000000000000000aabbccdd0000000000000000000300003a83126f3c23d70abd50e5603d2740da00000000"
    "00000000000200003f8000003c343958bd79db223cf5c28fbdc51eb93d8147ae000400003a83126fbc3851ebbd9168733cf5c28f3d2e147b3d4ccccd"
    "02030000000000003d23d70abb03126f3ca22222000000000000000000ff000000000000000000000000000000000000000000000000000000000000"
    "fffe000000000000000000000000000080000000bd4ccccd000000003f8000003c23d70abd4ccccd800000003f8000004479c0000000000000000000"
    "0000000080000000bdcccccd80000000800000004479c00000000000000000000000000001000001010000180100003001000048ffffffff00000000"
    "0000000000000000fffe00000000000000000000000000003ca3d70a80000000000000000000000000000000bcf5c28f00000000000000004479c000"
    "0000000000000000000000000100001801000048ffffffff00000000";
static const char* const kChainState =
    "o0 pal=\n"
    "p0 owner=0 w=0 h4=- rigid=0 anchor=-\n"
    " v 3f489374bc6a7efa,3feb1b3333333332,bfc0ef9db22d0e56 0:3ff0000000000000\n"
    " v 3fb28f5c28f5c28f,3fea05bc01a36e2f,bfc8000000000000 0:3ff0000000000000\n"
    " v 3f489374bc6a7efa,3fe91b3333333332,bfc8ef9db22d0e56 0:3ff0000000000000\n"
    " v 3f85810624dd2f1b,3fe6000000000000,bfc8000000000000 0:3ff0000000000000\n"
    " v 3fe051eb851eb852,3fe0000000000000,3fe0000000000000 0:3ff0000000000000\n"
    "p2 owner=0 w=1 h4=- rigid=1 anchor=3f489374bc6a7efa,3fec9b3333333332,bfafbe76c8b43958\n"
    " v 3f489374bc6a7efa,3feb1b3333333332,bfc0ef9db22d0e56 0:3ff0000000000000\n"
    " v 3f489374bc6a7efa,3fe91b3333333332,bfc8ef9db22d0e56 0:3ff0000000000000\n"
    " v 3f489374bc6a7efa,3fe91b3333333332,bfc8e79db22d0e56 0:3ff0000000000000\n"
    " v bfaf9db22d0e5604,3fe71b3333333332,bfc0ef9db22d0e56 0:3ff0000000000000\n"
    "o1 pal=0,2\n"
    "p1 owner=1 w=0 h4=2 rigid=0 anchor=-\n"
    " v bfaf9db22d0e5604,3fe71b3333333332,bfc0ef9db22d0e56 0:3fe0000000000000,2:3fe0000000000000\n"
    " v 3fd3333333333333,3fd3d70a3d70a3d7,3fd3333333333333 0:3fe0000000000000,2:3fe0000000000000\n"
    "o2 pal=\n"
    "p3 owner=2 w=0 h4=- rigid=0 anchor=-\n"
    " v 3fb0000000000000,3fea000000000000,bfc8000000000000 2:3ff0000000000000\n"
    ;
// AnchorSum order fixture: maps kMove p0 = 0, q0 = the terms, weights 1.0, piv0 = 0
// sequential (Python sum from 0): ['3ff0000000000000', '3ff0000000000000', '0000000000000000']  pairwise: ['0000000000000000', '3ff0000000000000', '0000000000000000']
// AnchorSum sign fixture: one term, weight -1.0, map output +0.0: Python sum ['0000000000000000', '0000000000000000', '0000000000000000']  first-term start ['8000000000000000', '8000000000000000', '8000000000000000']
// GroupKeyOf (0.0005, 0.0025, 0.1235) -> ['0000000000000000', '3f60624dd2f1a9fc', '3fbfbe76c8b43958'] ; Python round ['3f50624dd2f1a9fc', '3f689374bc6a7efa', '3fbf7ced916872b0']
// GroupKeyOf (-0.0025, 1.0005, -0.0005) -> ['bf60624dd2f1a9fc', '3ff0000000000000', '8000000000000000'] ; Python round ['bf689374bc6a7efa', '3ff0000000000000', 'bf50624dd2f1a9fc']
// GroupKeyOf (0.7071067811865476, 0.0, -0.7071067811865476) -> ['3fe69fbe76c8b439', '0000000000000000', 'bfe69fbe76c8b439'] ; Python round ['3fe69fbe76c8b439', '0000000000000000', 'bfe69fbe76c8b439']
// rest pull words 000000003dcccccdbca3d70a
}  // namespace chain_pins

static std::vector<uint8_t> FromHex(const char* h) {
  std::vector<uint8_t> out;
  for (size_t i = 0; h[i] && h[i + 1]; i += 2) {
    auto nib = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    out.push_back(static_cast<uint8_t>(nib(h[i]) * 16 + nib(h[i + 1])));
  }
  return out;
}
static std::string HexD(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%016llx", (unsigned long long)Bits(v));
  return b;
}
static uint32_t BeU32(const std::vector<uint8_t>& b, size_t o) {
  return o + 4 <= b.size() ? (uint32_t(b[o]) << 24 | uint32_t(b[o + 1]) << 16 | uint32_t(b[o + 2]) << 8 | b[o + 3]) : 0;
}
static size_t FirstDiff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
  size_t i = 0;
  while (i < a.size() && i < b.size() && a[i] == b[i]) ++i;
  return i;
}

// The fixture of chain_pins.py, built the same way (same literals, same part order: tag = Part::index).
struct ChainFixture {
  std::vector<std::unique_ptr<core::Part>> parts;
  core::Model suit, body;
  core::Maps maps;
  core::PyDict<int64_t, int64_t> chan2id;
  core::PyDict<int64_t, core::Vec3> bind4;
  std::vector<std::optional<core::Object>> objects;
  std::vector<tpr::ObjGeo> geos;
};
static tpr::Decl StrideDecl(uint32_t stride) {
  tpr::Decl d;
  core::Bytes t(16, 0);
  t[4] = uint8_t(stride >> 24), t[5] = uint8_t(stride >> 16), t[6] = uint8_t(stride >> 8), t[7] = uint8_t(stride);
  d.tails.push_back(t);
  return d;
}
static core::RetargetMap Seg(core::Vec3 p0, core::Vec3 q0, int ax, double s) {
  core::RetargetMap m;
  m.kind = core::RetargetMap::kSeg;
  m.p0 = p0, m.q0 = q0, m.ax = ax, m.s = s;
  return m;
}
static std::unique_ptr<ChainFixture> MakeChainFixture() {
  auto f = std::make_unique<ChainFixture>();
  f->suit.name = "synth_suit";
  f->suit.cat = std::make_shared<const core::Bytes>(FromHex(chain_pins::kChainCatHex));
  f->suit.joint.Set(5, {0.0625, 0.875, -0.125});
  f->suit.geo.resize(6);
  f->suit.geo[5].decls.push_back(StrideDecl(0x20));
  f->body.name = "synth_body";
  f->body.joint.Set(0, {0.0, 0.9375, 0.0});
  f->body.joint.Set(2, {0.0, 1.25, 0.0});
  f->maps.maps.Set(0, Seg({0.0, 0.9375, 0.0}, {0.001, 0.95, 0.002}, 1, 1.0625));
  f->maps.maps.Set(2, Seg({0.0, 1.25, 0.0}, {0.0, 1.3, -0.004}, 0, 0.96875));
  f->chan2id.Set(0x9000, 0);
  f->chan2id.Set(0x9002, 2);
  f->chan2id.Set(0x9101, 2);
  f->bind4.Set(0, {0.0, 0.94, 0.003});
  f->bind4.Set(1, {0.0, 1.0, 0.0});
  f->bind4.Set(2, {0.0, 1.31, -0.002});
  const std::vector<core::Vec3> s{{0.0625, 0.8125, -0.1875}, {0.0625, 0.75, -0.25}, {0.0625, 0.75, -0.249755859375},
                                  {0.0, 0.6875, -0.1875}};
  const std::vector<core::Vec3> q2{{0.0628, 0.8125, -0.1875}, {0.0625, 0.8132, -0.1875}, {0.0625, 0.75, -0.2498779296875},
                                   {chain_pins::kQ3x, 0.6875, -0.1875}, {0.5, 0.5, 0.5}};
  const std::vector<core::Vec3> q1{{0.0, 0.6875, -0.187255859375}, {0.3, 0.3, 0.3}};
  auto part = [&](int tag) {
    f->parts.push_back(std::make_unique<core::Part>());
    f->parts.back()->index = tag;
    return f->parts.back().get();
  };
  auto w = [](std::initializer_list<std::pair<int64_t, double>> l) {
    core::Weights x;
    for (const auto& [b, v] : l) x.Put(b, v);
    return x;
  };
  core::Part* Q2 = part(0);
  for (const auto& v : q2) {
    Q2->srcv.push_back({v, {}});
    Q2->verts.push_back({{v[0] + 0.01, v[1], v[2]}, w({{0, 1.0}})});
  }
  Q2->has_srcv = true;
  core::Part* Q1 = part(1);
  for (const auto& v : q1) {
    Q1->srcv.push_back({v, {}});
    Q1->verts.push_back({{v[0], v[1] + 0.01, v[2]}, w({{0, 0.5}, {2, 0.5}})});
  }
  Q1->has_srcv = true;
  Q1->h4 = std::vector<std::array<double, 4>>(2, {0.5, 0.5, 0.0, 0.0});
  Q1->owner = 1;
  core::Part* P = part(2);
  P->has_model = true;
  P->model = &f->suit;
  P->obj_id = 5;
  P->decl_index = 0;
  P->owner = 1;
  P->attach = core::AttachInfo{{{0, 0.75}, {2, 0.25}}, w({{0, 0.75}, {2, 0.25}}), 1, {0.0, -0.015625, 0.0078125}};
  for (const auto& v : s) {
    P->srcv.push_back({v, {{0, 0.75}, {2, 0.25}}});
    P->verts.push_back({{v[0] + 0.002, v[1] + 0.001, v[2]}, w({{0, 0.75}, {2, 0.25}})});
  }
  P->has_srcv = true;
  P->h4 = std::vector<std::array<double, 4>>(4, {0.75, 0.25, 0.0, 0.0});
  core::Part* N = part(3);
  N->native = core::NativeDecl{};
  N->srcv.push_back({s[0], {}});
  N->verts.push_back({s[0], w({{2, 1.0}})});
  N->has_srcv = true;
  N->owner = 2;
  f->objects.push_back(core::Object{{Q2}, {}});
  f->objects.push_back(core::Object{{Q1, P}, {0, 2}});
  f->objects.push_back(core::Object{{N}, {}});
  f->geos.resize(3);
  f->geos[0].decls = {StrideDecl(0x14), StrideDecl(0x18)};
  f->geos[1].decls = {StrideDecl(0x30)};
  f->geos[2].decls = {StrideDecl(0x10)};
  return f;
}
// chain_pins.state(objects): per object its palette, per part owner / writable / h4 / chain_rigid / chain_anchor, per
// vertex the position bits and the weights in dict order.
static std::string ChainState(const ChainFixture& f) {
  std::string out;
  for (size_t oi = 0; oi < f.objects.size(); ++oi) {
    const auto& ob = f.objects[oi];
    if (!ob) {
      out += "o" + std::to_string(oi) + " none\n";
      continue;
    }
    std::string pal;
    for (int64_t b : ob->pal) pal += (pal.empty() ? "" : ",") + std::to_string(b);
    out += "o" + std::to_string(oi) + " pal=" + pal + "\n";
    for (const core::Part* p : ob->ps) {
      out += "p" + std::to_string(p->index) + " owner=" + std::to_string(p->owner) + " w=" + std::to_string(int(p->writable)) +
             " h4=" + (p->h4 ? std::to_string(p->h4->size()) : std::string("-")) + " rigid=" +
             std::to_string(int(p->chain_rigid)) + " anchor=" +
             (p->chain_rigid ? HexD(p->chain_anchor[0]) + "," + HexD(p->chain_anchor[1]) + "," + HexD(p->chain_anchor[2])
                             : std::string("-")) +
             "\n";
      for (const core::Vert& v : p->verts) {
        std::string ws;
        for (const auto& [b, x] : v.w4.items()) ws += (ws.empty() ? "" : ",") + std::to_string(b) + ":" + HexD(x);
        out += " v " + HexD(v.pos[0]) + "," + HexD(v.pos[1]) + "," + HexD(v.pos[2]) + " " + ws + "\n";
      }
    }
  }
  return out;
}

// chain_group_key: np.round(u / norm, 3) per component at .0005 boundaries (x * 1000 == k + 0.5 exactly): numpy's
// half-even, NOT Python's round() and NOT half-away (both give the other neighbour on 0.0005, 0.0025, -0.0025, -0.0005).
void TestChainGroupKey() {
  Group("chain_group_key");
  struct Row {
    core::Vec3 in;
    uint64_t want[3], py[3];
  };
  static const Row kRows[] = {
      {{0.0005, 0.0025, 0.1235}, {0x0000000000000000, 0x3f60624dd2f1a9fc, 0x3fbfbe76c8b43958},
       {0x3f50624dd2f1a9fc, 0x3f689374bc6a7efa, 0x3fbf7ced916872b0}},
      {{-0.0025, 1.0005, -0.0005}, {0xbf60624dd2f1a9fc, 0x3ff0000000000000, 0x8000000000000000},
       {0xbf689374bc6a7efa, 0x3ff0000000000000, 0xbf50624dd2f1a9fc}},
      {{0.70710678118654757, 0.0, -0.70710678118654757}, {0x3fe69fbe76c8b439, 0x0000000000000000, 0xbfe69fbe76c8b439},
       {0x3fe69fbe76c8b439, 0x0000000000000000, 0xbfe69fbe76c8b439}}};
  int differ_py = 0;
  for (const Row& r : kRows) {
    const core::Vec3 k = chains::GroupKeyOf(r.in);
    for (int c = 0; c < 3; ++c) {
      CKF(Bits(k[c]) == r.want[c], "GroupKeyOf(%.17g)[%d] = %s, np.round %016llx", r.in[c], c, HexD(k[c]).c_str(),
          (unsigned long long)r.want[c]);
      differ_py += r.want[c] != r.py[c];
    }
  }
  CKF(differ_py == 5, "the fixture holds 5 components where Python's round() differs from numpy's (%d)", differ_py);
}

// chain_sum_order: the anchor `sum(wt * maps[bb](piv0) ...)` is Python's sequential sum from the int 0 (census row 16).
// Order fixture (kMove maps, weights 1.0): x terms 1, 1e16, -1e16, 1 -> sequential 1.0, NOT the pairwise
// (1 + 1e16) + (-1e16 + 1) = 0.0. Sign fixture: one term -1.0 * (+0.0) = -0.0 -> +0.0 (0 + -0.0), NOT -0.0 (a sum started
// from the first term).
void TestChainSumOrder() {
  Group("chain_sum_order");
  core::Maps maps;
  auto mv = [](core::Vec3 q0) {
    core::RetargetMap m;
    m.kind = core::RetargetMap::kMove;
    m.q0 = q0;
    return m;
  };
  maps.maps.Set(10, mv({1.0, 0.1, 0.0}));
  maps.maps.Set(11, mv({1e16, 0.2, 0.0}));
  maps.maps.Set(12, mv({-1e16, 0.3, 0.0}));
  maps.maps.Set(13, mv({1.0, 0.4, 0.0}));
  maps.maps.Set(20, mv({0.0, 0.0, 0.0}));
  const core::Vec3 a = chains::AnchorSum({{10, 1.0}, {11, 1.0}, {12, 1.0}, {13, 1.0}}, maps, {0.0, 0.0, 0.0});
  CKF(Bits(a[0]) == 0x3ff0000000000000 && Bits(a[1]) == 0x3ff0000000000000 && Bits(a[2]) == 0,
      "AnchorSum = %s %s %s, Python sum 3ff0000000000000 3ff0000000000000 0 (pairwise gives x = 0)", HexD(a[0]).c_str(),
      HexD(a[1]).c_str(), HexD(a[2]).c_str());
  const core::Vec3 z = chains::AnchorSum({{20, -1.0}}, maps, {0.0, 0.0, 0.0});
  CKF(Bits(z[0]) == 0 && Bits(z[1]) == 0 && Bits(z[2]) == 0, "AnchorSum of -1.0 * (+0.0) = %s %s %s, Python sum +0.0",
      HexD(z[0]).c_str(), HexD(z[1]).c_str(), HexD(z[2]).c_str());
}

// chain_rest_pull_bytes: WriteRecordHeader writes the pivot at +0x14 and, with rest_pull, the words of
// struct.pack('>3f', 0, 0.10, -0.02) = 00000000 3dcccccd bca3d70a at +0x24 (E); without it +0x24 keeps its bytes.
void TestChainRestPullBytes() {
  Group("chain_rest_pull_bytes");
  for (bool pull : {true, false}) {
    std::vector<uint8_t> rec(0x68, 0xEE);
    chains::WriteRecordHeader(rec, {0.25, -0.5, 1.0}, pull);
    CKF(BeU32(rec, 0x14) == 0x3e800000 && BeU32(rec, 0x18) == 0xbf000000 && BeU32(rec, 0x1C) == 0x3f800000,
        "pull %d: pivot words %08x %08x %08x", int(pull), BeU32(rec, 0x14), BeU32(rec, 0x18), BeU32(rec, 0x1C));
    const bool words = pull ? (BeU32(rec, 0x24) == 0 && BeU32(rec, 0x28) == 0x3dcccccd && BeU32(rec, 0x2C) == 0xbca3d70a)
                            : (BeU32(rec, 0x24) == 0xEEEEEEEE && BeU32(rec, 0x28) == 0xEEEEEEEE && BeU32(rec, 0x2C) == 0xEEEEEEEE);
    CKF(words, "pull %d: +0x24 words %08x %08x %08x", int(pull), BeU32(rec, 0x24), BeU32(rec, 0x28), BeU32(rec, 0x2C));
    size_t other = 0;
    for (size_t i = 0; i < rec.size(); ++i) other += (i < 0x14 || i >= 0x30 || (!pull && i >= 0x20)) && rec[i] != 0xEE;
    CKF(other == 0, "pull %d: %zu bytes outside +0x14..+0x2F changed", int(pull), other);
  }
}

// chain_synth: Prep then Build (with and without the rest pull) and MergeHead on the fixture, each equal to E's
// chain_port output; the C blocks' -0.0 words survive (census row 21); the rest pull is on BOTH records (+0x24).
// The fixture puts the chain part in a skinned object (it moves to object 0, the rigid object of bone 0, its h4 dropped),
// two chains on that one part (the second skips the placement), a D word with bit 0x80 in its decl byte and one seam
// duplicate, a sphere, a capsule, an ellipsoid and a bone-2 sphere, and seam partners: one at 0.3 mm (hit), one at
// 0.7 mm (miss: NOT < 0.001), one at exactly 0.0005 (miss: strict <), one equidistant (2^-13) from vertices 1 and 2
// (argmin takes vertex 1, NOT the last tie), one FLOAT16_4 partner (position only, weights kept), and a native part on
// vertex 0 (skipped).
void TestChainSynth() {
  Group("chain_synth");
  auto f = MakeChainFixture();
  std::optional<chains::Plan> plan;
  std::string what;
  try {
    plan = chains::Prep(f->suit, f->objects, "", f->maps, f->chan2id, f->body, false);
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(what.empty() && plan && plan->size() == 2, "Prep: %zu chains (want 2) %s", plan ? plan->size() : 0, what.c_str());
  const std::string st = ChainState(*f);
  CKF(st == chain_pins::kChainState, "the parts after Prep equal E's state (%zu / %zu chars, first difference at %zu)",
      st.size(), std::strlen(chain_pins::kChainState),
      FirstDiff(std::vector<uint8_t>(st.begin(), st.end()),
                std::vector<uint8_t>(chain_pins::kChainState, chain_pins::kChainState + std::strlen(chain_pins::kChainState))));
  if (st != chain_pins::kChainState) std::printf("   C++ state:\n%s", st.c_str());
  if (!plan || plan->size() != 2) return;
  std::vector<uint8_t> sec, sec0;
  what.clear();
  try {
    sec = chains::Build(*plan, f->objects, f->geos, f->bind4, f->chan2id, f->body, f->maps, true);
    sec0 = chains::Build(*plan, f->objects, f->geos, f->bind4, f->chan2id, f->body, f->maps, false);
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(what.empty(), "Build threw %s", what.c_str());
  const std::vector<uint8_t> want = FromHex(chain_pins::kChainSecHex), want0 = FromHex(chain_pins::kChainSecNoPullHex);
  CKF(sec == want, "section (rest pull) equals E's build: %zu / %zu bytes, first difference at 0x%zx", sec.size(), want.size(),
      FirstDiff(sec, want));
  CKF(sec0 == want0, "section (no rest pull) equals E's build: %zu / %zu bytes, first difference at 0x%zx", sec0.size(),
      want0.size(), FirstDiff(sec0, want0));
  CKF(want != want0, "the two pinned sections differ (the rest pull is visible)");
  CKF(ChainState(*f) == st, "Build changed no part");
  // the rest pull on both records; the C blocks verbatim (-0.0 words included), each joint ended by 999, 0, 0, 0
  const std::vector<uint8_t> cat = FromHex(chain_pins::kChainCatHex);
  int recs = 0, negzero = 0, cwords = 0;
  bool pull_ok = true, c_ok = true;
  for (size_t e = 0; e + 8 <= sec.size() && sec[e] != 0xFF; e += 8, ++recs) {
    const size_t r = BeU32(sec, e + 4);
    pull_ok = pull_ok && BeU32(sec, r + 0x24) == 0 && BeU32(sec, r + 0x28) == 0x3dcccccd && BeU32(sec, r + 0x2C) == 0xbca3d70a;
    // the source record of the same index (directory entry 1 + recs of the DOAX2 table; entry 0 is kind 2)
    const size_t base = BeU32(cat, 8) + 0x50, src = base + BeU32(cat, base + 8 * (recs + 1) + 4);
    size_t c_out = BeU32(sec, r + 0x50), c_in = base + BeU32(cat, src + 0x50);
    for (int j = 0; j < cat[src]; ++j) {
      while (true) {
        const bool term = std::fabs(double(std::bit_cast<float>(BeU32(cat, c_in))) - 999.0) < 1e-3;  // read_doax2's test
        if (term) {
          c_ok = c_ok && BeU32(sec, c_out) == 0x4479c000 && BeU32(sec, c_out + 4) == 0 && BeU32(sec, c_out + 8) == 0 &&
                 BeU32(sec, c_out + 12) == 0;
        } else {
          for (int q = 0; q < 4; ++q) {
            c_ok = c_ok && BeU32(sec, c_out + 4 * q) == BeU32(cat, c_in + 4 * q);
            negzero += BeU32(cat, c_in + 4 * q) == 0x80000000u && BeU32(sec, c_out + 4 * q) == 0x80000000u;
            ++cwords;
          }
        }
        c_in += 16, c_out += 16;
        if (term) break;
      }
    }
  }
  CKF(recs == 2 && pull_ok, "%d records, the rest pull words on each: %d", recs, int(pull_ok));
  CKF(c_ok && negzero == 6 && cwords == 20, "C blocks verbatim (%d), %d of the 6 source -0.0 words kept as 0x80000000 (%d words)",
      int(c_ok), negzero, cwords);
  // MergeHead (Tina): E's merge(head, section, ref_cat)
  std::vector<uint8_t> merged;
  what.clear();
  try {
    merged = chains::MergeHead(FromHex(chain_pins::kChainHeadHex), sec, FromHex(chain_pins::kChainRefCatHex));
  } catch (const std::exception& e) {
    what = e.what();
  }
  const std::vector<uint8_t> wm = FromHex(chain_pins::kChainMergedHex);
  CKF(what.empty() && merged == wm, "MergeHead equals E's merge: %zu / %zu bytes, first difference at 0x%zx %s", merged.size(),
      wm.size(), FirstDiff(merged, wm), what.c_str());
  std::vector<uint8_t> bad = FromHex(chain_pins::kChainHeadHex);
  bad[0x18] = 1;  // inside the directory area (8 * (3 + 1) = 0x20 bytes) after the kept entry and its 0xFF
  what.clear();
  try {
    chains::MergeHead(bad, sec, FromHex(chain_pins::kChainRefCatHex));
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(Has(what, "the head directory padding is not empty"), "a non-zero directory pad is refused: '%s'", what.c_str());
}

// chain_refusals: prep's asserts through the same fixture: no chain on the chosen objects (only = "7"), no rule-A1 part
// for the chain (the part's attach is None), and the 7a-only-list parse ("5" picks the chains of object 5).
void TestChainRefusals() {
  Group("chain_refusals");
  struct Row {
    const char* name;
    const char* only;
    bool drop_attach;
    const char* want;
  };
  static const Row kRows[] = {{"only 7", "7", false, "rule T1: no chain on the chosen objects"},
                              {"no A1 part", "", true, "chain target: expected one rule-A1 part"},
                              {"only 5", "5,", false, nullptr}};
  for (const Row& r : kRows) {
    auto f = MakeChainFixture();
    if (r.drop_attach) f->objects[1]->ps[1]->attach.reset();
    std::string what;
    std::optional<chains::Plan> plan;
    try {
      plan = chains::Prep(f->suit, f->objects, r.only, f->maps, f->chan2id, f->body, false);
    } catch (const std::exception& e) {
      what = e.what();
    }
    if (r.want) {
      CKF(Has(what, r.want), "%s: '%s', want '%s'", r.name, what.c_str(), r.want);
    } else {
      CKF(what.empty() && plan && plan->size() == 2, "%s: %zu chains %s", r.name, plan ? plan->size() : 0, what.c_str());
    }
  }
}

// ---- X040 Task 7b: rule H2 (chains::BoxOf / HeadTranslation / ApplyHeadFit) and the head-on-neck chain ----
// Every expected value below is printed by np_runs/x040/task7/b/chain_pins_7b.py under interpreter E (Python 3.12.1,
// numpy 1.26.3): rule H2's lines of the frozen snapshot's convert.py (read from the file and executed as written) and a
// copy of its chain_port.py, on synthetic values (no game bytes). The block is pasted from its output (chain_pins_7b.txt).
// HeadBox itself (the tpr read of object 0's decls) needs head .tpr bytes and is judged by the env rows (oracle040_e1).
namespace chain_pins_7b {
// rule H2 text: snapshot convert.py lines 1691-1702 (882 chars)
// h2_box: BoxOf(P, origin) = (P + origin).min(0), .max(0); mean differs from the box midpoint on x
static constexpr core::Vec3 kBoxLo = {0x1.0000000000000p-1, 0x1.c000000000000p-1, -0x1.0000000000000p-2}, kBoxHi = {0x1.8000000000000p+0, 0x1.0000000000000p+0, 0x1.0000000000000p-2};
struct H2Row { const char* name; core::Vec3 lo2, hi2, lo4, hi4; bool ok; core::Vec3 t; };
static const H2Row kH2Rows[] = {
    {"shifted", {-0x1.47ae147ae147bp-4, 0x1.8000000000000p+0, -0x1.999999999999ap-4}, {0x1.47ae147ae147bp-4, 0x1.c000000000000p+0, 0x1.eb851eb851eb8p-4}, {-0x1.4395810624dd3p-4, 0x1.870a3d70a3d71p+0, -0x1.a5e353f7ced91p-4}, {0x1.4bc6a7ef9db23p-4, 0x1.c70a3d70a3d71p+0, 0x1.df3b645a1cac1p-4}, true, {0x1.0624dd2f1aa00p-10, 0x1.c28f5c28f5c40p-6, -0x1.89374bc6a7ee0p-9}},
    {"asymmetric", {-0x1.999999999999ap-4, 0x1.6666666666666p+0, -0x1.999999999999ap-3}, {0x1.3333333333333p-2, 0x1.e666666666666p+0, 0x0.0p+0}, {0x0.0p+0, 0x1.7333333333333p+0, -0x1.0000000000000p-2}, {0x1.999999999999ap-2, 0x1.f333333333333p+0, -0x1.999999999999ap-5}, true, {0x1.999999999999bp-4, 0x1.99999999999a0p-5, -0x1.9999999999998p-5}},
    {"diff 0.0009", {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}, {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}, {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}, {0x1.d7dbf487fcb92p-11, 0x0.0p+0, 0x0.0p+0}, true, {0x1.d7dbf487fcb92p-12, 0x0.0p+0, 0x0.0p+0}},
    {"diff 0.001", {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}, {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}, {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}, {0x1.0624dd2f1a9fcp-10, 0x0.0p+0, 0x0.0p+0}, false, {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}},
    {"diff 0.002", {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}, {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}, {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}, {0x0.0p+0, 0x0.0p+0, 0x1.0624dd2f1a9fcp-9}, false, {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}},
    {"diff nan", {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}, {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}, {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}, {0x0.0p+0, NAN, 0x0.0p+0}, false, {0x0.0p+0, 0x0.0p+0, 0x0.0p+0}},
};
static constexpr core::Vec3 kApplyLo2 = {-0x1.47ae147ae147bp-4, 0x1.8000000000000p+0, -0x1.999999999999ap-4}, kApplyHi2 = {0x1.47ae147ae147bp-4, 0x1.c000000000000p+0, 0x1.eb851eb851eb8p-4}, kApplyLo4 = {-0x1.4395810624dd3p-4, 0x1.870a3d70a3d71p+0, -0x1.a5e353f7ced91p-4}, kApplyHi4 = {0x1.4bc6a7ef9db23p-4, 0x1.c70a3d70a3d71p+0, 0x1.df3b645a1cac1p-4};
static constexpr core::Vec3 kApplyT = {0x1.0624dd2f1aa00p-10, 0x1.c28f5c28f5c40p-6, -0x1.89374bc6a7ee0p-9};
// per part: moved (head_T set), then every vertex position after H2 (hex doubles)
static const char* const kApplyState =
    "p0 head_T=3f50624dd2f1aa00,3f9c28f5c28f5c40,bf689374bc6a7ee0 3f50624dd2f1aa00,3ffa0a3d70a3d70b,bf689374bc6a7ee0 3f50624dd2f1aa00,3ffa0e5604189375,bf978d4fdf3b6457 3f50624dd2f1aa00,3ffa126e978d4fe0,bfa604189374bc69\n"
    "p1 head_T=3f50624dd2f1aa00,3f9c28f5c28f5c40,bf689374bc6a7ee0 3f86872b020c49bb,3ffa0a3d70a3d70b,bf689374bc6a7ee0 3f86872b020c49bb,3ffa0e5604189375,bf978d4fdf3b6457\n"
    "p2 head_T=- 3fd47ae147ae147b,3ff6666666666667,3fb999999999999a 3fd47ae147ae147b,3ff66a7ef9db22d1,3fb47ae147ae147b\n"
    "p3 head_T=- 3fd51eb851eb851e,3ff6666666666667,3fb999999999999a 3fd51eb851eb851e,3ff66a7ef9db22d1,3fb47ae147ae147b 3fd51eb851eb851e,3ff66e978d4fdf3c,3faeb851eb851eb9\n"
    "p4 head_T=- 3fd5c28f5c28f5c2,3ff6666666666667,3fb999999999999a 3fd5c28f5c28f5c2,3ff66a7ef9db22d1,3fb47ae147ae147b 3fd5c28f5c28f5c2,3ff66e978d4fdf3c,3faeb851eb851eb9\n"
    "p5 head_T=-\n"
    "p6 head_T=- 3fd70a3d70a3d70a,3ff6666666666667,3fb999999999999a 3fd70a3d70a3d70a,3ff66a7ef9db22d1,3fb47ae147ae147b 3fd70a3d70a3d70a,3ff66e978d4fdf3c,3faeb851eb851eb9\n"
    "p7 head_T=3f50624dd2f1aa00,3f9c28f5c28f5c40,bf689374bc6a7ee0 3fb22d0e56041894,3ffa0a3d70a3d70b,bf689374bc6a7ee0 3fb22d0e56041894,3ffa0e5604189375,bf978d4fdf3b6457\n"
    "p8 head_T=3f50624dd2f1aa00,3f9c28f5c28f5c40,bf689374bc6a7ee0 3fb4bc6a7ef9db23,3ffa0a3d70a3d70b,bf689374bc6a7ee0\n"
    "p9 head_T=3f50624dd2f1aa00,3f9c28f5c28f5c40,bf689374bc6a7ee0 3fb74bc6a7ef9db2,3ffa0a3d70a3d70b,bf689374bc6a7ee0 3fb74bc6a7ef9db2,3ffa0e5604189375,bf978d4fdf3b6457\n"
    "p10 head_T=- 3fd999999999999a,3ff6666666666667,3fb999999999999a\n"
    ;
// 768 bytes
static const char* const kEarCatHex =
    "000000000000000000000020000000000000000000000000000000000000000074647061636b00000000000000000000000000000000000000000000"
    "000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000200000000000060"
    "01000000000000200100000000000090ff0000000000000002015a003d4ccccd3dcccccd3e4ccccd3e99999a00000000bd800000bd80000000000000"
    "00000000bc75c28fbccccccd000000003f800000400000004040000040800000112233440000010000000190000001a0000002000000021801020304"
    "05060708aabbccdd000000000000000001015a003d4ccccd3dcccccd3e4ccccd3e99999a00000000bd800000bd8000000000000000000000bc75c28f"
    "bccccccd000000003f8000004000000040400000408000001122334400000100000002300000024000000270000002780102030405060708aabbccdd"
    "000000000000000000030000000000003cf5c28fbc54fdf43a83126f000000000000000000ff00000000000000000000000000000000000000000000"
    "000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000ffff000500000000000000000000000080000000bd4ccccd00000000"
    "3f8000003c23d70abd4ccccd800000003f8000004479c00040e00000410000004110000080000000bdcccccd80000000800000004479c00800000000"
    "00000000000000000000000000000000000000000000000000000001000000208000004000000060ffffffff00000000000000000000000000000000"
    "000000000000000000000000fffe00050000000000000000000000003ca3d70a80000000000000000000000000000000bcf5c28f0000000000000000"
    "4479c0000000000000000000000000000000002000000060ffffffff0000000000000000000000000000000000000000";
static constexpr core::Vec3 kEarHeadT = {0x1.0624dd2f1a9fcp-10, 0x1.c28f5c28f5c29p-6, -0x1.47ae147ae147bp-9};
// 528 bytes
static const char* const kEarSecHex =
    "01000000000000200100000000000090ff00000000000000000000000000000002015a003d4ccccd3dcccccd3e4ccccd3e99999a3a83126f3eee147b"
    "bd851eb80000000000000000bc75c28fbccccccd000000003f80000040000000404000004080000011223344000001000000014000000150000001a0"
    "000001b00000000000000000aabbccdd000000000000000001015a003d4ccccd3dcccccd3e4ccccd3e99999a3a83126f3eee147bbd851eb800000000"
    "00000000bc75c28fbccccccd000000003f8000004000000040400000408000001122334400000100000001c0000001d0000002000000020800000000"
    "00000000aabbccdd0000000000000000000300003a83126f3d2b851fbc6560423a85cd7c000000000000000000ff0000000000000000000000000000"
    "0000000000000000000000000000000000000000fffe000100000000000000000000000080000000bd4ccccd000000003f8000003c23d70abd4ccccd"
    "800000003f8000004479c00000000000000000000000000080000000bdcccccd80000000800000004479c00000000000000000000000000001000001"
    "01000024010000480100006cffffffff000000000000000000000000fffe00010000000000000000000000003ca3d70a800000000000000000000000"
    "00000000bcf5c28f00000000000000004479c000000000000000000000000000010000240100006cffffffff00000000";
static const char* const kEarState =
    "o0 pal=\n"
    "p0 owner=0 w=0 h4=- rigid=0 anchor=-\n"
    " v 3f50624dd2f1a9fc,3ff6b0a3d70a3d71,bfc151eb851eb852 1:3ff0000000000000\n"
    " v 3fb28f5c28f5c28f,3fea05bc01a36e2f,bfc8000000000000 0:3ff0000000000000\n"
    " v 3fe051eb851eb852,3fe0000000000000,3fe0000000000000 0:3ff0000000000000\n"
    "o1 pal=0,2\n"
    "p1 owner=1 w=0 h4=2 rigid=0 anchor=-\n"
    " v bfaf7ced916872b0,3ff4b0a3d70a3d71,bfc151eb851eb852 1:3ff0000000000000\n"
    " v 3fd3333333333333,3fd3d70a3d70a3d7,3fd3333333333333 1:3ff0000000000000\n"
    "p2 owner=1 w=1 h4=4 rigid=1 anchor=3f50624dd2f1a9fc,3ff770a3d70a3d71,bfb0a3d70a3d70a4\n"
    " v 3f50624dd2f1a9fc,3ff6b0a3d70a3d71,bfc151eb851eb852 1:3ff0000000000000\n"
    " v 3f50624dd2f1a9fc,3ff5b0a3d70a3d71,bfc951eb851eb852 1:3ff0000000000000\n"
    " v 3f50624dd2f1a9fc,3ff5b0a3d70a3d71,bfc949eb851eb852 1:3ff0000000000000\n"
    " v bfaf7ced916872b0,3ff4b0a3d70a3d71,bfc151eb851eb852 1:3ff0000000000000\n"
    "o2 none\n"
    ;
// record 0: bone 1 target 0xfffe0001 shape 000300003a83126f3d2b851fbc6560423a85cd7c0000000000000000 radius f32 0.001020833384245634 D ['0x1000001', '0x1000024', '0x1000048', '0x100006c']
// record 1: bone 1 target 0xfffe0001 shape 000300003a83126f3d2b851fbc6560423a85cd7c0000000000000000 radius f32 0.001020833384245634 D ['0x1000024', '0x100006c']
static constexpr uint32_t kEarRadiusBits = 0x3a85cd7cu;
// head_on_neck off: KeyError: 36865
}  // namespace chain_pins_7b

static std::string HexV(const core::Vec3& v) { return HexD(v[0]) + "," + HexD(v[1]) + "," + HexD(v[2]); }

// h2_box: BoxOf = the snapshot's `P = np.array(P) + np.array(origin); return P.min(0), P.max(0)` on 4 points whose mean
// is not the box midpoint on x (so a mean in place of the box shows).
void TestH2Box() {
  Group("h2_box");
  const std::vector<core::Vec3> P{{0.0, 0.0, 0.0}, {0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.25, -0.125, 0.5}};
  const auto [lo, hi] = chains::BoxOf(P, {0.5, 1.0, -0.25});
  CKF(HexV(lo) == HexV(chain_pins_7b::kBoxLo) && HexV(hi) == HexV(chain_pins_7b::kBoxHi), "box (%s) .. (%s), E (%s) .. (%s)",
      HexV(lo).c_str(), HexV(hi).c_str(), HexV(chain_pins_7b::kBoxLo).c_str(), HexV(chain_pins_7b::kBoxHi).c_str());
}

// h2_translation: T_head = (lo4 + hi4) / 2 - (lo2 + hi2) / 2 (bits from E) and the shape assert `max |d| < 0.001`: a box
// difference of 0.0009 passes; exactly 0.001 (strict <), 0.002 and a NaN are refused with the rule's text.
void TestH2Translation() {
  Group("h2_translation");
  for (const auto& r : chain_pins_7b::kH2Rows) {
    std::string what;
    core::Vec3 t{};
    try {
      t = chains::HeadTranslation({r.lo2, r.hi2}, {r.lo4, r.hi4});
    } catch (const std::exception& e) {
      what = e.what();
    }
    if (r.ok)
      CKF(what.empty() && HexV(t) == HexV(r.t), "%s: T (%s), E (%s) %s", r.name, HexV(t).c_str(), HexV(r.t).c_str(), what.c_str());
    else
      CKF(Has(what, "rule H2: the two heads differ in shape"), "%s: refused '%s'", r.name, what.c_str());
  }
}

// h2_apply: which parts H2 moves and where (E's state: per part head_T and every vertex position after H2). The parts:
// head bones 1 / 8 / 27 (moved); a 1e-4 weight on a torso bone (not > 1e-4: moved); 2e-4 on it (stays); a native part
// and a part of another model with head weights (stay); an empty srcv and no srcv (skipped, no head_T); bone 27 only and
// bone 8 only (moved); a vertex with no weight above 1e-4 (passes: moved); a torso bone (stays).
struct ApplyFixture {
  core::Model suit, other;
  std::vector<std::unique_ptr<core::Part>> owned;
  std::vector<core::Part*> parts;
};
static std::unique_ptr<ApplyFixture> MakeApplyFixture() {
  auto f = std::make_unique<ApplyFixture>();
  const core::Blend b18{{1, 0.7}, {8, 0.3}}, b27{{27, 1.0}}, b1{{1, 1.0}};
  const std::vector<core::Blend> head{b18, b27, b1};
  auto add = [&](int tag, const core::Model* model, const std::vector<core::Blend>& blends, bool native, bool has_srcv) {
    f->owned.push_back(std::make_unique<core::Part>());
    core::Part* p = f->owned.back().get();
    p->index = tag;
    p->model = model;
    p->has_model = true;
    if (native) p->native = core::NativeDecl{};
    p->has_srcv = has_srcv;
    for (size_t k = 0; k < blends.size(); ++k) {
      const core::Vec3 b{0.01 * tag, 1.6 + 0.001 * double(k), -0.02 * double(k)};
      if (has_srcv) p->srcv.push_back({b, blends[k]});
      core::Weights w;
      w.Put(9, 1.0);
      p->verts.push_back({{b[0] + 0.3, b[1] - 0.2, b[2] + 0.1}, w});
    }
    f->parts.push_back(p);
  };
  add(0, &f->suit, head, false, true);
  add(1, &f->suit, {{{1, 0.9999}, {5, 1e-4}}, b1}, false, true);
  add(2, &f->suit, {{{1, 0.9998}, {5, 2e-4}}, b1}, false, true);
  add(3, &f->suit, head, true, true);
  add(4, &f->other, head, false, true);
  add(5, &f->suit, {}, false, true);
  add(6, &f->suit, head, false, false);
  add(7, &f->suit, {b27, {{27, 0.5}, {27, 0.5}}}, false, true);
  add(8, &f->suit, {{{8, 1.0}}}, false, true);
  add(9, &f->suit, {{{5, 1e-5}}, b1}, false, true);
  add(10, &f->suit, {{{1, 0.5}, {14, 0.5}}}, false, true);
  return f;
}
void TestH2Apply() {
  Group("h2_apply");
  const core::Vec3 T = chains::HeadTranslation({chain_pins_7b::kApplyLo2, chain_pins_7b::kApplyHi2},
                                               {chain_pins_7b::kApplyLo4, chain_pins_7b::kApplyHi4});
  CKF(HexV(T) == HexV(chain_pins_7b::kApplyT), "T (%s), E (%s)", HexV(T).c_str(), HexV(chain_pins_7b::kApplyT).c_str());
  auto f = MakeApplyFixture();
  chains::ApplyHeadFit(f->parts, f->suit, chain_pins_7b::kApplyT);
  std::string st;
  for (const core::Part* p : f->parts) {
    st += "p" + std::to_string(p->index) + " head_T=" + (p->head_T ? HexV(*p->head_T) : std::string("-"));
    for (const core::Vert& v : p->verts) st += " " + HexV(v.pos);
    st += "\n";
  }
  CKF(st == chain_pins_7b::kApplyState, "parts after H2 equal E's (%zu / %zu chars)", st.size(),
      std::strlen(chain_pins_7b::kApplyState));
  if (st != chain_pins_7b::kApplyState) std::printf("   C++ state:\n%s", st.c_str());
  bool w_kept = true;
  for (const core::Part* p : f->parts)
    for (const core::Vert& v : p->verts) w_kept = w_kept && v.w4.items().size() == 1 && v.w4.items()[0].first == 9;
  CKF(w_kept, "the weights stay (only positions move)");
}

// ear_wobble_sphere (--chain-head-on-neck, the Kasumi COS. 9 ears): chain_pins_7b.py's head_ok world, the 7a fixture with
// both records on bone 1, the chain part in the skinned neck object 1 (chan2id[0x9101] = 1, no 0x9001) weighted {1: 1.0},
// H2's head_T on it, and a one-entry shape list (a bone-0 sphere of radius 0.001). Prep keeps the part in the neck object
// and anchors at piv0 + head_T; Build writes per-decl D words ((k << 24) | vi * the neck decl's stride, k = the part's
// slot 1, stride 0x24) and the carried sphere with its radius scaled by the map (float32 0x3a85cd7c, NOT 0.001). The
// section is read back with chains::ReadDoa4Chains. With head_on_neck off, Prep refuses: chan2id has no 0x9001.
struct EarFixture {
  std::vector<std::unique_ptr<core::Part>> parts;
  core::Model suit, body;
  core::Maps maps;
  core::PyDict<int64_t, int64_t> chan2id;
  core::PyDict<int64_t, core::Vec3> bind4;
  std::vector<std::optional<core::Object>> objects;
  std::vector<tpr::ObjGeo> geos;
};
static std::unique_ptr<EarFixture> MakeEarFixture(bool head_t) {
  auto f = std::make_unique<EarFixture>();
  f->suit.name = "synth_suit";
  f->suit.cat = std::make_shared<const core::Bytes>(FromHex(chain_pins_7b::kEarCatHex));
  f->suit.joint.Set(5, {0.0625, 0.875, -0.125});
  f->suit.geo.resize(6);
  f->suit.geo[5].decls.push_back(StrideDecl(0x20));
  f->body.name = "synth_body";
  f->body.joint.Set(0, {0.0, 0.9375, 0.0});
  f->body.joint.Set(1, {0.0, 1.5, 0.0});
  f->body.joint.Set(2, {0.0, 1.25, 0.0});
  f->maps.maps.Set(0, Seg({0.0, 0.9375, 0.0}, {0.001, 0.95, 0.002}, 1, 1.0625));
  f->maps.maps.Set(2, Seg({0.0, 1.25, 0.0}, {0.0, 1.3, -0.004}, 0, 0.96875));
  f->chan2id.Set(0x9000, 0);
  f->chan2id.Set(0x9002, 2);
  f->chan2id.Set(0x9101, 1);
  f->bind4.Set(0, {0.0, 0.94, 0.003});
  f->bind4.Set(1, {0.0, 1.0, 0.0});
  f->bind4.Set(2, {0.0, 1.31, -0.002});
  const std::vector<core::Vec3> s{{0.0625, 0.8125, -0.1875}, {0.0625, 0.75, -0.25}, {0.0625, 0.75, -0.249755859375},
                                  {0.0, 0.6875, -0.1875}};
  const std::vector<core::Vec3> q2{{0.0628, 0.8125, -0.1875}, {0.0625, 0.8132, -0.1875}, {0.5, 0.5, 0.5}};
  const std::vector<core::Vec3> q1{{0.0, 0.6875, -0.187255859375}, {0.3, 0.3, 0.3}};
  auto part = [&](int tag) {
    f->parts.push_back(std::make_unique<core::Part>());
    f->parts.back()->index = tag;
    return f->parts.back().get();
  };
  auto w = [](int64_t b) {
    core::Weights x;
    x.Put(b, 1.0);
    return x;
  };
  core::Part* Q2 = part(0);
  for (const auto& v : q2) {
    Q2->srcv.push_back({v, {}});
    Q2->verts.push_back({{v[0] + 0.01, v[1], v[2]}, w(0)});
  }
  Q2->has_srcv = true;
  core::Part* Q1 = part(1);
  for (const auto& v : q1) {
    Q1->srcv.push_back({v, {}});
    Q1->verts.push_back({{v[0], v[1] + 0.01, v[2]}, w(1)});
  }
  Q1->has_srcv = true;
  Q1->h4 = std::vector<std::array<double, 4>>(2, {1.0, 0.0, 0.0, 0.0});
  Q1->owner = 1;
  core::Part* P = part(2);
  P->has_model = true;
  P->model = &f->suit;
  P->obj_id = 5;
  P->decl_index = 0;
  P->owner = 1;
  core::Weights aw;
  aw.Put(0, 0.75);
  aw.Put(2, 0.25);
  P->attach = core::AttachInfo{{{0, 0.75}, {2, 0.25}}, aw, 1, {0.0, -0.015625, 0.0078125}};
  for (const auto& v : s) {
    P->srcv.push_back({v, {{1, 1.0}}});
    P->verts.push_back({{v[0] + 0.002, v[1] + 0.001, v[2]}, w(1)});
  }
  P->has_srcv = true;
  P->h4 = std::vector<std::array<double, 4>>(4, {1.0, 0.0, 0.0, 0.0});
  if (head_t) P->head_T = chain_pins_7b::kEarHeadT;
  f->objects.push_back(core::Object{{Q2}, {}});
  f->objects.push_back(core::Object{{Q1, P}, {0, 2}});
  f->objects.push_back(std::nullopt);
  f->geos.resize(3);
  f->geos[0].decls = {StrideDecl(0x14)};
  f->geos[1].decls = {StrideDecl(0x30), StrideDecl(0x24)};
  return f;
}
static std::string EarState(const EarFixture& e) {
  ChainFixture tmp;  // ChainState reads only objects
  tmp.objects = e.objects;
  return ChainState(tmp);
}
void TestEarWobbleSphere() {
  Group("ear_wobble_sphere");
  auto f = MakeEarFixture(true);
  std::optional<chains::Plan> plan;
  std::string what;
  try {
    plan = chains::Prep(f->suit, f->objects, "", f->maps, f->chan2id, f->body, true);
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(what.empty() && plan && plan->size() == 2, "Prep: %zu chains (want 2) %s", plan ? plan->size() : 0, what.c_str());
  bool on_neck = plan && plan->size() == 2;
  for (size_t i = 0; on_neck && i < plan->size(); ++i) on_neck = (*plan)[i].oid == 1 && (*plan)[i].c.head_ok;
  CKF(on_neck, "both chains stay on the skinned neck object 1 (head_ok)");
  const std::string st = EarState(*f);
  CKF(st == chain_pins_7b::kEarState, "the parts after Prep equal E's state (anchor = piv0 + head_T; %zu / %zu chars)",
      st.size(), std::strlen(chain_pins_7b::kEarState));
  if (st != chain_pins_7b::kEarState) std::printf("   C++ state:\n%s", st.c_str());
  if (!plan || plan->size() != 2) return;
  std::vector<uint8_t> sec;
  what.clear();
  try {
    sec = chains::Build(*plan, f->objects, f->geos, f->bind4, f->chan2id, f->body, f->maps, false);
  } catch (const std::exception& e) {
    what = e.what();
  }
  const std::vector<uint8_t> want = FromHex(chain_pins_7b::kEarSecHex);
  CKF(what.empty() && sec == want, "section equals E's build: %zu / %zu bytes, first difference at 0x%zx %s", sec.size(),
      want.size(), FirstDiff(sec, want), what.c_str());
  std::vector<chains::ChainRecord> recs;
  what.clear();
  try {
    recs = chains::ReadDoa4Chains(sec);
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(what.empty() && recs.size() == 2, "ReadDoa4Chains: %zu records %s", recs.size(), what.c_str());
  // the read-back values, as chain_pins_7b.py printed them from E's section
  static const std::vector<uint32_t> kD[2] = {{0x1000001, 0x1000024, 0x1000048, 0x100006c}, {0x1000024, 0x100006c}};
  for (size_t i = 0; i < recs.size() && i < 2; ++i) {
    const chains::ChainRecord& r = recs[i];
    const bool sphere = r.shapes.size() == 1 && r.shapes[0].size() == 0x1C && r.shapes[0][0] == 0 && r.shapes[0][1] == 3;
    const uint32_t rad = sphere ? BeU32(r.shapes[0], 16) : 0;
    CKF(r.bone == 1 && r.target == 0xFFFE0001u, "record %zu: bone %d, target 0x%08x (want 1, 0xfffe0001)", i, r.bone, r.target);
    CKF(sphere && rad == chain_pins_7b::kEarRadiusBits && rad != std::bit_cast<uint32_t>(0.001f),
        "record %zu: one bone-0 sphere, radius bits 0x%08x (E 0x%08x; the source's 0.001 is 0x%08x)", i, rad,
        chain_pins_7b::kEarRadiusBits, std::bit_cast<uint32_t>(0.001f));
    CKF(r.words == kD[i], "record %zu: D words (%zu) equal E's: decl index 1, offsets vi * 0x24, bit 0 on the seam duplicate",
        i, r.words.size());
  }
  // --chain-head-on-neck off: the part would move to chan2id[0x9001], which the neck world lacks (Python: KeyError 36865)
  auto g = MakeEarFixture(true);
  what.clear();
  try {
    chains::Prep(g->suit, g->objects, "", g->maps, g->chan2id, g->body, false);
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(Has(what, "KeyError: 36865"), "head_on_neck off: '%s' (want KeyError: 36865, E's refusal)", what.c_str());
}

// ---- X040 Task 8: rule H3 (hair::, a port of hair_port.py) on synthetic inputs (audit task-8-s5-audit.md items 6, 10, 13).
// Every pin below comes from interpreter E (numpy 1.26.3 under E, -I -B): generator np_runs/x040/task8/gen_hair_pins.py,
// which runs a COPY of the frozen snapshot's hair_port.py on the same synthetic bytes and maps (no byte of a game file),
// and asserts there that each pin's likeliest wrong variant gives other bytes (argmax last index on the tie cases, _jac
// with e = 0.02 and e = 0.001, prefix vleAB, node_of 4 <-> 8). The synthetic maps are written out in both languages with
// the same operation order (left to right), so this file computes them without contraction:
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
namespace hair_pins {
// numpy 1.26.3 under E (Python 3.12.1), gen_hair_pins.py; hair_port.py copied from the frozen snapshot
// node_of from convert.py ROLE (Python dict order): {0: 0, 8: 18, 4: 11, 14: 37, 10: 30}
static const std::vector<std::pair<int64_t, int64_t>> kNodeOf = {{0, 0}, {4, 11}, {8, 18}, {10, 30}, {14, 37}};
struct MapPin { const char* name; int map; double o2[3], o4[3]; const char* rec; const char* want; };
// map 0 = linear (1, 2, 3) * p + (0.1, -0.2, 0.3); map 1 = cubic p * p * p + (0.1, 0.2, 0.3)
// tie2: |B - A| = [0.125, 0.125, 0.0625], argmax first 0; last-index variant differs: True
// tie3: |B - A| = [0.125, 0.125, 0.125], argmax first 0; last-index variant differs: True
// notie: |B - A| = [0.0625, 0.25, 0.125], argmax first 1; last-index variant differs: False
// jac_sphere: e = 0.02 and e = 0.001 variants differ: True
// jac_capsule: e = 0.02 and e = 0.001 variants differ: True
// jac_ellipsoid: e = 0.02 and e = 0.001 variants differ: True
// jac_sphere radius order: rad*mean 3d0e703b, mean(rad*n) 3d0e703b
static const MapPin kMapPins[] = {
    {"tie2", 0, {0.0, 0.0, 0.0}, {0.5, 0.25, -0.125}, "00000001000000005a5a5a5a00000050a0000000000000003333333344444444000102030405060708090a0b0c0d0e0f3e8000003f0000003f800000000000003e0000003e0000003d8000003c23d70a", "00000001000000005a5a5a5a00000050a0000000000000003333333344444444000102030405060708090a0b0c0d0e0fbe19999a3f0ccccd405b3333000000003e0000003e8000003e4000003ccccccd"},
    {"tie3", 0, {0.0, 0.0, 0.0}, {0.5, 0.25, -0.125}, "00000001000000005a5a5a5a00000050a00000010000000033333333444444440708090a0b0c0d0e0f101112131415163e8000003f0000003f800000000000003e0000003e0000003e0000003c23d70a", "00000001000000005a5a5a5a00000050a00000010000000033333333444444440708090a0b0c0d0e0f10111213141516be19999a3f0ccccd405b3333000000003e0000003e8000003ec000003ccccccd"},
    {"notie", 0, {0.0, 0.0, 0.0}, {0.5, 0.25, -0.125}, "00000001000000005a5a5a5a00000050a00000020000000033333333444444440e0f101112131415161718191a1b1c1d3e8000003f0000003f800000000000003d8000003e8000003e0000003c23d70a", "00000001000000005a5a5a5a00000050a00000020000000033333333444444440e0f101112131415161718191a1b1c1dbe19999a3f0ccccd405b3333000000003d8000003f0000003ec000003ca3d70a"},
    {"jac_sphere", 1, {0.01, -0.02, 0.03}, {0.002, 0.004, -0.006}, "00000002000000005a5a5a5a00000050a000000a000000003333333344444444464748494a4b4c4d4e4f5051525354553e99999a3f333333becccccd3d4ccccd00000000000000000000000000000000", "00000002000000005a5a5a5a00000050a000000a000000003333333344444444464748494a4b4c4d4e4f5051525354553e02dba53f02abac3e82bcd73d0e703b00000000000000000000000000000000"},
    {"jac_capsule", 1, {0.01, -0.02, 0.03}, {0.002, 0.004, -0.006}, "00000001000000005a5a5a5a00000050a000000b0000000033333333444444444d4e4f505152535455565758595a5b5c3e4ccccd3f666666be99999a000000003d4ccccd3e99999abca3d70a3d23d70a", "00000001000000005a5a5a5a00000050a000000b0000000033333333444444444d4e4f505152535455565758595a5b5c3ddbaba83f60a2003e929824000000003c083ba43f7628ccbb9a34cb3c036c9c"},
    {"jac_ellipsoid", 1, {0.01, -0.02, 0.03}, {0.002, 0.004, -0.006}, "00000004000000005a5a5a5a00000050a000000c0000000033333333444444445455565758595a5b5c5d5e5f60616263be8000003f19999a3eb33333000000003cf5c28f3d4ccccd3d8f5c2900000000", "00000004000000005a5a5a5a00000050a000000c0000000033333333444444445455565758595a5b5c5d5e5f606162633dac64773ec83fd63eb8c437000000003ba9f7b53d4eb4653cf878b700000000"},
};
static const char* const kMapNonSolid = "00000008000000005a5a5a5a00000050a000000d0000000033333333444444445b5c5d5e5f606162636465666768696a0000000000000000000000000000000000000000000000000000000000000000";  // type 8: _map_record returns None
struct LinkPin { const char* name; std::vector<std::pair<const char*, int>> recs; bool fgl; const char* want; };
static const LinkPin kLinkPins[] = {
    {"a_no_doax2_arm", {{"00000008000000005a5a5a5a00000050a00000140000000133333333444444448c8d8e8f909192939495969798999a9b0000000000000000000000000000000000000000000000000000000000000000", 0}, {"00000002000000005a5a5a5a00000050a0000015000000003333333344444444939495969798999a9b9c9d9e9fa0a1a20000000000000000000000000000000000000000000000000000000000000000", 1}, {"00000002000000045a5a5a5a00000050a0000018000000003333333344444444a8a9aaabacadaeafb0b1b2b3b4b5b6b70000000000000000000000000000000000000000000000000000000000000000", 3}}, false, "00000008000000000000005000000050a00000140000000100000000000000008c8d8e8f909192939495969798999a9b00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a0000015000000003333333300000001939495969798999a9b9c9d9e9fa0a1a2000000000000000000000000000000000000000000000000000000000000000000000002000000040000000000000050a0000018000000003333333300000002a8a9aaabacadaeafb0b1b2b3b4b5b6b70000000000000000000000000000000000000000000000000000000000000000"},
    {"b_bound_arms", {{"00000008000000005a5a5a5a00000050a00000140000000133333333444444448c8d8e8f909192939495969798999a9b0000000000000000000000000000000000000000000000000000000000000000", 0}, {"00000002000000005a5a5a5a00000050a0000015000000003333333344444444939495969798999a9b9c9d9e9fa0a1a20000000000000000000000000000000000000000000000000000000000000000", 1}, {"00000002000000005a5a5a5a00000050a00000160000000133333333444444449a9b9c9d9e9fa0a1a2a3a4a5a6a7a8a90000000000000000000000000000000000000000000000000000000000000000", 1}, {"00000002000000045a5a5a5a00000050a0000018000000003333333344444444a8a9aaabacadaeafb0b1b2b3b4b5b6b70000000000000000000000000000000000000000000000000000000000000000", 3}, {"00000001000000085a5a5a5a00000050a0000019000000003333333344444444afb0b1b2b3b4b5b6b7b8b9babbbcbdbe0000000000000000000000000000000000000000000000000000000000000000", 3}, {"00000002000000085a5a5a5a00000050a000001a000000013333333344444444b6b7b8b9babbbcbdbebfc0c1c2c3c4c50000000000000000000000000000000000000000000000000000000000000000", 3}, {"000000010000000a5a5a5a5a00000050a000001c000000003333333344444444c4c5c6c7c8c9cacbcccdcecfd0d1d2d30000000000000000000000000000000000000000000000000000000000000000", 3}, {"000000040000000e5a5a5a5a00000050a000001b000000013333333344444444bdbebfc0c1c2c3c4c5c6c7c8c9cacbcc0000000000000000000000000000000000000000000000000000000000000000", 3}}, true, "00000008000000000000005000000050a000001400000001000000f0000000008c8d8e8f909192939495969798999a9b00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a0000015000000003333333300000001939495969798999a9b9c9d9e9fa0a1a200000000000000000000000000000000000000000000000000000000000000000000000200000000000000f000000050a00000160000000100000190000000029a9b9c9d9e9fa0a1a2a3a4a5a6a7a8a9000000000000000000000000000000000000000000000000000000000000000000000002000000040000014000000050a0000018000000003333333300000003a8a9aaabacadaeafb0b1b2b3b4b5b6b7000000000000000000000000000000000000000000000000000000000000000000000001000000080000019000000050a0000019000000003333333300000004afb0b1b2b3b4b5b6b7b8b9babbbcbdbe00000000000000000000000000000000000000000000000000000000000000000000000200000008000001e000000050a000001a000000010000023000000005b6b7b8b9babbbcbdbebfc0c1c2c3c4c50000000000000000000000000000000000000000000000000000000000000000000000010000000a0000023000000050a000001c000000003333333300000006c4c5c6c7c8c9cacbcccdcecfd0d1d2d30000000000000000000000000000000000000000000000000000000000000000000000040000000e0000000000000050a000001b000000010000000000000007bdbebfc0c1c2c3c4c5c6c7c8c9cacbcc0000000000000000000000000000000000000000000000000000000000000000"},
    {"c_no_arm", {{"00000008000000005a5a5a5a00000050a00000140000000133333333444444448c8d8e8f909192939495969798999a9b0000000000000000000000000000000000000000000000000000000000000000", 0}, {"00000002000000005a5a5a5a00000050a0000015000000003333333344444444939495969798999a9b9c9d9e9fa0a1a20000000000000000000000000000000000000000000000000000000000000000", 1}, {"00000008000000005a5a5a5a00000050a0000017000000003333333344444444a1a2a3a4a5a6a7a8a9aaabacadaeafb00000000000000000000000000000000000000000000000000000000000000000", 2}}, true, "00000008000000000000005000000050a00000140000000100000000000000008c8d8e8f909192939495969798999a9b00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a0000015000000003333333300000001939495969798999a9b9c9d9e9fa0a1a2000000000000000000000000000000000000000000000000000000000000000000000008000000000000000000000050a0000017000000003333333300000002a1a2a3a4a5a6a7a8a9aaabacadaeafb00000000000000000000000000000000000000000000000000000000000000000"},
};
static const char* const kLinkBadSize = "00000002000000005a5a5a5a00000060a0000015000000003333333344444444939495969798999a9b9c9d9e9fa0a1a20000000000000000000000000000000000000000000000000000000000000000";  // AssertionError: ('hair port: record size field', 96, 80)
static const char* const kLinkBadSizeText = "AssertionError: ('hair port: record size field', 96, 80)";
static const char* const kClothCat = "0000000000000000000000000000000000000000000002f0000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f54480000000000000000000000000000000003000000200000003000000120000001c00000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000001e000000003333333344444444d2d3d4d5d6d7d8d9dadbdcdddedfe0e13dcccccd3e4ccccd3e99999a000000000000000000000000000000000000000000000002000000040000000000000050a000001f000000003333333344444444d9dadbdcdddedfe0e1e2e3e4e5e6e7e8000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c654141647570000000000000000000000002000000000000000000000050a0000020000000003333333344444444e0e1e2e3e4e5e6e7e8e9eaebecedeeef000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c654141647570000000000000000000000004000000000000005000000050a0000021000000003333333344444444e7e8e9eaebecedeeeff0f1f2f3f4f5f6000000000000000000000000000000000000000000000000000000000000000000000002000000080000000000000050a0000022000000013333333344444444eeeff0f1f2f3f4f5f6f7f8f9fafbfcfd00000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f54480000000000000000000000000000000001000000200000003000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000023000000003333333344444444f5f6f7f8f9fafbfcfdfeff00010203040000000000000000000000000000000000000000000000000000000000000000";
static const std::vector<std::pair<const char*, std::vector<const char*>>> kClothWant = {
    {"vleAAdup", {"00000004000000000000005000000050a0000021000000003333333344444444e7e8e9eaebecedeeeff0f1f2f3f4f5f60000000000000000000000000000000000000000000000000000000000000000", "00000002000000080000000000000050a0000022000000013333333344444444eeeff0f1f2f3f4f5f6f7f8f9fafbfcfd0000000000000000000000000000000000000000000000000000000000000000"}},
    {"vleAAlong_l", {"00000001000000000000005000000050a000001e000000003333333344444444d2d3d4d5d6d7d8d9dadbdcdddedfe0e13dcccccd3e4ccccd3e99999a0000000000000000000000000000000000000000", "00000002000000040000000000000050a000001f000000003333333344444444d9dadbdcdddedfe0e1e2e3e4e5e6e7e80000000000000000000000000000000000000000000000000000000000000000"}},
};
static const char* const kNoMcText = "AssertionError: hair port: the DOAX2 head has no MULTI_CLOTH";
// hair_rebuild_synth: the rebuilt spare differs from the input, prefix vleAB returns the input, node_of 4<->8 differs
// maps[did](p) = p * p * p + (0.1, 0.2, 0.3) + 0.001 * did; body.joint[did] = (0.01, 0.02, -0.005) * did; o4_of(bone) = (0.003, -0.002, 0.001) * bone
static const char* const kSynSpare = "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000";
static const char* const kSynX2 = "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000080000019000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000000000010000000e000001e000000050a0000041000000003333333344444444c7c8c9cacbcccdcecfd0d1d2d3d4d5d6bdcccccd3ca3d70a0000000000000000be19999a3c23d70a000000003d0f5c2900000004000000040000023000000050a0000042000000013333333344444444cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3db851ecbc23d70a3ca3d70a000000003d75c28f3d23d70a3d4ccccd0000000000000002000000010000028000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000000000020000000a0000000000000050a0000044000000003333333344444444dcdddedfe0e1e2e3e4e5e6e7e8e9eaebbde147ae3c23d70a000000003ccccccd00000000000000000000000000000000";
static const char* const kSynWant = "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000450000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000037000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001000001e00000000018191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000100000000000000a000000050a000003c000000003333333300000001a4a5a6a7a8a9aaabacadaeafb0b1b2b33dccdaf53e5041893e99893700000000000000003c85985b387fda413953bf300000000400000000000000f000000050a000003e000000003333333300000002b2b3b4b5b6b7b8b9babbbcbdbebfc0c13dccab3f3e54fdf43e99b5e900000000398073583b6c204f3a4804100000000000000002000000000000014000000050a00000290000000033333333000000031f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f0000000000000000000000000000000000000004000000000000019000000050a000002e00000000333333330000000442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f000000000000000800000000000001e000000050a000002a000000003333333300000005262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000001000000040000023000000050a000002c0000000033333333000000063435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f00000002000000080000028000000050a000004000000001000002d000000007c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df7ced93e8fb2253e9e75363c81a7a000000000000000000000000000000000000000010000000e000002d000000050a0000041000000003333333300000008c7c8c9cacbcccdcecfd0d1d2d3d4d5d63deadeec3f3437c53ea2225b00000000bc93165d3c8fd3b2000000003d05388b00000004000000040000032000000050a0000042000000010000000000000009cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3ddb22d13e69bd403e9d297c000000003bec204f3bad8a113945eb3200000000000000020000000a0000000000000050a000004400000000333333330000000adcdddedfe0e1e2e3e4e5e6e7e8e9eaeb3ddad8e43ef436db3ea21cac3c3074a80000000000000000000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000";
struct RefusalPin { const char* name; const char* spare; const char* x2; const char* text; };
static const RefusalPin kRefusalPins[] = {
    {"magic", "53504152455f4348554e5800000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000080000019000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000000000010000000e000001e000000050a0000041000000003333333344444444c7c8c9cacbcccdcecfd0d1d2d3d4d5d6bdcccccd3ca3d70a0000000000000000be19999a3c23d70a000000003d0f5c2900000004000000040000023000000050a0000042000000013333333344444444cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3db851ecbc23d70a3ca3d70a000000003d75c28f3d23d70a3d4ccccd0000000000000002000000010000028000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000000000020000000a0000000000000050a0000044000000003333333344444444dcdddedfe0e1e2e3e4e5e6e7e8e9eaebbde147ae3c23d70a000000003ccccccd00000000000000000000000000000000", "AssertionError"},
    {"no_multi_cloth", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f545800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000080000019000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000000000010000000e000001e000000050a0000041000000003333333344444444c7c8c9cacbcccdcecfd0d1d2d3d4d5d6bdcccccd3ca3d70a0000000000000000be19999a3c23d70a000000003d0f5c2900000004000000040000023000000050a0000042000000013333333344444444cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3db851ecbc23d70a3ca3d70a000000003d75c28f3d23d70a3d4ccccd0000000000000002000000010000028000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000000000020000000a0000000000000050a0000044000000003333333344444444dcdddedfe0e1e2e3e4e5e6e7e8e9eaebbde147ae3c23d70a000000003ccccccd00000000000000000000000000000000", "AssertionError: hair port: the DOAX2 head has no MULTI_CLOTH"},
    {"chain_does_not_end", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd000000000000000000000000000000000000000000000002000000000000005000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000080000019000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000000000010000000e000001e000000050a0000041000000003333333344444444c7c8c9cacbcccdcecfd0d1d2d3d4d5d6bdcccccd3ca3d70a0000000000000000be19999a3c23d70a000000003d0f5c2900000004000000040000023000000050a0000042000000013333333344444444cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3db851ecbc23d70a3ca3d70a000000003d75c28f3d23d70a3d4ccccd0000000000000002000000010000028000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000000000020000000a0000000000000050a0000044000000003333333344444444dcdddedfe0e1e2e3e4e5e6e7e8e9eaebbde147ae3c23d70a000000003ccccccd00000000000000000000000000000000", "AssertionError: hair port: chain does not end"},
    {"block_header_layout", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000003080d12171c21262b30353a3f44494e00000080676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000080000019000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000000000010000000e000001e000000050a0000041000000003333333344444444c7c8c9cacbcccdcecfd0d1d2d3d4d5d6bdcccccd3ca3d70a0000000000000000be19999a3c23d70a000000003d0f5c2900000004000000040000023000000050a0000042000000013333333344444444cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3db851ecbc23d70a3ca3d70a000000003d75c28f3d23d70a3d4ccccd0000000000000002000000010000028000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000000000020000000a0000000000000050a0000044000000003333333344444444dcdddedfe0e1e2e3e4e5e6e7e8e9eaebbde147ae3c23d70a000000003ccccccd00000000000000000000000000000000", "AssertionError: hair port: block header layout"},
    {"not_back_to_back", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000024000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000080000019000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000000000010000000e000001e000000050a0000041000000003333333344444444c7c8c9cacbcccdcecfd0d1d2d3d4d5d6bdcccccd3ca3d70a0000000000000000be19999a3c23d70a000000003d0f5c2900000004000000040000023000000050a0000042000000013333333344444444cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3db851ecbc23d70a3ca3d70a000000003d75c28f3d23d70a3d4ccccd0000000000000002000000010000028000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000000000020000000a0000000000000050a0000044000000003333333344444444dcdddedfe0e1e2e3e4e5e6e7e8e9eaebbde147ae3c23d70a000000003ccccccd00000000000000000000000000000000", "AssertionError: hair port: blocks are not back to back"},
    {"head_not_culling", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000001000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000080000019000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000000000010000000e000001e000000050a0000041000000003333333344444444c7c8c9cacbcccdcecfd0d1d2d3d4d5d6bdcccccd3ca3d70a0000000000000000be19999a3c23d70a000000003d0f5c2900000004000000040000023000000050a0000042000000013333333344444444cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3db851ecbc23d70a3ca3d70a000000003d75c28f3d23d70a3d4ccccd0000000000000002000000010000028000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000000000020000000a0000000000000050a0000044000000003333333344444444dcdddedfe0e1e2e3e4e5e6e7e8e9eaebbde147ae3c23d70a000000003ccccccd00000000000000000000000000000000", "AssertionError: hair port: DOA4 block does not open with a type-8 culling record"},
    {"doa4_arm_kinds", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000133333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000080000019000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000000000010000000e000001e000000050a0000041000000003333333344444444c7c8c9cacbcccdcecfd0d1d2d3d4d5d6bdcccccd3ca3d70a0000000000000000be19999a3c23d70a000000003d0f5c2900000004000000040000023000000050a0000042000000013333333344444444cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3db851ecbc23d70a3ca3d70a000000003d75c28f3d23d70a3d4ccccd0000000000000002000000010000028000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000000000020000000a0000000000000050a0000044000000003333333344444444dcdddedfe0e1e2e3e4e5e6e7e8e9eaebbde147ae3c23d70a000000003ccccccd00000000000000000000000000000000", "AssertionError: hair port: DOA4 arm record kinds"},
    {"doax2_arm_type", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000080000019000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000000000010000000e000001e000000050a0000041000000003333333344444444c7c8c9cacbcccdcecfd0d1d2d3d4d5d6bdcccccd3ca3d70a0000000000000000be19999a3c23d70a000000003d0f5c2900000004000000040000023000000050a0000042000000013333333344444444cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3db851ecbc23d70a3ca3d70a000000003d75c28f3d23d70a3d4ccccd0000000000000002000000010000028000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000000000080000000a0000000000000050a0000044000000003333333344444444dcdddedfe0e1e2e3e4e5e6e7e8e9eaebbde147ae3c23d70a000000003ccccccd00000000000000000000000000000000", "AssertionError: ('hair port: arm record of type', 8)"},
    {"record_size_field", "53504152455f4348554e4b00000000000000000000000000000000000000000100000040000000000000000000000000000000000000000000000000000000000000005000000000000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000060a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f00000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000080000019000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000000000010000000e000001e000000050a0000041000000003333333344444444c7c8c9cacbcccdcecfd0d1d2d3d4d5d6bdcccccd3ca3d70a0000000000000000be19999a3c23d70a000000003d0f5c2900000004000000040000023000000050a0000042000000013333333344444444cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3db851ecbc23d70a3ca3d70a000000003d75c28f3d23d70a3d4ccccd0000000000000002000000010000028000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000000000020000000a0000000000000050a0000044000000003333333344444444dcdddedfe0e1e2e3e4e5e6e7e8e9eaebbde147ae3c23d70a000000003ccccccd00000000000000000000000000000000", "AssertionError: ('hair port: record size field', 96, 80)"},
};
}  // namespace hair_pins

static core::Vec3 HairLin(const core::Vec3& p) {  // (1, 2, 3) * p + (0.1, -0.2, 0.3)
  return {1.0 * p[0] + 0.1, 2.0 * p[1] + -0.2, 3.0 * p[2] + 0.3};
}
static core::Vec3 HairCub(const core::Vec3& p) {  // p * p * p + (0.1, 0.2, 0.3)
  return {p[0] * p[0] * p[0] + 0.1, p[1] * p[1] * p[1] + 0.2, p[2] * p[2] * p[2] + 0.3};
}
static std::string HexBytes(const std::vector<uint8_t>& b) {
  std::string s;
  char buf[4];
  for (uint8_t x : b) {
    std::snprintf(buf, sizeof buf, "%02x", x);
    s += buf;
  }
  return s;
}
static void CheckMapPin(const hair_pins::MapPin& p) {
  const std::vector<uint8_t> rec = FromHex(p.rec), want = FromHex(p.want);
  const core::Vec3 o2{p.o2[0], p.o2[1], p.o2[2]}, o4{p.o4[0], p.o4[1], p.o4[2]};
  std::optional<std::vector<uint8_t>> got;
  std::string what;
  try {
    got = hair::MapRecord(rec, p.map == 0 ? hair::RetargetFn(HairLin) : hair::RetargetFn(HairCub), o2, o4);
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(what.empty() && got && *got == want, "%s: MapRecord equals E's _map_record (%zu bytes, first difference at 0x%zx) %s",
      p.name, got ? got->size() : 0, got ? FirstDiff(*got, want) : 0, what.c_str());
  if (got && *got != want) std::printf("   C++ %s\n   E   %s\n", HexBytes(*got).c_str(), p.want);
}

// hair_argmax_tie: `ax = np.argmax(np.abs(B - A))` decides the capsule's two radius columns. Dyadic capsules with o2 = 0, so
// |B - A| is exactly the float32 direction: tie2 (0.125, 0.125, 0.0625) and tie3 (0.125 x 3) give radius 2.5 * rad with
// the first index (columns 1, 2 of the linear map's (1, 2, 3)) and 2.0 / 1.5 * rad with the last; notie pins the plain
// maximum (index 1). Each fixture asserts its own tie (or its absence) in float64 first.
void TestHairArgmaxTie() {
  Group("hair_argmax_tie");
  for (const auto& p : hair_pins::kMapPins) {
    if (p.map != 0) continue;
    const std::vector<uint8_t> rec = FromHex(p.rec);
    double ad[3];
    for (int k = 0; k < 3; ++k) {
      const double a = double(std::bit_cast<float>(BeU32(rec, 0x30 + 4 * k))) + p.o2[k];
      const double b = a + double(std::bit_cast<float>(BeU32(rec, 0x40 + 4 * k)));
      ad[k] = std::fabs(b - a);
    }
    const std::string nm = p.name;
    const bool shape = nm == "tie2"   ? (ad[0] == ad[1] && ad[2] < ad[0])
                       : nm == "tie3" ? (ad[0] == ad[1] && ad[1] == ad[2])
                                      : (ad[0] != ad[1] && ad[1] != ad[2] && ad[0] != ad[2]);
    CKF(shape, "%s: |B - A| = (%.17g, %.17g, %.17g) has the fixture's tie shape", p.name, ad[0], ad[1], ad[2]);
    CheckMapPin(p);
  }
}

// hair_jac_step: a cubic map, whose central difference depends on the step (3p^2 + e^2): sphere, capsule and ellipsoid
// records through MapRecord equal E's bytes; E showed that e = 0.02 and e = 0.001 give other bytes on each. A type-8
// record is not mapped (nullopt, Python's None).
void TestHairJacStep() {
  Group("hair_jac_step");
  for (const auto& p : hair_pins::kMapPins)
    if (p.map == 1) CheckMapPin(p);
  const auto none = hair::MapRecord(FromHex(hair_pins::kMapNonSolid), HairLin, {0, 0, 0}, {0, 0, 0});
  CK(!none.has_value());
}

// hair_link_groups: _link's next / ordinal / group links. (a) no DOAX2 arm record (first_group_link false): the head's
// link is 0 although an own arm record exists; (b) bound DOAX2 arm records link to the next BOUND ARM record (a bound
// chest record links forward too), the last to 0, the head to the first arm record; (c) no arm
// record: the head's link is 0. A record whose size field is not its length is refused with Python's text.
void TestHairLinkGroups() {
  Group("hair_link_groups");
  for (const auto& p : hair_pins::kLinkPins) {
    std::vector<hair::KindRec> recs;
    for (const auto& [hex, k] : p.recs) recs.push_back({FromHex(hex), static_cast<hair::Kind>(k)});
    std::vector<uint8_t> got;
    std::string what;
    try {
      got = hair::Link(recs, p.fgl);
    } catch (const std::exception& e) {
      what = e.what();
    }
    const std::vector<uint8_t> want = FromHex(p.want);
    CKF(what.empty() && got == want, "%s: Link equals E's _link (%zu / %zu bytes, first difference at 0x%zx) %s", p.name,
        got.size(), want.size(), FirstDiff(got, want), what.c_str());
  }
  std::string what;
  try {
    hair::Link({{FromHex(hair_pins::kLinkPins[0].recs[0].first), hair::Kind::kHead},
                {FromHex(hair_pins::kLinkBadSize), hair::Kind::kChest}},
               true);
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(what == hair_pins::kLinkBadSizeText, "size field refusal: '%s' (E: '%s')", what.c_str(), hair_pins::kLinkBadSizeText);
}

// hair_cloth_find: doax2_cloths reads the FIRST "MULTI_CLOTH" in the file (bytes.find), not the chunk the header's +0x14
// names (the fixture's header points at a second chunk holding only vleAAother); a repeated cloth name keeps its last
// cloth. No MULTI_CLOTH at all is refused with Python's text.
void TestHairClothFind() {
  Group("hair_cloth_find");
  const std::vector<uint8_t> cat = FromHex(hair_pins::kClothCat);
  CK(BeU32(cat, 0x14) > 0x40);  // the decoy: the header names the second chunk
  std::map<std::string, std::vector<std::vector<uint8_t>>> got;
  std::string what;
  try {
    got = hair::Doax2Cloths(cat);
  } catch (const std::exception& e) {
    what = e.what();
  }
  bool same = what.empty() && got.size() == hair_pins::kClothWant.size();
  for (const auto& [name, recs] : hair_pins::kClothWant) {
    const auto it = got.find(name);
    std::vector<std::vector<uint8_t>> want;
    for (const char* h : recs) want.push_back(FromHex(h));
    same = same && it != got.end() && it->second == want;
  }
  CKF(same, "Doax2Cloths: %zu cloths (E: %zu: vleAAdup with 2 records, vleAAlong_l with 2) %s", got.size(),
      hair_pins::kClothWant.size(), what.c_str());
  std::vector<uint8_t> nomc = cat;
  for (size_t i = 0; i + 11 <= nomc.size(); ++i)
    if (std::memcmp(&nomc[i], "MULTI_CLOTH", 11) == 0) nomc[i + 10] = 'X';
  what.clear();
  try {
    hair::Doax2Cloths(nomc);
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(what == hair_pins::kNoMcText, "no MULTI_CLOTH: '%s' (E: '%s')", what.c_str(), hair_pins::kNoMcText);
}

// The synthetic rebuild context (gen_hair_pins.py): maps[did](p) = p * p * p + (0.1, 0.2, 0.3) + 0.001 * did, body.joint[did]
// = (0.01, 0.02, -0.005) * did, o4_of(bone) = (0.003, -0.002, 0.001) * bone, node_of = convert.py's (kNodeOf).
static hair::Context HairSynthContext() {
  hair::Context ctx;
  ctx.map_of = [](int64_t did) {
    const double k = 0.001 * double(did);
    return hair::RetargetFn([k](const core::Vec3& p) {
      return core::Vec3{p[0] * p[0] * p[0] + 0.1 + k, p[1] * p[1] * p[1] + 0.2 + k, p[2] * p[2] * p[2] + 0.3 + k};
    });
  };
  ctx.joint = [](int64_t did) { return core::Vec3{0.01 * double(did), 0.02 * double(did), -0.005 * double(did)}; };
  for (const auto& [b, d] : hair_pins::kNodeOf) ctx.node_of[b] = d;
  ctx.o4_of = [](int64_t bone) { return core::Vec3{0.003 * double(bone), -0.002 * double(bone), 0.001 * double(bone)}; };
  return ctx;
}

// hair_rebuild_synth: a two-block SPARE_CHUNK (hair_long_l, then hair_mid_l) and a DOAX2 cat whose MULTI_CLOTH holds
// vleAAother and vleAAlong_l: block 1 is rebuilt (the union of DOA4 head / own chest / planes / own arm records and the
// mapped DOAX2 chest and arm records, bound DOAX2 chest and bone-1 records left out), block 2 has no cloth and is kept,
// the table offsets follow the new block 1 length. Equal to E's rebuild; prefix "vleAB" keeps both blocks (the input back).
void TestHairRebuildSynth() {
  Group("hair_rebuild_synth");
  const std::vector<uint8_t> sp = FromHex(hair_pins::kSynSpare), x2 = FromHex(hair_pins::kSynX2),
                             want = FromHex(hair_pins::kSynWant);
  const hair::Context ctx = HairSynthContext();
  std::vector<uint8_t> got, ab;
  std::string what;
  try {
    got = hair::RebuildSpares(sp, x2, hair::kVleAAPrefix, ctx);
    ab = hair::RebuildSpares(sp, x2, "vleAB", ctx);
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(what.empty() && got == want, "RebuildSpares equals E's rebuild (%zu / %zu bytes, first difference at 0x%zx) %s",
      got.size(), want.size(), FirstDiff(got, want), what.c_str());
  CKF(ab == sp && sp != want, "prefix vleAB: every block kept, the input back (%zu / %zu bytes)", ab.size(), sp.size());
}

// More pins, for the rows the mutation round found alive (generators gen_hair_pins2.py and gen_sphere_order.py, E, numpy
// 1.26.3): rebuild with 0 and with exactly 1 DOAX2 arm record (first_group_link = n_arm > 0), a bound type-8 record of the
// DOA4 block (dropped); one refusal per remaining conjunct; and a sphere on which rad * mean(norm) and mean(rad * norm)
// round to different float32 radii.
namespace hair_pins {
// numpy 1.26.3 under E (Python 3.12.1), gen_hair_pins2.py
struct RebuildPin { const char* name; const char* spare; const char* x2; const char* want; };
static const RebuildPin kRebuildPins[] = {
    {"n_arm_0", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000010000000000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001000000000000000018191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000100000000000000a000000050a000003c000000003333333300000001a4a5a6a7a8a9aaabacadaeafb0b1b2b33dccdaf53e5041893e99893700000000000000003c85985b387fda413953bf300000000400000000000000f000000050a000003e000000003333333300000002b2b3b4b5b6b7b8b9babbbcbdbebfc0c13dccab3f3e54fdf43e99b5e900000000398073583b6c204f3a4804100000000000000002000000000000014000000050a00000290000000033333333000000031f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f0000000000000000000000000000000000000004000000000000019000000050a000002e00000000333333330000000442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f000000000000000800000000000001e000000050a000002a000000003333333300000005262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000001000000040000000000000050a000002c0000000033333333000000063435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f03080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000"},
    {"n_arm_1", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000010000019000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd0000000000000000000000000000000000000002000000080000000000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000360000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000028000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001000001e00000000018191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000100000000000000a000000050a000003c000000003333333300000001a4a5a6a7a8a9aaabacadaeafb0b1b2b33dccdaf53e5041893e99893700000000000000003c85985b387fda413953bf300000000400000000000000f000000050a000003e000000003333333300000002b2b3b4b5b6b7b8b9babbbcbdbebfc0c13dccab3f3e54fdf43e99b5e900000000398073583b6c204f3a4804100000000000000002000000000000014000000050a00000290000000033333333000000031f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f0000000000000000000000000000000000000004000000000000019000000050a000002e00000000333333330000000442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f000000000000000800000000000001e000000050a000002a000000003333333300000005262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000001000000040000023000000050a000002c0000000033333333000000063435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f00000002000000080000000000000050a0000040000000010000000000000007c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df7ced93e8fb2253e9e75363c81a7a00000000000000000000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000"},
    {"bound_plane_dropped", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000360000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000028000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000023000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000000000008000000000000000000000050a000002f000000013333333344444444494a4b4c4d4e4f505152535455565758000000003f000000000000003e4ccccd0000000000000000000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000080000019000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000000000010000000e000001e000000050a0000041000000003333333344444444c7c8c9cacbcccdcecfd0d1d2d3d4d5d6bdcccccd3ca3d70a0000000000000000be19999a3c23d70a000000003d0f5c2900000004000000040000023000000050a0000042000000013333333344444444cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3db851ecbc23d70a3ca3d70a000000003d75c28f3d23d70a3d4ccccd0000000000000002000000010000028000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000000000020000000a0000000000000050a0000044000000003333333344444444dcdddedfe0e1e2e3e4e5e6e7e8e9eaebbde147ae3c23d70a000000003ccccccd00000000000000000000000000000000", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000450000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000037000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001000001e00000000018191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000100000000000000a000000050a000003c000000003333333300000001a4a5a6a7a8a9aaabacadaeafb0b1b2b33dccdaf53e5041893e99893700000000000000003c85985b387fda413953bf300000000400000000000000f000000050a000003e000000003333333300000002b2b3b4b5b6b7b8b9babbbcbdbebfc0c13dccab3f3e54fdf43e99b5e900000000398073583b6c204f3a4804100000000000000002000000000000014000000050a00000290000000033333333000000031f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f0000000000000000000000000000000000000004000000000000019000000050a000002e00000000333333330000000442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f000000000000000800000000000001e000000050a000002a000000003333333300000005262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000001000000040000023000000050a000002c0000000033333333000000063435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f00000002000000080000028000000050a000004000000001000002d000000007c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df7ced93e8fb2253e9e75363c81a7a000000000000000000000000000000000000000010000000e000002d000000050a0000041000000003333333300000008c7c8c9cacbcccdcecfd0d1d2d3d4d5d63deadeec3f3437c53ea2225b00000000bc93165d3c8fd3b2000000003d05388b00000004000000040000032000000050a0000042000000010000000000000009cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3ddb22d13e69bd403e9d297c000000003bec204f3bad8a113945eb3200000000000000020000000a0000000000000050a000004400000000333333330000000adcdddedfe0e1e2e3e4e5e6e7e8e9eaeb3ddad8e43ef436db3ea21cac3c3074a80000000000000000000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000"},
};
static const RefusalPin kRefusalPins2[] = {
    {"head_not_bound", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000000333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000080000019000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000000000010000000e000001e000000050a0000041000000003333333344444444c7c8c9cacbcccdcecfd0d1d2d3d4d5d6bdcccccd3ca3d70a0000000000000000be19999a3c23d70a000000003d0f5c2900000004000000040000023000000050a0000042000000013333333344444444cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3db851ecbc23d70a3ca3d70a000000003d75c28f3d23d70a3d4ccccd0000000000000002000000010000028000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000000000020000000a0000000000000050a0000044000000003333333344444444dcdddedfe0e1e2e3e4e5e6e7e8e9eaebbde147ae3c23d70a000000003ccccccd00000000000000000000000000000000", "AssertionError: hair port: DOA4 block does not open with a type-8 culling record"},
    {"block_header_layout_28", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000001000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000080dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000080000019000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000000000010000000e000001e000000050a0000041000000003333333344444444c7c8c9cacbcccdcecfd0d1d2d3d4d5d6bdcccccd3ca3d70a0000000000000000be19999a3c23d70a000000003d0f5c2900000004000000040000023000000050a0000042000000013333333344444444cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3db851ecbc23d70a3ca3d70a000000003d75c28f3d23d70a3d4ccccd0000000000000002000000010000028000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000000000020000000a0000000000000050a0000044000000003333333344444444dcdddedfe0e1e2e3e4e5e6e7e8e9eaebbde147ae3c23d70a000000003ccccccd00000000000000000000000000000000", "AssertionError: hair port: block header layout"},
    {"doa4_arm_not_solid", "53504152455f4348554e4b00000000000000000000000000000000000000000200000040000000000000000000000000000000000000000000000000000000000000005000000310000000000000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb20000023000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6c6f6e675f6c000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a000002800000001333333334444444418191a1b1c1d1e1f2021222324252627000000003dcccccd3e4ccccd00000000000000000000000000000000000000000000000200000000000000a000000050a00000290000000033333333444444441f202122232425262728292a2b2c2d2e3c23d70a3df5c28f3cf5c28f3d75c28f000000000000000000000000000000000000000800000000000000f000000050a000002a000000003333333344444444262728292a2b2c2d2e2f303132333435000000003f800000000000003f0000000000000000000000000000000000000000000002000000000000014000000050a000002b0000000133333333444444442d2e2f303132333435363738393a3b3c0000000000000000000000003dcccccd0000000000000000000000000000000000000008000000040000019000000050a000002c0000000033333333444444443435363738393a3b3c3d3e3f404142433ca3d70a0000000000000000000000003dcccccd00000000000000003cf5c28f0000000200000001000001e000000050a000002d0000000033333333444444443b3c3d3e3f404142434445464748494a000000003d4ccccd000000003da3d70a0000000000000000000000000000000000000004000000000000000000000050a000002e00000000333333334444444442434445464748494a4b4c4d4e4f5051000000003dcccccdbca3d70a000000003d23d70a3d4ccccd3d75c28f0000000003080d12171c21262b30353a3f44494e00000090676c71767b80858a8f94999ea3a8adb2000000f000000090dfe4e9eef3f8fd02070c11161b20252a2f34393e686169725f6d69645f6c00000000000000000000000000000000000000000000e3e8edf2f7fc01060b10151a1f24292e33383d42474c51565b60656a6f74797e83888d92979ca1a6abb0b5babfc4c9ce00000008000000000000005000000050a00000320000000133333333444444445e5f606162636465666768696a6b6c6d00000000000000000000000000000000000000000000000000000000000000000000000200000000000000a000000050a000003300000000333333334444444465666768696a6b6c6d6e6f7071727374000000003e4ccccd000000003d4ccccd0000000000000000000000000000000000000001000000080000000000000050a00000340000000033333333444444446c6d6e6f707172737475767778797a7b0000000000000000000000000000000000000000000000000000000000000000", "0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004d554c54495f434c4f544800000000000000000000000000000000020000002000000030000000d0000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416f7468657200000000000000000002000000000000000000000050a0000046000000003333333344444444eaebecedeeeff0f1f2f3f4f5f6f7f8f9000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000005000000000766c6541416c6f6e675f6c000000000000000001000000000000005000000050a000003c000000003333333344444444a4a5a6a7a8a9aaabacadaeafb0b1b2b33cf5c28f3e19999abd4ccccd00000000000000003df5c28f3c23d70a3d3851ec0000000200000000000000a000000050a000003d000000013333333344444444abacadaeafb0b1b2b3b4b5b6b7b8b9ba000000003dcccccd000000003e4ccccd000000000000000000000000000000000000000400000000000000f000000050a000003e000000003333333344444444b2b3b4b5b6b7b8b9babbbcbdbebfc0c1bd23d70a3e4ccccd3d75c28f000000003d4ccccd3cf5c28f3d8f5c290000000000000008000000000000014000000050a000003f000000003333333344444444b9babbbcbdbebfc0c1c2c3c4c5c6c7c8000000000000000000000000000000000000000000000000000000000000000000000002000000080000019000000050a0000040000000013333333344444444c0c1c2c3c4c5c6c7c8c9cacbcccdcecf3df5c28f000000003c23d70a3d8f5c2900000000000000000000000000000000000000010000000e000001e000000050a0000041000000003333333344444444c7c8c9cacbcccdcecfd0d1d2d3d4d5d6bdcccccd3ca3d70a0000000000000000be19999a3c23d70a000000003d0f5c2900000004000000040000023000000050a0000042000000013333333344444444cecfd0d1d2d3d4d5d6d7d8d9dadbdcdd3db851ecbc23d70a3ca3d70a000000003d75c28f3d23d70a3d4ccccd0000000000000002000000010000028000000050a0000043000000003333333344444444d5d6d7d8d9dadbdcdddedfe0e1e2e3e4000000003e99999a000000003dcccccd00000000000000000000000000000000000000020000000a0000000000000050a0000044000000003333333344444444dcdddedfe0e1e2e3e4e5e6e7e8e9eaebbde147ae3c23d70a000000003ccccccd00000000000000000000000000000000", "AssertionError: hair port: DOA4 arm record kinds"},
};
// numpy 1.26.3 under E (Python 3.12.1), gen_sphere_order.py: 1 of 4 radii separate, 27999 values of k scanned
struct SphereOrderPin { double k; const char* rec; const char* want; const char* not_radius; };
static const SphereOrderPin kSphereOrderPins[] = {
    {0x1.0000009fffffdp+0, "00000002000000005a5a5a5a00000050a0000050000000003333333344444444303132333435363738393a3b3c3d3e3f0000000000000000000000003d4ccccd00000000000000000000000000000000", "00000002000000005a5a5a5a00000050a0000050000000003333333344444444303132333435363738393a3b3c3d3e3f0000000000000000000000003dcccccd00000000000000000000000000000000", "3dccccce"},  // rad 0.05: radius bits 3dcccccd (mean of products: 3dccccce)
};
}  // namespace hair_pins

// hair_link_bound_chest (gen_link_pin.py; mutant n08): a bound chest record between two bound arm records is no link
// target, so the first arm links past it. (In hair_link_groups (b) it comes before every arm and cannot be one.)
namespace hair_pins {
// numpy 1.26.3 under E (Python 3.12.1), gen_link_pin.py
static const LinkPin kLinkPins2[] = {
    {"d_bound_chest_between_arms", {{"00000008000000005a5a5a5a00000050a00000140000000133333333444444448c8d8e8f909192939495969798999a9b0000000000000000000000000000000000000000000000000000000000000000", 0}, {"00000002000000085a5a5a5a00000050a000001a000000013333333344444444b6b7b8b9babbbcbdbebfc0c1c2c3c4c50000000000000000000000000000000000000000000000000000000000000000", 3}, {"00000002000000005a5a5a5a00000050a00000160000000133333333444444449a9b9c9d9e9fa0a1a2a3a4a5a6a7a8a90000000000000000000000000000000000000000000000000000000000000000", 1}, {"000000040000000e5a5a5a5a00000050a000001b000000013333333344444444bdbebfc0c1c2c3c4c5c6c7c8c9cacbcc0000000000000000000000000000000000000000000000000000000000000000", 3}}, true, "00000008000000000000005000000050a00000140000000100000050000000008c8d8e8f909192939495969798999a9b00000000000000000000000000000000000000000000000000000000000000000000000200000008000000a000000050a000001a00000001000000f000000001b6b7b8b9babbbcbdbebfc0c1c2c3c4c500000000000000000000000000000000000000000000000000000000000000000000000200000000000000f000000050a000001600000001000000f0000000029a9b9c9d9e9fa0a1a2a3a4a5a6a7a8a90000000000000000000000000000000000000000000000000000000000000000000000040000000e0000000000000050a000001b000000010000000000000003bdbebfc0c1c2c3c4c5c6c7c8c9cacbcc0000000000000000000000000000000000000000000000000000000000000000"},
};
}  // namespace hair_pins
void TestHairLinkBoundChest() {
  Group("hair_link_bound_chest");
  for (const auto& p : hair_pins::kLinkPins2) {
    std::vector<hair::KindRec> recs;
    for (const auto& [hex, k] : p.recs) recs.push_back({FromHex(hex), static_cast<hair::Kind>(k)});
    std::vector<uint8_t> got;
    std::string what;
    try {
      got = hair::Link(recs, p.fgl);
    } catch (const std::exception& e) {
      what = e.what();
    }
    const std::vector<uint8_t> want = FromHex(p.want);
    CKF(what.empty() && got == want, "%s: Link equals E's _link (first difference at 0x%zx) %s", p.name, FirstDiff(got, want),
        what.c_str());
  }
}

// hair_rebuild_variants: see above; E asserts the head's group link is 0 with no DOAX2 arm record and non-zero with one.
void TestHairRebuildVariants() {
  Group("hair_rebuild_variants");
  const hair::Context ctx = HairSynthContext();
  for (const auto& p : hair_pins::kRebuildPins) {
    std::vector<uint8_t> got;
    std::string what;
    try {
      got = hair::RebuildSpares(FromHex(p.spare), FromHex(p.x2), hair::kVleAAPrefix, ctx);
    } catch (const std::exception& e) {
      what = e.what();
    }
    const std::vector<uint8_t> want = FromHex(p.want);
    CKF(what.empty() && got == want, "%s: RebuildSpares equals E's (%zu / %zu bytes, first difference at 0x%zx) %s", p.name,
        got.size(), want.size(), FirstDiff(got, want), what.c_str());
  }
}

// hair_sphere_order: the sphere radius is rad * mean(norm(J, axis=0)) (hair_port.py:93). Map (k, 2k, 3k) * p, centre 0.
void TestHairSphereOrder() {
  Group("hair_sphere_order");
  CK(std::size(hair_pins::kSphereOrderPins) == 1);
  for (const auto& p : hair_pins::kSphereOrderPins) {
    const double k1 = p.k, k2 = 2 * p.k, k3 = 3 * p.k;
    std::optional<std::vector<uint8_t>> got;
    std::string what;
    try {
      got = hair::MapRecord(
          FromHex(p.rec), [=](const core::Vec3& v) { return core::Vec3{k1 * v[0], k2 * v[1], k3 * v[2]}; }, {0, 0, 0},
          {0, 0, 0});
    } catch (const std::exception& e) {
      what = e.what();
    }
    const std::vector<uint8_t> want = FromHex(p.want);
    CKF(what.empty() && got && *got == want, "radius bits %08x, E %08x (NOT the mean of products, %s) %s",
        got ? BeU32(*got, 0x3C) : 0u, BeU32(want, 0x3C), p.not_radius, what.c_str());
  }
}

// hair_chain_bound: _chain's `assert k < 200` counts the record just read, so 199 records pass and 200 are refused
// (E's outcomes, gen_chain_bound.py; the cat below is that script's).
void TestHairChainBound() {
  Group("hair_chain_bound");
  for (const int n : {199, 200}) {
    std::vector<uint8_t> b(0x80, 0);
    auto put = [&](size_t o, uint32_t v) {
      for (int k = 0; k < 4; ++k) b[o + k] = uint8_t(v >> (24 - 8 * k));
    };
    std::memcpy(&b[0], "MULTI_CLOTH", 11);
    put(0x18, 1);
    put(0x1C, 0x20);
    put(0x20, 0x30);
    put(0x30 + 0x14, 0x40);
    put(0x30 + 0x38, 0x50);
    std::memcpy(&b[0x30 + 0x40], "abc", 3);
    for (int k = 0; k < n; ++k) {
      const size_t at = b.size();
      b.resize(at + 0x20, 0);
      put(at + 8, k + 1 < n ? uint32_t(0x20 * (k + 1)) : 0u);
      put(at + 0xC, 0x20);
    }
    std::string what;
    size_t records = 0;
    try {
      auto m = hair::Doax2Cloths(b);
      records = m["abc"].size();
    } catch (const std::exception& e) {
      what = e.what();
    }
    if (n == 199)
      CKF(what.empty() && records == 199, "199 records: %zu read %s", records, what.c_str());
    else
      CKF(what == "AssertionError: hair port: chain does not end", "200 records: '%s' (E refuses)", what.c_str());
  }
}

// hair_refusals (audit item 13): one input change per hair_port assert (and per conjunct: kRefusalPins2), each refused
// with Python's exception text (E's).
void TestHairRefusals() {
  Group("hair_refusals");
  const hair::Context ctx = HairSynthContext();
  auto run = [&](const hair_pins::RefusalPin& p) {
    std::string what = "(no refusal)";
    try {
      hair::RebuildSpares(FromHex(p.spare), FromHex(p.x2), hair::kVleAAPrefix, ctx);
    } catch (const std::exception& e) {
      what = e.what();
    }
    CKF(what == p.text, "%s: '%s' (E: '%s')", p.name, what.c_str(), p.text);
  };
  for (const auto& p : hair_pins::kRefusalPins) run(p);
  for (const auto& p : hair_pins::kRefusalPins2) run(p);
}

// hair_node_of: convert.py's node_of from ROLE (core::RoleTable) equals E's ({0: 0, 4: 11, 8: 18, 10: 30, 14: 37}); the
// first did per bone wins; a ROLE whose chest bone is not did 0 is refused with the rule's text.
void TestHairNodeOf() {
  Group("hair_node_of");
  std::map<int64_t, int64_t> got;
  std::string what;
  try {
    got = hair::NodeOf(core::RoleTable());
  } catch (const std::exception& e) {
    what = e.what();
  }
  const std::map<int64_t, int64_t> want(hair_pins::kNodeOf.begin(), hair_pins::kNodeOf.end());
  CKF(what.empty() && got == want && want.size() == 5, "NodeOf(RoleTable()): %zu entries (E: %zu) %s", got.size(), want.size(),
      what.c_str());
  got.clear();
  what.clear();
  try {
    got = hair::NodeOf({{0, 0x9000}, {3, 0x9004}, {6, 0x9000}, {11, 0x9004}, {12, 0x9101}});
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(what.empty() && got.size() == 2 && got[0] == 0 && got[4] == 3, "first did per bone: %zu entries, 4 -> %lld %s",
      got.size(), (long long)(got.count(4) ? got[4] : -1), what.c_str());
  what.clear();
  try {
    hair::NodeOf({{6, 0x9000}, {11, 0x9004}});
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(Has(what, "AssertionError: ('rule H3: DOAX2 chest node', {"), "chest node not did 0: '%s'", what.c_str());
}

// hair_o4_channel: o4_of's channel is chan2id[0x9000 + bone], else the first CHANNEL_ALIAS alternate present (0x9004 ->
// 0x9120, 0x900A -> 0x9121), else StopIteration. (ChannelMap fills an aliased code into chan2id itself, so production
// never reaches the alternate: these chan2id tables are ones ChannelMap could not produce.)
void TestHairO4Channel() {
  Group("hair_o4_channel");
  auto run = [](std::vector<std::pair<int64_t, int64_t>> kv, int64_t bone, std::string* what) {
    core::PyDict<int64_t, int64_t> c2;
    for (const auto& [k, v] : kv) c2.Set(k, v);
    try {
      return hair::O4Channel(c2, bone);
    } catch (const std::exception& e) {
      *what = e.what();
    }
    return int64_t(-2);
  };
  std::string w1, w2, w3, w4, w5;
  CKF(run({{0x9004, 3}, {0x9120, 7}}, 4, &w1) == 3 && w1.empty(), "bone 4 with 0x9004: its own channel");
  CKF(run({{0x9120, 7}}, 4, &w2) == 7 && w2.empty(), "bone 4 without 0x9004: the alias 0x9120");
  CKF(run({{0x9121, 9}}, 10, &w3) == 9 && w3.empty(), "bone 10 without 0x900A: the alias 0x9121");
  CKF(run({{0x9000, 1}}, 0, &w4) == 1 && w4.empty(), "bone 0: 0x9000");
  run({{0x9120, 7}}, 8, &w5);
  CKF(w5 == "StopIteration", "bone 8 with no channel: '%s' (want StopIteration)", w5.c_str());
}

// hair_with_spares_seam: catx::WithSpares calls the transform once, with exactly the reference's SPARE_CHUNK (to the end
// of the file), and appends its result where the spare would go; with no spares in the reference it is never called.
void TestHairWithSparesSeam() {
  Group("hair_with_spares_seam");
  const std::vector<uint8_t> sp = FromHex(hair_pins::kSynSpare);
  std::vector<uint8_t> ref(0x80, 0);
  ref[0x17] = 0x20;  // +0x14: MULTI_CLOTH at 0x20
  std::memcpy(&ref[0x20], "MULTI_CLOTH", 11);
  ref[0x20 + 0x23] = 0x60;  // MULTI_CLOTH +0x20: the spare at 0x20 + 0x60
  ref.insert(ref.end(), sp.begin(), sp.end());
  const std::vector<uint8_t> cloth(0x54, 0xC5);
  int calls = 0;
  std::vector<uint8_t> seen;
  const catx::SpareTransform t = [&](std::span<const uint8_t> s) {
    ++calls;
    seen.assign(s.begin(), s.end());
    std::vector<uint8_t> r(s.begin(), s.end());
    r.insert(r.end(), {1, 2, 3});
    return r;
  };
  std::optional<std::vector<uint8_t>> with, without;
  std::string what;
  try {
    without = catx::WithSpares(&cloth, ref);
    with = catx::WithSpares(&cloth, ref, &t);
  } catch (const std::exception& e) {
    what = e.what();
  }
  std::vector<uint8_t> plus3 = without ? *without : std::vector<uint8_t>{};
  plus3.insert(plus3.end(), {1, 2, 3});
  CKF(what.empty() && calls == 1 && seen == sp, "transform called %d times (want 1) on %zu bytes (the spare: %zu) %s", calls,
      seen.size(), sp.size(), what.c_str());
  CKF(with && without && *with == plus3, "the transform's bytes replace the spare after the aligned cloth");
  std::vector<uint8_t> none = ref;
  none[0x20 + 0x23] = 0;  // MULTI_CLOTH +0x20 = 0: no spares
  calls = 0;
  std::optional<std::vector<uint8_t>> kept;
  try {
    kept = catx::WithSpares(&cloth, none, &t);
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(calls == 0 && kept && *kept == cloth, "no spares in the reference: transform called %d times (want 0), cloth unchanged",
      calls);
}

// ---------------------------------------------------------------------------------------------------------------------
// X041 Task 4: K1 skirt fit synthetic pins (exact fixture & output from oracle_041/census/pins.json k1_synth, zero game
// data) and gencloth::Build soft_hem flag checks.

constexpr uint8_t kK1SynthIn[1200] = {
    0x4d, 0x55, 0x4c, 0x54, 0x49, 0x5f, 0x43, 0x4c, 0x4f, 0x54, 0x48, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x20,
    0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x43, 0x4c, 0x4f, 0x54, 0x48, 0x5f, 0x44, 0x41, 0x54, 0x41, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x60, 0x00, 0x00, 0x00, 0xe0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x50,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xb0, 0x00, 0x00, 0x01, 0xe0, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x02,
    0x00, 0x00, 0x00, 0x00, 0x3d, 0xa3, 0xd7, 0x0a, 0x3d, 0x4c, 0xcc, 0xcd, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x3d, 0x4c, 0xcc, 0xcd, 0x3d, 0x75, 0xc2, 0x8f, 0xbd, 0x23, 0xd7, 0x0a, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x60, 0x00, 0x00, 0x00, 0x60,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xbc, 0xa3, 0xd7, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x3c, 0x23, 0xd7, 0x0a, 0xbe, 0xa3, 0xd7, 0x0a, 0xbc, 0x03, 0x12, 0x6f, 0x3d, 0xeb, 0x85, 0x1f,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x09, 0x00, 0x00, 0x00, 0x0c, 0x00, 0x00, 0x00, 0xf0, 0x00, 0x00, 0x00, 0x90,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xbe, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xbd, 0x75, 0xc2, 0x8f, 0xbd, 0x23, 0xd7, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x02, 0x3d, 0xf5, 0xc2, 0x8f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x01, 0x60, 0x00, 0x00, 0x00, 0x70,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x3d, 0x2c, 0x08, 0x31, 0xbc, 0x75, 0xc2, 0x8f, 0xbc, 0x23, 0xd7, 0x0a, 0x00, 0x00, 0x00, 0x00,
    0x3e, 0x00, 0x00, 0x00, 0x3e, 0x05, 0x1e, 0xb8, 0x3d, 0xeb, 0x85, 0x1f, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x01, 0xd0, 0x00, 0x00, 0x00, 0x70,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xbd, 0x2c, 0x08, 0x31, 0xbc, 0x75, 0xc2, 0x8f, 0xbc, 0x23, 0xd7, 0x0a, 0x00, 0x00, 0x00, 0x00,
    0x3e, 0x00, 0x00, 0x00, 0x3e, 0x05, 0x1e, 0xb8, 0x3d, 0xeb, 0x85, 0x1f, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x02, 0x30, 0x00, 0x00, 0x00, 0x60,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x3d, 0x75, 0xc2, 0x8f, 0xbd, 0x4c, 0xcc, 0xcd, 0x00, 0x00, 0x00, 0x00, 0x3d, 0xc2, 0x8f, 0x5c,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x60,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xbd, 0x75, 0xc2, 0x8f, 0xbd, 0x4c, 0xcc, 0xcd, 0x00, 0x00, 0x00, 0x00, 0x3d, 0xc2, 0x8f, 0x5c,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
constexpr uint8_t kK1SynthOut[1200] = {
    0x4d, 0x55, 0x4c, 0x54, 0x49, 0x5f, 0x43, 0x4c, 0x4f, 0x54, 0x48, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x20,
    0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x43, 0x4c, 0x4f, 0x54, 0x48, 0x5f, 0x44, 0x41, 0x54, 0x41, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x60, 0x00, 0x00, 0x00, 0xe0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x50,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xb0, 0x00, 0x00, 0x01, 0xe0, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x02,
    0x00, 0x00, 0x00, 0x00, 0x3d, 0xa3, 0xd7, 0x0a, 0x3d, 0x4c, 0xcc, 0xcd, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x3d, 0x4c, 0xcc, 0xcd, 0x3d, 0x75, 0xc2, 0x8f, 0xbd, 0x23, 0xd7, 0x0a, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x60, 0x00, 0x00, 0x00, 0x60,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xbc, 0xa3, 0xd7, 0x0a, 0xbc, 0x65, 0xdf, 0x26, 0x00, 0x00, 0x00, 0x00,
    0x3c, 0x23, 0xd7, 0x0a, 0xbe, 0xa3, 0xd7, 0x0a, 0xbc, 0x03, 0x12, 0x6f, 0x3d, 0xc0, 0x19, 0x15,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x09, 0x00, 0x00, 0x00, 0x0c, 0x00, 0x00, 0x00, 0xf0, 0x00, 0x00, 0x00, 0x90,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0xbe, 0x80, 0x00, 0x00, 0xbc, 0xba, 0x28, 0x0b, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xbd, 0x75, 0xc2, 0x8f, 0xbd, 0x23, 0xd7, 0x0a, 0xbc, 0xba, 0x28, 0x0b, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x02, 0x3d, 0xc8, 0x8c, 0x0e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x01, 0x60, 0x00, 0x00, 0x00, 0x70,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x3d, 0x0b, 0x43, 0x95, 0xbc, 0x75, 0xc2, 0x8f, 0xbd, 0x1b, 0xa5, 0xe3, 0x00, 0x00, 0x00, 0x00,
    0x3d, 0xef, 0x9d, 0xb2, 0x3e, 0x05, 0x1e, 0xb8, 0x3d, 0xe3, 0x53, 0xf8, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x01, 0xd0, 0x00, 0x00, 0x00, 0x70,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xbd, 0x0b, 0x43, 0x95, 0xbc, 0x75, 0xc2, 0x8f, 0xbd, 0x1b, 0xa5, 0xe3, 0x00, 0x00, 0x00, 0x00,
    0x3d, 0xef, 0x9d, 0xb2, 0x3e, 0x05, 0x1e, 0xb8, 0x3d, 0xe3, 0x53, 0xf8, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x02, 0x30, 0x00, 0x00, 0x00, 0x60,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x3d, 0x75, 0xc2, 0x8f, 0xbd, 0x4c, 0xcc, 0xcd, 0x00, 0x00, 0x00, 0x00, 0x3b, 0xa3, 0xd7, 0x0a,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x60,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xbd, 0x75, 0xc2, 0x8f, 0xbd, 0x4c, 0xcc, 0xcd, 0x00, 0x00, 0x00, 0x00, 0x3b, 0xa3, 0xd7, 0x0a,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
constexpr double kK1Legs6[288][3] = {
    {0x1.851eb851eb852p-4, 0x1.a3d70a3d70a3dp-1, 0x1.eb851eb851eb8p-5}, {0x1.db1602474c7bcp-4, 0x1.a3d70a3d70a3dp-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.1521ea5b7f31ap-3, 0x1.a3d70a3d70a3dp-1, 0x1.bff89160e93b2p-5}, {0x1.35a52989e5a5bp-3, 0x1.a3d70a3d70a3dp-1, 0x1.67b97c1da40ccp-5},
    {0x1.4e8551c46c5f6p-3, 0x1.a3d70a3d70a3dp-1, 0x1.d0292a426b435p-6}, {0x1.602c01f66d715p-3, 0x1.a3d70a3d70a3dp-1, 0x1.2b55b160f29c0p-7},
    {0x1.6959fcd44eceap-3, 0x1.a3d70a3d70a3dp-1, -0x1.89374bc6a7ef7p-7}, {0x1.688b1161052c6p-3, 0x1.a3d70a3d70a3dp-1, -0x1.1151f02421db8p-5},
    {0x1.5bd9e68a6030bp-3, 0x1.a3d70a3d70a3dp-1, -0x1.baf4c6d861b0ap-5}, {0x1.41c87f94a8014p-3, 0x1.a3d70a3d70a3dp-1, -0x1.2c38e9e2e80cdp-4},
    {0x1.1c7ddf5d7243ap-3, 0x1.a3d70a3d70a3dp-1, -0x1.706752a5c3f64p-4}, {0x1.e06e16d571db2p-4, 0x1.a3d70a3d70a3dp-1, -0x1.a47f94220750ap-4},
    {0x1.80b971ed9bcd8p-4, 0x1.a3d70a3d70a3dp-1, -0x1.c28f5c28f5c29p-4}, {0x1.250f5f9cbfe31p-4, 0x1.a3d70a3d70a3dp-1, -0x1.a47f94220750ap-4},
    {0x1.a9d4822623017p-5, 0x1.a3d70a3d70a3dp-1, -0x1.706752a5c3f65p-4}, {0x1.1ec0f1101ac95p-5, 0x1.a3d70a3d70a3dp-1, -0x1.2c38e9e2e80d1p-4},
    {0x1.6122c93a476fap-6, 0x1.a3d70a3d70a3dp-1, -0x1.baf4c6d861b12p-5}, {0x1.b5474439bea6cp-7, 0x1.a3d70a3d70a3dp-1, -0x1.1151f02421db8p-5},
    {0x1.78c46dc26834ep-7, 0x1.a3d70a3d70a3dp-1, -0x1.89374bc6a7f03p-7}, {0x1.0d12eb843f3dfp-6, 0x1.a3d70a3d70a3dp-1, 0x1.2b55b160f29a8p-7},
    {0x1.b9e9066f8fd42p-6, 0x1.a3d70a3d70a3dp-1, 0x1.d0292a426b435p-6}, {0x1.4deb51bb49f32p-5, 0x1.a3d70a3d70a3dp-1, 0x1.67b97c1da40cap-5},
    {0x1.ceb3f681cbe9cp-5, 0x1.a3d70a3d70a3dp-1, 0x1.bff89160e93b0p-5}, {0x1.2f1d78895054ep-4, 0x1.a3d70a3d70a3dp-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.8c03699d72f50p-4, 0x1.989374bc6a7efp-1, 0x1.eb851eb851eb8p-5}, {0x1.dba4405281e61p-4, 0x1.989374bc6a7efp-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.11fc6c4d3d258p-3, 0x1.989374bc6a7efp-1, 0x1.bff89160e93b2p-5}, {0x1.31f79f4d50eeep-3, 0x1.989374bc6a7efp-1, 0x1.67b97c1da40ccp-5},
    {0x1.4db1611d8253dp-3, 0x1.989374bc6a7efp-1, 0x1.d0292a426b435p-6}, {0x1.62f48635fbd08p-3, 0x1.989374bc6a7efp-1, 0x1.2b55b160f29c0p-7},
    {0x1.6d2fe05a6c2a4p-3, 0x1.989374bc6a7efp-1, -0x1.89374bc6a7ef7p-7}, {0x1.69e795b6bf000p-3, 0x1.989374bc6a7efp-1, -0x1.1151f02421db8p-5},
    {0x1.597c9eec05bafp-3, 0x1.989374bc6a7efp-1, -0x1.baf4c6d861b0ap-5}, {0x1.3ddde9cfec6efp-3, 0x1.989374bc6a7efp-1, -0x1.2c38e9e2e80cdp-4},
    {0x1.1a9fc117c8e2dp-3, 0x1.989374bc6a7efp-1, -0x1.706752a5c3f64p-4}, {0x1.e439f2189a9b4p-4, 0x1.989374bc6a7efp-1, -0x1.a47f94220750ap-4},
    {0x1.888fdfc7beb0dp-4, 0x1.989374bc6a7efp-1, -0x1.c28f5c28f5c29p-4}, {0x1.29bbac6d316b4p-4, 0x1.989374bc6a7efp-1, -0x1.a47f94220750ap-4},
    {0x1.a4411ada03768p-5, 0x1.989374bc6a7efp-1, -0x1.706752a5c3f65p-4}, {0x1.0f61e1fa9a9eap-5, 0x1.989374bc6a7efp-1, -0x1.2c38e9e2e80d1p-4},
    {0x1.4b111b7fd5ce2p-6, 0x1.989374bc6a7efp-1, -0x1.baf4c6d861b12p-5}, {0x1.c3115d58d8136p-7, 0x1.989374bc6a7efp-1, -0x1.1151f02421db8p-5},
    {0x1.b3ce6d234e99fp-7, 0x1.989374bc6a7efp-1, -0x1.89374bc6a7f03p-7}, {0x1.2613ffa836e7ap-6, 0x1.989374bc6a7efp-1, 0x1.2b55b160f29a8p-7},
    {0x1.b7690fbdb8628p-6, 0x1.989374bc6a7efp-1, 0x1.d0292a426b435p-6}, {0x1.4011018f29e98p-5, 0x1.989374bc6a7efp-1, 0x1.67b97c1da40cap-5},
    {0x1.c0fbc849a7af5p-5, 0x1.989374bc6a7efp-1, 0x1.bff89160e93b0p-5}, {0x1.2ea0fcf9b58e7p-4, 0x1.989374bc6a7efp-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.8c91a7a8a85f5p-4, 0x1.8d4fdf3b645a1p-1, 0x1.eb851eb851eb8p-5}, {0x1.d5594435fdcdcp-4, 0x1.8d4fdf3b645a1p-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.0e4ee210a86ebp-3, 0x1.8d4fdf3b645a1p-1, 0x1.bff89160e93b2p-5}, {0x1.3123aea666e35p-3, 0x1.8d4fdf3b645a1p-1, 0x1.67b97c1da40ccp-5},
    {0x1.5079e55d10b30p-3, 0x1.8d4fdf3b645a1p-1, 0x1.d0292a426b435p-6}, {0x1.66ca69bc192c2p-3, 0x1.8d4fdf3b645a1p-1, 0x1.2b55b160f29c0p-7},
    {0x1.6e8c64b025fdep-3, 0x1.8d4fdf3b645a1p-1, -0x1.89374bc6a7ef7p-7}, {0x1.678a4e18648a4p-3, 0x1.8d4fdf3b645a1p-1, -0x1.1151f02421db8p-5},
    {0x1.559209274a28ap-3, 0x1.8d4fdf3b645a1p-1, -0x1.baf4c6d861b0ap-5}, {0x1.3bffcb8a430e2p-3, 0x1.8d4fdf3b645a1p-1, -0x1.2c38e9e2e80cdp-4},
    {0x1.1c85aeb95d42dp-3, 0x1.8d4fdf3b645a1p-1, -0x1.706752a5c3f64p-4}, {0x1.ec105ff2bd7e9p-4, 0x1.8d4fdf3b645a1p-1, -0x1.a47f94220750ap-4},
    {0x1.8d3c2c9830390p-4, 0x1.8d4fdf3b645a1p-1, -0x1.c28f5c28f5c29p-4}, {0x1.26f1f8c721a5cp-4, 0x1.8d4fdf3b645a1p-1, -0x1.a47f94220750ap-4},
    {0x1.94e20bc4834bdp-5, 0x1.8d4fdf3b645a1p-1, -0x1.706752a5c3f65p-4}, {0x1.04590b1d61cdep-5, 0x1.8d4fdf3b645a1p-1, -0x1.2c38e9e2e80d1p-4},
    {0x1.51f6280f62847p-6, 0x1.8d4fdf3b645a1p-1, -0x1.baf4c6d861b12p-5}, {0x1.fe1b5cb9be787p-7, 0x1.8d4fdf3b645a1p-1, -0x1.1151f02421db8p-5},
    {0x1.e5d0956b3ded4p-7, 0x1.8d4fdf3b645a1p-1, -0x1.89374bc6a7f03p-7}, {0x1.239408f65f760p-6, 0x1.8d4fdf3b645a1p-1, 0x1.2b55b160f29a8p-7},
    {0x1.9bb46f65784f4p-6, 0x1.8d4fdf3b645a1p-1, 0x1.d0292a426b435p-6}, {0x1.3258d35705af1p-5, 0x1.8d4fdf3b645a1p-1, 0x1.67b97c1da40cap-5},
    {0x1.c002d12a72228p-5, 0x1.8d4fdf3b645a1p-1, 0x1.bff89160e93b0p-5}, {0x1.34f68fda0bf1cp-4, 0x1.8d4fdf3b645a1p-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.8646ab8c24470p-4, 0x1.820c49ba5e354p-1, 0x1.eb851eb851eb8p-5}, {0x1.cdfe2fbcd4603p-4, 0x1.820c49ba5e354p-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.0d7af169be632p-3, 0x1.820c49ba5e354p-1, 0x1.bff89160e93b2p-5}, {0x1.33ec32e5f5428p-3, 0x1.820c49ba5e354p-1, 0x1.67b97c1da40ccp-5},
    {0x1.544fc8e32e0eap-3, 0x1.820c49ba5e354p-1, 0x1.d0292a426b435p-6}, {0x1.6826ee11d2ffcp-3, 0x1.820c49ba5e354p-1, 0x1.2b55b160f29c0p-7},
    {0x1.6c2f1d11cb882p-3, 0x1.820c49ba5e354p-1, -0x1.89374bc6a7ef7p-7}, {0x1.639fb853a8f7fp-3, 0x1.820c49ba5e354p-1, -0x1.1151f02421db8p-5},
    {0x1.53b3eae1a0c7dp-3, 0x1.820c49ba5e354p-1, -0x1.baf4c6d861b0ap-5}, {0x1.3de5b92bd76e2p-3, 0x1.820c49ba5e354p-1, -0x1.2c38e9e2e80cdp-4},
    {0x1.2070e5a66eb48p-3, 0x1.820c49ba5e354p-1, -0x1.706752a5c3f64p-4}, {0x1.f0bcacc32f06cp-4, 0x1.820c49ba5e354p-1, -0x1.a47f94220750ap-4},
    {0x1.8a7278f220738p-4, 0x1.820c49ba5e354p-1, -0x1.c28f5c28f5c29p-4}, {0x1.1f42713c61906p-4, 0x1.820c49ba5e354p-1, -0x1.a47f94220750ap-4},
    {0x1.89d934e74a7b1p-5, 0x1.820c49ba5e354p-1, -0x1.706752a5c3f65p-4}, {0x1.07cb916528290p-5, 0x1.820c49ba5e354p-1, -0x1.2c38e9e2e80d1p-4},
    {0x1.6f7b27bfd5b6fp-6, 0x1.820c49ba5e354p-1, -0x1.baf4c6d861b12p-5}, {0x1.180ec280d6e5ep-6, 0x1.820c49ba5e354p-1, -0x1.1151f02421db8p-5},
    {0x1.e0d0a8078f0a0p-7, 0x1.820c49ba5e354p-1, -0x1.89374bc6a7f03p-7}, {0x1.07df689e1f62cp-6, 0x1.820c49ba5e354p-1, 0x1.2b55b160f29a8p-7},
    {0x1.804412f52fda6p-6, 0x1.820c49ba5e354p-1, 0x1.d0292a426b435p-6}, {0x1.315fdc37d0224p-5, 0x1.820c49ba5e354p-1, 0x1.67b97c1da40cap-5},
    {0x1.ccadf6eb1ee92p-5, 0x1.820c49ba5e354p-1, 0x1.bff89160e93b0p-5}, {0x1.3c4b531b77266p-4, 0x1.820c49ba5e354p-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.7eeb9712fad97p-4, 0x1.76c8b43958106p-1, 0x1.eb851eb851eb8p-5}, {0x1.cc564e6f00490p-4, 0x1.76c8b43958106p-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.104375a94cc25p-3, 0x1.76c8b43958106p-1, 0x1.bff89160e93b2p-5}, {0x1.37c2166c129e2p-3, 0x1.76c8b43958106p-1, 0x1.67b97c1da40ccp-5},
    {0x1.55ac4d38e7e24p-3, 0x1.76c8b43958106p-1, 0x1.d0292a426b435p-6}, {0x1.65c9a673788a0p-3, 0x1.76c8b43958106p-1, 0x1.2b55b160f29c0p-7},
    {0x1.6844874d0ff5dp-3, 0x1.76c8b43958106p-1, -0x1.89374bc6a7ef7p-7}, {0x1.61c19a0dff972p-3, 0x1.76c8b43958106p-1, -0x1.1151f02421db8p-5},
    {0x1.5599d8833527dp-3, 0x1.76c8b43958106p-1, -0x1.baf4c6d861b0ap-5}, {0x1.41d0f018e8dfdp-3, 0x1.76c8b43958106p-1, -0x1.2c38e9e2e80cdp-4},
    {0x1.22c70c0ea7789p-3, 0x1.76c8b43958106p-1, -0x1.706752a5c3f64p-4}, {0x1.edf2f91d1f414p-4, 0x1.76c8b43958106p-1, -0x1.a47f94220750ap-4},
    {0x1.82c2f167605e2p-4, 0x1.76c8b43958106p-1, -0x1.c28f5c28f5c29p-4}, {0x1.19be05cdc5281p-4, 0x1.76c8b43958106p-1, -0x1.a47f94220750ap-4},
    {0x1.8d4bbb2f10d63p-5, 0x1.76c8b43958106p-1, -0x1.706752a5c3f65p-4}, {0x1.168e113d61c25p-5, 0x1.76c8b43958106p-1, -0x1.2c38e9e2e80d1p-4},
    {0x1.887c3be3cd60ap-6, 0x1.76c8b43958106p-1, -0x1.baf4c6d861b12p-5}, {0x1.158ecbceff744p-6, 0x1.76c8b43958106p-1, -0x1.1151f02421db8p-5},
    {0x1.a96767570ee37p-7, 0x1.76c8b43958106p-1, -0x1.89374bc6a7f03p-7}, {0x1.d8de185baddbcp-7, 0x1.76c8b43958106p-1, 0x1.2b55b160f29a8p-7},
    {0x1.7e5224b6c4c0cp-6, 0x1.76c8b43958106p-1, 0x1.d0292a426b435p-6}, {0x1.3e0b01f87ce8ep-5, 0x1.76c8b43958106p-1, 0x1.67b97c1da40cap-5},
    {0x1.db577d6df5526p-5, 0x1.76c8b43958106p-1, 0x1.bff89160e93b0p-5}, {0x1.3de1ca12cbc75p-4, 0x1.76c8b43958106p-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.7d43b5c526c24p-4, 0x1.6b851eb851eb8p-1, 0x1.eb851eb851eb8p-5}, {0x1.d1e756ee1d077p-4, 0x1.6b851eb851eb8p-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.1419592f6a1dfp-3, 0x1.6b851eb851eb8p-1, 0x1.bff89160e93b2p-5}, {0x1.391e9ac1cc71cp-3, 0x1.6b851eb851eb8p-1, 0x1.67b97c1da40ccp-5},
    {0x1.534f059a8d6c8p-3, 0x1.6b851eb851eb8p-1, 0x1.d0292a426b435p-6}, {0x1.61df10aebcf7bp-3, 0x1.6b851eb851eb8p-1, 0x1.2b55b160f29c0p-7},
    {0x1.6666690766950p-3, 0x1.6b851eb851eb8p-1, -0x1.89374bc6a7ef7p-7}, {0x1.63a787af93f72p-3, 0x1.6b851eb851eb8p-1, -0x1.1151f02421db8p-5},
    {0x1.59850f7046998p-3, 0x1.6b851eb851eb8p-1, -0x1.baf4c6d861b0ap-5}, {0x1.4427168121a3ep-3, 0x1.6b851eb851eb8p-1, -0x1.2c38e9e2e80cdp-4},
    {0x1.2162323b9f95ep-3, 0x1.6b851eb851eb8p-1, -0x1.706752a5c3f64p-4}, {0x1.e64371925f2bep-4, 0x1.6b851eb851eb8p-1, -0x1.a47f94220750ap-4},
    {0x1.7d3e85f8c3f5dp-4, 0x1.6b851eb851eb8p-1, -0x1.c28f5c28f5c29p-4}, {0x1.1b7748f1a855ap-4, 0x1.6b851eb851eb8p-1, -0x1.a47f94220750ap-4},
    {0x1.9c0e3b074a6f8p-5, 0x1.6b851eb851eb8p-1, -0x1.706752a5c3f65p-4}, {0x1.230e9b4f5d972p-5, 0x1.6b851eb851eb8p-1, -0x1.2c38e9e2e80d1p-4},
    {0x1.85fc4531f5ef0p-6, 0x1.6b851eb851eb8p-1, -0x1.baf4c6d861b12p-5}, {0x1.f3b456ed7ec1fp-7, 0x1.6b851eb851eb8p-1, -0x1.1151f02421db8p-5},
    {0x1.7286ae767df9cp-7, 0x1.6b851eb851eb8p-1, -0x1.89374bc6a7f03p-7}, {0x1.d4fa3bded7a87p-7, 0x1.6b851eb851eb8p-1, 0x1.2b55b160f29a8p-7},
    {0x1.97a870381e4dfp-6, 0x1.6b851eb851eb8p-1, 0x1.d0292a426b435p-6}, {0x1.4cb4887b53522p-5, 0x1.6b851eb851eb8p-1, 0x1.67b97c1da40cap-5},
    {0x1.de846b5c9e944p-5, 0x1.6b851eb851eb8p-1, 0x1.bff89160e93b0p-5}, {0x1.384441181ad5cp-4, 0x1.6b851eb851eb8p-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.82d4be444380bp-4, 0x1.604189374bc6ap-1, 0x1.eb851eb851eb8p-5}, {0x1.d9931dfa57be9p-4, 0x1.604189374bc6ap-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.1575dd8523f19p-3, 0x1.604189374bc6ap-1, 0x1.bff89160e93b2p-5}, {0x1.36c1532371fc0p-3, 0x1.604189374bc6ap-1, 0x1.67b97c1da40ccp-5},
    {0x1.4f646fd5d1da3p-3, 0x1.604189374bc6ap-1, 0x1.d0292a426b435p-6}, {0x1.6000f2691396ep-3, 0x1.604189374bc6ap-1, 0x1.2b55b160f29c0p-7},
    {0x1.684c56a8faf50p-3, 0x1.604189374bc6ap-1, -0x1.89374bc6a7ef7p-7}, {0x1.6792be9ca568dp-3, 0x1.604189374bc6ap-1, -0x1.1151f02421db8p-5},
    {0x1.5bdb35d87f5d9p-3, 0x1.604189374bc6ap-1, -0x1.baf4c6d861b0ap-5}, {0x1.42c23cae19c12p-3, 0x1.604189374bc6ap-1, -0x1.2c38e9e2e80cdp-4},
    {0x1.1d8a6e763f8b3p-3, 0x1.604189374bc6ap-1, -0x1.706752a5c3f64p-4}, {0x1.e0bf0623c2c39p-4, 0x1.604189374bc6ap-1, -0x1.a47f94220750ap-4},
    {0x1.7ef7c91ca7236p-4, 0x1.604189374bc6ap-1, -0x1.c28f5c28f5c29p-4}, {0x1.22d888ddc5224p-4, 0x1.604189374bc6ap-1, -0x1.a47f94220750ap-4},
    {0x1.a88ec51946445p-5, 0x1.604189374bc6ap-1, -0x1.706752a5c3f65p-4}, {0x1.21ce9ff671de5p-5, 0x1.604189374bc6ap-1, -0x1.2c38e9e2e80d1p-4},
    {0x1.6a47a4d9b5dbcp-6, 0x1.604189374bc6ap-1, -0x1.baf4c6d861b12p-5}, {0x1.bcd39e0cedd84p-7, 0x1.604189374bc6ap-1, -0x1.1151f02421db8p-5},
    {0x1.6ea2d1f9a7c67p-7, 0x1.604189374bc6ap-1, -0x1.89374bc6a7f03p-7}, {0x1.03d36970c5617p-6, 0x1.604189374bc6ap-1, 0x1.2b55b160f29a8p-7},
    {0x1.b4fb7d3dcb209p-6, 0x1.604189374bc6ap-1, 0x1.d0292a426b435p-6}, {0x1.4fe17669fc940p-5, 0x1.604189374bc6ap-1, 0x1.67b97c1da40cap-5},
    {0x1.d34959673cb11p-5, 0x1.604189374bc6ap-1, 0x1.bff89160e93b0p-5}, {0x1.309c61ed89162p-4, 0x1.604189374bc6ap-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.8a8085507e37dp-4, 0x1.54fdf3b645a1cp-1, 0x1.eb851eb851eb8p-5}, {0x1.dc4c26a5cb65ep-4, 0x1.54fdf3b645a1cp-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.131895e6c97bdp-3, 0x1.54fdf3b645a1cp-1, 0x1.bff89160e93b2p-5}, {0x1.32d6bd5eb669bp-3, 0x1.54fdf3b645a1cp-1, 0x1.67b97c1da40ccp-5},
    {0x1.4d86519028796p-3, 0x1.54fdf3b645a1cp-1, 0x1.d0292a426b435p-6}, {0x1.61e6e00aa7f6ep-3, 0x1.54fdf3b645a1cp-1, 0x1.2b55b160f29c0p-7},
    {0x1.6c378d960c66bp-3, 0x1.54fdf3b645a1cp-1, -0x1.89374bc6a7ef7p-7}, {0x1.69e8e504de2cep-3, 0x1.54fdf3b645a1cp-1, -0x1.1151f02421db8p-5},
    {0x1.5a765c05777aep-3, 0x1.54fdf3b645a1cp-1, -0x1.baf4c6d861b0ap-5}, {0x1.3eea78e8b9b68p-3, 0x1.54fdf3b645a1cp-1, -0x1.2c38e9e2e80cdp-4},
    {0x1.1ac838bef1570p-3, 0x1.54fdf3b645a1cp-1, -0x1.706752a5c3f64p-4}, {0x1.e2784947a5f12p-4, 0x1.54fdf3b645a1cp-1, -0x1.a47f94220750ap-4},
    {0x1.86590908c3f00p-4, 0x1.54fdf3b645a1cp-1, -0x1.c28f5c28f5c29p-4}, {0x1.2918cde6c30cap-4, 0x1.54fdf3b645a1cp-1, -0x1.a47f94220750ap-4},
    {0x1.a74ec9c05a8b8p-5, 0x1.54fdf3b645a1cp-1, -0x1.706752a5c3f65p-4}, {0x1.13f44fca51d4bp-5, 0x1.54fdf3b645a1cp-1, -0x1.2c38e9e2e80d1p-4},
    {0x1.4ed748696d66ep-6, 0x1.54fdf3b645a1cp-1, -0x1.baf4c6d861b12p-5}, {0x1.b8efc19017a4fp-7, 0x1.54fdf3b645a1cp-1, -0x1.1151f02421db8p-5},
    {0x1.a14f68fc5ae0ep-7, 0x1.54fdf3b645a1cp-1, -0x1.89374bc6a7f03p-7}, {0x1.2126767672341p-6, 0x1.54fdf3b645a1cp-1, 0x1.2b55b160f29a8p-7},
    {0x1.bb55591b1da45p-6, 0x1.54fdf3b645a1cp-1, 0x1.d0292a426b435p-6}, {0x1.44a664749ab0dp-5, 0x1.54fdf3b645a1cp-1, 0x1.67b97c1da40cap-5},
    {0x1.c3f99b121931fp-5, 0x1.54fdf3b645a1cp-1, 0x1.bff89160e93b0p-5}, {0x1.2df41237a8605p-4, 0x1.54fdf3b645a1cp-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.8d398dfbf1df2p-4, 0x1.49ba5e353f7cep-1, 0x1.eb851eb851eb8p-5}, {0x1.d7919769167a7p-4, 0x1.49ba5e353f7cep-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.0f2e00220de98p-3, 0x1.49ba5e353f7cep-1, 0x1.bff89160e93b2p-5}, {0x1.30f89f190d08ep-3, 0x1.49ba5e353f7cep-1, 0x1.67b97c1da40ccp-5},
    {0x1.4f6c3f31bcd96p-3, 0x1.49ba5e353f7cep-1, 0x1.d0292a426b435p-6}, {0x1.65d216f7b9689p-3, 0x1.49ba5e353f7cep-1, 0x1.2b55b160f29c0p-7},
    {0x1.6e8db3fe452acp-3, 0x1.49ba5e353f7cep-1, -0x1.89374bc6a7ef7p-7}, {0x1.68840b31d64a2p-3, 0x1.49ba5e353f7cep-1, -0x1.1151f02421db8p-5},
    {0x1.569e984017703p-3, 0x1.49ba5e353f7cep-1, -0x1.baf4c6d861b0ap-5}, {0x1.3c2843316b825p-3, 0x1.49ba5e353f7cep-1, -0x1.2c38e9e2e80cdp-4},
    {0x1.1ba4da50e2edcp-3, 0x1.49ba5e353f7cep-1, -0x1.706752a5c3f64p-4}, {0x1.e9d98933c2bdcp-4, 0x1.49ba5e353f7cep-1, -0x1.a47f94220750ap-4},
    {0x1.8c994e11c1da6p-4, 0x1.49ba5e353f7cep-1, -0x1.c28f5c28f5c29p-4}, {0x1.2878d03a4d304p-4, 0x1.49ba5e353f7cep-1, -0x1.a47f94220750ap-4},
    {0x1.997479943a81ep-5, 0x1.49ba5e353f7cep-1, -0x1.706752a5c3f65p-4}, {0x1.063c21922d9a4p-5, 0x1.49ba5e353f7cep-1, -0x1.2c38e9e2e80d1p-4},
    {0x1.4ce55a2b024d4p-6, 0x1.49ba5e353f7cep-1, -0x1.baf4c6d861b12p-5}, {0x1.eb9c5892cabf6p-7, 0x1.49ba5e353f7cep-1, -0x1.1151f02421db8p-5},
    {0x1.dbf58307b4861p-7, 0x1.49ba5e353f7cep-1, -0x1.89374bc6a7f03p-7}, {0x1.27805253c4b7dp-6, 0x1.49ba5e353f7cep-1, 0x1.2b55b160f29a8p-7},
    {0x1.a4df353059ddep-6, 0x1.49ba5e353f7cep-1, 0x1.d0292a426b435p-6}, {0x1.3556a61f7731bp-5, 0x1.49ba5e353f7cep-1, 0x1.67b97c1da40cap-5},
    {0x1.bea8fba657c64p-5, 0x1.49ba5e353f7cep-1, 0x1.bff89160e93b0p-5}, {0x1.32bccb98ef0cep-4, 0x1.49ba5e353f7cep-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.887efebf3cf3bp-4, 0x1.3e76c8b439581p-1, 0x1.eb851eb851eb8p-5}, {0x1.cfbc6bdf9f55cp-4, 0x1.3e76c8b439581p-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.0d4fe1dc6488bp-3, 0x1.3e76c8b439581p-1, 0x1.bff89160e93b2p-5}, {0x1.32de8cbaa168ep-3, 0x1.3e76c8b439581p-1, 0x1.67b97c1da40ccp-5},
    {0x1.5357761ece4b1p-3, 0x1.3e76c8b439581p-1, 0x1.d0292a426b435p-6}, {0x1.68283d5ff22cap-3, 0x1.3e76c8b439581p-1, 0x1.2b55b160f29c0p-7},
    {0x1.6d28da2b3d480p-3, 0x1.3e76c8b439581p-1, -0x1.89374bc6a7ef7p-7}, {0x1.64ac476c763f8p-3, 0x1.3e76c8b439581p-1, -0x1.1151f02421db8p-5},
    {0x1.53dc6288c93c0p-3, 0x1.3e76c8b439581p-1, -0x1.baf4c6d861b0ap-5}, {0x1.3d04e4c35d191p-3, 0x1.3e76c8b439581p-1, -0x1.2c38e9e2e80cdp-4},
    {0x1.1f557a46f1541p-3, 0x1.3e76c8b439581p-1, -0x1.706752a5c3f64p-4}, {0x1.f019ce3cc0a82p-4, 0x1.3e76c8b439581p-1, -0x1.a47f94220750ap-4},
    {0x1.8bf950654bfe0p-4, 0x1.3e76c8b439581p-1, -0x1.c28f5c28f5c29p-4}, {0x1.218ba8243d2b7p-4, 0x1.3e76c8b439581p-1, -0x1.a47f94220750ap-4},
    {0x1.8bbc4b5c16477p-5, 0x1.3e76c8b439581p-1, -0x1.706752a5c3f65p-4}, {0x1.05432a72f80d7p-5, 0x1.3e76c8b439581p-1, -0x1.2c38e9e2e80d1p-4},
    {0x1.663ba5ac5bda7p-6, 0x1.3e76c8b439581p-1, -0x1.baf4c6d861b12p-5}, {0x1.1321394f12325p-6, 0x1.3e76c8b439581p-1, -0x1.1151f02421db8p-5},
    {0x1.e8a93ac2598dap-7, 0x1.3e76c8b439581p-1, -0x1.89374bc6a7f03p-7}, {0x1.110a2e6900f16p-6, 0x1.3e76c8b439581p-1, 0x1.2b55b160f29a8p-7},
    {0x1.863fb88612dfap-6, 0x1.3e76c8b439581p-1, 0x1.d0292a426b435p-6}, {0x1.300606b3b5c60p-5, 0x1.3e76c8b439581p-1, 0x1.67b97c1da40cap-5},
    {0x1.c83a6e68e51f5p-5, 0x1.3e76c8b439581p-1, 0x1.bff89160e93b0p-5}, {0x1.3a908c9a0e828p-4, 0x1.3e76c8b439581p-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.80a9d335c5cf0p-4, 0x1.3333333333333p-1, 0x1.eb851eb851eb8p-5}, {0x1.cc002f544c941p-4, 0x1.3333333333333p-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.0f35cf7df8e8bp-3, 0x1.3333333333333p-1, 0x1.bff89160e93b2p-5}, {0x1.36c9c3a7b2da9p-3, 0x1.3333333333333p-1, 0x1.67b97c1da40ccp-5},
    {0x1.55ad9c87070f2p-3, 0x1.3333333333333p-1, 0x1.d0292a426b435p-6}, {0x1.66c3638cea49ep-3, 0x1.3333333333333p-1, 0x1.2b55b160f29c0p-7},
    {0x1.69511665dd3d6p-3, 0x1.3333333333333p-1, -0x1.89374bc6a7ef7p-7}, {0x1.61ea11b5280b5p-3, 0x1.3333333333333p-1, -0x1.1151f02421db8p-5},
    {0x1.54b9041abad2cp-3, 0x1.3333333333333p-1, -0x1.baf4c6d861b0ap-5}, {0x1.40b584b96b7f6p-3, 0x1.3333333333333p-1, -0x1.2c38e9e2e80cdp-4},
    {0x1.22759ccb70495p-3, 0x1.3333333333333p-1, -0x1.706752a5c3f64p-4}, {0x1.ef79d0904acbcp-4, 0x1.3333333333333p-1, -0x1.a47f94220750ap-4},
    {0x1.850c284f3bf93p-4, 0x1.3333333333333p-1, -0x1.c28f5c28f5c29p-4}, {0x1.1aaf91082b0e4p-4, 0x1.3333333333333p-1, -0x1.a47f94220750ap-4},
    {0x1.8ac3543ce0baap-5, 0x1.3333333333333p-1, -0x1.706752a5c3f65p-4}, {0x1.11ee5033a4d41p-5, 0x1.3333333333333p-1, -0x1.2c38e9e2e80d1p-4},
    {0x1.838eb2b208ad1p-6, 0x1.3333333333333p-1, -0x1.baf4c6d861b12p-5}, {0x1.197b152c64b61p-6, 0x1.3333333333333p-1, -0x1.1151f02421db8p-5},
    {0x1.bbbcf2ecd200cp-7, 0x1.3333333333333p-1, -0x1.89374bc6a7f03p-7}, {0x1.e4d5637d73e63p-7, 0x1.3333333333333p-1, 0x1.2b55b160f29a8p-7},
    {0x1.7b9e79ae90084p-6, 0x1.3333333333333p-1, 0x1.d0292a426b435p-6}, {0x1.39977976431f1p-5, 0x1.3333333333333p-1, 0x1.67b97c1da40cap-5},
    {0x1.d7e1f06b240abp-5, 0x1.3333333333333p-1, 0x1.bff89160e93b0p-5}, {0x1.3e3d173fb00afp-4, 0x1.3333333333333p-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.7ced96aa730d5p-4, 0x1.27ef9db22d0e5p-1, 0x1.eb851eb851eb8p-5}, {0x1.cfcc0a9775543p-4, 0x1.27ef9db22d0e5p-1, 0x1.ebe6f8d82e86ap-5},
    {0x1.1321066b0a5a6p-3, 0x1.27ef9db22d0e5p-1, 0x1.bff89160e93b2p-5}, {0x1.391fea0feb9eap-3, 0x1.27ef9db22d0e5p-1, 0x1.67b97c1da40ccp-5},
    {0x1.5448c2b3ff2c6p-3, 0x1.27ef9db22d0e5p-1, 0x1.d0292a426b435p-6}, {0x1.62eb9fc78a3f4p-3, 0x1.27ef9db22d0e5p-1, 0x1.2b55b160f29c0p-7},
    {0x1.668ee0ae8f093p-3, 0x1.27ef9db22d0e5p-1, -0x1.89374bc6a7ef7p-7}, {0x1.62c6b34719a21p-3, 0x1.27ef9db22d0e5p-1, -0x1.1151f02421db8p-5},
    {0x1.5869a410c9391p-3, 0x1.27ef9db22d0e5p-1, -0x1.baf4c6d861b0ap-5}, {0x1.43d5a73dea74ap-3, 0x1.27ef9db22d0e5p-1, -0x1.2c38e9e2e80cdp-4},
    {0x1.22259df5355b2p-3, 0x1.27ef9db22d0e5p-1, -0x1.706752a5c3f64p-4}, {0x1.e88ca87a3ac6fp-4, 0x1.27ef9db22d0e5p-1, -0x1.a47f94220750ap-4},
    {0x1.7e30113329dc0p-4, 0x1.27ef9db22d0e5p-1, -0x1.c28f5c28f5c29p-4}, {0x1.1a3315789047dp-4, 0x1.27ef9db22d0e5p-1, -0x1.a47f94220750ap-4},
    {0x1.976e79fd8d814p-5, 0x1.27ef9db22d0e5p-1, -0x1.706752a5c3f65p-4}, {0x1.2097d6b67b3d5p-5, 0x1.27ef9db22d0e5p-1, -0x1.2c38e9e2e80d1p-4},
    {0x1.89e88e8f5b30dp-6, 0x1.27ef9db22d0e5p-1, -0x1.baf4c6d861b12p-5}, {0x1.0304f141a0efap-6, 0x1.27ef9db22d0e5p-1, -0x1.1151f02421db8p-5},
    {0x1.7e7df99844043p-7, 0x1.27ef9db22d0e5p-1, -0x1.89374bc6a7f03p-7}, {0x1.cf92e5ce6e377p-7, 0x1.27ef9db22d0e5p-1, 0x1.2b55b160f29a8p-7},
    {0x1.8ec15f33aaba6p-6, 0x1.27ef9db22d0e5p-1, 0x1.d0292a426b435p-6}, {0x1.493efb78820a7p-5, 0x1.27ef9db22d0e5p-1, 0x1.67b97c1da40cap-5},
    {0x1.df3b05b6671b7p-5, 0x1.27ef9db22d0e5p-1, 0x1.bff89160e93b0p-5}, {0x1.3a61b0c2c032bp-4, 0x1.27ef9db22d0e5p-1, 0x1.ebe6f8d82e86ap-5},
};
constexpr double kK1Legs12[288][3] = {
    {-0x1.851eb851eb852p-4, 0x1.a3d70a3d70a3dp-1, 0x1.db22d0e56041ap-5}, {-0x1.302d3fb6f16bap-4, 0x1.a3d70a3d70a3dp-1, 0x1.e444bccc429fcp-5},
    {-0x1.bff337d9b14dcp-5, 0x1.a3d70a3d70a3dp-1, 0x1.bff89160e93b4p-5}, {-0x1.3919bf6d256f7p-5, 0x1.a3d70a3d70a3dp-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.a0050a57d8b78p-6, 0x1.a3d70a3d70a3dp-1, 0x1.dc279bd42e215p-6}, {-0x1.0a171dbc223a4p-6, 0x1.a3d70a3d70a3dp-1, 0x1.3b2409b1416e6p-7},
    {-0x1.7ac2808e04bf1p-7, 0x1.a3d70a3d70a3dp-1, -0x1.89374bc6a7ef7p-7}, {-0x1.87c4b26dd7887p-7, 0x1.a3d70a3d70a3dp-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.29f8842f5c12dp-6, 0x1.a3d70a3d70a3dp-1, -0x1.c43ee4d22638ap-5}, {-0x1.fcbccb3d0f5aap-6, 0x1.a3d70a3d70a3dp-1, -0x1.33b6288e2b3ddp-4},
    {-0x1.9639a973afc66p-5, 0x1.a3d70a3d70a3dp-1, -0x1.7b0b9a6b87a93p-4}, {-0x1.261e448125e84p-4, 0x1.a3d70a3d70a3dp-1, -0x1.b246ad5d0dd74p-4},
    {-0x1.8983feb63b3ccp-4, 0x1.a3d70a3d70a3dp-1, -0x1.d2f1a9fbe76c8p-4}, {-0x1.e8df2654566e2p-4, 0x1.a3d70a3d70a3dp-1, -0x1.b246ad5d0dd76p-4},
    {-0x1.1dbc065ff014ap-3, 0x1.a3d70a3d70a3dp-1, -0x1.7b0b9a6b87a94p-4}, {-0x1.412d1b63866b6p-3, 0x1.a3d70a3d70a3dp-1, -0x1.33b6288e2b3e1p-4},
    {-0x1.5d00206c42694p-3, 0x1.a3d70a3d70a3dp-1, -0x1.c43ee4d226394p-5}, {-0x1.6de19fd8587afp-3, 0x1.a3d70a3d70a3dp-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.71ab04ea816c5p-3, 0x1.a3d70a3d70a3dp-1, -0x1.89374bc6a7f03p-7}, {-0x1.672c2d855d69fp-3, 0x1.a3d70a3d70a3dp-1, 0x1.3b2409b1416d0p-7},
    {-0x1.507a5cc67d996p-3, 0x1.a3d70a3d70a3dp-1, 0x1.dc279bd42e215p-6}, {-0x1.32d702cfd58bfp-3, 0x1.a3d70a3d70a3dp-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.1171bab1788abp-3, 0x1.a3d70a3d70a3dp-1, 0x1.bff89160e93b2p-5}, {-0x1.da1a26c01fd83p-4, 0x1.a3d70a3d70a3dp-1, 0x1.e444bccc429fcp-5},
    {-0x1.7e3a070664154p-4, 0x1.989374bc6a7efp-1, 0x1.db22d0e56041ap-5}, {-0x1.2f9f01abbc015p-4, 0x1.989374bc6a7efp-1, 0x1.e444bccc429fcp-5},
    {-0x1.cc893012b97e6p-5, 0x1.989374bc6a7efp-1, 0x1.bff89160e93b4p-5}, {-0x1.47cfe85f784a9p-5, 0x1.989374bc6a7efp-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.a6a48f8f29144p-6, 0x1.989374bc6a7efp-1, 0x1.dc279bd42e215p-6}, {-0x1.e7a5f77f5e811p-7, 0x1.989374bc6a7efp-1, 0x1.3b2409b1416e6p-7},
    {-0x1.3d64482c2f05fp-7, 0x1.989374bc6a7efp-1, -0x1.89374bc6a7ef7p-7}, {-0x1.71fc6d123a4e3p-7, 0x1.989374bc6a7efp-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.3ce2c1222fc0ap-6, 0x1.989374bc6a7efp-1, -0x1.c43ee4d22638ap-5}, {-0x1.0e08bcb175f69p-5, 0x1.989374bc6a7efp-1, -0x1.33b6288e2b3ddp-4},
    {-0x1.9db2228a5549cp-5, 0x1.989374bc6a7efp-1, -0x1.7b0b9a6b87a93p-4}, {-0x1.2252693dfd282p-4, 0x1.989374bc6a7efp-1, -0x1.b246ad5d0dd74p-4},
    {-0x1.81ad90dc18597p-4, 0x1.989374bc6a7efp-1, -0x1.d2f1a9fbe76c8p-4}, {-0x1.e432d983e4e60p-4, 0x1.989374bc6a7efp-1, -0x1.b246ad5d0dd76p-4},
    {-0x1.1f20e032f7f76p-3, 0x1.989374bc6a7efp-1, -0x1.7b0b9a6b87a94p-4}, {-0x1.4504df28e6760p-3, 0x1.989374bc6a7efp-1, -0x1.33b6288e2b3e1p-4},
    {-0x1.5fc25623909d7p-3, 0x1.989374bc6a7efp-1, -0x1.c43ee4d226394p-5}, {-0x1.6d04fe4666e43p-3, 0x1.989374bc6a7efp-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.6dfa64f473060p-3, 0x1.989374bc6a7efp-1, -0x1.89374bc6a7f03p-7}, {-0x1.640c0b00de74bp-3, 0x1.989374bc6a7efp-1, 0x1.3b2409b1416d0p-7},
    {-0x1.50ca5b9cb8879p-3, 0x1.989374bc6a7efp-1, 0x1.dc279bd42e215p-6}, {-0x1.364d96dadd8e6p-3, 0x1.989374bc6a7efp-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.14dfc63f81995p-3, 0x1.989374bc6a7efp-1, 0x1.bff89160e93b2p-5}, {-0x1.da96a24fba9eap-4, 0x1.989374bc6a7efp-1, 0x1.e444bccc429fcp-5},
    {-0x1.7dabc8fb2eaafp-4, 0x1.8d4fdf3b645a1p-1, 0x1.db22d0e56041ap-5}, {-0x1.35e9fdc84019ap-4, 0x1.8d4fdf3b645a1p-1, 0x1.e444bccc429fcp-5},
    {-0x1.db3f59050c598p-5, 0x1.8d4fdf3b645a1p-1, 0x1.bff89160e93b4p-5}, {-0x1.4b1faafb2078fp-5, 0x1.8d4fdf3b645a1p-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.90606d92b61a9p-6, 0x1.8d4fdf3b645a1p-1, 0x1.dc279bd42e215p-6}, {-0x1.aa47bf1d88c7fp-7, 0x1.8d4fdf3b645a1p-1, 0x1.3b2409b1416e6p-7},
    {-0x1.279c02d091cbbp-7, 0x1.8d4fdf3b645a1p-1, -0x1.89374bc6a7ef7p-7}, {-0x1.97d0e6f7e1a9bp-7, 0x1.8d4fdf3b645a1p-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.5c376f480c532p-6, 0x1.8d4fdf3b645a1p-1, -0x1.c43ee4d22638ap-5}, {-0x1.158135c81b79fp-5, 0x1.8d4fdf3b645a1p-1, -0x1.33b6288e2b3ddp-4},
    {-0x1.961a6c0403c9ap-5, 0x1.8d4fdf3b645a1p-1, -0x1.7b0b9a6b87a93p-4}, {-0x1.1a7bfb63da44dp-4, 0x1.8d4fdf3b645a1p-1, -0x1.b246ad5d0dd74p-4},
    {-0x1.7d01440ba6d14p-4, 0x1.8d4fdf3b645a1p-1, -0x1.d2f1a9fbe76c8p-4}, {-0x1.e6fc8d29f4ab7p-4, 0x1.8d4fdf3b645a1p-1, -0x1.b246ad5d0dd76p-4},
    {-0x1.22f8a3f858020p-3, 0x1.8d4fdf3b645a1p-1, -0x1.7b0b9a6b87a94p-4}, {-0x1.47c714e034aa3p-3, 0x1.8d4fdf3b645a1p-1, -0x1.33b6288e2b3e1p-4},
    {-0x1.5ee5b4919f06bp-3, 0x1.8d4fdf3b645a1p-1, -0x1.c43ee4d226394p-5}, {-0x1.69545e50587dep-3, 0x1.8d4fdf3b645a1p-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.6ada426ff410cp-3, 0x1.8d4fdf3b645a1p-1, -0x1.89374bc6a7f03p-7}, {-0x1.645c09d71962ep-3, 0x1.8d4fdf3b645a1p-1, 0x1.3b2409b1416d0p-7},
    {-0x1.5440efa7c08a0p-3, 0x1.8d4fdf3b645a1p-1, 0x1.dc279bd42e215p-6}, {-0x1.39bba268e69d0p-3, 0x1.8d4fdf3b645a1p-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.151e04074efc8p-3, 0x1.8d4fdf3b645a1p-1, 0x1.bff89160e93b2p-5}, {-0x1.d4410f6f643b5p-4, 0x1.8d4fdf3b645a1p-1, 0x1.e444bccc429fcp-5},
    {-0x1.83f6c517b2c34p-4, 0x1.820c49ba5e354p-1, 0x1.db22d0e56041ap-5}, {-0x1.3d45124169873p-4, 0x1.820c49ba5e354p-1, 0x1.e444bccc429fcp-5},
    {-0x1.de8f1ba0b487ep-5, 0x1.820c49ba5e354p-1, 0x1.bff89160e93b4p-5}, {-0x1.3ffd99fce6fc1p-5, 0x1.820c49ba5e354p-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.71b15161cb3dfp-6, 0x1.820c49ba5e354p-1, 0x1.dc279bd42e215p-6}, {-0x1.947f79c1eb8dbp-7, 0x1.820c49ba5e354p-1, 0x1.3b2409b1416e6p-7},
    {-0x1.4d707cb639273p-7, 0x1.820c49ba5e354p-1, -0x1.89374bc6a7ef7p-7}, {-0x1.d67a43439acecp-7, 0x1.820c49ba5e354p-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.6b2861755759ep-6, 0x1.820c49ba5e354p-1, -0x1.c43ee4d22638ap-5}, {-0x1.0de97f41c9f9dp-5, 0x1.820c49ba5e354p-1, -0x1.33b6288e2b3ddp-4},
    {-0x1.866d904fbe02ep-5, 0x1.820c49ba5e354p-1, -0x1.7b0b9a6b87a93p-4}, {-0x1.15cfae9368bcap-4, 0x1.820c49ba5e354p-1, -0x1.b246ad5d0dd74p-4},
    {-0x1.7fcaf7b1b696cp-4, 0x1.820c49ba5e354p-1, -0x1.d2f1a9fbe76c8p-4}, {-0x1.eeac14b4b4c0dp-4, 0x1.820c49ba5e354p-1, -0x1.b246ad5d0dd76p-4},
    {-0x1.25bad9afa6363p-3, 0x1.820c49ba5e354p-1, -0x1.7b0b9a6b87a94p-4}, {-0x1.46ea734e43137p-3, 0x1.820c49ba5e354p-1, -0x1.33b6288e2b3e1p-4},
    {-0x1.5b35149b90a06p-3, 0x1.820c49ba5e354p-1, -0x1.c43ee4d226394p-5}, {-0x1.66343bcbd988ap-3, 0x1.820c49ba5e354p-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.6b2a41462efefp-3, 0x1.820c49ba5e354p-1, -0x1.89374bc6a7f03p-7}, {-0x1.67d29de221655p-3, 0x1.820c49ba5e354p-1, 0x1.3b2409b1416d0p-7},
    {-0x1.57aefb35c998ap-3, 0x1.820c49ba5e354p-1, 0x1.dc279bd42e215p-6}, {-0x1.39f9e030b4003p-3, 0x1.820c49ba5e354p-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.11f33a9723caep-3, 0x1.820c49ba5e354p-1, 0x1.bff89160e93b2p-5}, {-0x1.ccec4c2df906bp-4, 0x1.820c49ba5e354p-1, 0x1.e444bccc429fcp-5},
    {-0x1.8b51d990dc30dp-4, 0x1.76c8b43958106p-1, 0x1.db22d0e56041ap-5}, {-0x1.3eecf38f3d9e6p-4, 0x1.76c8b43958106p-1, 0x1.e444bccc429fcp-5},
    {-0x1.d36d0aa27b0b0p-5, 0x1.76c8b43958106p-1, 0x1.bff89160e93b4p-5}, {-0x1.30a60be4718ddp-5, 0x1.76c8b43958106p-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.66cd2eb3fca0dp-6, 0x1.76c8b43958106p-1, 0x1.dc279bd42e215p-6}, {-0x1.ba53f3a792e93p-7, 0x1.76c8b43958106p-1, 0x1.3b2409b1416e6p-7},
    {-0x1.8c19d901f24c4p-7, 0x1.76c8b43958106p-1, -0x1.89374bc6a7ef7p-7}, {-0x1.f45c279e30dc5p-7, 0x1.76c8b43958106p-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.5bf8f468b459ap-6, 0x1.76c8b43958106p-1, -0x1.c43ee4d22638ap-5}, {-0x1.fc79471b08662p-6, 0x1.76c8b43958106p-1, -0x1.33b6288e2b3ddp-4},
    {-0x1.7d14f6aedaf2ap-5, 0x1.76c8b43958106p-1, -0x1.7b0b9a6b87a93p-4}, {-0x1.1899623978822p-4, 0x1.76c8b43958106p-1, -0x1.b246ad5d0dd74p-4},
    {-0x1.877a7f3c76ac2p-4, 0x1.76c8b43958106p-1, -0x1.d2f1a9fbe76c8p-4}, {-0x1.f430802351292p-4, 0x1.76c8b43958106p-1, -0x1.b246ad5d0dd76p-4},
    {-0x1.24de381db49f7p-3, 0x1.76c8b43958106p-1, -0x1.7b0b9a6b87a94p-4}, {-0x1.4339d35834ad2p-3, 0x1.76c8b43958106p-1, -0x1.33b6288e2b3e1p-4},
    {-0x1.5814f21711ab2p-3, 0x1.76c8b43958106p-1, -0x1.c43ee4d226394p-5}, {-0x1.66843aa21476dp-3, 0x1.76c8b43958106p-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.6ea0d55137016p-3, 0x1.76c8b43958106p-1, -0x1.89374bc6a7f03p-7}, {-0x1.6b40a9702a73fp-3, 0x1.76c8b43958106p-1, 0x1.3b2409b1416d0p-7},
    {-0x1.57ed38fd96fbdp-3, 0x1.76c8b43958106p-1, 0x1.dc279bd42e215p-6}, {-0x1.36cf16c088ce9p-3, 0x1.76c8b43958106p-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.0e48d8f66e308p-3, 0x1.76c8b43958106p-1, 0x1.bff89160e93b2p-5}, {-0x1.cb55d536a465cp-4, 0x1.76c8b43958106p-1, 0x1.e444bccc429fcp-5},
    {-0x1.8cf9badeb0480p-4, 0x1.6b851eb851eb8p-1, 0x1.db22d0e56041ap-5}, {-0x1.395beb1020dffp-4, 0x1.6b851eb851eb8p-1, 0x1.e444bccc429fcp-5},
    {-0x1.c4157c8a059ccp-5, 0x1.6b851eb851eb8p-1, 0x1.bff89160e93b4p-5}, {-0x1.2b33fa8d8a3f4p-5, 0x1.6b851eb851eb8p-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.79b76ba6d04eap-6, 0x1.6b851eb851eb8p-1, 0x1.dc279bd42e215p-6}, {-0x1.f8fd4ff34c0e4p-7, 0x1.6b851eb851eb8p-1, 0x1.3b2409b1416e6p-7},
    {-0x1.a9fbbd5c8859dp-7, 0x1.6b851eb851eb8p-1, -0x1.89374bc6a7ef7p-7}, {-0x1.d5fd4d84eadbcp-7, 0x1.6b851eb851eb8p-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.3c9f3d0028cc2p-6, 0x1.6b851eb851eb8p-1, -0x1.c43ee4d22638ap-5}, {-0x1.e9c813d94245ap-6, 0x1.6b851eb851eb8p-1, -0x1.33b6288e2b3ddp-4},
    {-0x1.82a85dfafa7d9p-5, 0x1.6b851eb851eb8p-1, -0x1.7b0b9a6b87a93p-4}, {-0x1.2048e9c438978p-4, 0x1.6b851eb851eb8p-1, -0x1.b246ad5d0dd74p-4},
    {-0x1.8cfeeaab13147p-4, 0x1.6b851eb851eb8p-1, -0x1.d2f1a9fbe76c8p-4}, {-0x1.f2773cff6dfb9p-4, 0x1.6b851eb851eb8p-1, -0x1.b246ad5d0dd76p-4},
    {-0x1.212d9827a6392p-3, 0x1.6b851eb851eb8p-1, -0x1.7b0b9a6b87a94p-4}, {-0x1.4019b0d3b5b7ep-3, 0x1.6b851eb851eb8p-1, -0x1.33b6288e2b3e1p-4},
    {-0x1.5864f0ed4c995p-3, 0x1.6b851eb851eb8p-1, -0x1.c43ee4d226394p-5}, {-0x1.69facead1c794p-3, 0x1.6b851eb851eb8p-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.720ee0df40100p-3, 0x1.6b851eb851eb8p-1, -0x1.89374bc6a7f03p-7}, {-0x1.6b7ee737f7d72p-3, 0x1.6b851eb851eb8p-1, 0x1.3b2409b1416d0p-7},
    {-0x1.54c26f8d6bca3p-3, 0x1.6b851eb851eb8p-1, 0x1.dc279bd42e215p-6}, {-0x1.3324b51fd3343p-3, 0x1.6b851eb851eb8p-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.0d7d9d7ac3e01p-3, 0x1.6b851eb851eb8p-1, 0x1.bff89160e93b2p-5}, {-0x1.d0f35e3155575p-4, 0x1.6b851eb851eb8p-1, 0x1.e444bccc429fcp-5},
    {-0x1.8768b25f93899p-4, 0x1.604189374bc6ap-1, 0x1.db22d0e56041ap-5}, {-0x1.31b02403e628dp-4, 0x1.604189374bc6ap-1, 0x1.e444bccc429fcp-5},
    {-0x1.bea36b331e4e3p-5, 0x1.604189374bc6ap-1, 0x1.bff89160e93b4p-5}, {-0x1.34a91906f4162p-5, 0x1.604189374bc6ap-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.990c19ccace12p-6, 0x1.604189374bc6ap-1, 0x1.dc279bd42e215p-6}, {-0x1.0b6f9a26f10dep-6, 0x1.604189374bc6ap-1, 0x1.3b2409b1416e6p-7},
    {-0x1.8b9ce34342594p-7, 0x1.604189374bc6ap-1, -0x1.89374bc6a7ef7p-7}, {-0x1.9749deb3d3c0dp-7, 0x1.604189374bc6ap-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.29ee09be62abap-6, 0x1.604189374bc6ap-1, -0x1.c43ee4d22638ap-5}, {-0x1.f4eee271815b8p-6, 0x1.604189374bc6ap-1, -0x1.33b6288e2b3ddp-4},
    {-0x1.92076d107aa84p-5, 0x1.604189374bc6ap-1, -0x1.7b0b9a6b87a93p-4}, {-0x1.25cd5532d4ffdp-4, 0x1.604189374bc6ap-1, -0x1.b246ad5d0dd74p-4},
    {-0x1.8b45a7872fe6ep-4, 0x1.604189374bc6ap-1, -0x1.d2f1a9fbe76c8p-4}, {-0x1.eb15fd13512efp-4, 0x1.604189374bc6ap-1, -0x1.b246ad5d0dd76p-4},
    {-0x1.1e0d75a32743ep-3, 0x1.604189374bc6ap-1, -0x1.7b0b9a6b87a94p-4}, {-0x1.4069afa9f0a61p-3, 0x1.604189374bc6ap-1, -0x1.33b6288e2b3e1p-4},
    {-0x1.5bdb84f8549bcp-3, 0x1.604189374bc6ap-1, -0x1.c43ee4d226394p-5}, {-0x1.6d68da3b2587ep-3, 0x1.604189374bc6ap-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.724d1ea70d733p-3, 0x1.604189374bc6ap-1, -0x1.89374bc6a7f03p-7}, {-0x1.68541dc7cca58p-3, 0x1.604189374bc6ap-1, 0x1.3b2409b1416d0p-7},
    {-0x1.51180decb62fdp-3, 0x1.604189374bc6ap-1, 0x1.dc279bd42e215p-6}, {-0x1.325979a428e3cp-3, 0x1.604189374bc6ap-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.104c61f81c58ep-3, 0x1.604189374bc6ap-1, 0x1.bff89160e93b2p-5}, {-0x1.d89b3d5be716fp-4, 0x1.604189374bc6ap-1, 0x1.e444bccc429fcp-5},
    {-0x1.7fbceb5358d27p-4, 0x1.54fdf3b645a1cp-1, 0x1.db22d0e56041ap-5}, {-0x1.2ef71b5872818p-4, 0x1.54fdf3b645a1cp-1, 0x1.e444bccc429fcp-5},
    {-0x1.c81889ac88251p-5, 0x1.54fdf3b645a1cp-1, 0x1.bff89160e93b4p-5}, {-0x1.44537019e25f6p-5, 0x1.54fdf3b645a1cp-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.a7fd0bf9f7e7ep-6, 0x1.54fdf3b645a1cp-1, 0x1.dc279bd42e215p-6}, {-0x1.f8805a349c1b4p-7, 0x1.54fdf3b645a1cp-1, 0x1.3b2409b1416e6p-7},
    {-0x1.4ce974722b3e5p-7, 0x1.54fdf3b645a1cp-1, -0x1.89374bc6a7ef7p-7}, {-0x1.71e77830477fcp-7, 0x1.54fdf3b645a1cp-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.3514d856a1c18p-6, 0x1.54fdf3b645a1cp-1, -0x1.c43ee4d22638ap-5}, {-0x1.09d6804e40d87p-5, 0x1.54fdf3b645a1cp-1, -0x1.33b6288e2b3ddp-4},
    {-0x1.9d1043edb3790p-5, 0x1.54fdf3b645a1cp-1, -0x1.7b0b9a6b87a93p-4}, {-0x1.2414120ef1d24p-4, 0x1.54fdf3b645a1cp-1, -0x1.b246ad5d0dd74p-4},
    {-0x1.83e4679b131a4p-4, 0x1.54fdf3b645a1cp-1, -0x1.d2f1a9fbe76c8p-4}, {-0x1.e4d5b80a53449p-4, 0x1.54fdf3b645a1cp-1, -0x1.b246ad5d0dd76p-4},
    {-0x1.1e5d747962321p-3, 0x1.54fdf3b645a1cp-1, -0x1.7b0b9a6b87a94p-4}, {-0x1.43e043b4f8a88p-3, 0x1.54fdf3b645a1cp-1, -0x1.33b6288e2b3e1p-4},
    {-0x1.5f4990865daa6p-3, 0x1.54fdf3b645a1cp-1, -0x1.c43ee4d226394p-5}, {-0x1.6da71802f2eb1p-3, 0x1.54fdf3b645a1cp-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.6f225536e2419p-3, 0x1.54fdf3b645a1cp-1, -0x1.89374bc6a7f03p-7}, {-0x1.64a9bc27170b2p-3, 0x1.54fdf3b645a1cp-1, 0x1.3b2409b1416d0p-7},
    {-0x1.504cd2710bdf6p-3, 0x1.54fdf3b645a1cp-1, 0x1.dc279bd42e215p-6}, {-0x1.35283e21815c9p-3, 0x1.54fdf3b645a1cp-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.1420518d6538ap-3, 0x1.54fdf3b645a1cp-1, 0x1.bff89160e93b2p-5}, {-0x1.db438d11c7cccp-4, 0x1.54fdf3b645a1cp-1, 0x1.e444bccc429fcp-5},
    {-0x1.7d03e2a7e52b2p-4, 0x1.49ba5e353f7cep-1, 0x1.db22d0e56041ap-5}, {-0x1.33b1aa95276cfp-4, 0x1.49ba5e353f7cep-1, 0x1.e444bccc429fcp-5},
    {-0x1.d7c2e0bf766e5p-5, 0x1.49ba5e353f7cep-1, 0x1.bff89160e93b4p-5}, {-0x1.4bcbe93087e2cp-5, 0x1.49ba5e353f7cep-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.98cd9eed54e7ap-6, 0x1.49ba5e353f7cep-1, 0x1.dc279bd42e215p-6}, {-0x1.b9cceb6385005p-7, 0x1.49ba5e353f7cep-1, 0x1.3b2409b1416e6p-7},
    {-0x1.27870dee9efd4p-7, 0x1.49ba5e353f7cep-1, -0x1.89374bc6a7ef7p-7}, {-0x1.88351560c5ab8p-7, 0x1.49ba5e353f7cep-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.53d2f681a216ep-6, 0x1.49ba5e353f7cep-1, -0x1.c43ee4d22638ap-5}, {-0x1.14df572b79a93p-5, 0x1.49ba5e353f7cep-1, -0x1.33b6288e2b3ddp-4},
    {-0x1.999dbda5ed1dep-5, 0x1.49ba5e353f7cep-1, -0x1.7b0b9a6b87a93p-4}, {-0x1.1cb2d222d505ap-4, 0x1.49ba5e353f7cep-1, -0x1.b246ad5d0dd74p-4},
    {-0x1.7da42292152fep-4, 0x1.49ba5e353f7cep-1, -0x1.d2f1a9fbe76c8p-4}, {-0x1.e575b5b6c920fp-4, 0x1.49ba5e353f7cep-1, -0x1.b246ad5d0dd76p-4},
    {-0x1.21d408846a348p-3, 0x1.49ba5e353f7cep-1, -0x1.7b0b9a6b87a94p-4}, {-0x1.474e4f4301b72p-3, 0x1.49ba5e353f7cep-1, -0x1.33b6288e2b3e1p-4},
    {-0x1.5f87ce4e2b0d9p-3, 0x1.49ba5e353f7cep-1, -0x1.c43ee4d226394p-5}, {-0x1.6a7c4e92c7b97p-3, 0x1.49ba5e353f7cep-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.6b77f3962ca73p-3, 0x1.49ba5e353f7cep-1, -0x1.89374bc6a7f03p-7}, {-0x1.63de80ab6cbabp-3, 0x1.49ba5e353f7cep-1, 0x1.3b2409b1416d0p-7},
    {-0x1.531b96ee64583p-3, 0x1.49ba5e353f7cep-1, 0x1.dc279bd42e215p-6}, {-0x1.38fc2db6ca3c5p-3, 0x1.49ba5e353f7cep-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.1574796855939p-3, 0x1.49ba5e353f7cep-1, 0x1.bff89160e93b2p-5}, {-0x1.d67ad3b081203p-4, 0x1.49ba5e353f7cep-1, 0x1.e444bccc429fcp-5},
    {-0x1.81be71e49a169p-4, 0x1.3e76c8b439581p-1, 0x1.db22d0e56041ap-5}, {-0x1.3b86d61e9e91ap-4, 0x1.3e76c8b439581p-1, 0x1.e444bccc429fcp-5},
    {-0x1.df3b59d61bf1bp-5, 0x1.3e76c8b439581p-1, 0x1.bff89160e93b4p-5}, {-0x1.443432aa3662ap-5, 0x1.3e76c8b439581p-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.7973e784c95a2p-6, 0x1.3e76c8b439581p-1, 0x1.dc279bd42e215p-6}, {-0x1.946a84dff8bf4p-7, 0x1.3e76c8b439581p-1, 0x1.3b2409b1416e6p-7},
    {-0x1.3dd4ab1f1d290p-7, 0x1.3e76c8b439581p-1, -0x1.89374bc6a7ef7p-7}, {-0x1.c5b151b6c6565p-7, 0x1.3e76c8b439581p-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.69e4a43c13b86p-6, 0x1.3e76c8b439581p-1, -0x1.c43ee4d22638ap-5}, {-0x1.116cd0e3b34e1p-5, 0x1.3e76c8b439581p-1, -0x1.33b6288e2b3ddp-4},
    {-0x1.8adb3dcdb3849p-5, 0x1.3e76c8b439581p-1, -0x1.7b0b9a6b87a93p-4}, {-0x1.16728d19d71b4p-4, 0x1.3e76c8b439581p-1, -0x1.b246ad5d0dd74p-4},
    {-0x1.7e44203e8b0c4p-4, 0x1.3e76c8b439581p-1, -0x1.d2f1a9fbe76c8p-4}, {-0x1.ec62ddccd925cp-4, 0x1.3e76c8b439581p-1, -0x1.b246ad5d0dd76p-4},
    {-0x1.2542141273432p-3, 0x1.3e76c8b439581p-1, -0x1.7b0b9a6b87a94p-4}, {-0x1.478c8d0acf1a5p-3, 0x1.3e76c8b439581p-1, -0x1.33b6288e2b3e1p-4},
    {-0x1.5c5d04ddffdbfp-3, 0x1.3e76c8b439581p-1, -0x1.c43ee4d226394p-5}, {-0x1.66d1ecf2121f1p-3, 0x1.3e76c8b439581p-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.6aacb81a8256cp-3, 0x1.3e76c8b439581p-1, -0x1.89374bc6a7f03p-7}, {-0x1.66ad4528c5338p-3, 0x1.3e76c8b439581p-1, 0x1.3b2409b1416d0p-7},
    {-0x1.56ef8683ad37fp-3, 0x1.3e76c8b439581p-1, 0x1.dc279bd42e215p-6}, {-0x1.3a505591ba974p-3, 0x1.3e76c8b439581p-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.13101cb7b23d5p-3, 0x1.3e76c8b439581p-1, 0x1.bff89160e93b2p-5}, {-0x1.cea712af61aa9p-4, 0x1.3e76c8b439581p-1, 0x1.e444bccc429fcp-5},
    {-0x1.89939d6e113b4p-4, 0x1.3333333333333p-1, 0x1.db22d0e56041ap-5}, {-0x1.3f4312a9f1535p-4, 0x1.3333333333333p-1, 0x1.e444bccc429fcp-5},
    {-0x1.d7a3a34fca719p-5, 0x1.3333333333333p-1, 0x1.bff89160e93b4p-5}, {-0x1.348756f5f09bep-5, 0x1.3333333333333p-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.66c2b4430339ap-6, 0x1.3333333333333p-1, 0x1.dc279bd42e215p-6}, {-0x1.aab8221076eb0p-7, 0x1.3333333333333p-1, 0x1.3b2409b1416e6p-7},
    {-0x1.7b50e7751dd3dp-7, 0x1.3333333333333p-1, -0x1.89374bc6a7ef7p-7}, {-0x1.f1d4ad2ba9994p-7, 0x1.3333333333333p-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.62ff97ac87021p-6, 0x1.3333333333333p-1, -0x1.c43ee4d22638ap-5}, {-0x1.02aa510b79b4cp-5, 0x1.3333333333333p-1, -0x1.33b6288e2b3ddp-4},
    {-0x1.7e5ab3bbb7afcp-5, 0x1.3333333333333p-1, -0x1.7b0b9a6b87a93p-4}, {-0x1.17128ac64cf7ap-4, 0x1.3333333333333p-1, -0x1.b246ad5d0dd74p-4},
    {-0x1.853148549b111p-4, 0x1.3333333333333p-1, -0x1.d2f1a9fbe76c8p-4}, {-0x1.f33ef4e8eb42fp-4, 0x1.3333333333333p-1, -0x1.b246ad5d0dd76p-4},
    {-0x1.258051da40a65p-3, 0x1.3333333333333p-1, -0x1.7b0b9a6b87a94p-4}, {-0x1.4461c39aa3e8bp-3, 0x1.3333333333333p-1, -0x1.33b6288e2b3e1p-4},
    {-0x1.58b2a33d4a419p-3, 0x1.3333333333333p-1, -0x1.c43ee4d226394p-5}, {-0x1.6606b17667ceap-3, 0x1.3333333333333p-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.6d7b7c97dacf9p-3, 0x1.3333333333333p-1, -0x1.89374bc6a7f03p-7}, {-0x1.6a8134be0e134p-3, 0x1.3333333333333p-1, 0x1.3b2409b1416d0p-7},
    {-0x1.5843ae5e9d92ep-3, 0x1.3333333333333p-1, 0x1.dc279bd42e215p-6}, {-0x1.37ebf8e117410p-3, 0x1.3333333333333p-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.0f263c3722827p-3, 0x1.3333333333333p-1, 0x1.bff89160e93b2p-5}, {-0x1.cafa8809c0222p-4, 0x1.3333333333333p-1, 0x1.e444bccc429fcp-5},
    {-0x1.8d4fd9f963fcfp-4, 0x1.27ef9db22d0e5p-1, 0x1.db22d0e56041ap-5}, {-0x1.3b773766c8933p-4, 0x1.27ef9db22d0e5p-1, 0x1.e444bccc429fcp-5},
    {-0x1.c7f6c79b84aadp-5, 0x1.27ef9db22d0e5p-1, 0x1.bff89160e93b4p-5}, {-0x1.2b2ebd550d8bap-5, 0x1.27ef9db22d0e5p-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.71e982db424f8p-6, 0x1.27ef9db22d0e5p-1, 0x1.dc279bd42e215p-6}, {-0x1.e8345e667795dp-7, 0x1.27ef9db22d0e5p-1, 0x1.3b2409b1416e6p-7},
    {-0x1.a77442ea0116cp-7, 0x1.27ef9db22d0e5p-1, -0x1.89374bc6a7ef7p-7}, {-0x1.e40a940c902cap-7, 0x1.27ef9db22d0e5p-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.457a97fc13cf9p-6, 0x1.27ef9db22d0e5p-1, -0x1.c43ee4d22638ap-5}, {-0x1.ec538df2fbbfep-6, 0x1.27ef9db22d0e5p-1, -0x1.33b6288e2b3ddp-4},
    {-0x1.7f9aaf14a3689p-5, 0x1.27ef9db22d0e5p-1, -0x1.7b0b9a6b87a93p-4}, {-0x1.1dffb2dc5cfc7p-4, 0x1.27ef9db22d0e5p-1, -0x1.b246ad5d0dd74p-4},
    {-0x1.8c0d5f70ad2e4p-4, 0x1.27ef9db22d0e5p-1, -0x1.d2f1a9fbe76c8p-4}, {-0x1.f3bb707886096p-4, 0x1.27ef9db22d0e5p-1, -0x1.b246ad5d0dd76p-4},
    {-0x1.2255886a1574bp-3, 0x1.27ef9db22d0e5p-1, -0x1.7b0b9a6b87a94p-4}, {-0x1.40b761f9ee4e5p-3, 0x1.27ef9db22d0e5p-1, -0x1.33b6288e2b3e1p-4},
    {-0x1.57e767c19ff12p-3, 0x1.27ef9db22d0e5p-1, -0x1.c43ee4d226394p-5}, {-0x1.68d575f3c0477p-3, 0x1.27ef9db22d0e5p-1, -0x1.15b47e5a2fb1cp-5},
    {-0x1.714f6c2d23af5p-3, 0x1.27ef9db22d0e5p-1, -0x1.89374bc6a7f03p-7}, {-0x1.6bd55c98fe6e3p-3, 0x1.27ef9db22d0e5p-1, 0x1.3b2409b1416d0p-7},
    {-0x1.55df51adfa3cap-3, 0x1.27ef9db22d0e5p-1, 0x1.dc279bd42e215p-6}, {-0x1.3402186087862p-3, 0x1.27ef9db22d0e5p-1, 0x1.6c85f7d0961b2p-5},
    {-0x1.0d4ff6e451be4p-3, 0x1.27ef9db22d0e5p-1, 0x1.bff89160e93b2p-5}, {-0x1.ced5ee86affa6p-4, 0x1.27ef9db22d0e5p-1, 0x1.e444bccc429fcp-5},
};
constexpr double kK1Hips[360][3] = {
    {0x0.0p+0, 0x1.999999999999ap-1, 0x1.126e978d4fdf4p-4}, {0x1.9c8852192674cp-6, 0x1.999999999999ap-1, 0x1.0d2485d7eb4e5p-4},
    {0x1.9643e49bedaabp-5, 0x1.999999999999ap-1, 0x1.fadeea805437ep-5}, {0x1.28f5c28f5c28ep-4, 0x1.999999999999ap-1, 0x1.c79326b17d4d0p-5},
    {0x1.7dc3b0d78e672p-4, 0x1.999999999999ap-1, 0x1.81f4c0c867d7cp-5}, {0x1.c6f817f6b5d0ep-4, 0x1.999999999999ap-1, 0x1.2c213f0dcfb42p-5},
    {0x1.012cc680a40f2p-3, 0x1.999999999999ap-1, 0x1.916872b020c4dp-6}, {0x1.170d163e7fb71p-3, 0x1.999999999999ap-1, 0x1.6acc40de1fbb0p-7},
    {0x1.2472d192c29e4p-3, 0x1.999999999999ap-1, -0x1.a8a92b29299bcp-9}, {0x1.28f5c28f5c28fp-3, 0x1.999999999999ap-1, -0x1.26e978d4fdf39p-6},
    {0x1.2472d192c29e4p-3, 0x1.999999999999ap-1, -0x1.4545905ada962p-5}, {0x1.170d163e7fb71p-3, 0x1.999999999999ap-1, -0x1.f1af43b31fb8ep-5},
    {0x1.012cc680a40f2p-3, 0x1.999999999999ap-1, -0x1.49ba5e353f7cdp-4}, {0x1.c6f817f6b5d0ep-4, 0x1.999999999999ap-1, -0x1.92d5d35900decp-4},
    {0x1.7dc3b0d78e674p-4, 0x1.999999999999ap-1, -0x1.d1f1586234807p-4}, {0x1.28f5c28f5c292p-4, 0x1.999999999999ap-1, -0x1.0291065d6223cp-3},
    {0x1.9643e49bedaafp-5, 0x1.999999999999ap-1, -0x1.156ce12d31275p-3}, {0x1.9c8852192674ap-6, 0x1.999999999999ap-1, -0x1.20f98b7ea89f3p-3},
    {0x1.4790d97698978p-56, 0x1.999999999999ap-1, -0x1.24dd2f1a9fbe7p-3}, {-0x1.9c88521926740p-6, 0x1.999999999999ap-1, -0x1.20f98b7ea89f3p-3},
    {-0x1.9643e49bedaaap-5, 0x1.999999999999ap-1, -0x1.156ce12d31275p-3}, {-0x1.28f5c28f5c290p-4, 0x1.999999999999ap-1, -0x1.0291065d6223cp-3},
    {-0x1.7dc3b0d78e66ep-4, 0x1.999999999999ap-1, -0x1.d1f158623480bp-4}, {-0x1.c6f817f6b5d0dp-4, 0x1.999999999999ap-1, -0x1.92d5d35900dedp-4},
    {-0x1.012cc680a40f1p-3, 0x1.999999999999ap-1, -0x1.49ba5e353f7d3p-4}, {-0x1.170d163e7fb71p-3, 0x1.999999999999ap-1, -0x1.f1af43b31fb90p-5},
    {-0x1.2472d192c29e4p-3, 0x1.999999999999ap-1, -0x1.4545905ada962p-5}, {-0x1.28f5c28f5c28fp-3, 0x1.999999999999ap-1, -0x1.26e978d4fdf42p-6},
    {-0x1.2472d192c29e5p-3, 0x1.999999999999ap-1, -0x1.a8a92b2929a14p-9}, {-0x1.170d163e7fb71p-3, 0x1.999999999999ap-1, 0x1.6acc40de1fbb8p-7},
    {-0x1.012cc680a40f4p-3, 0x1.999999999999ap-1, 0x1.916872b020c3bp-6}, {-0x1.c6f817f6b5d10p-4, 0x1.999999999999ap-1, 0x1.2c213f0dcfb42p-5},
    {-0x1.7dc3b0d78e675p-4, 0x1.999999999999ap-1, 0x1.81f4c0c867d7ap-5}, {-0x1.28f5c28f5c28cp-4, 0x1.999999999999ap-1, 0x1.c79326b17d4d2p-5},
    {-0x1.9643e49bedaa9p-5, 0x1.999999999999ap-1, 0x1.fadeea805437ep-5}, {-0x1.9c8852192674fp-6, 0x1.999999999999ap-1, 0x1.0d2485d7eb4e5p-4},
    {0x0.0p+0, 0x1.a2d0e56041894p-1, 0x1.126e978d4fdf4p-4}, {0x1.9c8852192674cp-6, 0x1.a2d0e56041894p-1, 0x1.0d2485d7eb4e5p-4},
    {0x1.9643e49bedaabp-5, 0x1.a2d0e56041894p-1, 0x1.fadeea805437ep-5}, {0x1.28f5c28f5c28ep-4, 0x1.a2d0e56041894p-1, 0x1.c79326b17d4d0p-5},
    {0x1.7dc3b0d78e672p-4, 0x1.a2d0e56041894p-1, 0x1.81f4c0c867d7cp-5}, {0x1.c6f817f6b5d0ep-4, 0x1.a2d0e56041894p-1, 0x1.2c213f0dcfb42p-5},
    {0x1.012cc680a40f2p-3, 0x1.a2d0e56041894p-1, 0x1.916872b020c4dp-6}, {0x1.170d163e7fb71p-3, 0x1.a2d0e56041894p-1, 0x1.6acc40de1fbb0p-7},
    {0x1.2472d192c29e4p-3, 0x1.a2d0e56041894p-1, -0x1.a8a92b29299bcp-9}, {0x1.28f5c28f5c28fp-3, 0x1.a2d0e56041894p-1, -0x1.26e978d4fdf39p-6},
    {0x1.2472d192c29e4p-3, 0x1.a2d0e56041894p-1, -0x1.4545905ada962p-5}, {0x1.170d163e7fb71p-3, 0x1.a2d0e56041894p-1, -0x1.f1af43b31fb8ep-5},
    {0x1.012cc680a40f2p-3, 0x1.a2d0e56041894p-1, -0x1.49ba5e353f7cdp-4}, {0x1.c6f817f6b5d0ep-4, 0x1.a2d0e56041894p-1, -0x1.92d5d35900decp-4},
    {0x1.7dc3b0d78e674p-4, 0x1.a2d0e56041894p-1, -0x1.d1f1586234807p-4}, {0x1.28f5c28f5c292p-4, 0x1.a2d0e56041894p-1, -0x1.0291065d6223cp-3},
    {0x1.9643e49bedaafp-5, 0x1.a2d0e56041894p-1, -0x1.156ce12d31275p-3}, {0x1.9c8852192674ap-6, 0x1.a2d0e56041894p-1, -0x1.20f98b7ea89f3p-3},
    {0x1.4790d97698978p-56, 0x1.a2d0e56041894p-1, -0x1.24dd2f1a9fbe7p-3}, {-0x1.9c88521926740p-6, 0x1.a2d0e56041894p-1, -0x1.20f98b7ea89f3p-3},
    {-0x1.9643e49bedaaap-5, 0x1.a2d0e56041894p-1, -0x1.156ce12d31275p-3}, {-0x1.28f5c28f5c290p-4, 0x1.a2d0e56041894p-1, -0x1.0291065d6223cp-3},
    {-0x1.7dc3b0d78e66ep-4, 0x1.a2d0e56041894p-1, -0x1.d1f158623480bp-4}, {-0x1.c6f817f6b5d0dp-4, 0x1.a2d0e56041894p-1, -0x1.92d5d35900dedp-4},
    {-0x1.012cc680a40f1p-3, 0x1.a2d0e56041894p-1, -0x1.49ba5e353f7d3p-4}, {-0x1.170d163e7fb71p-3, 0x1.a2d0e56041894p-1, -0x1.f1af43b31fb90p-5},
    {-0x1.2472d192c29e4p-3, 0x1.a2d0e56041894p-1, -0x1.4545905ada962p-5}, {-0x1.28f5c28f5c28fp-3, 0x1.a2d0e56041894p-1, -0x1.26e978d4fdf42p-6},
    {-0x1.2472d192c29e5p-3, 0x1.a2d0e56041894p-1, -0x1.a8a92b2929a14p-9}, {-0x1.170d163e7fb71p-3, 0x1.a2d0e56041894p-1, 0x1.6acc40de1fbb8p-7},
    {-0x1.012cc680a40f4p-3, 0x1.a2d0e56041894p-1, 0x1.916872b020c3bp-6}, {-0x1.c6f817f6b5d10p-4, 0x1.a2d0e56041894p-1, 0x1.2c213f0dcfb42p-5},
    {-0x1.7dc3b0d78e675p-4, 0x1.a2d0e56041894p-1, 0x1.81f4c0c867d7ap-5}, {-0x1.28f5c28f5c28cp-4, 0x1.a2d0e56041894p-1, 0x1.c79326b17d4d2p-5},
    {-0x1.9643e49bedaa9p-5, 0x1.a2d0e56041894p-1, 0x1.fadeea805437ep-5}, {-0x1.9c8852192674fp-6, 0x1.a2d0e56041894p-1, 0x1.0d2485d7eb4e5p-4},
    {0x0.0p+0, 0x1.ac083126e978ep-1, 0x1.126e978d4fdf4p-4}, {0x1.9c8852192674cp-6, 0x1.ac083126e978ep-1, 0x1.0d2485d7eb4e5p-4},
    {0x1.9643e49bedaabp-5, 0x1.ac083126e978ep-1, 0x1.fadeea805437ep-5}, {0x1.28f5c28f5c28ep-4, 0x1.ac083126e978ep-1, 0x1.c79326b17d4d0p-5},
    {0x1.7dc3b0d78e672p-4, 0x1.ac083126e978ep-1, 0x1.81f4c0c867d7cp-5}, {0x1.c6f817f6b5d0ep-4, 0x1.ac083126e978ep-1, 0x1.2c213f0dcfb42p-5},
    {0x1.012cc680a40f2p-3, 0x1.ac083126e978ep-1, 0x1.916872b020c4dp-6}, {0x1.170d163e7fb71p-3, 0x1.ac083126e978ep-1, 0x1.6acc40de1fbb0p-7},
    {0x1.2472d192c29e4p-3, 0x1.ac083126e978ep-1, -0x1.a8a92b29299bcp-9}, {0x1.28f5c28f5c28fp-3, 0x1.ac083126e978ep-1, -0x1.26e978d4fdf39p-6},
    {0x1.2472d192c29e4p-3, 0x1.ac083126e978ep-1, -0x1.4545905ada962p-5}, {0x1.170d163e7fb71p-3, 0x1.ac083126e978ep-1, -0x1.f1af43b31fb8ep-5},
    {0x1.012cc680a40f2p-3, 0x1.ac083126e978ep-1, -0x1.49ba5e353f7cdp-4}, {0x1.c6f817f6b5d0ep-4, 0x1.ac083126e978ep-1, -0x1.92d5d35900decp-4},
    {0x1.7dc3b0d78e674p-4, 0x1.ac083126e978ep-1, -0x1.d1f1586234807p-4}, {0x1.28f5c28f5c292p-4, 0x1.ac083126e978ep-1, -0x1.0291065d6223cp-3},
    {0x1.9643e49bedaafp-5, 0x1.ac083126e978ep-1, -0x1.156ce12d31275p-3}, {0x1.9c8852192674ap-6, 0x1.ac083126e978ep-1, -0x1.20f98b7ea89f3p-3},
    {0x1.4790d97698978p-56, 0x1.ac083126e978ep-1, -0x1.24dd2f1a9fbe7p-3}, {-0x1.9c88521926740p-6, 0x1.ac083126e978ep-1, -0x1.20f98b7ea89f3p-3},
    {-0x1.9643e49bedaaap-5, 0x1.ac083126e978ep-1, -0x1.156ce12d31275p-3}, {-0x1.28f5c28f5c290p-4, 0x1.ac083126e978ep-1, -0x1.0291065d6223cp-3},
    {-0x1.7dc3b0d78e66ep-4, 0x1.ac083126e978ep-1, -0x1.d1f158623480bp-4}, {-0x1.c6f817f6b5d0dp-4, 0x1.ac083126e978ep-1, -0x1.92d5d35900dedp-4},
    {-0x1.012cc680a40f1p-3, 0x1.ac083126e978ep-1, -0x1.49ba5e353f7d3p-4}, {-0x1.170d163e7fb71p-3, 0x1.ac083126e978ep-1, -0x1.f1af43b31fb90p-5},
    {-0x1.2472d192c29e4p-3, 0x1.ac083126e978ep-1, -0x1.4545905ada962p-5}, {-0x1.28f5c28f5c28fp-3, 0x1.ac083126e978ep-1, -0x1.26e978d4fdf42p-6},
    {-0x1.2472d192c29e5p-3, 0x1.ac083126e978ep-1, -0x1.a8a92b2929a14p-9}, {-0x1.170d163e7fb71p-3, 0x1.ac083126e978ep-1, 0x1.6acc40de1fbb8p-7},
    {-0x1.012cc680a40f4p-3, 0x1.ac083126e978ep-1, 0x1.916872b020c3bp-6}, {-0x1.c6f817f6b5d10p-4, 0x1.ac083126e978ep-1, 0x1.2c213f0dcfb42p-5},
    {-0x1.7dc3b0d78e675p-4, 0x1.ac083126e978ep-1, 0x1.81f4c0c867d7ap-5}, {-0x1.28f5c28f5c28cp-4, 0x1.ac083126e978ep-1, 0x1.c79326b17d4d2p-5},
    {-0x1.9643e49bedaa9p-5, 0x1.ac083126e978ep-1, 0x1.fadeea805437ep-5}, {-0x1.9c8852192674fp-6, 0x1.ac083126e978ep-1, 0x1.0d2485d7eb4e5p-4},
    {0x0.0p+0, 0x1.b53f7ced91688p-1, 0x1.126e978d4fdf4p-4}, {0x1.9c8852192674cp-6, 0x1.b53f7ced91688p-1, 0x1.0d2485d7eb4e5p-4},
    {0x1.9643e49bedaabp-5, 0x1.b53f7ced91688p-1, 0x1.fadeea805437ep-5}, {0x1.28f5c28f5c28ep-4, 0x1.b53f7ced91688p-1, 0x1.c79326b17d4d0p-5},
    {0x1.7dc3b0d78e672p-4, 0x1.b53f7ced91688p-1, 0x1.81f4c0c867d7cp-5}, {0x1.c6f817f6b5d0ep-4, 0x1.b53f7ced91688p-1, 0x1.2c213f0dcfb42p-5},
    {0x1.012cc680a40f2p-3, 0x1.b53f7ced91688p-1, 0x1.916872b020c4dp-6}, {0x1.170d163e7fb71p-3, 0x1.b53f7ced91688p-1, 0x1.6acc40de1fbb0p-7},
    {0x1.2472d192c29e4p-3, 0x1.b53f7ced91688p-1, -0x1.a8a92b29299bcp-9}, {0x1.28f5c28f5c28fp-3, 0x1.b53f7ced91688p-1, -0x1.26e978d4fdf39p-6},
    {0x1.2472d192c29e4p-3, 0x1.b53f7ced91688p-1, -0x1.4545905ada962p-5}, {0x1.170d163e7fb71p-3, 0x1.b53f7ced91688p-1, -0x1.f1af43b31fb8ep-5},
    {0x1.012cc680a40f2p-3, 0x1.b53f7ced91688p-1, -0x1.49ba5e353f7cdp-4}, {0x1.c6f817f6b5d0ep-4, 0x1.b53f7ced91688p-1, -0x1.92d5d35900decp-4},
    {0x1.7dc3b0d78e674p-4, 0x1.b53f7ced91688p-1, -0x1.d1f1586234807p-4}, {0x1.28f5c28f5c292p-4, 0x1.b53f7ced91688p-1, -0x1.0291065d6223cp-3},
    {0x1.9643e49bedaafp-5, 0x1.b53f7ced91688p-1, -0x1.156ce12d31275p-3}, {0x1.9c8852192674ap-6, 0x1.b53f7ced91688p-1, -0x1.20f98b7ea89f3p-3},
    {0x1.4790d97698978p-56, 0x1.b53f7ced91688p-1, -0x1.24dd2f1a9fbe7p-3}, {-0x1.9c88521926740p-6, 0x1.b53f7ced91688p-1, -0x1.20f98b7ea89f3p-3},
    {-0x1.9643e49bedaaap-5, 0x1.b53f7ced91688p-1, -0x1.156ce12d31275p-3}, {-0x1.28f5c28f5c290p-4, 0x1.b53f7ced91688p-1, -0x1.0291065d6223cp-3},
    {-0x1.7dc3b0d78e66ep-4, 0x1.b53f7ced91688p-1, -0x1.d1f158623480bp-4}, {-0x1.c6f817f6b5d0dp-4, 0x1.b53f7ced91688p-1, -0x1.92d5d35900dedp-4},
    {-0x1.012cc680a40f1p-3, 0x1.b53f7ced91688p-1, -0x1.49ba5e353f7d3p-4}, {-0x1.170d163e7fb71p-3, 0x1.b53f7ced91688p-1, -0x1.f1af43b31fb90p-5},
    {-0x1.2472d192c29e4p-3, 0x1.b53f7ced91688p-1, -0x1.4545905ada962p-5}, {-0x1.28f5c28f5c28fp-3, 0x1.b53f7ced91688p-1, -0x1.26e978d4fdf42p-6},
    {-0x1.2472d192c29e5p-3, 0x1.b53f7ced91688p-1, -0x1.a8a92b2929a14p-9}, {-0x1.170d163e7fb71p-3, 0x1.b53f7ced91688p-1, 0x1.6acc40de1fbb8p-7},
    {-0x1.012cc680a40f4p-3, 0x1.b53f7ced91688p-1, 0x1.916872b020c3bp-6}, {-0x1.c6f817f6b5d10p-4, 0x1.b53f7ced91688p-1, 0x1.2c213f0dcfb42p-5},
    {-0x1.7dc3b0d78e675p-4, 0x1.b53f7ced91688p-1, 0x1.81f4c0c867d7ap-5}, {-0x1.28f5c28f5c28cp-4, 0x1.b53f7ced91688p-1, 0x1.c79326b17d4d2p-5},
    {-0x1.9643e49bedaa9p-5, 0x1.b53f7ced91688p-1, 0x1.fadeea805437ep-5}, {-0x1.9c8852192674fp-6, 0x1.b53f7ced91688p-1, 0x1.0d2485d7eb4e5p-4},
    {0x0.0p+0, 0x1.be76c8b439581p-1, 0x1.126e978d4fdf4p-4}, {0x1.9c8852192674cp-6, 0x1.be76c8b439581p-1, 0x1.0d2485d7eb4e5p-4},
    {0x1.9643e49bedaabp-5, 0x1.be76c8b439581p-1, 0x1.fadeea805437ep-5}, {0x1.28f5c28f5c28ep-4, 0x1.be76c8b439581p-1, 0x1.c79326b17d4d0p-5},
    {0x1.7dc3b0d78e672p-4, 0x1.be76c8b439581p-1, 0x1.81f4c0c867d7cp-5}, {0x1.c6f817f6b5d0ep-4, 0x1.be76c8b439581p-1, 0x1.2c213f0dcfb42p-5},
    {0x1.012cc680a40f2p-3, 0x1.be76c8b439581p-1, 0x1.916872b020c4dp-6}, {0x1.170d163e7fb71p-3, 0x1.be76c8b439581p-1, 0x1.6acc40de1fbb0p-7},
    {0x1.2472d192c29e4p-3, 0x1.be76c8b439581p-1, -0x1.a8a92b29299bcp-9}, {0x1.28f5c28f5c28fp-3, 0x1.be76c8b439581p-1, -0x1.26e978d4fdf39p-6},
    {0x1.2472d192c29e4p-3, 0x1.be76c8b439581p-1, -0x1.4545905ada962p-5}, {0x1.170d163e7fb71p-3, 0x1.be76c8b439581p-1, -0x1.f1af43b31fb8ep-5},
    {0x1.012cc680a40f2p-3, 0x1.be76c8b439581p-1, -0x1.49ba5e353f7cdp-4}, {0x1.c6f817f6b5d0ep-4, 0x1.be76c8b439581p-1, -0x1.92d5d35900decp-4},
    {0x1.7dc3b0d78e674p-4, 0x1.be76c8b439581p-1, -0x1.d1f1586234807p-4}, {0x1.28f5c28f5c292p-4, 0x1.be76c8b439581p-1, -0x1.0291065d6223cp-3},
    {0x1.9643e49bedaafp-5, 0x1.be76c8b439581p-1, -0x1.156ce12d31275p-3}, {0x1.9c8852192674ap-6, 0x1.be76c8b439581p-1, -0x1.20f98b7ea89f3p-3},
    {0x1.4790d97698978p-56, 0x1.be76c8b439581p-1, -0x1.24dd2f1a9fbe7p-3}, {-0x1.9c88521926740p-6, 0x1.be76c8b439581p-1, -0x1.20f98b7ea89f3p-3},
    {-0x1.9643e49bedaaap-5, 0x1.be76c8b439581p-1, -0x1.156ce12d31275p-3}, {-0x1.28f5c28f5c290p-4, 0x1.be76c8b439581p-1, -0x1.0291065d6223cp-3},
    {-0x1.7dc3b0d78e66ep-4, 0x1.be76c8b439581p-1, -0x1.d1f158623480bp-4}, {-0x1.c6f817f6b5d0dp-4, 0x1.be76c8b439581p-1, -0x1.92d5d35900dedp-4},
    {-0x1.012cc680a40f1p-3, 0x1.be76c8b439581p-1, -0x1.49ba5e353f7d3p-4}, {-0x1.170d163e7fb71p-3, 0x1.be76c8b439581p-1, -0x1.f1af43b31fb90p-5},
    {-0x1.2472d192c29e4p-3, 0x1.be76c8b439581p-1, -0x1.4545905ada962p-5}, {-0x1.28f5c28f5c28fp-3, 0x1.be76c8b439581p-1, -0x1.26e978d4fdf42p-6},
    {-0x1.2472d192c29e5p-3, 0x1.be76c8b439581p-1, -0x1.a8a92b2929a14p-9}, {-0x1.170d163e7fb71p-3, 0x1.be76c8b439581p-1, 0x1.6acc40de1fbb8p-7},
    {-0x1.012cc680a40f4p-3, 0x1.be76c8b439581p-1, 0x1.916872b020c3bp-6}, {-0x1.c6f817f6b5d10p-4, 0x1.be76c8b439581p-1, 0x1.2c213f0dcfb42p-5},
    {-0x1.7dc3b0d78e675p-4, 0x1.be76c8b439581p-1, 0x1.81f4c0c867d7ap-5}, {-0x1.28f5c28f5c28cp-4, 0x1.be76c8b439581p-1, 0x1.c79326b17d4d2p-5},
    {-0x1.9643e49bedaa9p-5, 0x1.be76c8b439581p-1, 0x1.fadeea805437ep-5}, {-0x1.9c8852192674fp-6, 0x1.be76c8b439581p-1, 0x1.0d2485d7eb4e5p-4},
    {0x0.0p+0, 0x1.c7ae147ae147bp-1, 0x1.126e978d4fdf4p-4}, {0x1.9c8852192674cp-6, 0x1.c7ae147ae147bp-1, 0x1.0d2485d7eb4e5p-4},
    {0x1.9643e49bedaabp-5, 0x1.c7ae147ae147bp-1, 0x1.fadeea805437ep-5}, {0x1.28f5c28f5c28ep-4, 0x1.c7ae147ae147bp-1, 0x1.c79326b17d4d0p-5},
    {0x1.7dc3b0d78e672p-4, 0x1.c7ae147ae147bp-1, 0x1.81f4c0c867d7cp-5}, {0x1.c6f817f6b5d0ep-4, 0x1.c7ae147ae147bp-1, 0x1.2c213f0dcfb42p-5},
    {0x1.012cc680a40f2p-3, 0x1.c7ae147ae147bp-1, 0x1.916872b020c4dp-6}, {0x1.170d163e7fb71p-3, 0x1.c7ae147ae147bp-1, 0x1.6acc40de1fbb0p-7},
    {0x1.2472d192c29e4p-3, 0x1.c7ae147ae147bp-1, -0x1.a8a92b29299bcp-9}, {0x1.28f5c28f5c28fp-3, 0x1.c7ae147ae147bp-1, -0x1.26e978d4fdf39p-6},
    {0x1.2472d192c29e4p-3, 0x1.c7ae147ae147bp-1, -0x1.4545905ada962p-5}, {0x1.170d163e7fb71p-3, 0x1.c7ae147ae147bp-1, -0x1.f1af43b31fb8ep-5},
    {0x1.012cc680a40f2p-3, 0x1.c7ae147ae147bp-1, -0x1.49ba5e353f7cdp-4}, {0x1.c6f817f6b5d0ep-4, 0x1.c7ae147ae147bp-1, -0x1.92d5d35900decp-4},
    {0x1.7dc3b0d78e674p-4, 0x1.c7ae147ae147bp-1, -0x1.d1f1586234807p-4}, {0x1.28f5c28f5c292p-4, 0x1.c7ae147ae147bp-1, -0x1.0291065d6223cp-3},
    {0x1.9643e49bedaafp-5, 0x1.c7ae147ae147bp-1, -0x1.156ce12d31275p-3}, {0x1.9c8852192674ap-6, 0x1.c7ae147ae147bp-1, -0x1.20f98b7ea89f3p-3},
    {0x1.4790d97698978p-56, 0x1.c7ae147ae147bp-1, -0x1.24dd2f1a9fbe7p-3}, {-0x1.9c88521926740p-6, 0x1.c7ae147ae147bp-1, -0x1.20f98b7ea89f3p-3},
    {-0x1.9643e49bedaaap-5, 0x1.c7ae147ae147bp-1, -0x1.156ce12d31275p-3}, {-0x1.28f5c28f5c290p-4, 0x1.c7ae147ae147bp-1, -0x1.0291065d6223cp-3},
    {-0x1.7dc3b0d78e66ep-4, 0x1.c7ae147ae147bp-1, -0x1.d1f158623480bp-4}, {-0x1.c6f817f6b5d0dp-4, 0x1.c7ae147ae147bp-1, -0x1.92d5d35900dedp-4},
    {-0x1.012cc680a40f1p-3, 0x1.c7ae147ae147bp-1, -0x1.49ba5e353f7d3p-4}, {-0x1.170d163e7fb71p-3, 0x1.c7ae147ae147bp-1, -0x1.f1af43b31fb90p-5},
    {-0x1.2472d192c29e4p-3, 0x1.c7ae147ae147bp-1, -0x1.4545905ada962p-5}, {-0x1.28f5c28f5c28fp-3, 0x1.c7ae147ae147bp-1, -0x1.26e978d4fdf42p-6},
    {-0x1.2472d192c29e5p-3, 0x1.c7ae147ae147bp-1, -0x1.a8a92b2929a14p-9}, {-0x1.170d163e7fb71p-3, 0x1.c7ae147ae147bp-1, 0x1.6acc40de1fbb8p-7},
    {-0x1.012cc680a40f4p-3, 0x1.c7ae147ae147bp-1, 0x1.916872b020c3bp-6}, {-0x1.c6f817f6b5d10p-4, 0x1.c7ae147ae147bp-1, 0x1.2c213f0dcfb42p-5},
    {-0x1.7dc3b0d78e675p-4, 0x1.c7ae147ae147bp-1, 0x1.81f4c0c867d7ap-5}, {-0x1.28f5c28f5c28cp-4, 0x1.c7ae147ae147bp-1, 0x1.c79326b17d4d2p-5},
    {-0x1.9643e49bedaa9p-5, 0x1.c7ae147ae147bp-1, 0x1.fadeea805437ep-5}, {-0x1.9c8852192674fp-6, 0x1.c7ae147ae147bp-1, 0x1.0d2485d7eb4e5p-4},
    {0x0.0p+0, 0x1.d0e5604189375p-1, 0x1.126e978d4fdf4p-4}, {0x1.9c8852192674cp-6, 0x1.d0e5604189375p-1, 0x1.0d2485d7eb4e5p-4},
    {0x1.9643e49bedaabp-5, 0x1.d0e5604189375p-1, 0x1.fadeea805437ep-5}, {0x1.28f5c28f5c28ep-4, 0x1.d0e5604189375p-1, 0x1.c79326b17d4d0p-5},
    {0x1.7dc3b0d78e672p-4, 0x1.d0e5604189375p-1, 0x1.81f4c0c867d7cp-5}, {0x1.c6f817f6b5d0ep-4, 0x1.d0e5604189375p-1, 0x1.2c213f0dcfb42p-5},
    {0x1.012cc680a40f2p-3, 0x1.d0e5604189375p-1, 0x1.916872b020c4dp-6}, {0x1.170d163e7fb71p-3, 0x1.d0e5604189375p-1, 0x1.6acc40de1fbb0p-7},
    {0x1.2472d192c29e4p-3, 0x1.d0e5604189375p-1, -0x1.a8a92b29299bcp-9}, {0x1.28f5c28f5c28fp-3, 0x1.d0e5604189375p-1, -0x1.26e978d4fdf39p-6},
    {0x1.2472d192c29e4p-3, 0x1.d0e5604189375p-1, -0x1.4545905ada962p-5}, {0x1.170d163e7fb71p-3, 0x1.d0e5604189375p-1, -0x1.f1af43b31fb8ep-5},
    {0x1.012cc680a40f2p-3, 0x1.d0e5604189375p-1, -0x1.49ba5e353f7cdp-4}, {0x1.c6f817f6b5d0ep-4, 0x1.d0e5604189375p-1, -0x1.92d5d35900decp-4},
    {0x1.7dc3b0d78e674p-4, 0x1.d0e5604189375p-1, -0x1.d1f1586234807p-4}, {0x1.28f5c28f5c292p-4, 0x1.d0e5604189375p-1, -0x1.0291065d6223cp-3},
    {0x1.9643e49bedaafp-5, 0x1.d0e5604189375p-1, -0x1.156ce12d31275p-3}, {0x1.9c8852192674ap-6, 0x1.d0e5604189375p-1, -0x1.20f98b7ea89f3p-3},
    {0x1.4790d97698978p-56, 0x1.d0e5604189375p-1, -0x1.24dd2f1a9fbe7p-3}, {-0x1.9c88521926740p-6, 0x1.d0e5604189375p-1, -0x1.20f98b7ea89f3p-3},
    {-0x1.9643e49bedaaap-5, 0x1.d0e5604189375p-1, -0x1.156ce12d31275p-3}, {-0x1.28f5c28f5c290p-4, 0x1.d0e5604189375p-1, -0x1.0291065d6223cp-3},
    {-0x1.7dc3b0d78e66ep-4, 0x1.d0e5604189375p-1, -0x1.d1f158623480bp-4}, {-0x1.c6f817f6b5d0dp-4, 0x1.d0e5604189375p-1, -0x1.92d5d35900dedp-4},
    {-0x1.012cc680a40f1p-3, 0x1.d0e5604189375p-1, -0x1.49ba5e353f7d3p-4}, {-0x1.170d163e7fb71p-3, 0x1.d0e5604189375p-1, -0x1.f1af43b31fb90p-5},
    {-0x1.2472d192c29e4p-3, 0x1.d0e5604189375p-1, -0x1.4545905ada962p-5}, {-0x1.28f5c28f5c28fp-3, 0x1.d0e5604189375p-1, -0x1.26e978d4fdf42p-6},
    {-0x1.2472d192c29e5p-3, 0x1.d0e5604189375p-1, -0x1.a8a92b2929a14p-9}, {-0x1.170d163e7fb71p-3, 0x1.d0e5604189375p-1, 0x1.6acc40de1fbb8p-7},
    {-0x1.012cc680a40f4p-3, 0x1.d0e5604189375p-1, 0x1.916872b020c3bp-6}, {-0x1.c6f817f6b5d10p-4, 0x1.d0e5604189375p-1, 0x1.2c213f0dcfb42p-5},
    {-0x1.7dc3b0d78e675p-4, 0x1.d0e5604189375p-1, 0x1.81f4c0c867d7ap-5}, {-0x1.28f5c28f5c28cp-4, 0x1.d0e5604189375p-1, 0x1.c79326b17d4d2p-5},
    {-0x1.9643e49bedaa9p-5, 0x1.d0e5604189375p-1, 0x1.fadeea805437ep-5}, {-0x1.9c8852192674fp-6, 0x1.d0e5604189375p-1, 0x1.0d2485d7eb4e5p-4},
    {0x0.0p+0, 0x1.da1cac083126fp-1, 0x1.126e978d4fdf4p-4}, {0x1.9c8852192674cp-6, 0x1.da1cac083126fp-1, 0x1.0d2485d7eb4e5p-4},
    {0x1.9643e49bedaabp-5, 0x1.da1cac083126fp-1, 0x1.fadeea805437ep-5}, {0x1.28f5c28f5c28ep-4, 0x1.da1cac083126fp-1, 0x1.c79326b17d4d0p-5},
    {0x1.7dc3b0d78e672p-4, 0x1.da1cac083126fp-1, 0x1.81f4c0c867d7cp-5}, {0x1.c6f817f6b5d0ep-4, 0x1.da1cac083126fp-1, 0x1.2c213f0dcfb42p-5},
    {0x1.012cc680a40f2p-3, 0x1.da1cac083126fp-1, 0x1.916872b020c4dp-6}, {0x1.170d163e7fb71p-3, 0x1.da1cac083126fp-1, 0x1.6acc40de1fbb0p-7},
    {0x1.2472d192c29e4p-3, 0x1.da1cac083126fp-1, -0x1.a8a92b29299bcp-9}, {0x1.28f5c28f5c28fp-3, 0x1.da1cac083126fp-1, -0x1.26e978d4fdf39p-6},
    {0x1.2472d192c29e4p-3, 0x1.da1cac083126fp-1, -0x1.4545905ada962p-5}, {0x1.170d163e7fb71p-3, 0x1.da1cac083126fp-1, -0x1.f1af43b31fb8ep-5},
    {0x1.012cc680a40f2p-3, 0x1.da1cac083126fp-1, -0x1.49ba5e353f7cdp-4}, {0x1.c6f817f6b5d0ep-4, 0x1.da1cac083126fp-1, -0x1.92d5d35900decp-4},
    {0x1.7dc3b0d78e674p-4, 0x1.da1cac083126fp-1, -0x1.d1f1586234807p-4}, {0x1.28f5c28f5c292p-4, 0x1.da1cac083126fp-1, -0x1.0291065d6223cp-3},
    {0x1.9643e49bedaafp-5, 0x1.da1cac083126fp-1, -0x1.156ce12d31275p-3}, {0x1.9c8852192674ap-6, 0x1.da1cac083126fp-1, -0x1.20f98b7ea89f3p-3},
    {0x1.4790d97698978p-56, 0x1.da1cac083126fp-1, -0x1.24dd2f1a9fbe7p-3}, {-0x1.9c88521926740p-6, 0x1.da1cac083126fp-1, -0x1.20f98b7ea89f3p-3},
    {-0x1.9643e49bedaaap-5, 0x1.da1cac083126fp-1, -0x1.156ce12d31275p-3}, {-0x1.28f5c28f5c290p-4, 0x1.da1cac083126fp-1, -0x1.0291065d6223cp-3},
    {-0x1.7dc3b0d78e66ep-4, 0x1.da1cac083126fp-1, -0x1.d1f158623480bp-4}, {-0x1.c6f817f6b5d0dp-4, 0x1.da1cac083126fp-1, -0x1.92d5d35900dedp-4},
    {-0x1.012cc680a40f1p-3, 0x1.da1cac083126fp-1, -0x1.49ba5e353f7d3p-4}, {-0x1.170d163e7fb71p-3, 0x1.da1cac083126fp-1, -0x1.f1af43b31fb90p-5},
    {-0x1.2472d192c29e4p-3, 0x1.da1cac083126fp-1, -0x1.4545905ada962p-5}, {-0x1.28f5c28f5c28fp-3, 0x1.da1cac083126fp-1, -0x1.26e978d4fdf42p-6},
    {-0x1.2472d192c29e5p-3, 0x1.da1cac083126fp-1, -0x1.a8a92b2929a14p-9}, {-0x1.170d163e7fb71p-3, 0x1.da1cac083126fp-1, 0x1.6acc40de1fbb8p-7},
    {-0x1.012cc680a40f4p-3, 0x1.da1cac083126fp-1, 0x1.916872b020c3bp-6}, {-0x1.c6f817f6b5d10p-4, 0x1.da1cac083126fp-1, 0x1.2c213f0dcfb42p-5},
    {-0x1.7dc3b0d78e675p-4, 0x1.da1cac083126fp-1, 0x1.81f4c0c867d7ap-5}, {-0x1.28f5c28f5c28cp-4, 0x1.da1cac083126fp-1, 0x1.c79326b17d4d2p-5},
    {-0x1.9643e49bedaa9p-5, 0x1.da1cac083126fp-1, 0x1.fadeea805437ep-5}, {-0x1.9c8852192674fp-6, 0x1.da1cac083126fp-1, 0x1.0d2485d7eb4e5p-4},
    {0x0.0p+0, 0x1.e353f7ced9169p-1, 0x1.126e978d4fdf4p-4}, {0x1.9c8852192674cp-6, 0x1.e353f7ced9169p-1, 0x1.0d2485d7eb4e5p-4},
    {0x1.9643e49bedaabp-5, 0x1.e353f7ced9169p-1, 0x1.fadeea805437ep-5}, {0x1.28f5c28f5c28ep-4, 0x1.e353f7ced9169p-1, 0x1.c79326b17d4d0p-5},
    {0x1.7dc3b0d78e672p-4, 0x1.e353f7ced9169p-1, 0x1.81f4c0c867d7cp-5}, {0x1.c6f817f6b5d0ep-4, 0x1.e353f7ced9169p-1, 0x1.2c213f0dcfb42p-5},
    {0x1.012cc680a40f2p-3, 0x1.e353f7ced9169p-1, 0x1.916872b020c4dp-6}, {0x1.170d163e7fb71p-3, 0x1.e353f7ced9169p-1, 0x1.6acc40de1fbb0p-7},
    {0x1.2472d192c29e4p-3, 0x1.e353f7ced9169p-1, -0x1.a8a92b29299bcp-9}, {0x1.28f5c28f5c28fp-3, 0x1.e353f7ced9169p-1, -0x1.26e978d4fdf39p-6},
    {0x1.2472d192c29e4p-3, 0x1.e353f7ced9169p-1, -0x1.4545905ada962p-5}, {0x1.170d163e7fb71p-3, 0x1.e353f7ced9169p-1, -0x1.f1af43b31fb8ep-5},
    {0x1.012cc680a40f2p-3, 0x1.e353f7ced9169p-1, -0x1.49ba5e353f7cdp-4}, {0x1.c6f817f6b5d0ep-4, 0x1.e353f7ced9169p-1, -0x1.92d5d35900decp-4},
    {0x1.7dc3b0d78e674p-4, 0x1.e353f7ced9169p-1, -0x1.d1f1586234807p-4}, {0x1.28f5c28f5c292p-4, 0x1.e353f7ced9169p-1, -0x1.0291065d6223cp-3},
    {0x1.9643e49bedaafp-5, 0x1.e353f7ced9169p-1, -0x1.156ce12d31275p-3}, {0x1.9c8852192674ap-6, 0x1.e353f7ced9169p-1, -0x1.20f98b7ea89f3p-3},
    {0x1.4790d97698978p-56, 0x1.e353f7ced9169p-1, -0x1.24dd2f1a9fbe7p-3}, {-0x1.9c88521926740p-6, 0x1.e353f7ced9169p-1, -0x1.20f98b7ea89f3p-3},
    {-0x1.9643e49bedaaap-5, 0x1.e353f7ced9169p-1, -0x1.156ce12d31275p-3}, {-0x1.28f5c28f5c290p-4, 0x1.e353f7ced9169p-1, -0x1.0291065d6223cp-3},
    {-0x1.7dc3b0d78e66ep-4, 0x1.e353f7ced9169p-1, -0x1.d1f158623480bp-4}, {-0x1.c6f817f6b5d0dp-4, 0x1.e353f7ced9169p-1, -0x1.92d5d35900dedp-4},
    {-0x1.012cc680a40f1p-3, 0x1.e353f7ced9169p-1, -0x1.49ba5e353f7d3p-4}, {-0x1.170d163e7fb71p-3, 0x1.e353f7ced9169p-1, -0x1.f1af43b31fb90p-5},
    {-0x1.2472d192c29e4p-3, 0x1.e353f7ced9169p-1, -0x1.4545905ada962p-5}, {-0x1.28f5c28f5c28fp-3, 0x1.e353f7ced9169p-1, -0x1.26e978d4fdf42p-6},
    {-0x1.2472d192c29e5p-3, 0x1.e353f7ced9169p-1, -0x1.a8a92b2929a14p-9}, {-0x1.170d163e7fb71p-3, 0x1.e353f7ced9169p-1, 0x1.6acc40de1fbb8p-7},
    {-0x1.012cc680a40f4p-3, 0x1.e353f7ced9169p-1, 0x1.916872b020c3bp-6}, {-0x1.c6f817f6b5d10p-4, 0x1.e353f7ced9169p-1, 0x1.2c213f0dcfb42p-5},
    {-0x1.7dc3b0d78e675p-4, 0x1.e353f7ced9169p-1, 0x1.81f4c0c867d7ap-5}, {-0x1.28f5c28f5c28cp-4, 0x1.e353f7ced9169p-1, 0x1.c79326b17d4d2p-5},
    {-0x1.9643e49bedaa9p-5, 0x1.e353f7ced9169p-1, 0x1.fadeea805437ep-5}, {-0x1.9c8852192674fp-6, 0x1.e353f7ced9169p-1, 0x1.0d2485d7eb4e5p-4},
    {0x0.0p+0, 0x1.ec8b439581062p-1, 0x1.126e978d4fdf4p-4}, {0x1.9c8852192674cp-6, 0x1.ec8b439581062p-1, 0x1.0d2485d7eb4e5p-4},
    {0x1.9643e49bedaabp-5, 0x1.ec8b439581062p-1, 0x1.fadeea805437ep-5}, {0x1.28f5c28f5c28ep-4, 0x1.ec8b439581062p-1, 0x1.c79326b17d4d0p-5},
    {0x1.7dc3b0d78e672p-4, 0x1.ec8b439581062p-1, 0x1.81f4c0c867d7cp-5}, {0x1.c6f817f6b5d0ep-4, 0x1.ec8b439581062p-1, 0x1.2c213f0dcfb42p-5},
    {0x1.012cc680a40f2p-3, 0x1.ec8b439581062p-1, 0x1.916872b020c4dp-6}, {0x1.170d163e7fb71p-3, 0x1.ec8b439581062p-1, 0x1.6acc40de1fbb0p-7},
    {0x1.2472d192c29e4p-3, 0x1.ec8b439581062p-1, -0x1.a8a92b29299bcp-9}, {0x1.28f5c28f5c28fp-3, 0x1.ec8b439581062p-1, -0x1.26e978d4fdf39p-6},
    {0x1.2472d192c29e4p-3, 0x1.ec8b439581062p-1, -0x1.4545905ada962p-5}, {0x1.170d163e7fb71p-3, 0x1.ec8b439581062p-1, -0x1.f1af43b31fb8ep-5},
    {0x1.012cc680a40f2p-3, 0x1.ec8b439581062p-1, -0x1.49ba5e353f7cdp-4}, {0x1.c6f817f6b5d0ep-4, 0x1.ec8b439581062p-1, -0x1.92d5d35900decp-4},
    {0x1.7dc3b0d78e674p-4, 0x1.ec8b439581062p-1, -0x1.d1f1586234807p-4}, {0x1.28f5c28f5c292p-4, 0x1.ec8b439581062p-1, -0x1.0291065d6223cp-3},
    {0x1.9643e49bedaafp-5, 0x1.ec8b439581062p-1, -0x1.156ce12d31275p-3}, {0x1.9c8852192674ap-6, 0x1.ec8b439581062p-1, -0x1.20f98b7ea89f3p-3},
    {0x1.4790d97698978p-56, 0x1.ec8b439581062p-1, -0x1.24dd2f1a9fbe7p-3}, {-0x1.9c88521926740p-6, 0x1.ec8b439581062p-1, -0x1.20f98b7ea89f3p-3},
    {-0x1.9643e49bedaaap-5, 0x1.ec8b439581062p-1, -0x1.156ce12d31275p-3}, {-0x1.28f5c28f5c290p-4, 0x1.ec8b439581062p-1, -0x1.0291065d6223cp-3},
    {-0x1.7dc3b0d78e66ep-4, 0x1.ec8b439581062p-1, -0x1.d1f158623480bp-4}, {-0x1.c6f817f6b5d0dp-4, 0x1.ec8b439581062p-1, -0x1.92d5d35900dedp-4},
    {-0x1.012cc680a40f1p-3, 0x1.ec8b439581062p-1, -0x1.49ba5e353f7d3p-4}, {-0x1.170d163e7fb71p-3, 0x1.ec8b439581062p-1, -0x1.f1af43b31fb90p-5},
    {-0x1.2472d192c29e4p-3, 0x1.ec8b439581062p-1, -0x1.4545905ada962p-5}, {-0x1.28f5c28f5c28fp-3, 0x1.ec8b439581062p-1, -0x1.26e978d4fdf42p-6},
    {-0x1.2472d192c29e5p-3, 0x1.ec8b439581062p-1, -0x1.a8a92b2929a14p-9}, {-0x1.170d163e7fb71p-3, 0x1.ec8b439581062p-1, 0x1.6acc40de1fbb8p-7},
    {-0x1.012cc680a40f4p-3, 0x1.ec8b439581062p-1, 0x1.916872b020c3bp-6}, {-0x1.c6f817f6b5d10p-4, 0x1.ec8b439581062p-1, 0x1.2c213f0dcfb42p-5},
    {-0x1.7dc3b0d78e675p-4, 0x1.ec8b439581062p-1, 0x1.81f4c0c867d7ap-5}, {-0x1.28f5c28f5c28cp-4, 0x1.ec8b439581062p-1, 0x1.c79326b17d4d2p-5},
    {-0x1.9643e49bedaa9p-5, 0x1.ec8b439581062p-1, 0x1.fadeea805437ep-5}, {-0x1.9c8852192674fp-6, 0x1.ec8b439581062p-1, 0x1.0d2485d7eb4e5p-4},
};

void TestK1SynthPins() {
  Group("k1_synth_pins");
  const num::FpEnvGuard fp;
  const std::vector<uint8_t> chunk_in(std::begin(kK1SynthIn), std::end(kK1SynthIn));
  const std::vector<uint8_t> want_out(std::begin(kK1SynthOut), std::end(kK1SynthOut));
  CKF(Sha1(chunk_in) == "71c764834ad7318253895f57d6ed0559ffc9a8df", "k1_synth input sha1 %s", Sha1(chunk_in).c_str());
  CKF(Sha1(want_out) == "7ed1bf04f6d425f82d8f679e2fd5d692231817cf", "k1_synth expected sha1 %s", Sha1(want_out).c_str());
  core::PyDict<int64_t, core::Vec3> bones;
  bones.Set(2, {0x0.0p+0, 0x1.ccccccccccccdp-1, 0x0.0p+0});
  bones.Set(6, {0x1.851eb851eb852p-4, 0x1.ae147ae147ae1p-1, -0x1.47ae147ae147bp-8});
  bones.Set(12, {-0x1.851eb851eb852p-4, 0x1.ae147ae147ae1p-1, -0x1.47ae147ae147bp-8});
  const core::Vec3 bind_own{0x0.0p+0, 0x1.ccccccccccccdp-1, 0x0.0p+0};
  std::map<int64_t, std::vector<core::Vec3>> legs;
  for (const auto& r : kK1Legs6) legs[6].push_back({r[0], r[1], r[2]});
  for (const auto& r : kK1Legs12) legs[12].push_back({r[0], r[1], r[2]});
  std::vector<core::Vec3> hips;
  hips.reserve(std::size(kK1Hips));
  for (const auto& r : kK1Hips) hips.push_back({r[0], r[1], r[2]});
  const std::vector<uint8_t> got = skirt::FitChunk(chunk_in, bones, bind_own, legs, hips);
  CKF(got.size() == want_out.size(), "k1_synth output size %zu (want %zu)", got.size(), want_out.size());
  CKF(got == want_out, "k1_synth output sha1 %s (want 7ed1bf04f6d425f82d8f679e2fd5d692231817cf)", Sha1(got).c_str());
  if (got != want_out && got.size() == want_out.size()) {
    int diffs = 0;
    for (size_t off = 0; off + 4 <= got.size(); off += 4) {
      const uint32_t g = synth::gensy::U32At(got, off), w = synth::gensy::U32At(want_out, off);
      if (g != w && diffs++ < 12) std::printf("  k1_synth +0x%03zx: got %08x want %08x\n", off, g, w);
    }
  }
  std::printf("k1_synth_pins: %zu B, sha1 %s\n", got.size(), Sha1(got).c_str());
}

void TestK1SoftHemFlag() {
  Group("k1_soft_hem_flag");
  namespace gc = doa4::suitconv::gencloth;
  namespace gensy = synth::gensy;
  const num::FpEnvGuard fp;
  const std::vector<uint8_t> donor = gensy::Donor(), bend = gensy::Bend();
  gensy::Skirt sk_def, sk_false, sk_true;
  gensy::MakeSkirt(sk_def);
  gensy::MakeSkirt(sk_false);
  gensy::MakeSkirt(sk_true);
  gc::Spec spec_def{"vks_on_o", 1, 1, sk_def.part, {1}};
  gc::Spec spec_false{"vks_on_o", 1, 1, sk_false.part, {1}};
  gc::Spec spec_true{"vks_on_o", 1, 1, sk_true.part, {1}};

  const std::vector<uint8_t> c_def = gc::Build(spec_def, sk_def.geos, sk_def.bind4, donor, bend);
  const std::vector<uint8_t> c_false = gc::Build(spec_false, sk_false.geos, sk_false.bind4, donor, bend, false);
  const std::vector<uint8_t> c_true = gc::Build(spec_true, sk_true.geos, sk_true.bind4, donor, bend, true);

  // Default and soft_hem=false keep m1 behavior identically.
  CKF(c_def == c_false, "default soft_hem matches explicit false");
  CKF(c_false.size() == gensy::kPins[0].length && Sha1(c_false) == gensy::kPins[0].sha1,
      "soft_hem=false keeps vks_on_o m1 bytes (%zu B, %s)", c_false.size(), Sha1(c_false).c_str());
  CKF(c_true != c_false, "soft_hem=true produces different bytes from soft_hem=false");

  // soft_hem=true passes Walk, drops rings, zeroes table-A sub_o/sub_n while keeping sub_at/pool, sets +0x5C=0.05f and doubles +0x34.
  bool walk_ok = true;
  try {
    gc::Walk(c_true, 0);
  } catch (const std::exception& e) {
    walk_ok = false;
    std::printf("  soft_hem=true Walk threw: %s\n", e.what());
  }
  CK(walk_ok);

  const size_t c = 0x50;
  const size_t th_f = c + gensy::U32At(c_false, c + 0x34);
  const size_t th_t = c + gensy::U32At(c_true, c + 0x34);
  const uint32_t ta_t = gensy::U32At(c_true, th_t + 0x18), na_t = gensy::U32At(c_true, th_t + 0x1C);
  const uint32_t nb_f = gensy::U32At(c_false, th_f + 0x24), nb_t = gensy::U32At(c_true, th_t + 0x24);
  const uint32_t pool_at_t = gensy::U32At(c_true, th_t + 0x28), pool_n_t = gensy::U32At(c_true, th_t + 0x2C);
  CKF(nb_f == 2u && nb_t == 0u, "rings: false=%u (want 2), true=%u (want 0)", nb_f, nb_t);
  CKF(na_t == 8u, "strands preserved: %u (want 8)", na_t);
  int sub_zero_ok = 0;
  for (uint32_t i = 0; i < na_t; ++i) {
    const uint32_t sub_o = gensy::U32At(c_true, th_t + ta_t + 24 * i + 16);
    const uint32_t sub_n = gensy::U32At(c_true, th_t + ta_t + 24 * i + 20);
    if (sub_o == 0u && sub_n == 0u) ++sub_zero_ok;
  }
  CKF(sub_zero_ok == 8, "table-A sub_o/sub_n zeroed on %d/8 strands", sub_zero_ok);
  // sub_at pointer table and 0x40-byte pool block remain present in THREAD_DATA.
  CKF(pool_n_t == 1u && th_t + pool_at_t + 0x40 <= c_true.size(), "pool block kept at +0x%x (count %u)", pool_at_t, pool_n_t);
  if (th_t + pool_at_t + 0x40 <= c_true.size()) {
    CKF(gensy::U32At(c_true, th_t + pool_at_t) == 1u && gensy::U32At(c_true, th_t + pool_at_t + 4) == 0x40u &&
            gensy::U32At(c_true, th_t + pool_at_t + 0x2C) == 2u,
        "pool block header intact");
    // Verify the 8 preserved sub_at pointer slots immediately preceding the aligned pool block point to pool_at_t.
    if (na_t > 0u) {
      const size_t entries_end_t = gensy::U32At(c_true, th_t + ta_t + 24 * (na_t - 1) + 8) +
                                   12u * gensy::U32At(c_true, th_t + ta_t + 24 * (na_t - 1) + 12);
      const size_t sub_table = (entries_end_t + 3u) & ~size_t(3u);
      int ptr_ok = 0;
      for (uint32_t i = 0; i < na_t; ++i)
        if (gensy::U32At(c_true, th_t + sub_table + 4 * i) == pool_at_t) ++ptr_ok;
      CKF(ptr_ok == 8, "preserved sub_at pointer table points to pool_at on %d/8 strands", ptr_ok);
    }
  }
  const size_t prop_f = c + gensy::U32At(c_false, c + 0x20);
  const size_t prop_t = c + gensy::U32At(c_true, c + 0x20);
  const float fall_f = std::bit_cast<float>(gensy::U32At(c_false, prop_f + 0x34));
  const float bend_f = std::bit_cast<float>(gensy::U32At(c_false, prop_f + 0x5C));
  const float fall_t = std::bit_cast<float>(gensy::U32At(c_true, prop_t + 0x34));
  const float bend_t = std::bit_cast<float>(gensy::U32At(c_true, prop_t + 0x5C));
  CKF(fall_f == 1.5f && bend_f == 0.75f, "soft_hem=false PROPERTY: fall=%g bend=%g (want 1.5, 0.75)", double(fall_f), double(bend_f));
  CKF(fall_t == 3.0f && bend_t == 0.05f, "soft_hem=true PROPERTY: fall=%g bend=%g (want 3.0, 0.05)", double(fall_t), double(bend_t));
  std::printf("k1_soft_hem_flag: false (%zu B, rings %u, fall %g, bend %g) vs true (%zu B, rings %u, fall %g, bend %g)\n",
              c_false.size(), nb_f, double(fall_f), double(bend_f), c_true.size(), nb_t, double(fall_t), double(bend_t));
}

// ---------------------------------------------------------------------------------------------------------------------
// X041 Task 5: B2/B3 bust cover (bust_cover.py port): ClosestOnTri, FollowTop (open-edge blend, clearance, border guard,
// closed seam near other_pts) and Unflip (synth_mesh pins from oracle_041/census/pins.json, Interpreter E).

void PackTrisIntoPart(core::Part& part, const std::vector<std::array<uint16_t, 3>>& tris) {
  std::vector<uint16_t> idx;
  idx.reserve(tris.size() * 4);
  for (const auto& t : tris) {
    idx.push_back(t[0]);
    idx.push_back(t[1]);
    idx.push_back(t[2]);
    idx.push_back(0xFFFFu);
  }
  part.icount = static_cast<uint32_t>(idx.size());
  part.ib.clear();
  part.ib.reserve(idx.size() * 2);
  for (uint16_t v : idx) {
    part.ib.push_back(static_cast<uint8_t>(v >> 8));
    part.ib.push_back(static_cast<uint8_t>(v & 0xFFu));
  }
  core::Bytes mesh(0x18, 0);
  // st = 0 at +0x10, cnt = icount at +0x14 (big-endian u32)
  mesh[0x14] = static_cast<uint8_t>(part.icount >> 24);
  mesh[0x15] = static_cast<uint8_t>(part.icount >> 16);
  mesh[0x16] = static_cast<uint8_t>(part.icount >> 8);
  mesh[0x17] = static_cast<uint8_t>(part.icount);
  part.meshes = {std::move(mesh)};
}

void TestB2ClosestOnTri() {
  Group("b2_closest_on_tri");
  const num::FpEnvGuard fp;
  struct Row {
    const char* region;
    core::Vec3 p, a, b, c, q, bc;
    double dist;
  };
  static constexpr core::Vec3 kA{0x1.18d757a9dae66p-3, -0x1.ffa03ecf48a81p-3, 0x1.095b29c82a9a9p-1};
  static constexpr core::Vec3 kB{0x1.ac4feb7069033p-2, -0x1.8cffcaf6bfd7ap-3, 0x1.913b3150d24cep-2};
  static constexpr core::Vec3 kC{0x1.c14cc5a49123cp-3, 0x1.e472e7e1cda64p-4, 0x1.ee5262eb8b129p-2};
  static constexpr Row kRows[] = {
      {"vertex_A", {0x1.0dd3f8b723966p-5, -0x1.b273b7c36ac6ap-2, 0x1.48554bcda99a6p-1}, kA, kB, kC, kA,
       {1.0, 0.0, 0.0}, 0x1.e6746bd9577f4p-3},
      {"vertex_B", {0x1.13c1d517f223cp-1, -0x1.0ad58f8619967p-2, 0x1.21471b1ab7e85p-2}, kA, kB, kC, kB,
       {0.0, 1.0, 0.0}, 0x1.67e65852f7a36p-3},
      {"vertex_C", {0x1.b77473b7fa67fp-3, 0x1.4f8b5558e1280p-2, 0x1.2b419398b7cc0p-1}, kA, kB, kC, kC,
       {0.0, 0.0, 1.0}, 0x1.dce92fb62c88ep-3},
      {"edge_AB", {0x1.5e01c61b221d8p-2, -0x1.214e93936d5b5p-2, 0x1.e110667197ec6p-2}, kA, kB, kC,
       {0x1.41cad3e78588cp-2, -0x1.b7693d81bf438p-3, 0x1.c123a1d3d7374p-2},
       {0x1.7ae147ae147aep-2, 0x1.428f5c28f5c29p-1, 0.0}, 0x1.466d08112d770p-4},
      {"edge_AC", {0x1.552901fc9b3dap-4, -0x1.3f5d67d4af1bdp-4, 0x1.e8e48b3f6d845p-2}, kA, kB, kC,
       {0x1.5f9805dad5854p-3, -0x1.860481119ca0ep-4, 0x1.01b6d0d8c2b72p-1},
       {0x1.28f5c28f5c28fp-1, 0.0, 0x1.ae147ae147ae2p-2}, 0x1.7fd344c0dbd07p-4},
      {"edge_BC", {0x1.8fd164b9ad986p-2, 0x1.22c8aef1af88ap-5, 0x1.c0bce8dce3599p-2}, kA, kB, kC,
       {0x1.3a42e69cfaaf4p-2, -0x1.38458fd1288c8p-6, 0x1.c55ca94110d01p-2},
       {0.0, 0x1.c28f5c28f5c28p-2, 0x1.1eb851eb851ecp-1}, 0x1.9923c97fd56fap-4},
      {"interior", {0x1.4baeaac2d30fep-2, -0x1.c07eea0bc3ceep-4, 0x1.1c56823725de9p-1}, kA, kB, kC,
       {0x1.1d68d781e8c9fp-2, -0x1.becb315869233p-4, 0x1.d1fae69899bb8p-2},
       {0x1.147ae147ae149p-2, 0x1.a3d70a3d70a3bp-2, 0x1.47ae147ae147bp-2}, 0x1.c28f5c28f5c27p-4},
  };
  for (const Row& r : kRows) {
    try {
      const auto [q, bc] = bustcover::ClosestOnTri(r.p, r.a, r.b, r.c);
      for (int c = 0; c < 3; ++c) {
        CKF(std::bit_cast<uint64_t>(q[c]) == std::bit_cast<uint64_t>(r.q[c]), "%s q[%d]: got %a, want %a", r.region, c,
            q[c], r.q[c]);
        CKF(std::bit_cast<uint64_t>(bc[c]) == std::bit_cast<uint64_t>(r.bc[c]), "%s bc[%d]: got %a, want %a", r.region,
            c, bc[c], r.bc[c]);
      }
      const double diff[3] = {r.p[0] - q[0], r.p[1] - q[1], r.p[2] - q[2]};
      const double d = std::sqrt(num::NpDotFused(diff, diff, 3));
      CKF(std::bit_cast<uint64_t>(d) == std::bit_cast<uint64_t>(r.dist), "%s dist: got %a, want %a", r.region, d, r.dist);
    } catch (const std::exception& e) {
      CKF(false, "%s threw: %s", r.region, e.what());
    }
  }
  std::printf("b2_closest_on_tri: 7 Voronoi regions checked bit-exact\n");
}

void TestB2OpenEdgeBlend() {
  Group("b2_open_edge_blend");
  const num::FpEnvGuard fp;
  core::Model suit;
  core::PartArena arena;

  // Top triangle in z=0 plane: A=(0,0,0), B=(0.04,0,0), C=(0,0.04,0). Uniform down/up offsets.
  core::Part* top = arena.New();
  top->model = &suit;
  top->verts = {{{0.0, 0.0, 0.0}, {}}, {{0.04, 0.0, 0.0}, {}}, {{0.0, 0.04, 0.0}, {}}};
  PackTrisIntoPart(*top, {{0, 1, 2}});
  const core::Vec3 top_dn{0.0, -0.02, 0.004}, top_up{0.0, 0.016, -0.002};
  top->bust = std::make_pair(std::vector<core::Vec3>(3, top_dn), std::vector<core::Vec3>(3, top_up));

  // Non-bouncing suit piece ("other") sitting along edge AB (y=0) so edge AB is closed (< 0.006),
  // while edge AC (x=0) has no other_pts within 0.006 and stays an open edge.
  core::Part* other = arena.New();
  other->model = &suit;
  other->verts = {{{0.02, 0.0, 0.0}, {}}, {{0.04, -0.02, 0.0}, {}}, {{0.0, -0.02, 0.0}, {}}};
  // Keep other's triangles empty so closest point for v1 lands on top's closed seam AB.

  // Skin part with 7 test vertices:
  // 0: interior under top (d=0.004) -> k=1.0, full top motion + 0.002 clearance push along -z (to z=-0.006)
  // 1: past closed seam AB (d=0.005 < 0.015, edge AB near other_pts) -> k=1.0, full top motion + 0.002 push along -y
  // 2: past open edge AC (d=0.005 < blend=0.01) -> a=0.5, k=step(0.5)=0.5, 50/50 blend, NO clearance push
  // 3: in p.border right under interior (d=0.004) -> untouched (skin motion + original pos)
  // 4: past open edge AC beyond blend (d=0.012 >= 0.01, < 0.015) -> k=0.0, untouched
  // 5: beyond reach (d=0.02 >= 0.015) -> untouched
  // 6: past open edge AC off-midpoint (d=0.0025 < blend=0.01) -> a=0.75, k=a^2*(3-2a)=0.84375 (!= linear 0.75), NO clearance push
  core::Part* skin = arena.New();
  skin->model = nullptr;
  const std::vector<core::Vec3> skin_pos = {
      {0.01, 0.01, -0.004},
      {0.02, -0.005, 0.0},
      {-0.005, 0.02, 0.0},
      {0.01, 0.01, -0.004},
      {-0.012, 0.02, 0.0},
      {0.01, 0.01, -0.02},
      {-0.0025, 0.02, 0.0},
  };
  for (const auto& p : skin_pos) skin->verts.push_back({p, {}});
  const core::Vec3 skin_dn{0.002, -0.006, 0.0}, skin_up{-0.002, 0.004, 0.002};
  skin->bust = std::make_pair(std::vector<core::Vec3>(skin_pos.size(), skin_dn),
                              std::vector<core::Vec3>(skin_pos.size(), skin_up));
  skin->border = std::set<int64_t>{3};

  std::vector<std::optional<core::Object>> objects(2);
  objects[0] = core::Object{{top, skin}, {}};
  objects[1] = core::Object{{other}, {}};

  bustcover::FollowTop(objects, 0, suit);

  auto vec_near = [](const core::Vec3& a, const core::Vec3& b, double tol = 1e-12) {
    return std::fabs(a[0] - b[0]) <= tol && std::fabs(a[1] - b[1]) <= tol && std::fabs(a[2] - b[2]) <= tol;
  };
  const auto& dn = skin->bust->first;
  const auto& up = skin->bust->second;

  // Vertex 0: interior k=1.0 + clearance push along -z
  CKF(vec_near(dn[0], top_dn) && vec_near(up[0], top_up), "v0 interior motion: dn=(%g,%g,%g)", dn[0][0], dn[0][1], dn[0][2]);
  CKF(vec_near(skin->verts[0].pos, {0.01, 0.01, -0.006}), "v0 clearance push: pos=(%g,%g,%g)", skin->verts[0].pos[0],
      skin->verts[0].pos[1], skin->verts[0].pos[2]);

  // Vertex 1: closed seam AB -> k=1.0 + clearance push along -y
  CKF(vec_near(dn[1], top_dn) && vec_near(up[1], top_up), "v1 closed seam motion: dn=(%g,%g,%g)", dn[1][0], dn[1][1], dn[1][2]);
  CKF(vec_near(skin->verts[1].pos, {0.02, -0.007, 0.0}), "v1 closed seam clearance: pos=(%g,%g,%g)", skin->verts[1].pos[0],
      skin->verts[1].pos[1], skin->verts[1].pos[2]);

  // Vertex 2: open edge AC, d=0.005 -> k = step(0.5) = 0.5, no clearance push
  const core::Vec3 mid_dn{0.5 * top_dn[0] + 0.5 * skin_dn[0], 0.5 * top_dn[1] + 0.5 * skin_dn[1],
                          0.5 * top_dn[2] + 0.5 * skin_dn[2]};
  const core::Vec3 mid_up{0.5 * top_up[0] + 0.5 * skin_up[0], 0.5 * top_up[1] + 0.5 * skin_up[1],
                          0.5 * top_up[2] + 0.5 * skin_up[2]};
  CKF(vec_near(dn[2], mid_dn) && vec_near(up[2], mid_up), "v2 open-edge blend k=0.5: dn=(%g,%g,%g) want (%g,%g,%g)", dn[2][0],
      dn[2][1], dn[2][2], mid_dn[0], mid_dn[1], mid_dn[2]);
  CKF(vec_near(skin->verts[2].pos, skin_pos[2]), "v2 no clearance push: pos=(%g,%g,%g)", skin->verts[2].pos[0],
      skin->verts[2].pos[1], skin->verts[2].pos[2]);

  // Vertex 3: border guard -> untouched
  CKF(vec_near(dn[3], skin_dn) && vec_near(up[3], skin_up) && vec_near(skin->verts[3].pos, skin_pos[3]),
      "v3 border untouched: dn=(%g,%g,%g) pos=(%g,%g,%g)", dn[3][0], dn[3][1], dn[3][2], skin->verts[3].pos[0],
      skin->verts[3].pos[1], skin->verts[3].pos[2]);

  // Vertex 4: open edge beyond blend (k=0.0) -> untouched
  CKF(vec_near(dn[4], skin_dn) && vec_near(up[4], skin_up) && vec_near(skin->verts[4].pos, skin_pos[4]),
      "v4 beyond blend untouched: dn=(%g,%g,%g)", dn[4][0], dn[4][1], dn[4][2]);

  // Vertex 5: beyond reach -> untouched
  CKF(vec_near(dn[5], skin_dn) && vec_near(up[5], skin_up) && vec_near(skin->verts[5].pos, skin_pos[5]),
      "v5 beyond reach untouched: dn=(%g,%g,%g)", dn[5][0], dn[5][1], dn[5][2]);

  // Vertex 6: open edge AC off-midpoint (d=0.0025 -> a=0.75, cubic smoothstep k=0.84375 != linear 0.75), no clearance push
  const double k6 = 0.84375;
  const core::Vec3 q_dn{k6 * top_dn[0] + (1.0 - k6) * skin_dn[0], k6 * top_dn[1] + (1.0 - k6) * skin_dn[1],
                        k6 * top_dn[2] + (1.0 - k6) * skin_dn[2]};
  const core::Vec3 q_up{k6 * top_up[0] + (1.0 - k6) * skin_up[0], k6 * top_up[1] + (1.0 - k6) * skin_up[1],
                        k6 * top_up[2] + (1.0 - k6) * skin_up[2]};
  CKF(vec_near(dn[6], q_dn) && vec_near(up[6], q_up), "v6 open-edge smoothstep k=0.84375: dn=(%g,%g,%g) want (%g,%g,%g)",
      dn[6][0], dn[6][1], dn[6][2], q_dn[0], q_dn[1], q_dn[2]);
  CKF(vec_near(skin->verts[6].pos, skin_pos[6]), "v6 no clearance push: pos=(%g,%g,%g)", skin->verts[6].pos[0],
      skin->verts[6].pos[1], skin->verts[6].pos[2]);

  std::printf("b2_open_edge_blend: interior/closed-seam/open-edge/smoothstep/border/beyond-blend/beyond-reach verified\n");
}

void TestB3UnflipPins() {
  Group("b3_unflip_pins");
  const num::FpEnvGuard fp;
  core::Model suit;
  core::PartArena arena;

  static constexpr core::Vec3 kP0[13] = {
      {-0x1.47ae147ae147bp-7, -0x1.47ae147ae147bp-7, 0.0},
      {0.0, -0x1.47ae147ae147bp-7, 0.0},
      {0x1.47ae147ae147bp-7, -0x1.47ae147ae147bp-7, 0.0},
      {0x1.47ae147ae147bp-6, -0x1.47ae147ae147bp-7, 0.0},
      {-0x1.47ae147ae147bp-7, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0x1.47ae147ae147bp-7, 0.0, 0.0},
      {0x1.47ae147ae147bp-6, 0.0, 0.0},
      {-0x1.47ae147ae147bp-7, 0x1.47ae147ae147bp-7, 0.0},
      {0.0, 0x1.47ae147ae147bp-7, 0.0},
      {0x1.47ae147ae147bp-7, 0x1.47ae147ae147bp-7, 0.0},
      {0x1.47ae147ae147bp-6, 0x1.47ae147ae147bp-7, 0.0},
      {0x1.a36e2eb1c432dp-14, -0x1.a36e2eb1c432dp-14, 0x1.a36e2eb1c432dp-15},
  };
  const std::vector<std::array<uint16_t, 3>> kTris = {
      {0, 1, 5},   {0, 5, 4},  {1, 2, 6},  {1, 6, 5},  {2, 3, 7},   {2, 7, 6},
      {4, 5, 9},   {4, 9, 8},  {12, 6, 10}, {12, 10, 9}, {6, 7, 11}, {6, 11, 10},
  };
  static constexpr core::Vec3 kDownIn[13] = {
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0x1.0624dd2f1a9fcp-8, -0x1.0624dd2f1a9fcp-6, 0x1.0624dd2f1a9fcp-10},
      {-0x1.89374bc6a7efap-9, -0x1.eb851eb851eb8p-7, -0x1.0624dd2f1a9fcp-10},
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0x1.0624dd2f1a9fcp-8, -0x1.0624dd2f1a9fcp-6, 0x1.0624dd2f1a9fcp-10},
  };
  static constexpr core::Vec3 kUpIn[13] = {
      {0.0, 0x1.0624dd2f1a9fcp-9, -0.0},
      {0x1.0624dd2f1a9fcp-11, 0x1.0624dd2f1a9fcp-9, -0x1.3a92a30553261p-12},
      {0x1.0624dd2f1a9fcp-10, 0x1.0624dd2f1a9fcp-9, -0.0},
      {0.0, 0x1.0624dd2f1a9fcp-9, -0x1.3a92a30553261p-12},
      {0x1.0624dd2f1a9fcp-11, 0x1.0624dd2f1a9fcp-9, -0.0},
      {0x1.0624dd2f1a9fcp-10, 0x1.0624dd2f1a9fcp-9, -0x1.3a92a30553261p-12},
      {0.0, 0x1.0624dd2f1a9fcp-9, -0.0},
      {0x1.0624dd2f1a9fcp-11, 0x1.0624dd2f1a9fcp-9, -0x1.3a92a30553261p-12},
      {0x1.0624dd2f1a9fcp-10, 0x1.0624dd2f1a9fcp-9, -0.0},
      {0.0, 0x1.0624dd2f1a9fcp-9, -0x1.3a92a30553261p-12},
      {0x1.0624dd2f1a9fcp-11, 0x1.0624dd2f1a9fcp-9, -0.0},
      {0x1.0624dd2f1a9fcp-10, 0x1.0624dd2f1a9fcp-9, -0x1.3a92a30553261p-12},
      {0.0, 0x1.0624dd2f1a9fcp-9, -0.0},
  };
  static constexpr core::Vec3 kDownWant[13] = {
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0x1.cac083126e979p-10, -0x1.2f1a9fbe76c8bp-7, 0x1.b4e81b4e81b4fp-12},
      {-0x1.62fc962fc9630p-10, -0x1.0f04c756b2dbdp-7, -0x1.e7e10d6cffc5cp-12},
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0.0, 0.0, 0.0},
      {0x1.cac083126e979p-10, -0x1.2f1a9fbe76c8bp-7, 0x1.b4e81b4e81b4fp-12},
  };

  core::Part* top = arena.New();
  top->model = &suit;
  for (const auto& p : kP0) top->verts.push_back({p, {}});
  PackTrisIntoPart(*top, kTris);
  top->border = std::set<int64_t>{0, 1, 2, 3, 4, 7, 8, 9, 10, 11};
  top->bust = std::make_pair(std::vector<core::Vec3>(std::begin(kDownIn), std::end(kDownIn)),
                             std::vector<core::Vec3>(std::begin(kUpIn), std::end(kUpIn)));

  // Dummy far-away skin part so FollowTop runs unflip on top without B2 modifying skin.
  core::Part* skin = arena.New();
  skin->model = nullptr;
  skin->verts.push_back({{100.0, 100.0, 100.0}, {}});
  skin->bust = std::make_pair(std::vector<core::Vec3>{{0.0, 0.0, 0.0}}, std::vector<core::Vec3>{{0.0, 0.0, 0.0}});

  std::vector<std::optional<core::Object>> objects(1);
  objects[0] = core::Object{{top, skin}, {}};

  bustcover::FollowTop(objects, 0, suit);

  const auto& dn_out = top->bust->first;
  const auto& up_out = top->bust->second;
  CK(dn_out.size() == 13 && up_out.size() == 13);
  int changed = 0;
  for (size_t i = 0; i < 13; ++i) {
    if (dn_out[i] != kDownIn[i]) ++changed;
    for (int c = 0; c < 3; ++c) {
      CKF(std::bit_cast<uint64_t>(dn_out[i][c]) == std::bit_cast<uint64_t>(kDownWant[i][c]),
          "b3 down[%zu][%d]: got %a, want %a", i, c, dn_out[i][c], kDownWant[i][c]);
      CKF(std::bit_cast<uint64_t>(up_out[i][c]) == std::bit_cast<uint64_t>(kUpIn[i][c]),
          "b3 up[%zu][%d]: got %a, want %a (up pose must be untouched)", i, c, up_out[i][c], kUpIn[i][c]);
    }
  }
  CKF(changed == 3, "b3 unflip changed %d vertices (want 3: welded 5 & 12, plus 6)", changed);
  CKF(dn_out[5] == dn_out[12], "welded pair 5 & 12 keep identical offset");
  std::printf("b3_unflip_pins: 13 down + 13 up offsets bit-exact (%d vertices smoothed, up pose untouched)\n", changed);
}

// ---------------------------------------------------------------------------------------------------------------------
// X041 Task 6: S2F Kokoro sarong (sarong_r5.py port): ReadFrame8 / InsideType8 / PushOutType8, BendNative / PropsNative,
// and RelaxFree pinned verbatim to oracle_041/census/pins.json (s2f_synth, Interpreter E).

std::vector<uint8_t> HexToBytes(const char* hex) {
  auto nibble = [](char c) -> uint8_t {
    if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(c - 'A' + 10);
    return 0;
  };
  const size_t n = std::strlen(hex);
  std::vector<uint8_t> out;
  out.reserve(n / 2);
  for (size_t i = 0; i + 1 < n; i += 2)
    out.push_back(static_cast<uint8_t>((nibble(hex[i]) << 4) | nibble(hex[i + 1])));
  return out;
}

void TestS2fFrame8PushOut() {
  Group("s2f_frame8_push_out");
  const num::FpEnvGuard fp;
  const std::vector<uint8_t> chunk = HexToBytes(
      "4d554c54495f434c4f54480000000000000000000000000000000001000000200000004000000000000000000000000000000000000000000000000000000000"
      "434c4f54485f444154410000000000000000000000000000000000000000000000000060000000e000000000000001500000000000000190000001c000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000040000000010000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000700000000000000000"
      "000000000000000000000000000000000000000000000000000000000000000000000000000000000000002000000001000000003d4ccccd0000000000000000"
      "00000000000000400000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "0000000800000002000000000000009000000000000000000000000000000000000000000000000000000000000000003cfdf3b6bd2c08313c9ba5e300000000"
      "3df5c28f3f7851ecbe3851ec00000000bdb851ec3e570a3d3f70a3d7000000003dc28f5c3de147ae3e0000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000");
  CKF(Sha1(chunk) == "9a79c0cec080a7abbe37f312e90a2af60d1978e1", "frame8 chunk sha1 %s", Sha1(chunk).c_str());
  constexpr int64_t kRecAt = 512;
  const sarong::Frame8 f = sarong::ReadFrame8(chunk, kRecAt);
  static constexpr core::Vec3 kWantX{0x1.f9dea10e51965p-1, -0x1.9baf5951dfdacp-4, 0x1.df7261eb4a5cep-4};
  static constexpr core::Vec3 kWantY{0x1.ee922ce0acd9ep-4, 0x1.f3b909b5b2763p-1, -0x1.72eda32ae3d70p-3};
  static constexpr core::Vec3 kWantZ{-0x1.89630d8065978p-4, 0x1.8b6eb109894edp-3, 0x1.f3f3fb61a64f2p-1};
  static constexpr double kWantRx = 0x1.851eb80000000p-4;
  static constexpr double kWantHl = 0x1.c28f5c0000000p-4;
  static constexpr double kWantRz = 0x1.0000000000000p-3;
  for (int c = 0; c < 3; ++c) {
    CKF(std::bit_cast<uint64_t>(f.x[c]) == std::bit_cast<uint64_t>(kWantX[c]), "frame8 X[%d]: got %a, want %a", c, f.x[c],
        kWantX[c]);
    CKF(std::bit_cast<uint64_t>(f.y[c]) == std::bit_cast<uint64_t>(kWantY[c]), "frame8 Y[%d]: got %a, want %a", c, f.y[c],
        kWantY[c]);
    CKF(std::bit_cast<uint64_t>(f.z[c]) == std::bit_cast<uint64_t>(kWantZ[c]), "frame8 Z[%d]: got %a, want %a", c, f.z[c],
        kWantZ[c]);
  }
  CKF(std::bit_cast<uint64_t>(f.rx) == std::bit_cast<uint64_t>(kWantRx), "frame8 rx: got %a, want %a", f.rx, kWantRx);
  CKF(std::bit_cast<uint64_t>(f.hl) == std::bit_cast<uint64_t>(kWantHl), "frame8 hl: got %a, want %a", f.hl, kWantHl);
  CKF(std::bit_cast<uint64_t>(f.rz) == std::bit_cast<uint64_t>(kWantRz), "frame8 rz: got %a, want %a", f.rz, kWantRz);

  static constexpr core::Vec3 kCenter{0x1.604188f1a9fbep-5, 0x1.af9db231eb852p-1, 0x1.0624d7ef9db20p-9};
  static constexpr core::Vec3 kPQuery[6] = {
      {0x1.1fa3c686ffc66p-4, 0x1.b99fc82c30dc7p-1, -0x1.48eb630d2cc9cp-5},
      {-0x1.658e15e1f9258p-6, 0x1.902487831438cp-1, 0x1.1b8baf807f69ap-4},
      {0x1.14f53ae542e4dp-4, 0x1.f10dcefcfb6c6p-1, -0x1.5bab4bba1174cp-7},
      {0x1.37a8925fd6c97p-3, 0x1.b5ed4c9b32235p-1, 0x1.f8589488a2186p-6},
      {0x1.6139059f82d56p-5, 0x1.af97513098ce7p-1, 0x1.dc293e489b7a1p-10},
      {0x1.83e8a9349b2d8p-7, 0x1.ed164d357c4ddp-1, 0x1.b0882cf2fc20dp-6},
  };
  static constexpr bool kWantIns[6] = {true, true, false, false, true, true};
  const std::vector<bool> ins = sarong::InsideType8(chunk, kRecAt, kCenter, kPQuery);
  CK(ins.size() == 6);
  for (size_t i = 0; i < ins.size() && i < 6; ++i)
    CKF(ins[i] == kWantIns[i], "inside8[%zu]: got %d, want %d", i, int(ins[i]), int(kWantIns[i]));

  static constexpr double kMargin = 0x1.0624dd2f1a9fcp-8;  // 0.004
  static constexpr core::Vec3 kWantMulti[6] = {
      {0x1.c590298749a8cp-4, 0x1.b1275eb1e005ap-1, -0x1.a302c13799d34p-4},
      {-0x1.83522b3042719p-5, 0x1.93feed45b312bp-1, 0x1.7c24ab7a06ed1p-4},
      {0x1.14f53ae542e4dp-4, 0x1.f10dcefcfb6c6p-1, -0x1.5bab4bba1174cp-7},
      {0x1.37a8925fd6c97p-3, 0x1.b5ed4c9b32235p-1, 0x1.f8589488a2186p-6},
      {0x1.b6b9d270f9f57p-4, 0x1.a2298024402fdp-1, -0x1.8cc13e1ea2f64p-4},
      {-0x1.7d8b0d64a152cp-6, 0x1.f29012614894cp-1, 0x1.f08eb422b00aap-5},
  };
  const std::vector<core::Vec3> po_multi = sarong::PushOutType8(chunk, kRecAt, kCenter, kPQuery, kMargin);
  CK(po_multi.size() == 6);
  for (size_t i = 0; i < po_multi.size() && i < 6; ++i)
    for (int c = 0; c < 3; ++c)
      CKF(std::bit_cast<uint64_t>(po_multi[i][c]) == std::bit_cast<uint64_t>(kWantMulti[i][c]),
          "push_out8 multi[%zu][%d]: got %a, want %a", i, c, po_multi[i][c], kWantMulti[i][c]);

  const std::vector<core::Vec3> po_one = sarong::PushOutType8(chunk, kRecAt, kCenter, std::span<const core::Vec3>(kPQuery, 1), kMargin);
  CK(po_one.size() == 1);
  if (po_one.size() == 1)
    for (int c = 0; c < 3; ++c)
      CKF(std::bit_cast<uint64_t>(po_one[0][c]) == std::bit_cast<uint64_t>(kWantMulti[0][c]),
          "push_out8 single[%d]: got %a, want %a", c, po_one[0][c], kWantMulti[0][c]);

  std::printf("s2f_frame8_push_out: frame8 + inside(6) + push_out multi(6)/single(1) bit-exact\n");
}

void TestS2fBendProps() {
  Group("s2f_bend_props");
  const num::FpEnvGuard fp;
  // 1. bend_native pin
  const std::vector<uint8_t> bend_in = HexToBytes(
      "4d554c54495f434c4f54480000000000000000000000000000000001000000200000004000000000000000000000000000000000000000000000000000000000"
      "434c4f54485f444154410000000000000000000000000000000000000000000000000060000000e000000000000001500000000000000190000002c000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000040000000010000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000700000000000000000"
      "000000000000000000000000000000000000000000000000000000000000000000000000000000000000002000000001000000003d4ccccd0000000000000000"
      "00000000000000400000000000000000000000000000000000000000000000000000000000000000000000300000000200000000000000000000000000000000"
      "00000000000000000000000000000000000000600000000200000000000000000000000000000000000000680000000200000070000000b0000000b0000000f0"
      "000000000000000000000000000000003f490fdb000000013f060a924016cbe4000000000000000000000000000000003f000000000000000000000000000000"
      "000000000000000000000000000000003f060a92000000013edf66f34016cbe4000000000000000000000000000000003f000000000000000000000000000000"
      "000000000000000000000000000000003e860a92000000023e860a923fc90fdb000000000000000000000000000000003f19999a000000000000000000000000"
      "0000000800000002000000000000009000000000000000000000000000000000000000000000000000000000000000003cfdf3b6bd2c08313c9ba5e300000000"
      "3df5c28f3f7851ecbe3851ec00000000bdb851ec3e570a3d3f70a3d7000000003dc28f5c3de147ae3e0000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000");
  const std::vector<uint8_t> bend_want = HexToBytes(
      "4d554c54495f434c4f54480000000000000000000000000000000001000000200000004000000000000000000000000000000000000000000000000000000000"
      "434c4f54485f444154410000000000000000000000000000000000000000000000000060000000e000000000000001500000000000000190000002c000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000040000000010000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000700000000000000000"
      "000000000000000000000000000000000000000000000000000000000000000000000000000000000000002000000001000000003d4ccccd0000000000000000"
      "00000000000000400000000000000000000000000000000000000000000000000000000000000000000000300000000200000000000000000000000000000000"
      "00000000000000000000000000000000000000600000000200000000000000000000000000000000000000680000000200000070000000b0000000b0000000f0"
      "000000000000000000000000000000003e860a92000000023e860a923fc90fdb000000000000000000000000000000003f400000000000000000000000000000"
      "000000000000000000000000000000003e860a92000000023e860a923fc90fdb000000000000000000000000000000003f400000000000000000000000000000"
      "000000000000000000000000000000003e860a92000000023e860a923fc90fdb000000000000000000000000000000003f400000000000000000000000000000"
      "0000000800000002000000000000009000000000000000000000000000000000000000000000000000000000000000003cfdf3b6bd2c08313c9ba5e300000000"
      "3df5c28f3f7851ecbe3851ec00000000bdb851ec3e570a3d3f70a3d7000000003dc28f5c3de147ae3e0000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000");
  CKF(Sha1(bend_in) == "858db5495b27ac18ffd9bb3338910b1488103d0a", "bend_in sha1 %s", Sha1(bend_in).c_str());
  CKF(Sha1(bend_want) == "4842ff44c7b1e8c0e5f258ba6a4631888a7f9d09", "bend_want sha1 %s", Sha1(bend_want).c_str());
  std::vector<uint8_t> bend_got = bend_in;
  sarong::BendNative(bend_got, 0x40);
  CKF(bend_got == bend_want, "BendNative sha1 %s (want 4842ff44c7b1e8c0e5f258ba6a4631888a7f9d09)", Sha1(bend_got).c_str());

  // 2. props_native pin
  const std::vector<uint8_t> props_in = HexToBytes(
      "4d554c54495f434c4f54480000000000000000000000000000000001000000200000004000000000000000000000000000000000000000000000000000000000"
      "434c4f54485f444154410000000000000000000000000000000000000000000000000060000000e000000000000001500000000000000190000001c000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "0000000000000000000000000000000000000000bc8f5c293f800000000000253e99999a00000000000000000000000000000000000000000000000000000000"
      "3f26666600000000000000000000000000000000bc23d70a3ba3d70a000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000040000000010000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000700000000000000000"
      "000000000000000000000000000000000000000000000000000000000000000000000000000000000000002000000001000000003d4ccccd0000000000000000"
      "00000000000000400000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "0000000800000002000000000000009000000000000000000000000000000000000000000000000000000000000000003cfdf3b6bd2c08313c9ba5e300000000"
      "3df5c28f3f7851ecbe3851ec00000000bdb851ec3e570a3d3f70a3d7000000003dc28f5c3de147ae3e0000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000");
  const std::vector<uint8_t> props_want = HexToBytes(
      "4d554c54495f434c4f54480000000000000000000000000000000001000000200000004000000000000000000000000000000000000000000000000000000000"
      "434c4f54485f444154410000000000000000000000000000000000000000000000000060000000e000000000000001500000000000000190000001c000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "0000000000000000000000000000000000000000bccccccd3f000000000000053e4ccccd00000000000000000000000000000000000000000000000000000000"
      "3f400000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000040000000010000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000700000000000000000"
      "000000000000000000000000000000000000000000000000000000000000000000000000000000000000002000000001000000003d4ccccd0000000000000000"
      "00000000000000400000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "0000000800000002000000000000009000000000000000000000000000000000000000000000000000000000000000003cfdf3b6bd2c08313c9ba5e300000000"
      "3df5c28f3f7851ecbe3851ec00000000bdb851ec3e570a3d3f70a3d7000000003dc28f5c3de147ae3e0000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000");
  CKF(Sha1(props_in) == "d5c288624fc73af8841974babfdb4361d4441846", "props_in sha1 %s", Sha1(props_in).c_str());
  CKF(Sha1(props_want) == "20ae57647e43d12cac2174df8f68a38979b52def", "props_want sha1 %s", Sha1(props_want).c_str());
  std::vector<uint8_t> props_got = props_in;
  sarong::PropsNative(props_got, 0x40);
  CKF(props_got == props_want, "PropsNative sha1 %s (want 20ae57647e43d12cac2174df8f68a38979b52def)", Sha1(props_got).c_str());

  std::printf("s2f_bend_props: bend (%zu B, %s) + props (%zu B, %s)\n", bend_got.size(), Sha1(bend_got).c_str(),
              props_got.size(), Sha1(props_got).c_str());
}

void TestS2fRelaxFree() {
  Group("s2f_relax_free");
  const num::FpEnvGuard fp;
  const std::vector<uint8_t> rel_in = HexToBytes(
      "4d554c54495f434c4f54480000000000000000000000000000000001000000200000004000000000000000000000000000000000000000000000000000000000"
      "434c4f54485f444154410000000000000000000000000000000000000000000000000060000000e0000000000000026000000000000002a0000002d000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "0000004000000004000000000000000000000000000000000000000000000000000000003d4ccccd000000000000000000000001000001000000000000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000300000110000000000000000000000000000000000000000000000000"
      "3cf5c28fbd23d70a3c23d70a0000000000000002000001400000000000000000000000000000000000000000000000003cf5c28fbd23d70a3d4ccccd00000000"
      "0000000200000160000000000000000000000000000000000000000000000000000000703c23d70a0000000000000000000000403c23d70a0000000000000000"
      "000000a03d23d70a0000000000000000000000d03db851ec0000000000000000000000703d50db170000000000000000000000d03d23d6d50000000000000000"
      "000000a03d0f5c290000000000000000000000700000000000000000000000000000000000000000000000000000000000000000000000000000002000000001"
      "000000003d4ccccd0000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000000000080000000200000000000000900000000000000000000000000000000000000000000000000000000000000000"
      "3cfdf3b6bd2c08313c9ba5e3000000003df5c28f3f7851ecbe3851ec00000000bdb851ec3e570a3d3f70a3d7000000003dc28f5c3de147ae3e00000000000000"
      "0000000000000000000000000000000000000000000000000000000000000000");
  const std::vector<uint8_t> rel_want = HexToBytes(
      "4d554c54495f434c4f54480000000000000000000000000000000001000000200000004000000000000000000000000000000000000000000000000000000000"
      "434c4f54485f444154410000000000000000000000000000000000000000000000000060000000e0000000000000026000000000000002a0000002d000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "0000004000000004000000000000000000000000000000000000000000000000000000003d4ccccd000000000000000000000001000001000000000000000000"
      "00000000000000000000000000000000000000000000000000000000000000000000000300000110000000000000000000000000000000000000000000000000"
      "3cf5c28fbd23d70a3c23d70a0000000000000002000001400000000000000000000000000000000000000000000000003cf5c28fbd23d70a3d4ccccd00000000"
      "0000000200000160000000000000000000000000000000000000000000000000000000703c23d70a0000000000000000000000403c23d70a0000000000000000"
      "000000a03d50db180000000000000000000000d03db851ec0000000000000000000000703d50db170000000000000000000000d03d23d6d50000000000000000"
      "000000a03d23d70a0000000000000000000000700000000000000000000000000000000000000000000000000000000000000000000000000000002000000001"
      "000000003d4ccccd0000000000000000000000000000004000000000000000000000000000000000000000000000000000000000000000000000000000000000"
      "00000000000000000000000000000000000000080000000200000000000000900000000000000000000000000000000000000000000000000000000000000000"
      "3cfdf3b6bd2c08313c9ba5e3000000003df5c28f3f7851ecbe3851ec00000000bdb851ec3e570a3d3f70a3d7000000003dc28f5c3de147ae3e00000000000000"
      "0000000000000000000000000000000000000000000000000000000000000000");
  CKF(Sha1(rel_in) == "c2685f426763319c26b3fdf661e3fa6d63e2272a", "rel_in sha1 %s", Sha1(rel_in).c_str());
  CKF(Sha1(rel_want) == "3a22fcb30cbba178c2c614e05b3015b5a7a6c9d4", "rel_want sha1 %s", Sha1(rel_want).c_str());
  const std::vector<uint8_t> rel_got = sarong::RelaxFree(rel_in);
  CKF(rel_got == rel_want, "RelaxFree sha1 %s (want 3a22fcb30cbba178c2c614e05b3015b5a7a6c9d4)", Sha1(rel_got).c_str());
  std::printf("s2f_relax_free: %zu B, sha1 %s\n", rel_got.size(), Sha1(rel_got).c_str());
}

// ---------------------------------------------------------------------------------------------------------------------
// X042 Task 2: Helena-style smooth sarong (k2_helena_v2) for Kokoro COS. 11 (vco_sk_c c0).

std::vector<uint8_t> MakeSyntheticMcChain(const std::vector<int32_t>& rec_types, bool truncate_tail, bool oob_next) {
  // Build a minimal synthetic .cat containing a MULTI_CLOTH\0 chunk at offset 0x20 with a CLOTH_DATA record at +0x40
  // and a collider chain starting at C + 0x60 (= mc + 0xA0), each record 0x80 bytes.
  auto put_u32 = [](std::vector<uint8_t>& b, size_t o, uint32_t v) {
    b[o] = static_cast<uint8_t>(v >> 24);
    b[o + 1] = static_cast<uint8_t>(v >> 16);
    b[o + 2] = static_cast<uint8_t>(v >> 8);
    b[o + 3] = static_cast<uint8_t>(v);
  };
  const size_t mc = 0x20;
  const size_t cloth_rel = 0x40;
  const size_t chain_rel_to_c = 0x60;
  const size_t chain_rel_to_mc = cloth_rel + chain_rel_to_c;
  const size_t rec_stride = 0x80;
  const size_t total = mc + chain_rel_to_mc + std::max<size_t>(1, rec_types.size()) * rec_stride;
  std::vector<uint8_t> cat(total, 0);
  put_u32(cat, 0x14, static_cast<uint32_t>(mc));
  static constexpr char kMagic[12] = "MULTI_CLOTH";
  std::memcpy(cat.data() + mc, kMagic, 12);
  put_u32(cat, mc + 0x18, 1u);
  put_u32(cat, mc + 0x1C, 0x20u);
  put_u32(cat, mc + 0x20, static_cast<uint32_t>(cloth_rel));
  static constexpr char kCloth[10] = {'C', 'L', 'O', 'T', 'H', '_', 'D', 'A', 'T', 'A'};
  std::memcpy(cat.data() + mc + cloth_rel, kCloth, 10);
  put_u32(cat, mc + cloth_rel + 0x38, static_cast<uint32_t>(chain_rel_to_c));
  for (size_t i = 0; i < rec_types.size(); ++i) {
    const size_t p = mc + chain_rel_to_mc + i * rec_stride;
    put_u32(cat, p, static_cast<uint32_t>(rec_types[i]));
    put_u32(cat, p + 4, 2u);
    const uint32_t nxt = (i + 1 < rec_types.size()) ? static_cast<uint32_t>((i + 1) * rec_stride) : 0u;
    put_u32(cat, p + 8, oob_next && i == 0 ? 0x00100000u : nxt);
    put_u32(cat, p + 0x14, (i == 0 || i == 4 || i == 11) ? 1u : 0u);
  }
  if (truncate_tail && cat.size() > mc + chain_rel_to_mc + 0x10) {
    cat.resize(mc + chain_rel_to_mc + 0x10);
  }
  return cat;
}

void TestSarongHelenaGuards() {
  Group("sarong_helena_guards");
  const num::FpEnvGuard fp;

  auto expect_throws = [&](const char* label, std::vector<uint8_t> tpr, std::vector<uint8_t> cat) {
    const std::vector<uint8_t> tpr_orig = tpr, cat_orig = cat;
    bool threw = false;
    std::string msg;
    try {
      sarong::ApplyHelenaStyle(&tpr, &cat);
    } catch (const ConvertError& e) {
      threw = true;
      msg = e.what();
    }
    CKF(threw, "%s: expected ConvertError", label);
    CKF(tpr == tpr_orig && cat == cat_orig, "%s: buffers unchanged on error (%s)", label, msg.c_str());
  };

  // 1. Null pointers throw ConvertError
  {
    std::vector<uint8_t> dummy(64, 0);
    bool t1 = false, t2 = false;
    try { sarong::ApplyHelenaStyle(nullptr, &dummy); } catch (const ConvertError&) { t1 = true; }
    try { sarong::ApplyHelenaStyle(&dummy, nullptr); } catch (const ConvertError&) { t2 = true; }
    CK(t1 && t2);
  }

  // 2. Missing MULTI_CLOTH\0
  expect_throws("missing MULTI_CLOTH", std::vector<uint8_t>(64, 0), std::vector<uint8_t>(128, 0));

  // 3. Truncated collider chain
  const std::vector<int32_t> kGood18 = {2, 8, 4, 4, 4, 9, 1, 2, 2, 2, 1, 4, 9, 1, 2, 2, 2, 1};
  expect_throws("truncated collider chain", std::vector<uint8_t>(64, 0), MakeSyntheticMcChain(kGood18, true, false));

  // 4. OOB next offset in collider chain
  expect_throws("oob collider next offset", std::vector<uint8_t>(64, 0), MakeSyntheticMcChain(kGood18, false, true));

  // 5. Wrong collider count (< 18 and > 18)
  expect_throws("collider count 3 != 18", std::vector<uint8_t>(64, 0), MakeSyntheticMcChain({2, 8, 4}, false, false));
  std::vector<int32_t> too_many = kGood18;
  too_many.push_back(1);
  expect_throws("collider count 19 != 18", std::vector<uint8_t>(64, 0), MakeSyntheticMcChain(too_many, false, false));

  // 6. Unexpected collider record type (rec 5 is type 1 instead of 9)
  std::vector<int32_t> bad_type = kGood18;
  bad_type[5] = 1;
  expect_throws("unexpected rec 5 type != 9", std::vector<uint8_t>(64, 0), MakeSyntheticMcChain(bad_type, false, false));

  std::printf("sarong_helena_guards: null, missing MULTI_CLOTH, truncated, OOB, count!=18, bad record type verified\n");
}

std::string GetEnvStr(const char* name) {
  char* buf = nullptr;
  size_t len = 0;
  if (_dupenv_s(&buf, &len, name) != 0 || !buf) return {};
  std::string out(buf);
  std::free(buf);
  return out;
}

void TestSarongHelenaRealKokoro() {
  const std::string disc = GetEnvStr("DOA4_SUITCONV_DISC");
  const std::string game = GetEnvStr("DOA4_SUITCONV_GAME_DIR");
  if (disc.empty() || game.empty()) {
    std::printf("sarong_helena_kokoro: SKIPPED (DOA4_SUITCONV_DISC / DOA4_SUITCONV_GAME_DIR unset)\n");
    return;
  }
  Group("sarong_helena_kokoro");
  std::string err;
  auto set = InputSet::Open(disc, game, CheckedDiscEntries(), CheckedGameEntries(), &err);
  CKF(set != nullptr, "InputSet::Open failed: %s", err.c_str());
  if (!set) return;

  const SuitRecipe* sr = nullptr;
  for (const SuitRecipe& s : Suits()) {
    if (std::strcmp(s.design, "vco_sk_c") == 0 && s.colour == 0) {
      sr = &s;
      break;
    }
  }
  CK(sr != nullptr);
  if (!sr) return;
  const GirlRecipe* girl = FindGirl(sr->girl);
  CK(girl != nullptr);
  if (!girl) return;
  const SuitInputs in = ReadSuitInputs(*set, *sr, *girl);

  auto rd_file = [](const std::filesystem::path& p) -> std::optional<std::vector<uint8_t>> {
    std::ifstream f(p, std::ios::binary);
    if (!f) return std::nullopt;
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  };

  // Convert at Level::kX042 -> exact oracle_042/vco_sk_c_0.{tpr,cat}
  ConvertFailure f42;
  const auto r42 = ConvertSuit(*sr, *girl, in, Level::kX042, nullptr, nullptr, &f42);
  CKF(r42.has_value(), "vco_sk_c c0 kX042 converted (%s: %s)", f42.stage.c_str(), f42.what.c_str());
  if (r42) {
    static constexpr size_t kWant42TprSize = 8781824u;
    static constexpr size_t kWant42CatSize = 1248800u;
    static constexpr const char* kWant42TprSha1 = "39a3ad948934e6099b622f32437c54f7f4d4e14b";
    static constexpr const char* kWant42CatSha1 = "c59f39493587d669cb6c63be067933f0aeb1fcd5";
    const std::string tpr_sha = Sha1(r42->tpr);
    const std::string cat_sha = Sha1(r42->cat);
    CKF(r42->tpr.size() == kWant42TprSize && tpr_sha == kWant42TprSha1,
        "kX042 vco_sk_c_0.tpr: got %zu B (%s), want %zu B (%s)", r42->tpr.size(), tpr_sha.c_str(), kWant42TprSize,
        kWant42TprSha1);
    CKF(r42->cat.size() == kWant42CatSize && cat_sha == kWant42CatSha1,
        "kX042 vco_sk_c_0.cat: got %zu B (%s), want %zu B (%s)", r42->cat.size(), cat_sha.c_str(), kWant42CatSize,
        kWant42CatSha1);
    CKF(r42->tpr.size() <= girl->budget_tpr && r42->cat.size() <= girl->budget_cat,
        "kX042 budgets: (%zu, %zu) <= (0x%llx, 0x%llx)", r42->tpr.size(), r42->cat.size(),
        static_cast<unsigned long long>(girl->budget_tpr), static_cast<unsigned long long>(girl->budget_cat));

    if (const std::string o42 = GetEnvStr("DOA4_SUITCONV_ORACLE042_DIR"); !o42.empty()) {
      const auto wt = rd_file(std::filesystem::path(o42) / "vco_sk_c_0.tpr");
      const auto wc = rd_file(std::filesystem::path(o42) / "vco_sk_c_0.cat");
      CKF(wt.has_value() && r42->tpr == *wt, "kX042 vco_sk_c_0.tpr byte-exact vs oracle_042 on disk");
      CKF(wc.has_value() && r42->cat == *wc, "kX042 vco_sk_c_0.cat byte-exact vs oracle_042 on disk");
    }
    std::printf("sarong_helena_kokoro kX042: .tpr %zu B (%s), .cat %zu B (%s)\n", r42->tpr.size(), tpr_sha.c_str(),
                r42->cat.size(), cat_sha.c_str());
  }

  // Verify Level::kX041 still matches oracle_041 (sarong_s2f intact)
  ConvertFailure f41;
  const auto r41 = ConvertSuit(*sr, *girl, in, Level::kX041, nullptr, nullptr, &f41);
  CKF(r41.has_value(), "vco_sk_c c0 kX041 converted (%s: %s)", f41.stage.c_str(), f41.what.c_str());
  if (r41) {
    static constexpr size_t kWant41TprSize = 8790016u;
    static constexpr size_t kWant41CatSize = 1248800u;
    static constexpr const char* kWant41TprSha1 = "a80cc72a3fec90165072c0a5272677caf2f1fb19";
    static constexpr const char* kWant41CatSha1 = "cc6b602eb32657a69af72e4f4095a7595d9ab00b";
    const std::string tpr_sha = Sha1(r41->tpr);
    const std::string cat_sha = Sha1(r41->cat);
    CKF(r41->tpr.size() == kWant41TprSize && tpr_sha == kWant41TprSha1,
        "kX041 vco_sk_c_0.tpr: got %zu B (%s), want %zu B (%s)", r41->tpr.size(), tpr_sha.c_str(), kWant41TprSize,
        kWant41TprSha1);
    CKF(r41->cat.size() == kWant41CatSize && cat_sha == kWant41CatSha1,
        "kX041 vco_sk_c_0.cat: got %zu B (%s), want %zu B (%s)", r41->cat.size(), cat_sha.c_str(), kWant41CatSize,
        kWant41CatSha1);
    if (const std::string o41 = GetEnvStr("DOA4_SUITCONV_ORACLE041_DIR"); !o41.empty()) {
      const auto wt = rd_file(std::filesystem::path(o41) / "vco_sk_c_0.tpr");
      const auto wc = rd_file(std::filesystem::path(o41) / "vco_sk_c_0.cat");
      CKF(wt.has_value() && r41->tpr == *wt, "kX041 vco_sk_c_0.tpr byte-exact vs oracle_041 on disk");
      CKF(wc.has_value() && r41->cat == *wc, "kX041 vco_sk_c_0.cat byte-exact vs oracle_041 on disk");
    }
    std::printf("sarong_helena_kokoro kX041: .tpr %zu B (%s), .cat %zu B (%s)\n", r41->tpr.size(), tpr_sha.c_str(),
                r41->cat.size(), cat_sha.c_str());
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// X042 Task 4: Lei Fang COS. 10 (vle_sk_h c0, rs5) retail kind-2 sheet + post-slim trim.

std::vector<uint8_t> MakeSyntheticKind2Cat(uint8_t ring, uint8_t axis, uint32_t flags) {
  sheet::Kind2Sheet s;
  s.ring = ring;
  s.axis = axis;
  s.bone = 2;
  s.obj = 7;
  s.cols = 2;
  s.segs = 2;
  s.flags = flags;
  s.coeff = {0.04, 0.01, 0.0, 0.5, 0.1, 0.1, 0.9, 0.5, 0.0, 0.0};
  s.lateral = {0.05, 0.06};
  s.segment = {0.04, 0.04};
  s.angle = {-1, -1};
  s.anchor = {{0.0, 0.1, 0.1}, {0.0, 0.1, -0.1}};
  s.map_words = {0x01000000u, 0x0100003Cu, 0x01000078u, 0x010000B4u};
  const core::Bytes rec = sheet::EncodeSheet(s, 0x10);
  be::Writer w;
  w.Zeros(8);
  w.U32(0x20);  // +8 section offset
  w.Zeros(0x14);
  w.U8(2);
  w.U8(0);
  w.U8(0);
  w.U8(0);
  w.U32(0x10);
  w.U8(0xFF);
  w.Zeros(7);
  w.Bytes(rec);
  const size_t pad = (16u - (w.size() % 16u)) % 16u;
  w.Zeros(pad);
  return w.Take();
}

void TestLeiSheetGuards() {
  Group("leisheet_guards");
  const num::FpEnvGuard fp;

  const std::vector<uint8_t> good_ref_cat = MakeSyntheticKind2Cat(/*ring=*/0, /*axis=*/1, /*flags=*/0x11u);
  const std::vector<uint8_t> dummy_tpr(64, 0);

  auto expect_throws = [&](const char* label, std::span<const uint8_t> ref_tpr, std::span<const uint8_t> ref_cat,
                           std::span<const uint8_t> coeff_cat) {
    std::vector<uint8_t> tpr(64, 0xAB);
    std::vector<uint8_t> cat(64, 0xCD);
    const std::vector<uint8_t> tpr_orig = tpr, cat_orig = cat;
    bool threw = false;
    std::string msg;
    try {
      leisheet::Apply(&tpr, &cat, ref_tpr, ref_cat, coeff_cat);
    } catch (const ConvertError& e) {
      threw = true;
      msg = e.what();
    }
    CKF(threw, "%s: expected ConvertError", label);
    CKF(tpr == tpr_orig && cat == cat_orig, "%s: buffers unchanged on error (%s)", label, msg.c_str());
  };

  // 1. Null pointers throw ConvertError
  {
    std::vector<uint8_t> dummy(64, 0);
    bool t1 = false, t2 = false;
    try { leisheet::Apply(nullptr, &dummy, dummy_tpr, good_ref_cat, good_ref_cat); } catch (const ConvertError&) { t1 = true; }
    try { leisheet::Apply(&dummy, nullptr, dummy_tpr, good_ref_cat, good_ref_cat); } catch (const ConvertError&) { t2 = true; }
    CK(t1 && t2);
  }

  // 2. Truncated / missing ref_cat or coeff_cat
  const std::vector<uint8_t> empty;
  const std::vector<uint8_t> trunc(16, 0);
  expect_throws("empty ref_cat", dummy_tpr, empty, good_ref_cat);
  expect_throws("truncated ref_cat", dummy_tpr, trunc, good_ref_cat);
  expect_throws("empty coeff_cat", dummy_tpr, good_ref_cat, empty);
  expect_throws("truncated coeff_cat", dummy_tpr, good_ref_cat, trunc);

  // 3. Mismatched (ring, axis, flags) between ref_cat and coeff_cat
  expect_throws("mismatched ring", dummy_tpr, good_ref_cat, MakeSyntheticKind2Cat(1, 1, 0x11u));
  expect_throws("mismatched axis", dummy_tpr, good_ref_cat, MakeSyntheticKind2Cat(0, 2, 0x11u));
  expect_throws("mismatched flags", dummy_tpr, good_ref_cat, MakeSyntheticKind2Cat(0, 1, 0x22u));

  // 4. Open-ring ref_cat refused
  const std::vector<uint8_t> open_ref = MakeSyntheticKind2Cat(1, 1, 0x11u);
  expect_throws("open-ring ref_cat", dummy_tpr, open_ref, open_ref);

  std::printf("leisheet_guards: null, empty/truncated ref/coeff, mismatched (ring, axis, flags), open-ring verified\n");
}

void TestLeiSheetRealVleSkH() {
  const std::string disc = GetEnvStr("DOA4_SUITCONV_DISC");
  const std::string game = GetEnvStr("DOA4_SUITCONV_GAME_DIR");
  if (disc.empty() || game.empty()) {
    std::printf("leisheet_vle_sk_h: SKIPPED (DOA4_SUITCONV_DISC / DOA4_SUITCONV_GAME_DIR unset)\n");
    return;
  }
  Group("leisheet_vle_sk_h");
  std::string err;
  auto set = InputSet::Open(disc, game, CheckedDiscEntries(), CheckedGameEntries(), &err);
  CKF(set != nullptr, "InputSet::Open failed: %s", err.c_str());
  if (!set) return;

  const SuitRecipe* sr = nullptr;
  for (const SuitRecipe& s : Suits()) {
    if (std::strcmp(s.design, "vle_sk_h") == 0 && s.colour == 0) {
      sr = &s;
      break;
    }
  }
  CK(sr != nullptr);
  if (!sr) return;
  const GirlRecipe* girl = FindGirl(sr->girl);
  CK(girl != nullptr);
  if (!girl) return;
  const SuitInputs in = ReadSuitInputs(*set, *sr, *girl);

  auto rd_file = [](const std::filesystem::path& p) -> std::optional<std::vector<uint8_t>> {
    std::ifstream f(p, std::ios::binary);
    if (!f) return std::nullopt;
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  };

  // Convert at Level::kX042 -> exact oracle_042/vle_sk_h_0.{tpr,cat}
  ConvertFailure f42;
  const auto r42 = ConvertSuit(*sr, *girl, in, Level::kX042, nullptr, nullptr, &f42);
  CKF(r42.has_value(), "vle_sk_h c0 kX042 converted (%s: %s)", f42.stage.c_str(), f42.what.c_str());

  // Convert at Level::kX041 -> exact oracle_041/vle_sk_h_0.{tpr,cat}
  ConvertFailure f41;
  const auto r41 = ConvertSuit(*sr, *girl, in, Level::kX041, nullptr, nullptr, &f41);
  CKF(r41.has_value(), "vle_sk_h c0 kX041 converted (%s: %s)", f41.stage.c_str(), f41.what.c_str());

  if (r42) {
    static constexpr size_t kWant42TprSize = 9297920u;
    static constexpr size_t kWant42CatSize = 862976u;
    static constexpr const char* kWant42TprSha1 = "c3bd41d0fa6e5367030e1ef2a113fe8c82d02b89";
    static constexpr const char* kWant42CatSha1 = "6555eda10a60b1a61c178ea40d80a643d5399e15";
    const std::string tpr_sha = Sha1(r42->tpr);
    const std::string cat_sha = Sha1(r42->cat);
    CKF(r42->tpr.size() == kWant42TprSize && tpr_sha == kWant42TprSha1,
        "kX042 vle_sk_h_0.tpr: got %zu B (%s), want %zu B (%s)", r42->tpr.size(), tpr_sha.c_str(), kWant42TprSize,
        kWant42TprSha1);
    CKF(r42->cat.size() == kWant42CatSize && cat_sha == kWant42CatSha1,
        "kX042 vle_sk_h_0.cat: got %zu B (%s), want %zu B (%s)", r42->cat.size(), cat_sha.c_str(), kWant42CatSize,
        kWant42CatSha1);
    CKF(r42->tpr.size() <= girl->budget_tpr && r42->cat.size() <= girl->budget_cat,
        "kX042 budgets: (%zu, %zu) <= (0x%llx, 0x%llx)", r42->tpr.size(), r42->cat.size(),
        static_cast<unsigned long long>(girl->budget_tpr), static_cast<unsigned long long>(girl->budget_cat));

    // Verify MULTI_CLOTH count and entry 0 are zeroed, and kind-2 sheet decodes cleanly
    const be::Reader crd(r42->cat);
    const uint32_t mc = crd.U32(0x14);
    const uint32_t mc_count = crd.U32(static_cast<int64_t>(uint64_t(mc) + 0x18));
    const uint32_t mc_tab = crd.U32(static_cast<int64_t>(uint64_t(mc) + 0x1C));
    const uint32_t mc_e0 = crd.U32(static_cast<int64_t>(uint64_t(mc) + uint64_t(mc_tab)));
    CKF(mc_count == 0u && mc_e0 == 0u, "kX042 MULTI_CLOTH disabled: count=%u entry0=%u", mc_count, mc_e0);

    const sheet::Kind2Sheet dec = sheet::DecodeSheet(r42->cat, 0);
    size_t total_members = 0;
    for (const auto& g : dec.offsets) total_members += g.size();
    CKF(dec.cols == 22 && dec.segs == 6 && dec.shapes.size() == 6 && dec.offsets.size() == 132 &&
            total_members == 220 && dec.map_words.size() == 1149,
        "kX042 sheet structure: cols=%u segs=%u shapes=%zu groups=%zu members=%zu map=%zu", dec.cols, dec.segs,
        dec.shapes.size(), dec.offsets.size(), total_members, dec.map_words.size());

    if (const std::string o42 = GetEnvStr("DOA4_SUITCONV_ORACLE042_DIR"); !o42.empty()) {
      const auto wt = rd_file(std::filesystem::path(o42) / "vle_sk_h_0.tpr");
      const auto wc = rd_file(std::filesystem::path(o42) / "vle_sk_h_0.cat");
      CKF(wt.has_value() && r42->tpr == *wt, "kX042 vle_sk_h_0.tpr byte-exact vs oracle_042 on disk");
      CKF(wc.has_value() && r42->cat == *wc, "kX042 vle_sk_h_0.cat byte-exact vs oracle_042 on disk");
    }

    // Verify CopyObjects (reflection/shadow objects) were not modified by TrimUnderBand
    if (r41) {
      const std::set<int64_t> copies = sheet::CopyObjects(r41->cat);
      CKF(!copies.empty(), "CopyObjects non-empty (%zu)", copies.size());
      const tpr::Xpr x41 = tpr::Xpr::Parse(r41->tpr);
      const tpr::Xpr x42 = tpr::Xpr::Parse(r42->tpr);
      const auto g41 = tpr::ParseMdlGeo(x41.res[x41.OfType(tpr::MakeFourcc("USER"))[1]].blob);
      const auto g42 = tpr::ParseMdlGeo(x42.res[x42.OfType(tpr::MakeFourcc("USER"))[1]].blob);
      const auto vb41 = x41.OfType(tpr::MakeFourcc("VBUF"));
      const auto vb42 = x42.OfType(tpr::MakeFourcc("VBUF"));
      bool copies_untouched = true;
      for (int64_t cid : copies) {
        if (cid < 0 || static_cast<size_t>(cid) >= g41.size() || static_cast<size_t>(cid) >= g42.size()) continue;
        for (size_t dk = 0; dk < g41[static_cast<size_t>(cid)].decls.size(); ++dk) {
          const auto& d1 = g41[static_cast<size_t>(cid)].decls[dk];
          const auto& d2 = g42[static_cast<size_t>(cid)].decls[dk];
          const auto [b1, s1] = tpr::BufSpan(x41.res[vb41[d1.Vb()]].blob);
          const auto [b2, s2] = tpr::BufSpan(x42.res[vb42[d2.Vb()]].blob);
          if (s1 != s2 || std::memcmp(x41.data.data() + b1, x42.data.data() + b2, s1) != 0) {
            copies_untouched = false;
          }
        }
      }
      CKF(copies_untouched, "kX042 CopyObjects (%zu) vertex buffers untouched by TrimUnderBand", copies.size());
    }
    std::printf("leisheet_vle_sk_h kX042: .tpr %zu B (%s), .cat %zu B (%s)\n", r42->tpr.size(), tpr_sha.c_str(),
                r42->cat.size(), cat_sha.c_str());
  }

  if (r41) {
    static constexpr size_t kWant41TprSize = 9297920u;
    static constexpr size_t kWant41CatSize = 851872u;
    static constexpr const char* kWant41TprSha1 = "9ececd0979c6a4526e497dbfa19f8111c36879dd";
    static constexpr const char* kWant41CatSha1 = "9e1f30a0e384236f43d97e9a2f4dc4681376ed68";
    const std::string tpr_sha = Sha1(r41->tpr);
    const std::string cat_sha = Sha1(r41->cat);
    CKF(r41->tpr.size() == kWant41TprSize && tpr_sha == kWant41TprSha1,
        "kX041 vle_sk_h_0.tpr: got %zu B (%s), want %zu B (%s)", r41->tpr.size(), tpr_sha.c_str(), kWant41TprSize,
        kWant41TprSha1);
    CKF(r41->cat.size() == kWant41CatSize && cat_sha == kWant41CatSha1,
        "kX041 vle_sk_h_0.cat: got %zu B (%s), want %zu B (%s)", r41->cat.size(), cat_sha.c_str(), kWant41CatSize,
        kWant41CatSha1);
    if (const std::string o41 = GetEnvStr("DOA4_SUITCONV_ORACLE041_DIR"); !o41.empty()) {
      const auto wt = rd_file(std::filesystem::path(o41) / "vle_sk_h_0.tpr");
      const auto wc = rd_file(std::filesystem::path(o41) / "vle_sk_h_0.cat");
      CKF(wt.has_value() && r41->tpr == *wt, "kX041 vle_sk_h_0.tpr byte-exact vs oracle_041 on disk");
      CKF(wc.has_value() && r41->cat == *wc, "kX041 vle_sk_h_0.cat byte-exact vs oracle_041 on disk");
    }
    std::printf("leisheet_vle_sk_h kX041: .tpr %zu B (%s), .cat %zu B (%s)\n", r41->tpr.size(), tpr_sha.c_str(),
                r41->cat.size(), cat_sha.c_str());
  }
}

// ---------------------------------------------------------------------------------------------------------------------
// X042 Task 5: Ayane COS. 9 (vay_sk_d c0, as1_v2) retail kind-2 sheet with bind-derived 8 mm back hip clearance.

std::vector<uint8_t> MakeSyntheticG1Cat(uint32_t grid_write_obj) {
  // Minimal .cat with header +0x14 pointing to a MULTI_CLOTH chunk containing 1 CLOTH_DATA with 1 node, 0 faces,
  // and a GRID_WRITE targeting `grid_write_obj`.
  be::Writer w;
  w.Zeros(0x14);
  w.U32(0x20);  // +0x14: MULTI_CLOTH offset
  w.Zeros(8);   // pad to 0x20

  // 0x20: MULTI_CLOTH (0x30 bytes header + table)
  static constexpr uint8_t kMc[16] = {'M', 'U', 'L', 'T', 'I', '_', 'C', 'L', 'O', 'T', 'H', 0, 0, 0, 0, 0};
  w.Bytes(kMc);
  w.U32(0);     // +0x10
  w.U32(0);     // +0x14
  w.U32(1);     // +0x18: count = 1
  w.U32(0x20);  // +0x1C: table_rel = 0x20 -> file 0x40
  w.U32(0x30);  // +0x20 (file 0x40): entry 0 rel = 0x30 -> file 0x50
  w.Zeros(0x0C);

  // 0x50: CLOTH_DATA (0x40 bytes header)
  static constexpr uint8_t kCd[16] = {'C', 'L', 'O', 'T', 'H', '_', 'D', 'A', 'T', 'A', 0, 0, 0, 0, 0, 0};
  w.Bytes(kCd);
  w.Zeros(0x14);  // +0x10..+0x23
  w.U32(0x40);    // +0x24: GRID_DATA rel = 0x40 -> file 0x90
  w.Zeros(0x08);  // +0x28..+0x2F
  w.U32(0xB0);    // +0x30: GRID_WRITE rel = 0xB0 -> file 0x100
  w.Zeros(0x0C);  // +0x34..+0x3F

  // 0x90: GRID_DATA (0x40 header + 1 node x 48 bytes = 0x70 bytes -> ends at 0x100)
  w.Zeros(0x20);
  w.U32(0x40);  // +0x20: node offset = 0x40
  w.U32(1);     // +0x24: nn = 1
  w.U32(0x70);  // +0x28: face offset = 0x70
  w.U32(0);     // +0x2C: fc = 0
  w.Zeros(0x10);
  w.Zeros(48);  // 1 node

  // 0x100: GRID_WRITE (0x20 header + stop word)
  w.Zeros(0x18);
  w.U32(grid_write_obj);  // +0x18: obj_id
  w.U32(0x20);            // +0x1C: writes rel = 0x20
  w.U32(0xFFFFFFFFu);     // stop word
  return w.Take();
}

void TestAyaneSheetGuards() {
  Group("ayanesheet_guards");
  const num::FpEnvGuard fp;

  auto make_aya_ref_cat = [](uint8_t ring, uint8_t axis, uint32_t flags, bool with_shapes) {
    sheet::Kind2Sheet s;
    s.ring = ring;
    s.axis = axis;
    s.bone = 2;
    s.obj = 3;
    s.cols = 2;
    s.segs = 2;
    s.flags = flags;
    s.coeff = {0.04, 0.01, 0.0, 0.5, 0.1, 0.1, 0.9, 0.5, 0.0, 0.0};
    s.lateral = {0.05, 0.06};
    s.segment = {0.04, 0.04};
    s.angle = {-1, -1};
    s.anchor = {{0.0, 0.1, 0.1}, {0.0, 0.1, -0.1}};
    s.map_words = {0x01000000u, 0x0100003Cu, 0x01000078u, 0x010000B4u};
    if (with_shapes) {
      s.shapes = {
          sheet::Shape{2, 4, {0.0, 0.0, 0.0, 0.1, 0.1, 0.1}},
          sheet::Shape{0, 4, {0.0, 0.0, 0.0, 0.1, 0.1, 0.1}},
          sheet::Shape{0x82, 7, {0.0, 0.0, 0.08, 0.06, -0.02, 0.30}},
          sheet::Shape{0x86, 7, {0.0, 0.0, 0.08, 0.06, -0.02, 0.30}},
      };
    }
    const core::Bytes rec = sheet::EncodeSheet(s, 0x10);
    be::Writer w;
    w.Zeros(8);
    w.U32(0x20);
    w.Zeros(0x14);
    w.U8(2);
    w.U8(0);
    w.U8(0);
    w.U8(0);
    w.U32(0x10);
    w.U8(0xFF);
    w.Zeros(7);
    w.Bytes(rec);
    const size_t pad = (16u - (w.size() % 16u)) % 16u;
    w.Zeros(pad);
    return w.Take();
  };

  const std::vector<uint8_t> good_ref_cat = make_aya_ref_cat(/*ring=*/0, /*axis=*/1, /*flags=*/0x11u, true);
  const std::vector<uint8_t> dummy_tpr(64, 0);

  auto expect_throws = [&](const char* label, std::vector<uint8_t> cat, std::span<const uint8_t> ref_tpr,
                           std::span<const uint8_t> ref_cat, const char* must_contain = nullptr) {
    const std::vector<uint8_t> cat_orig = cat;
    bool threw = false;
    std::string msg;
    try {
      ayanesheet::Apply(dummy_tpr, &cat, ref_tpr, ref_cat);
    } catch (const ConvertError& e) {
      threw = true;
      msg = e.what();
    }
    CKF(threw, "%s: expected ConvertError", label);
    CKF(cat == cat_orig, "%s: cat unchanged on error (%s)", label, msg.c_str());
    if (must_contain && threw) {
      CKF(msg.find(must_contain) != std::string::npos, "%s: error '%s' missing '%s'", label, msg.c_str(), must_contain);
    }
  };

  // 1. Null cat_bytes throws ConvertError
  {
    bool threw = false;
    try {
      ayanesheet::Apply(dummy_tpr, nullptr, dummy_tpr, good_ref_cat);
    } catch (const ConvertError&) {
      threw = true;
    }
    CK(threw);
  }

  // 2. Empty / truncated / open-ring / bad-axis / missing-shapes ref_cat
  const std::vector<uint8_t> empty;
  const std::vector<uint8_t> trunc(16, 0);
  expect_throws("empty ref_cat", std::vector<uint8_t>(64, 0xCD), dummy_tpr, empty);
  expect_throws("truncated ref_cat", std::vector<uint8_t>(64, 0xCD), dummy_tpr, trunc);
  expect_throws("open-ring ref_cat", std::vector<uint8_t>(64, 0xCD), dummy_tpr,
                make_aya_ref_cat(/*ring=*/1, /*axis=*/1, /*flags=*/0x11u, true));
  expect_throws("bad-axis ref_cat", std::vector<uint8_t>(64, 0xCD), dummy_tpr,
                make_aya_ref_cat(/*ring=*/0, /*axis=*/3, /*flags=*/0x11u, true));
  expect_throws("missing-shapes ref_cat", std::vector<uint8_t>(64, 0xCD), dummy_tpr,
                make_aya_ref_cat(/*ring=*/0, /*axis=*/1, /*flags=*/0x11u, false));

  // 3. Missing MULTI_CLOTH in cat_bytes
  expect_throws("missing MULTI_CLOTH", std::vector<uint8_t>(128, 0), dummy_tpr, good_ref_cat, "MULTI_CLOTH");

  // 4. Wrong GRID_WRITE object ID (!= 3)
  expect_throws("wrong GRID_WRITE obj_id (7 != 3)", MakeSyntheticG1Cat(7), dummy_tpr, good_ref_cat, "GRID_WRITE");

  // 5. Non-finite (NaN) G1 cloth vertex position rejected cleanly with ConvertError (no sort UB, cat unchanged)
  {
    auto make_node = [](int64_t id, double x, double y, double z) {
      const double mat[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1};
      return tpr::Node::FromFloats(std::span<const double>(mat, 16), id, -1, {});
    };
    const std::vector<tpr::Node> nodes = {
        make_node(0, 0.0, 0.1, 0.0),    // 0x9000
        make_node(1, 0.0, 0.0, 0.0),    // 0x9002 (hips)
        make_node(2, 0.1, 0.0, 0.0),    // 0x9006 (L thigh)
        make_node(3, 0.1, -0.35, 0.0),  // 0x9007 (L knee, also obj 3)
        make_node(4, -0.1, 0.0, 0.0),   // 0x900C (R thigh)
        make_node(5, -0.1, -0.35, 0.0), // 0x900D (R knee)
    };
    const tpr::T2Group t2{tpr::T2Group::Kind::kMain, 0,
                          {{0x9000u, 0}, {0x9002u, 1}, {0x9006u, 2}, {0x9007u, 3}, {0x900Cu, 4}, {0x900Du, 5}}};
    const core::Bytes t2_bytes = tpr::T2Bytes(t2);

    auto make_tpr = [&](bool inject_nan) {
      std::vector<tpr::ObjGeo> geos(6);
      std::vector<tpr::ObjInfo> infos(6);
      for (uint32_t i = 0; i < 6; ++i) {
        be::Writer pw;
        pw.U32(0x00020000u);
        pw.U32(i);
        pw.U32(0);
        pw.U32(0);
        geos[i].pre = pw.Take();
        infos[i].words[0] = 0x00010001u;
        infos[i].words[1] = i;
        infos[i].bounds.assign(48, 0);
      }
      tpr::Decl d;
      d.head = {0, 1, 0, 0, 3, 4, 0, 0, 1, 0, 0, 0};
      d.elems = {tpr::DeclElem{0, 0, 0x2A23B9u, 0, 0, 0, 0}, tpr::DeclElem{0xFFu, 0, 0, 0, 0, 0, 0}};
      be::Writer tw;
      tw.U32(0);   // vb 0
      tw.U32(60);  // stride 60
      tw.U32(0);
      tw.U32(0);
      d.tails = {tw.Take()};
      geos[3].decls = {d, d};

      be::Writer vbw;
      const double pts[4][3] = {
          {inject_nan ? std::numeric_limits<double>::quiet_NaN() : 0.1, -0.05, 0.1},
          {-0.1, -0.05, 0.1},
          {0.1, -0.15, -0.1},
          {-0.1, -0.15, -0.1},
      };
      for (int vi = 0; vi < 4; ++vi) {
        for (int c = 0; c < 3; ++c) {
          const uint32_t bits =
              std::isnan(pts[vi][c]) ? 0x7FC00000u : std::bit_cast<uint32_t>(static_cast<float>(pts[vi][c]));
          vbw.U32(bits);
        }
        vbw.Zeros(48);
      }
      const std::vector<core::Bytes> vbs = {vbw.Take()};
      const std::vector<core::Bytes> ibs = {core::Bytes(16, 0)};
      return core::BuildTpr(nodes, geos, infos, vbs, ibs, {});
    };

    const core::Bytes ref_tpr = make_tpr(false);
    const core::Bytes nan_suit_tpr = make_tpr(true);

    // ref_cat with type-2 map + kind-2 sheet
    sheet::Kind2Sheet rs;
    rs.ring = 0;
    rs.axis = 1;
    rs.bone = 2;
    rs.obj = 3;
    rs.cols = 2;
    rs.segs = 2;
    rs.flags = 0x11u;
    rs.coeff = {0.04, 0.01, 0.0, 0.5, 0.1, 0.1, 0.9, 0.5, 0.0, 0.0};
    rs.lateral = {0.05, 0.06};
    rs.segment = {0.04, 0.04};
    rs.angle = {-1, -1};
    rs.anchor = {{0.0, 0.1, 0.1}, {0.0, 0.1, -0.1}};
    rs.map_words = {0x01000000u, 0x0100003Cu, 0x01000078u, 0x010000B4u};
    rs.shapes = {
        sheet::Shape{2, 4, {0.0, 0.0, 0.0, 0.1, 0.1, 0.1}},
        sheet::Shape{0, 4, {0.0, 0.0, 0.0, 0.1, 0.1, 0.1}},
        sheet::Shape{0x82, 7, {0.0, 0.0, 0.08, 0.06, -0.02, 0.30}},
        sheet::Shape{0x86, 7, {0.0, 0.0, 0.08, 0.06, -0.02, 0.30}},
    };
    const core::Bytes srec = sheet::EncodeSheet(rs, 0x10);
    be::Writer rcw;
    rcw.U32(0);
    rcw.U32(0x20);  // +4: cat dir
    rcw.U32(0x60);  // +8: kind-2 sheet section
    rcw.Zeros(0x14);
    rcw.U8(1);
    rcw.U8(0);
    rcw.U8(2);
    rcw.U8(0);
    rcw.U32(0x30);  // type-2 map at 0x30
    rcw.Zeros(8);   // dir end
    rcw.Bytes(t2_bytes);
    rcw.U8(0);
    rcw.Zeros(0x60u - rcw.size());
    rcw.U8(2);
    rcw.Zeros(3);
    rcw.U32(0x10);
    rcw.U8(0xFF);
    rcw.Zeros(7);
    rcw.Bytes(srec);
    rcw.Zeros((16u - (rcw.size() % 16u)) % 16u);
    const core::Bytes ref_cat = rcw.Take();

    // suit_cat with type-2 map + MULTI_CLOTH targeting obj 3, node 0 writing decl 1 byte 0 (the NaN vertex)
    be::Writer scw;
    scw.U32(0);
    scw.U32(0x20);  // +4: cat dir
    scw.U32(0);     // +8: no sheet
    scw.Zeros(8);
    scw.U32(0x60);  // +0x14: MULTI_CLOTH at 0x60
    scw.Zeros(8);
    scw.U8(1);
    scw.U8(0);
    scw.U8(2);
    scw.U8(0);
    scw.U32(0x30);
    scw.Zeros(8);
    scw.Bytes(t2_bytes);
    scw.U8(0);
    scw.Zeros(0x60u - scw.size());
    static constexpr uint8_t kMc[16] = {'M', 'U', 'L', 'T', 'I', '_', 'C', 'L', 'O', 'T', 'H', 0, 0, 0, 0, 0};
    scw.Bytes(kMc);
    scw.U32(0);
    scw.U32(0);
    scw.U32(1);
    scw.U32(0x20);
    scw.U32(0x30);
    scw.Zeros(0x0C);
    static constexpr uint8_t kCd[16] = {'C', 'L', 'O', 'T', 'H', '_', 'D', 'A', 'T', 'A', 0, 0, 0, 0, 0, 0};
    scw.Bytes(kCd);
    scw.Zeros(0x14);
    scw.U32(0x40);  // GRID_DATA rel
    scw.Zeros(0x08);
    scw.U32(0xB0);  // GRID_WRITE rel
    scw.Zeros(0x0C);
    scw.Zeros(0x20);
    scw.U32(0x40);  // node offset
    scw.U32(1);     // 1 node
    scw.U32(0x70);  // face offset
    scw.U32(0);     // 0 faces
    scw.Zeros(0x10);
    scw.Zeros(48);
    scw.Zeros(0x18);
    scw.U32(3);     // obj_id = 3
    scw.U32(0x20);  // writes rel
    scw.U32(0x80000000u);  // node 0 header
    scw.U32(0x01000000u);  // decl 1, byte 0
    scw.U32(0xFFFFFFFFu);  // stop
    core::Bytes nan_cat = scw.Take();
    const core::Bytes nan_cat_orig = nan_cat;

    bool threw = false;
    std::string msg;
    try {
      ayanesheet::Apply(nan_suit_tpr, &nan_cat, ref_tpr, ref_cat);
    } catch (const ConvertError& e) {
      threw = true;
      msg = e.what();
    }
    CKF(threw, "NaN vertex position: expected ConvertError");
    CKF(nan_cat == nan_cat_orig, "NaN vertex position: cat unchanged on error (%s)", msg.c_str());
    CKF(msg.find("non-finite") != std::string::npos, "NaN vertex position: error '%s' missing 'non-finite'",
        msg.c_str());
  }

  std::printf("ayanesheet_guards: null, empty/truncated/open/bad-axis/no-shapes ref_cat, missing MULTI_CLOTH, wrong GRID_WRITE obj, NaN vertex verified\n");
}

void TestAyaneSheetRealVaySkD() {
  const std::string disc = GetEnvStr("DOA4_SUITCONV_DISC");
  const std::string game = GetEnvStr("DOA4_SUITCONV_GAME_DIR");
  if (disc.empty() || game.empty()) {
    std::printf("ayanesheet_vay_sk_d: SKIPPED (DOA4_SUITCONV_DISC / DOA4_SUITCONV_GAME_DIR unset)\n");
    return;
  }
  Group("ayanesheet_vay_sk_d");
  std::string err;
  auto set = InputSet::Open(disc, game, CheckedDiscEntries(), CheckedGameEntries(), &err);
  CKF(set != nullptr, "InputSet::Open failed: %s", err.c_str());
  if (!set) return;

  const SuitRecipe* sr = nullptr;
  for (const SuitRecipe& s : Suits()) {
    if (std::strcmp(s.design, "vay_sk_d") == 0 && s.colour == 0) {
      sr = &s;
      break;
    }
  }
  CK(sr != nullptr);
  if (!sr) return;
  const GirlRecipe* girl = FindGirl(sr->girl);
  CK(girl != nullptr);
  if (!girl) return;
  const SuitInputs in = ReadSuitInputs(*set, *sr, *girl);

  auto rd_file = [](const std::filesystem::path& p) -> std::optional<std::vector<uint8_t>> {
    std::ifstream f(p, std::ios::binary);
    if (!f) return std::nullopt;
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  };

  // Convert at Level::kX042 -> exact oracle_042/vay_sk_d_0.{tpr,cat}
  ConvertFailure f42;
  const auto r42 = ConvertSuit(*sr, *girl, in, Level::kX042, nullptr, nullptr, &f42);
  CKF(r42.has_value(), "vay_sk_d c0 kX042 converted (%s: %s)", f42.stage.c_str(), f42.what.c_str());

  // Convert at Level::kX041 -> exact oracle_041/vay_sk_d_0.{tpr,cat}
  ConvertFailure f41;
  const auto r41 = ConvertSuit(*sr, *girl, in, Level::kX041, nullptr, nullptr, &f41);
  CKF(r41.has_value(), "vay_sk_d c0 kX041 converted (%s: %s)", f41.stage.c_str(), f41.what.c_str());

  if (r42) {
    static constexpr size_t kWant42TprSize = 8638464u;
    static constexpr size_t kWant42CatSize = 942544u;
    static constexpr const char* kWant42TprSha1 = "2528c8db652ec7858d66f84b60068b7aee8d17e9";
    static constexpr const char* kWant42CatSha1 = "1d1030bcef535439919551c1ce9a04484f294e73";
    const std::string tpr_sha = Sha1(r42->tpr);
    const std::string cat_sha = Sha1(r42->cat);
    CKF(r42->tpr.size() == kWant42TprSize && tpr_sha == kWant42TprSha1,
        "kX042 vay_sk_d_0.tpr: got %zu B (%s), want %zu B (%s)", r42->tpr.size(), tpr_sha.c_str(), kWant42TprSize,
        kWant42TprSha1);
    CKF(r42->cat.size() == kWant42CatSize && cat_sha == kWant42CatSha1,
        "kX042 vay_sk_d_0.cat: got %zu B (%s), want %zu B (%s)", r42->cat.size(), cat_sha.c_str(), kWant42CatSize,
        kWant42CatSha1);
    CKF(r42->tpr.size() <= girl->budget_tpr && r42->cat.size() <= girl->budget_cat,
        "kX042 budgets: (%zu, %zu) <= (0x%llx, 0x%llx)", r42->tpr.size(), r42->cat.size(),
        static_cast<unsigned long long>(girl->budget_tpr), static_cast<unsigned long long>(girl->budget_cat));

    // Verify MULTI_CLOTH count and entry 0 are zeroed
    const be::Reader crd(r42->cat);
    const uint32_t mc = crd.U32(0x14);
    const uint32_t mc_count = crd.U32(static_cast<int64_t>(uint64_t(mc) + 0x18));
    const uint32_t mc_tab = crd.U32(static_cast<int64_t>(uint64_t(mc) + 0x1C));
    const uint32_t mc_e0 = crd.U32(static_cast<int64_t>(uint64_t(mc) + uint64_t(mc_tab)));
    CKF(mc_count == 0u && mc_e0 == 0u, "kX042 MULTI_CLOTH disabled: count=%u entry0=%u", mc_count, mc_e0);

    // Verify decoded sheet structure
    const sheet::Kind2Sheet dec = sheet::DecodeSheet(r42->cat, 0);
    size_t total_members = 0;
    for (const auto& g : dec.offsets) total_members += g.size();
    CKF(dec.cols == 18 && dec.segs == 7 && dec.shapes.size() == 5 && dec.offsets.size() == 126 &&
            total_members == 114 && dec.map_words.size() == 563,
        "kX042 sheet structure: cols=%u segs=%u shapes=%zu groups=%zu members=%zu map=%zu", dec.cols, dec.segs,
        dec.shapes.size(), dec.offsets.size(), total_members, dec.map_words.size());

    // Geometric verification of decoded float32 sheet: Q3(y < -10mm) <= -8.0 mm, emin >= +1.0 mm, front <= 0
    if (dec.shapes.size() == 5) {
      const num::FpEnvGuard fp;
      const auto cat_sp = std::make_shared<const core::Bytes>(r42->cat.begin(), r42->cat.end());
      const core::Model m = core::LoadModel("vay_out", r42->tpr, cat_sp);
      const auto cm = core::ChannelMapOf(m);
      const sheet::Vec3 H = m.joint.At(cm.out.At(0x9002));
      const auto frames = sheet::SheetFrames(m, 2, false);

      // Q3 = obj 3 decl 2 mesh 3 vertices with y < -0.010
      const auto P32 = sheet::DeclPositions(m, 3, 2, H);
      const auto& g3 = m.geo[3];
      const auto& dc2 = g3.decls[2];
      const auto [ib_base, ib_sz] = tpr::BufSpan(m.ibs[dc2.head[2]]);
      (void)ib_sz;
      const auto mw = tpr::MeshWords(g3.meshes[3]);
      const be::Reader drd(m.x.data);
      const auto raw_idx = drd.U16s(static_cast<int64_t>(ib_base) + 2ll * static_cast<int64_t>(mw[4]), mw[5]);
      std::set<uint16_t> q3_vs;
      for (uint16_t v : raw_idx) {
        if (v != 0xFFFFu && v < dc2.head[5]) q3_vs.insert(v);
      }
      double q3_max = -std::numeric_limits<double>::infinity();
      size_t q3_cnt = 0;
      for (uint16_t v : q3_vs) {
        if (P32[v][1] < -0.010) {
          const double sd = sheet::PointStandoff(dec.shapes, frames, P32[v]);
          if (sd > q3_max) q3_max = sd;
          ++q3_cnt;
        }
      }
      CKF(q3_cnt > 0 && q3_max <= -0.008, "kX042 Q3(y < -10mm) max standoff %.4f mm <= -8.0 mm (%zu verts)",
          q3_max * 1000.0, q3_cnt);

      // Simulated bind skirt emin >= +1.0 mm and front <= 0
      const auto bind = sheet::SheetBindPoints(m, dec);
      std::vector<std::vector<sheet::Vec3>> bind_rows(bind.begin() + 1, bind.begin() + 7);
      const auto e_bind = sheet::EdgePoints(bind_rows, bind[0]);
      double emin = std::numeric_limits<double>::infinity();
      const std::span<const sheet::Shape> s4(&dec.shapes[4], 1);
      for (const auto& p : e_bind) emin = (std::min)(emin, sheet::PointStandoff(s4, frames, p));
      for (size_t r = 0; r < 7; ++r) {
        for (const auto& p : bind[r]) emin = (std::min)(emin, sheet::PointStandoff(s4, frames, p));
      }
      CKF(emin >= 0.0010, "kX042 shape[4] bind emin %.4f mm >= +1.0 mm", emin * 1000.0);

      constexpr double kPi = 3.141592653589793;
      const auto th_all = num::NpLinspace(0.0, kPi, 25);
      const auto ph_all = num::NpLinspace(-kPi, kPi, 49);
      std::vector<sheet::Vec3> U;
      for (size_t ai = 1; ai + 1 < th_all.size(); ++ai) {
        const double sa = num::Sin(th_all[ai]), ca = num::Cos(th_all[ai]);
        for (size_t bi = 0; bi + 1 < ph_all.size(); ++bi) {
          U.push_back({sa * num::Cos(ph_all[bi]), ca, sa * num::Sin(ph_all[bi])});
        }
      }
      U.push_back({0.0, 1.0, 0.0});
      U.push_back({0.0, -1.0, 0.0});
      double front = -std::numeric_limits<double>::infinity();
      const std::span<const sheet::Shape> four(dec.shapes.data(), 4);
      for (const auto& u : U) {
        const sheet::Vec3 surf{dec.shapes[4].params[0] + u[0] * dec.shapes[4].params[3],
                               dec.shapes[4].params[1] + u[1] * dec.shapes[4].params[4],
                               dec.shapes[4].params[2] + u[2] * dec.shapes[4].params[5]};
        const int sec = sheet::SectorIndex(num::NpDegrees(num::Atan2(surf[0], surf[2])));
        if (sec == 0 || sec == 1 || sec == 7) {
          front = (std::max)(front, sheet::PointStandoff(four, frames, surf));
        }
      }
      CKF(front <= 0.0, "kX042 shape[4] front reach %.4f mm <= 0.0 mm", front * 1000.0);
    }

    if (const std::string o42 = GetEnvStr("DOA4_SUITCONV_ORACLE042_DIR"); !o42.empty()) {
      const auto wt = rd_file(std::filesystem::path(o42) / "vay_sk_d_0.tpr");
      const auto wc = rd_file(std::filesystem::path(o42) / "vay_sk_d_0.cat");
      CKF(wt.has_value() && r42->tpr == *wt, "kX042 vay_sk_d_0.tpr byte-exact vs oracle_042 on disk");
      CKF(wc.has_value() && r42->cat == *wc, "kX042 vay_sk_d_0.cat byte-exact vs oracle_042 on disk");
    }
    std::printf("ayanesheet_vay_sk_d kX042: .tpr %zu B (%s), .cat %zu B (%s)\n", r42->tpr.size(), tpr_sha.c_str(),
                r42->cat.size(), cat_sha.c_str());
  }

  if (r41) {
    static constexpr size_t kWant41TprSize = 8491008u;
    static constexpr size_t kWant41CatSize = 853696u;
    static constexpr const char* kWant41TprSha1 = "5eb212fb2caf3f5586050dabb3294f75df188e12";
    static constexpr const char* kWant41CatSha1 = "001c3ab0f4ca0f0f94dee9b0797343ddea46d0f2";
    const std::string tpr_sha = Sha1(r41->tpr);
    const std::string cat_sha = Sha1(r41->cat);
    CKF(r41->tpr.size() == kWant41TprSize && tpr_sha == kWant41TprSha1,
        "kX041 vay_sk_d_0.tpr: got %zu B (%s), want %zu B (%s)", r41->tpr.size(), tpr_sha.c_str(), kWant41TprSize,
        kWant41TprSha1);
    CKF(r41->cat.size() == kWant41CatSize && cat_sha == kWant41CatSha1,
        "kX041 vay_sk_d_0.cat: got %zu B (%s), want %zu B (%s)", r41->cat.size(), cat_sha.c_str(), kWant41CatSize,
        kWant41CatSha1);
    if (const std::string o41 = GetEnvStr("DOA4_SUITCONV_ORACLE041_DIR"); !o41.empty()) {
      const auto wt = rd_file(std::filesystem::path(o41) / "vay_sk_d_0.tpr");
      const auto wc = rd_file(std::filesystem::path(o41) / "vay_sk_d_0.cat");
      CKF(wt.has_value() && r41->tpr == *wt, "kX041 vay_sk_d_0.tpr byte-exact vs oracle_041 on disk");
      CKF(wc.has_value() && r41->cat == *wc, "kX041 vay_sk_d_0.cat byte-exact vs oracle_041 on disk");
    }
    std::printf("ayanesheet_vay_sk_d kX041: .tpr %zu B (%s), .cat %zu B (%s)\n", r41->tpr.size(), tpr_sha.c_str(),
                r41->cat.size(), cat_sha.c_str());
  }
}

// Review Focus #5 (Wave 2 Task 1): kind-1 chain typ == 1 AABB collider bounds in PortShapes.
void TestChainPortShapeType1Box() {
  Group("chain_port_shape_type1_box");
  auto make_box_fixture = [&](const std::array<float, 6>& bounds) {
    auto f = MakeChainFixture();
    // Overwrite shape table at base + 0x100 = 0x70 + 0x100 = 0x170 with a single typ==1 box on bone 0 + 0xFF terminator.
    core::Bytes cat = *f->suit.cat;
    const size_t shape_off = 0x70 + 0x100;
    std::memset(cat.data() + shape_off, 0, 0x1C * 2);
    cat[shape_off + 0] = 0;  // bone 0
    cat[shape_off + 1] = 1;  // typ 1 (AABB)
    auto put_u32 = [&](size_t o, uint32_t v) {
      cat[o] = uint8_t(v >> 24);
      cat[o + 1] = uint8_t(v >> 16);
      cat[o + 2] = uint8_t(v >> 8);
      cat[o + 3] = uint8_t(v);
    };
    for (size_t i = 0; i < 6; ++i) put_u32(shape_off + 4 + 4 * i, std::bit_cast<uint32_t>(bounds[i]));
    cat[shape_off + 0x1C + 0] = 0;
    cat[shape_off + 0x1C + 1] = 0xFF;  // terminator
    f->suit.cat = std::make_shared<const core::Bytes>(std::move(cat));

    // Exact linear retarget map on bone 0 (did=0): scale (1.1, 1.05, 1.0), translation (0.0, -0.04, 0.01).
    f->maps.torso = std::make_unique<core::TorsoFit>(
        core::TorsoFit{0.0, -0.04, 1.0, 1.01, 0.0, 0.01, 0.0, 0.01, 1.1, 1.1, 1.05});
    core::RetargetMap lin;
    lin.kind = core::RetargetMap::kTorso;
    lin.torso = f->maps.torso.get();
    f->maps.maps.Set(0, lin);
    return f;
  };

  // Case 1: valid AABB [-0.2, 0.2, -0.1, 0.16, -0.03, 0.17].
  {
    const std::array<float, 6> box{-0.2f, 0.2f, -0.1f, 0.16f, -0.03f, 0.17f};
    auto f = make_box_fixture(box);
    std::string what;
    std::vector<uint8_t> sec;
    try {
      const auto plan = chains::Prep(f->suit, f->objects, "", f->maps, f->chan2id, f->body, false);
      CK(plan.has_value());
      if (plan) sec = chains::Build(*plan, f->objects, f->geos, f->bind4, f->chan2id, f->body, f->maps, false);
    } catch (const std::exception& e) {
      what = e.what();
    }
    CKF(what.empty() && !sec.empty(), "valid typ==1 box threw: %s", what.c_str());
    if (what.empty() && !sec.empty()) {
      const size_t a_off = BeU32(sec, 0x20 + 0x48);
      CKF(a_off + 0x1C * 2 <= sec.size(), "shapes block out of bounds (%zu / %zu)", a_off, sec.size());
      if (a_off + 0x1C * 2 <= sec.size()) {
        CKF(sec[a_off + 0] == 0 && sec[a_off + 1] == 1, "got bone=%u typ=%u (want 0, 1)", sec[a_off + 0], sec[a_off + 1]);
        CKF(sec[a_off + 0x1C + 1] == 0xFF, "missing shape terminator");
        const core::Vec3 o2 = f->body.joint.At(0);
        const core::Vec3 o4 = f->bind4.At(0);
        const core::Vec3 cen{(double(box[0]) + double(box[1])) * 0.5, (double(box[2]) + double(box[3])) * 0.5,
                             (double(box[4]) + double(box[5])) * 0.5};
        const core::Vec3 half{(double(box[1]) - double(box[0])) * 0.5, (double(box[3]) - double(box[2])) * 0.5,
                              (double(box[5]) - double(box[4])) * 0.5};
        const core::Vec3 g{cen[0] + o2[0], cen[1] + o2[1], cen[2] + o2[2]};
        const core::Vec3 loc{1.1 * g[0] - o4[0], (1.05 * g[1] - 0.04) - o4[1], (1.0 * g[2] + 0.01) - o4[2]};
        const core::Vec3 h4{1.1 * half[0], 1.05 * half[1], 1.0 * half[2]};
        const std::array<double, 6> want{loc[0] - h4[0], loc[0] + h4[0], loc[1] - h4[1],
                                         loc[1] + h4[1], loc[2] - h4[2], loc[2] + h4[2]};
        for (size_t i = 0; i < 6; ++i) {
          const double got = double(std::bit_cast<float>(BeU32(sec, a_off + 4 + 4 * i)));
          CKF(std::fabs(got - want[i]) < 1e-5, "box[%zu]: got %.7f want %.7f", i, got, want[i]);
        }
      }
    }
  }

  // Case 2: inverted bounds [0.2, -0.2, ...] -> must throw.
  {
    auto f = make_box_fixture({0.2f, -0.2f, -0.1f, 0.16f, -0.03f, 0.17f});
    bool threw = false;
    std::string what;
    try {
      const auto plan = chains::Prep(f->suit, f->objects, "", f->maps, f->chan2id, f->body, false);
      CK(plan.has_value());
      if (plan) (void)chains::Build(*plan, f->objects, f->geos, f->bind4, f->chan2id, f->body, f->maps, false);
    } catch (const std::exception& e) {
      threw = true;
      what = e.what();
    }
    CKF(threw && what.find("invalid box") != std::string::npos && what.find("bounds") != std::string::npos,
        "inverted typ==1 box bounds must throw invalid box bounds (got '%s')", what.c_str());
  }

  // Case 3: NaN bound -> must throw.
  {
    auto f = make_box_fixture({std::numeric_limits<float>::quiet_NaN(), 0.2f, -0.1f, 0.16f, -0.03f, 0.17f});
    bool threw = false;
    std::string what;
    try {
      const auto plan = chains::Prep(f->suit, f->objects, "", f->maps, f->chan2id, f->body, false);
      CK(plan.has_value());
      if (plan) (void)chains::Build(*plan, f->objects, f->geos, f->bind4, f->chan2id, f->body, f->maps, false);
    } catch (const std::exception& e) {
      threw = true;
      what = e.what();
    }
    CKF(threw && what.find("invalid box") != std::string::npos && what.find("bounds") != std::string::npos,
        "NaN typ==1 box bound must throw invalid box bounds (got '%s')", what.c_str());
  }
}

// Kind-1 chain vertex-anchor remapping (rec[2] = anchor_obj, rec[0x44] = 0x80000000 | (decl<<24) | byte_off).
// Runtime sub_82338668 reads (x, y, z) from object rec[2], decl ((w44>>24)&0x7F), byte offset (w44&0xFFFFFF) into
// the chain's pivot each frame. Unremapped DOAX2 rec[2] / rec[0x44] dereferences NULL on non-writable decls (crash on
// Kasumi sailor uniform vks_sk_f and latent on all 5 sailor uniforms).
void TestChainVertexAnchorRemap() {
  Group("chain_vertex_anchor_remap");
  auto make_anchor_fixture = [&](uint8_t src_anc_obj, uint32_t src_w44, bool anchor_skinned, bool anchor_writable_geo,
                                 bool frame_mismatch) {
    auto f = MakeChainFixture();
    // Add rigid object 3 as bone 0's DOA4 chest (different from DOAX2 anc_obj=2) and bind4[3].
    f->chan2id.Set(0x9000, 3);
    f->bind4.Set(3, {0.0, 0.94, 0.003});
    f->suit.geo[2].decls.push_back(StrideDecl(0x20));

    auto mk_part = [&](int tag) {
      f->parts.push_back(std::make_unique<core::Part>());
      f->parts.back()->index = tag;
      return f->parts.back().get();
    };
    core::Part* dummy = mk_part(10);
    dummy->owner = 3;
    core::Part* anc = mk_part(11);
    anc->has_model = true;
    anc->model = &f->suit;
    anc->obj_id = 2;
    anc->decl_index = 0;
    anc->owner = anchor_skinned ? 1 : (frame_mismatch ? 2 : 3);
    for (int i = 0; i < 5; ++i) {
      const core::Vec3 p{0.01 * i, 0.30 + 0.02 * i, 0.10 + 0.01 * i};
      anc->srcv.push_back({p, {}});
      anc->verts.push_back({{p[0] + 0.005, p[1] + 0.01, p[2] + 0.02}, {}});
    }
    anc->has_srcv = true;

    if (anchor_skinned) {
      f->objects[1]->ps.push_back(anc);
      f->objects.push_back(core::Object{{dummy}, {}});
    } else if (frame_mismatch) {
      f->objects[2]->ps.push_back(anc);
      f->objects.push_back(core::Object{{dummy}, {}});
    } else {
      f->objects.push_back(core::Object{{dummy, anc}, {}});
    }

    f->geos.resize(4);
    tpr::Decl anc_decl = StrideDecl(0x38);  // expanded DOA4 stride != DOAX2 0x20
    anc_decl.head[8] = anchor_writable_geo ? 1u : 0u;
    if (anchor_skinned) {
      f->geos[1].decls.push_back(anc_decl);
      f->geos[3].decls = {StrideDecl(0x14), StrideDecl(0x18)};
    } else if (frame_mismatch) {
      f->geos[2].decls.push_back(anc_decl);
      f->geos[3].decls = {StrideDecl(0x14), StrideDecl(0x18)};
    } else {
      // kk=0 dummy, kk=1 anc (stride 0x38), kk=2 chain part P (moved by Prep from o1 to o3)
      f->geos[3].decls = {StrideDecl(0x14), anc_decl, StrideDecl(0x18)};
    }

    // Patch both kind-1 records in kChainCatHex (at base+0x20 = 0x90 and base+0x90 = 0x100):
    // set rec[2] = src_anc_obj, rec[3] = 1, rec[0x14..0x1F] = 0, rec[0x44] = src_w44.
    core::Bytes cat = *f->suit.cat;
    auto put_u32 = [&](size_t o, uint32_t v) {
      cat[o] = uint8_t(v >> 24);
      cat[o + 1] = uint8_t(v >> 16);
      cat[o + 2] = uint8_t(v >> 8);
      cat[o + 3] = uint8_t(v);
    };
    for (size_t r : {size_t(0x70 + 0x20), size_t(0x70 + 0x90)}) {
      cat[r + 2] = src_anc_obj;
      cat[r + 3] = 1;
      for (size_t k = 0; k < 3; ++k) put_u32(r + 0x14 + 4 * k, 0);
      put_u32(r + 0x44, src_w44);
    }
    f->suit.cat = std::make_shared<const core::Bytes>(std::move(cat));
    return std::pair{std::move(f), anc};
  };

  // Case 1: valid remap — DOAX2 obj 2, decl 0, vi=3 (off=0x60) -> DOA4 oid 3, kk=1, vi=3 (off=0xA8).
  {
    auto [f, anc] = make_anchor_fixture(2, 0x80000000u | (3u * 0x20u), false, true, false);
    std::string what;
    std::vector<uint8_t> sec;
    std::optional<chains::Plan> plan;
    try {
      plan = chains::Prep(f->suit, f->objects, "", f->maps, f->chan2id, f->body, false);
      if (plan) sec = chains::Build(*plan, f->objects, f->geos, f->bind4, f->chan2id, f->body, f->maps, false);
    } catch (const std::exception& e) {
      what = e.what();
    }
    CKF(what.empty() && plan.has_value() && plan->size() == 2 && !sec.empty(),
        "valid anchor remap failed: '%s'", what.c_str());
    if (what.empty() && plan.has_value() && plan->size() == 2 && !sec.empty()) {
      CKF(anc->writable, "Prep must mark anchor part writable");
      const core::Vec3 want_anchor = anc->verts[3].pos;
      const core::Vec3 got_anchor = (*plan)[0].p->chain_anchor;
      CKF(got_anchor[0] == want_anchor[0] && got_anchor[1] == want_anchor[1] && got_anchor[2] == want_anchor[2],
          "chain_anchor should equal anchor vertex pos");
      const core::Vec3 b4 = f->bind4.At(3);
      const uint32_t want_w44 = 0x80000000u | (1u << 24) | (3u * 0x38u);
      for (size_t i = 0; i < 2; ++i) {
        const size_t r = BeU32(sec, 8 * i + 4);
        CKF(r + 0x68 <= sec.size(), "rec %zu out of bounds", i);
        if (r + 0x68 <= sec.size()) {
          CKF(sec[r + 2] == 3, "rec %zu: rec[2]=%u, want 3", i, unsigned(sec[r + 2]));
          CKF(sec[r + 3] == 1, "rec %zu: rec[3]=%u, want 1", i, unsigned(sec[r + 3]));
          const uint32_t got_w44 = BeU32(sec, r + 0x44);
          CKF(got_w44 == want_w44, "rec %zu: rec[0x44]=0x%08x, want 0x%08x", i, got_w44, want_w44);
          for (int k = 0; k < 3; ++k) {
            const float got_p = std::bit_cast<float>(BeU32(sec, r + 0x14 + 4 * k));
            const float want_p = static_cast<float>(want_anchor[k] - b4[k]);
            CKF(got_p == want_p, "rec %zu piv[%d]=%.7f want %.7f", i, k, got_p, want_p);
          }
        }
      }
    }
  }

  // Case 2: missing anchor object -> throws.
  {
    auto [f, anc] = make_anchor_fixture(99, 0x80000060u, false, true, false);
    bool threw = false;
    std::string what;
    try {
      (void)chains::Prep(f->suit, f->objects, "", f->maps, f->chan2id, f->body, false);
    } catch (const std::exception& e) {
      threw = true;
      what = e.what();
    }
    CKF(threw && what.find("chain anchor") != std::string::npos, "missing anchor must throw (got '%s')", what.c_str());
  }

  // Case 3: anchor on skinned object -> throws.
  {
    auto [f, anc] = make_anchor_fixture(2, 0x80000060u, true, true, false);
    bool threw = false;
    std::string what;
    try {
      (void)chains::Prep(f->suit, f->objects, "", f->maps, f->chan2id, f->body, false);
    } catch (const std::exception& e) {
      threw = true;
      what = e.what();
    }
    CKF(threw && what.find("chain anchor") != std::string::npos, "skinned anchor must throw (got '%s')", what.c_str());
  }

  // Case 4: misaligned anchor offset -> throws.
  {
    auto [f, anc] = make_anchor_fixture(2, 0x80000004u, false, true, false);
    bool threw = false;
    std::string what;
    try {
      (void)chains::Prep(f->suit, f->objects, "", f->maps, f->chan2id, f->body, false);
    } catch (const std::exception& e) {
      threw = true;
      what = e.what();
    }
    CKF(threw && what.find("chain anchor") != std::string::npos, "misaligned anchor must throw (got '%s')", what.c_str());
  }

  // Case 5: out-of-range anchor vertex -> throws.
  {
    auto [f, anc] = make_anchor_fixture(2, 0x80000000u | (9u * 0x20u), false, true, false);
    bool threw = false;
    std::string what;
    try {
      (void)chains::Prep(f->suit, f->objects, "", f->maps, f->chan2id, f->body, false);
    } catch (const std::exception& e) {
      threw = true;
      what = e.what();
    }
    CKF(threw && what.find("chain anchor") != std::string::npos, "OOB anchor vertex must throw (got '%s')", what.c_str());
  }

  // Case 6: anchor object differs from chain frame -> throws.
  {
    auto [f, anc] = make_anchor_fixture(2, 0x80000060u, false, true, true);
    bool threw = false;
    std::string what;
    try {
      (void)chains::Prep(f->suit, f->objects, "", f->maps, f->chan2id, f->body, false);
    } catch (const std::exception& e) {
      threw = true;
      what = e.what();
    }
    CKF(threw && what.find("chain anchor") != std::string::npos, "frame-mismatched anchor must throw (got '%s')", what.c_str());
  }

  // Case 7: anchor decl not writable in geos -> Build throws.
  {
    auto [f, anc] = make_anchor_fixture(2, 0x80000060u, false, false, false);
    bool threw = false;
    std::string what;
    try {
      const auto plan = chains::Prep(f->suit, f->objects, "", f->maps, f->chan2id, f->body, false);
      if (plan) (void)chains::Build(*plan, f->objects, f->geos, f->bind4, f->chan2id, f->body, f->maps, false);
    } catch (const std::exception& e) {
      threw = true;
      what = e.what();
    }
    CKF(threw && what.find("chain anchor") != std::string::npos, "non-writable anchor decl must throw (got '%s')", what.c_str());
  }
}

void TestChestColliderRetarget() {
  Group("chest_collider_retarget");
  // Build a minimal synthetic MULTI_CLOTH (1 CLOTH_DATA, root_bone = 0, 1 node, 1 FIX_GRID pin, 1 GRID_WRITE, and
  // 5 colliders covering bone 0 [t=2, t=4, t=9 p0, t=9 p1], bone 23 [bust], and bone 2 [hips]).
  std::vector<uint8_t> cat(0x400, 0);
  auto put_str = [&](size_t o, const char* s) { std::memcpy(cat.data() + o, s, std::strlen(s)); };
  auto put_u32 = [&](size_t o, uint32_t v) {
    cat[o] = uint8_t(v >> 24);
    cat[o + 1] = uint8_t(v >> 16);
    cat[o + 2] = uint8_t(v >> 8);
    cat[o + 3] = uint8_t(v);
  };
  auto put_f32 = [&](size_t o, float v) { put_u32(o, std::bit_cast<uint32_t>(v)); };

  const size_t mc = 0x20;
  const size_t C = mc + 0x40;
  put_str(mc, "MULTI_CLOTH");
  put_u32(mc + 0x10, 2);      // ver
  put_u32(mc + 0x18, 1);      // count
  put_u32(mc + 0x1C, 0x30);   // table
  put_u32(mc + 0x30, uint32_t(C - mc));

  const size_t hdr = C + 0x40;    // root_bone at hdr + 0x30 = 0
  const size_t gd = C + 0x80;     // GRID_DATA (1 node at base = gd + 0x20)
  const size_t fg = C + 0xE0;     // FIX_GRID (1 pin at fg + 0x30)
  const size_t gw = C + 0x140;    // GRID_WRITE (1 node + 1 write)
  const size_t col = C + 0x180;   // 5 colliders * 0x70 bytes = 0x230 -> end at C + 0x3B0
  const size_t end_off = C + 0x3B0;
  cat.resize(end_off, 0);

  put_str(C, "CLOTH_DATA");
  put_u32(C + 0x14, uint32_t(end_off - C));  // name/end base
  put_u32(C + 0x18, 0);                      // name len
  put_u32(C + 0x20, uint32_t(hdr - C));
  put_u32(C + 0x24, uint32_t(gd - C));
  put_u32(C + 0x2C, uint32_t(fg - C));
  put_u32(C + 0x30, uint32_t(gw - C));
  put_u32(C + 0x38, uint32_t(col - C));
  put_u32(hdr + 0x30, 0);  // root_bone = 0

  put_str(gd, "GRID_DATA");
  put_u32(gd + 0x14, 0x10);
  put_u32(gd + 0x20, 0x20);
  put_u32(gd + 0x24, 1);
  // Node 0 at gd + 0x20: (0.0, 0.05, 0.08), w=1.0, spring count=0
  put_f32(gd + 0x20, 0.0f);
  put_f32(gd + 0x24, 0.05f);
  put_f32(gd + 0x28, 0.08f);
  put_f32(gd + 0x2C, 1.0f);

  put_str(fg, "FIX_GRID");
  put_u32(fg + 0x10, 1);     // form 1
  put_u32(fg + 0x14, 0x30);  // entries offset
  put_u32(fg + 0x18, 0x30);
  put_u32(fg + 0x1C, 1);     // count
  put_f32(fg + 0x30, 0.0f);
  put_f32(fg + 0x34, 0.05f);
  put_f32(fg + 0x38, 0.08f);
  put_u32(fg + 0x40, 0);     // bone 0
  put_u32(fg + 0x44, 0x20);  // node 0 offset in gd

  put_str(gw, "GRID_WRITE");
  put_u32(gw + 0x14, 0x30);
  put_u32(gw + 0x18, 1);  // DOAX2 obj 1
  put_u32(gw + 0x20, 1);
  put_u32(gw + 0x24, 1);
  put_u32(gw + 0x28, 0);
  put_u32(gw + 0x30, 0x80000000u);  // node 0
  put_u32(gw + 0x34, 0x00000000u);  // decl 0, off 0

  auto add_col = [&](size_t idx, int32_t t, int32_t b, core::Vec3 p0, int32_t b2, core::Vec3 p1, bool has_next) {
    const size_t at = col + idx * 0x70;
    put_u32(at + 0x00, static_cast<uint32_t>(t));
    put_u32(at + 0x04, static_cast<uint32_t>(b));
    put_u32(at + 0x08, has_next ? uint32_t((idx + 1) * 0x70) : 0u);
    put_f32(at + 0x30, static_cast<float>(p0[0]));
    put_f32(at + 0x34, static_cast<float>(p0[1]));
    put_f32(at + 0x38, static_cast<float>(p0[2]));
    put_f32(at + 0x3C, 0.19f);
    put_f32(at + 0x40, 0.11f);
    put_f32(at + 0x44, 0.13f);
    put_f32(at + 0x48, 0.08f);
    put_f32(at + 0x50, static_cast<float>(p1[0]));
    put_f32(at + 0x54, static_cast<float>(p1[1]));
    put_f32(at + 0x58, static_cast<float>(p1[2]));
    put_u32(at + 0x60, static_cast<uint32_t>(b2));
    put_f32(at + 0x64, 0.08f);
  };
  add_col(0, 2, 0, {0.0, 0.225, 0.0}, 0, {0.0, 0.0, 0.0}, true);
  add_col(1, 4, 0, {0.0, 0.070, 0.015}, 0, {0.0, 0.0, 0.0}, true);
  add_col(2, 9, 0, {0.010, 0.070, 0.010}, 23, {0.050, 0.005, 0.002}, true);
  add_col(3, 9, 23, {0.040, 0.010, 0.020}, 0, {0.020, -0.010, 0.022}, true);
  add_col(4, 4, 2, {0.0, -0.050, 0.0}, 0, {0.0, 0.0, 0.0}, false);

  core::Model suit;
  suit.name = "synth_chest_cloth";
  suit.cat = std::make_shared<const core::Bytes>(cat);
  const core::Vec3 j0_x2{0.0, 0.230, 0.0};
  const core::Vec3 own4{0.0, 0.185, 0.005};
  suit.joint.Set(1, j0_x2);
  suit.geo.resize(2);
  suit.geo[1].decls.push_back(StrideDecl(0x20));

  core::Maps maps;
  // Map chest: scale Y by 1.05 around j0_x2 and shift to (0.0, 0.215, 0.002)
  maps.maps.Set(0, Seg(j0_x2, {0.0, 0.215, 0.002}, 1, 1.05));
  core::PyDict<int64_t, core::Vec3> bind4;
  bind4.Set(0, own4);

  core::Part part;
  part.model = &suit;
  part.obj_id = 1;
  part.decl_index = 0;
  part.has_srcv = true;
  const core::Vec3 v_x2{0.0 + j0_x2[0], 0.05 + j0_x2[1], 0.08 + j0_x2[2]};
  const core::Vec3 v_d4 = maps.At(0)(v_x2);
  part.srcv.push_back({v_x2, {{0, 1.0}}});
  part.verts.push_back({v_d4, {}});

  cloth::SheetSpec sh;
  sh.off = static_cast<int64_t>(C);
  sh.obj = 1;
  sh.where.Set(0, cloth::WhereEntry{0, 0, &part});
  cloth::Spec spec;
  spec.mc = static_cast<int64_t>(mc);
  spec.owner = 0;
  spec.sheets.push_back(sh);

  std::vector<tpr::ObjGeo> geos(1);
  geos[0].decls.push_back(StrideDecl(0x30));
  const std::optional<std::array<double, 2>> peak = std::array<double, 2>{0.10, 0.12};
  const core::Vec3 bust_org{0.0, (*peak)[0] - 0.005, (*peak)[1] - 0.015 - 0.08 - 0.01};

  auto rd_v3 = [](const std::vector<uint8_t>& b, size_t o) -> core::Vec3 {
    return {std::bit_cast<float>(BeU32(b, o)), std::bit_cast<float>(BeU32(b, o + 4)),
            std::bit_cast<float>(BeU32(b, o + 8))};
  };
  auto near_v3 = [](const core::Vec3& a, const core::Vec3& b) {
    return std::fabs(a[0] - b[0]) < 1e-6 && std::fabs(a[1] - b[1]) < 1e-6 && std::fabs(a[2] - b[2]) < 1e-6;
  };
  auto exp_retarget = [&](const core::Vec3& x) -> core::Vec3 {
    const core::Vec3 c4 = maps.At(0)({x[0] + j0_x2[0], x[1] + j0_x2[1], x[2] + j0_x2[2]});
    return {static_cast<float>(c4[0] - own4[0]), static_cast<float>(c4[1] - own4[1]),
            static_cast<float>(c4[2] - own4[2])};
  };

  // Without chest_joint_x2: bone-0 colliders keep raw DOAX2 coords; bone-23 gets bust_org shift.
  const auto blob_off = cloth::BuildCloth(suit, spec, geos, bind4, maps, nullptr, peak, nullptr);
  const size_t c_rel = (C - mc) + 0x180;
  CK(near_v3(rd_v3(blob_off, c_rel + 0 * 0x70 + 0x30), {0.0, 0.225, 0.0}));
  CK(near_v3(rd_v3(blob_off, c_rel + 2 * 0x70 + 0x30), {0.010, 0.070, 0.010}));
  CK(near_v3(rd_v3(blob_off, c_rel + 2 * 0x70 + 0x50),
             {0.050 + bust_org[0], 0.005 + bust_org[1], 0.002 + bust_org[2]}));

  // With chest_joint_x2: original bone-0 points retarget via maps.At(0), bone-23 still gets bust_org ONLY (no
  // double-shift), and bone-2 stays untouched.
  const auto blob_on = cloth::BuildCloth(suit, spec, geos, bind4, maps, nullptr, peak, &j0_x2);
  CK(near_v3(rd_v3(blob_on, c_rel + 0 * 0x70 + 0x30), exp_retarget({0.0, 0.225, 0.0})));
  CK(near_v3(rd_v3(blob_on, c_rel + 1 * 0x70 + 0x30), exp_retarget({0.0, 0.070, 0.015})));
  CK(near_v3(rd_v3(blob_on, c_rel + 2 * 0x70 + 0x30), exp_retarget({0.010, 0.070, 0.010})));
  CK(near_v3(rd_v3(blob_on, c_rel + 2 * 0x70 + 0x50),
             {0.050 + bust_org[0], 0.005 + bust_org[1], 0.002 + bust_org[2]}));
  CK(BeU32(blob_on, c_rel + 2 * 0x70 + 0x60) == 0u);  // bone 23 rewritten to 0 by MoveBustColliders
  CK(near_v3(rd_v3(blob_on, c_rel + 3 * 0x70 + 0x30),
             {0.040 + bust_org[0], 0.010 + bust_org[1], 0.020 + bust_org[2]}));
  CK(BeU32(blob_on, c_rel + 3 * 0x70 + 0x04) == 0u);
  CK(near_v3(rd_v3(blob_on, c_rel + 3 * 0x70 + 0x50), exp_retarget({0.020, -0.010, 0.022})));
  CK(near_v3(rd_v3(blob_on, c_rel + 4 * 0x70 + 0x30), {0.0, -0.050, 0.0}));  // bone 2 untouched

  // kX046, WaistOrigin: a bone-23 (waist) point goes through DOAX2's waist joint and maps.At(40) into the chest frame,
  // so the collider sits at the converted waist; no bust peak is needed. Bones 0 and 2 stay as above.
  const cloth::WaistOrigin waist{{0.0, 0.100, -0.010}, own4};
  maps.maps.Set(40, Seg(waist.waist_x2, {0.0, 0.085, -0.020}, 1, 0.95));
  auto exp_waist = [&](const core::Vec3& x) -> core::Vec3 {
    return {x[0] - own4[0], 0.085 + 0.95 * x[1] - own4[1], -0.020 + x[2] - own4[2]};
  };
  const auto blob_waist =
      cloth::BuildCloth(suit, spec, geos, bind4, maps, nullptr, std::nullopt, &j0_x2, false, &waist);
  const core::Vec3 w2 = rd_v3(blob_waist, c_rel + 2 * 0x70 + 0x50), w3 = rd_v3(blob_waist, c_rel + 3 * 0x70 + 0x30);
  CKF(near_v3(w2, exp_waist({0.050, 0.005, 0.002})), "waist p1 %.5f %.5f %.5f", w2[0], w2[1], w2[2]);
  CKF(near_v3(w3, exp_waist({0.040, 0.010, 0.020})), "waist p0 %.5f %.5f %.5f", w3[0], w3[1], w3[2]);
  CK(BeU32(blob_waist, c_rel + 2 * 0x70 + 0x60) == 0u && BeU32(blob_waist, c_rel + 3 * 0x70 + 0x04) == 0u);
  CK(near_v3(rd_v3(blob_waist, c_rel + 2 * 0x70 + 0x30), exp_retarget({0.010, 0.070, 0.010})));
  CK(near_v3(rd_v3(blob_waist, c_rel + 4 * 0x70 + 0x30), {0.0, -0.050, 0.0}));

  // With extend_back_collider: place the cloth node on the center back (z_local = -0.088 after map -> target_zb =
  // -0.086); col[1] (bone-0 central ellipsoid: c.z=0.015, h.z=0.080, front=+0.095, back=-0.065) extends -Z only to
  // -0.086 while +Z front stays +0.095, and bone-2 col[4] stays untouched.
  put_f32(gd + 0x28, -0.085f);
  put_f32(fg + 0x38, -0.085f);
  suit.cat = std::make_shared<const core::Bytes>(cat);
  const core::Vec3 vb_x2{0.0 + j0_x2[0], 0.05 + j0_x2[1], -0.085 + j0_x2[2]};
  part.srcv[0] = {vb_x2, {{0, 1.0}}};
  part.verts[0] = {maps.At(0)(vb_x2), {}};
  const auto blob_ext = cloth::BuildCloth(suit, spec, geos, bind4, maps, nullptr, peak, nullptr, true);
  const core::Vec3 c1_ext = rd_v3(blob_ext, c_rel + 1 * 0x70 + 0x30);
  const core::Vec3 h1_ext = rd_v3(blob_ext, c_rel + 1 * 0x70 + 0x40);
  CKF(std::fabs((c1_ext[2] - h1_ext[2]) - (-0.086)) < 1e-5, "back z_back %.6f", c1_ext[2] - h1_ext[2]);
  CKF(std::fabs((c1_ext[2] + h1_ext[2]) - 0.095) < 1e-5, "front z_front %.6f", c1_ext[2] + h1_ext[2]);
  CK(near_v3(rd_v3(blob_ext, c_rel + 4 * 0x70 + 0x30), {0.0, -0.050, 0.0}));
}

void TestDoax2Kind2Sheets() {
  Group("doax2_kind2_sheets");
  auto f = MakeChainFixture();
  // Add DOAX2/DOA4 thigh/knee joints + maps for virtual thigh kind-7 shape retargeting (bones 130/134).
  f->body.joint.Set(14, {-0.08, 0.85, 0.0});
  f->body.joint.Set(17, {-0.08, 0.45, 0.0});
  f->body.joint.Set(33, {0.08, 0.85, 0.0});
  f->body.joint.Set(36, {0.08, 0.45, 0.0});
  f->maps.maps.Set(14, Seg({-0.08, 0.85, 0.0}, {-0.085, 0.88, 0.005}, 1, 0.95));
  f->maps.maps.Set(33, Seg({0.08, 0.85, 0.0}, {0.085, 0.88, 0.005}, 1, 0.95));
  f->chan2id.Set(0x9006, 3);
  f->chan2id.Set(0x9007, 4);
  f->chan2id.Set(0x900C, 5);
  f->chan2id.Set(0x900D, 6);
  f->bind4.Set(3, {-0.085, 0.88, 0.005});
  f->bind4.Set(4, {-0.085, 0.50, 0.005});
  f->bind4.Set(5, {0.085, 0.88, 0.005});
  f->bind4.Set(6, {0.085, 0.50, 0.005});

  // Add suit objects 7 (closed 4x2 pleated skirt, rigid on o2=hips) and 9 (open 3x2 collar flap on skinned o1 ->
  // moved to rigid o0=chest by PrepSheets, bust cleared).
  f->suit.geo.resize(10);
  f->suit.geo[7].decls.push_back(StrideDecl(0x20));
  f->suit.geo[9].decls.push_back(StrideDecl(0x20));

  auto add_part = [&](int tag, int64_t src_obj, int64_t owner, std::vector<core::Vec3> pts, bool with_bust) {
    f->parts.push_back(std::make_unique<core::Part>());
    core::Part* p = f->parts.back().get();
    p->index = tag;
    p->has_model = true;
    p->model = &f->suit;
    p->obj_id = src_obj;
    p->decl_index = 0;
    p->owner = owner;
    for (const auto& pt : pts) {
      core::Weights w;
      w.Put(owner, 1.0);
      p->verts.push_back({pt, w});
    }
    if (with_bust) {
      p->bust = std::make_pair(std::vector<core::Vec3>(pts.size(), {0.0, -0.01, 0.0}),
                               std::vector<core::Vec3>(pts.size(), {0.0, 0.01, 0.0}));
      p->h4 = std::vector<std::array<double, 4>>(pts.size(), {0.5, 0.5, 0.0, 0.0});
    }
    f->objects[static_cast<size_t>(owner)]->ps.push_back(p);
    return p;
  };

  // Closed 4x2 skirt around bind4[2] = (0, 1.31, -0.002); 2 members per node (16 verts total).
  const core::Vec3 H2 = f->bind4.At(2);
  std::vector<core::Vec3> sk_pts;
  const double xs[4] = {0.0, 0.12, 0.0, -0.12};
  const double zs[4] = {0.10, 0.0, -0.10, 0.0};
  for (int col = 0; col < 4; ++col) {
    for (int row = 0; row < 2; ++row) {
      const double y = 0.04 - 0.05 * row;
      const double scale = 1.0 + 0.1 * row;
      const core::Vec3 outer{H2[0] + xs[col] * scale, H2[1] + y, H2[2] + zs[col] * scale};
      const core::Vec3 inner{outer[0] + 0.004, outer[1], outer[2] + 0.003};
      if (col % 2 == 0) {
        sk_pts.push_back(outer);
        sk_pts.push_back(inner);
      } else {
        sk_pts.push_back(inner);
        sk_pts.push_back(outer);
      }
    }
  }
  core::Part* p_skirt = add_part(10, 7, 2, sk_pts, false);

  // Open 3x2 collar flap on skinned object 1 (bone 0 = chest, bind4[0] = (0, 0.94, 0.003)).
  const core::Vec3 H0 = f->bind4.At(0);
  std::vector<core::Vec3> fl_pts;
  for (int col = 0; col < 3; ++col) {
    for (int row = 0; row < 2; ++row) {
      fl_pts.push_back({H0[0] + (-0.06 + 0.06 * col), H0[1] + (0.16 - 0.04 * row), H0[2] - 0.08});
    }
  }
  core::Part* p_flap = add_part(11, 9, 1, fl_pts, true);

  // Build two synthetic DOAX2 kind-2 sheets and append them into a DOAX2 tdpack .cat alongside the existing kind-1 chains.
  sheet::Kind2Sheet s0;
  s0.ring = 0;
  s0.axis = 1;
  s0.bone = 2;
  s0.obj = 7;
  s0.cols = 4;
  s0.segs = 2;
  s0.split = 255;
  s0.flags = 0x80;
  s0.lateral = {0.1, 0.1};
  s0.segment = {0.05, 0.05, 0.05, 0.05};
  s0.angle = {0, 16384, -32768, -16384};
  s0.anchor = {{0, 0.09, 0.09}, {0.11, 0.09, 0}, {0, 0.09, -0.09}, {-0.11, 0.09, 0}};
  for (int col = 0; col < 4; ++col) {
    for (int row = 0; row < 2; ++row) {
      if (col % 2 == 0)
        s0.offsets.push_back({{0.0, 0.0, 0.0}, {0.004, 0.0, 0.003}});
      else
        s0.offsets.push_back({{0.004, 0.0, 0.003}, {0.0, 0.0, 0.0}});
    }
  }
  for (uint32_t vi = 0; vi < 16; ++vi) s0.map_words.push_back(vi * 0x20u);
  s0.shapes = {
      {0, 2, {1.0, 0.0, 0.0, 0.05, 0.02, 0.12}},
      {23, 4, {0.0, 0.01, 0.01, 0.13, 0.11, 0.09}},          // DOAX2-only bone 23: must be dropped!
      {2, 4, {0.0, 0.01, 0.01, 0.14, 0.16, 0.10}},
      {130, 7, {0.003, 0.017, 0.100, 0.120, 0.002, 0.350}},  // [lx, ly, r0, r1, z0, z1]
      {134, 7, {-0.003, 0.017, 0.100, 0.120, 0.002, 0.350}},
  };

  sheet::Kind2Sheet s1;
  s1.ring = 1;
  s1.axis = 1;
  s1.bone = 0;
  s1.b3 = 1;
  s1.obj = 9;
  s1.cols = 3;
  s1.segs = 2;
  s1.split = 255;
  s1.flags = 0;
  s1.lateral = {0.06, 0.06};
  s1.segment = {0.04, 0.04, 0.04};
  s1.angle = {24000, -32768, -24000};
  s1.anchor = {{-0.06, 0.20, -0.08}, {0.0, 0.20, -0.08}, {0.06, 0.20, -0.08}};
  for (uint32_t vi = 0; vi < 6; ++vi) s1.map_words.push_back(vi * 0x20u);
  s1.shapes = {{0, 2, {0.0, 0.01, 0.13, 0.10, -0.07, 0.07}}};

  // Construct a DOAX2 tdpack .cat at +0x20 (base = 0x70) with 2 kind-1 chains (from kChainCatHex) + 2 kind-2 sheets.
  // Keep kChainCatHex's existing directory shifted down cleanly by appending sheets into a fresh tdpack section.
  std::vector<uint8_t> x2cat(0x70 + 0x20, 0);
  x2cat[11] = 0x20;
  std::memcpy(x2cat.data() + 0x20, "tdpack", 6);
  const size_t base = 0x70;
  auto put_u32_cat = [&](size_t o, uint32_t v) {
    x2cat[o] = uint8_t(v >> 24);
    x2cat[o + 1] = uint8_t(v >> 16);
    x2cat[o + 2] = uint8_t(v >> 8);
    x2cat[o + 3] = uint8_t(v);
  };
  auto pad16_cat = [&]() { x2cat.resize(x2cat.size() + (16 - x2cat.size() % 16) % 16, 0); };
  pad16_cat();
  const uint32_t off0 = static_cast<uint32_t>(x2cat.size() - base);
  const auto b0 = sheet::EncodeSheet(s0, off0);
  x2cat.insert(x2cat.end(), b0.begin(), b0.end());
  pad16_cat();
  const uint32_t off1 = static_cast<uint32_t>(x2cat.size() - base);
  const auto b1 = sheet::EncodeSheet(s1, off1);
  x2cat.insert(x2cat.end(), b1.begin(), b1.end());
  pad16_cat();
  x2cat[base + 0] = 2;
  put_u32_cat(base + 4, off0);
  x2cat[base + 8] = 2;
  put_u32_cat(base + 12, off1);
  x2cat[base + 16] = 0xFF;

  // Test ReadDoax2Sheets + PrepSheets + BuildSection (combining chains from kChainCatHex + sheets from x2cat) + MergeHead.
  const auto chain_plan = chains::Prep(f->suit, f->objects, "", f->maps, f->chan2id, f->body, false);
  CK(chain_plan.has_value() && chain_plan->size() == 2);

  f->suit.cat = std::make_shared<const core::Bytes>(x2cat);
  const auto sheet_plan = chains::PrepSheets(f->suit, f->objects, f->chan2id);
  CK(sheet_plan.has_value() && sheet_plan->size() == 2);
  CK(p_skirt->writable && p_skirt->owner == 2);
  CK(p_flap->writable && p_flap->owner == 0 && !p_flap->bust.has_value() && !p_flap->h4.has_value());
  CK(f->objects[0]->ps.back() == p_flap);
  CK(p_flap->verts[0].w4.items().size() == 1 && p_flap->verts[0].w4.items()[0].first == 0 &&
     p_flap->verts[0].w4.items()[0].second == 1.0);

  // Set writable geos matching objects[0]->ps = {Q2, P, p_flap} and objects[2]->ps = {N, p_skirt}.
  tpr::Decl d_skirt = StrideDecl(0x38);
  d_skirt.head[8] = 1;
  tpr::Decl d_flap = StrideDecl(0x34);
  d_flap.head[8] = 1;
  f->geos[0].decls.resize(f->objects[0]->ps.size() - 1);
  f->geos[0].decls.push_back(d_flap);
  f->geos[2].decls.resize(f->objects[2]->ps.size() - 1);
  f->geos[2].decls.push_back(d_skirt);

  const auto sec = chains::BuildSection(&*chain_plan, &*sheet_plan, f->objects, f->geos, f->bind4, f->chan2id,
                                        f->body, f->maps, false);
  // Directory must have 2 kind-1 + 2 kind-2 + 0xFF.
  CK(sec[0] == 1 && sec[8] == 1 && sec[16] == 2 && sec[24] == 2 && sec[32] == 0xFF);

  const auto d0 = sheet::DecodeSheetAt(sec, 0, 0);
  const auto d1 = sheet::DecodeSheetAt(sec, 0, 1);
  CK(d0.obj == 2 && d0.cols == 4 && d0.segs == 2 && d0.offsets.size() == 8);
  CK(d0.shapes.size() == 4);  // bone 23 dropped!
  for (const auto& sh : d0.shapes) CK(sh.bone != 23);
  // Check kind-7 param order: ly centered at 0, r0=0.100+0.008=0.108, r1 tapered to r0*0.94=0.10152, z0/z1 (~0.0019, 0.3325).
  CK(d0.shapes[2].bone == 130 && d0.shapes[2].kind == 7);
  CKF(std::fabs(d0.shapes[2].params[1]) < 1e-6, "kind-7 ly not centered: %.4f", d0.shapes[2].params[1]);
  CKF(std::fabs(d0.shapes[2].params[2] - 0.108) < 1e-4 && std::fabs(d0.shapes[2].params[3] - 0.10152) < 1e-4,
      "kind-7 radii wrong: r0=%.4f r1=%.4f", d0.shapes[2].params[2], d0.shapes[2].params[3]);
  CKF(std::fabs(d0.shapes[2].params[4] - 0.0019) < 1e-3 && std::fabs(d0.shapes[2].params[5] - 0.3325) < 1e-3,
      "kind-7 z-span wrong: z0=%.4f z1=%.4f", d0.shapes[2].params[4], d0.shapes[2].params[5]);
  // Verify map_words remapped to decl kk=1, stride 0x38.
  CK(d0.map_words.size() == 16 && d0.map_words[0] == (1u << 24) && d0.map_words[3] == ((1u << 24) | (3u * 0x38u)));
  // Open-strip sheet[1]: lateral must be ~0.06 (NOT ~0.12 wrapped col2->col0!), decl kk=2, stride 0x34.
  CK(d1.obj == 0 && d1.ring == 1 && d1.cols == 3 && d1.segs == 2);
  CKF(std::fabs(d1.lateral[0] - 0.06) < 1e-4 && std::fabs(d1.segment[0] - 0.04) < 1e-4,
      "open sheet derive wrong: lat=%.4f seg=%.4f", d1.lateral[0], d1.segment[0]);
  CK(d1.map_words.size() == 6 && d1.map_words[2] == ((2u << 24) | (2u * 0x34u)));

  // MergeHead with a Tina-style head section holding 5 directory slots (1 head + 4 free): must relocate BOTH kind-1
  // and kind-2 pointers cleanly!
  std::vector<uint8_t> head(8 * 6 + 16, 0);
  head[0] = 1;
  head[7] = 0x30;
  head[8] = 0xFF;
  std::vector<uint8_t> ref_cat(0x10 + 8 * 6, 0);
  ref_cat[11] = 0x10;
  for (int i = 0; i < 5; ++i) ref_cat[0x10 + 8 * i] = 1;
  ref_cat[0x10 + 8 * 5] = 0xFF;
  const auto merged = chains::MergeHead(head, sec, ref_cat);
  CK(merged[0] == 1 && merged[8] == 1 && merged[16] == 1 && merged[24] == 2 && merged[32] == 2 && merged[40] == 0xFF);
  const auto md0 = sheet::DecodeSheetAt(merged, 0, 0);
  const auto md1 = sheet::DecodeSheetAt(merged, 0, 1);
  CK(md0.obj == d0.obj && md0.map_words == d0.map_words && md0.shapes.size() == 4);
  CK(md1.obj == d1.obj && md1.map_words == d1.map_words && md1.shapes.size() == 1);

  // CullCoveredSleeveSkin: keep V-neck (|x|<0.085) and outer cuff overlap (|x|>=arm_keep_x), cull interior sleeve skin.
  {
    core::PartArena arena;
    std::vector<std::optional<core::Object>> objs(12);
    core::PyDict<int64_t, int64_t> c2i;
    c2i.Set(0x9108, 8);
    c2i.Set(0x9008, 9);
    core::Part* sh_skin = arena.New();
    sh_skin->model = &f->body;
    // 3 triangles: [0,1,2] neck (|x|=0.05), [3,4,5] interior (|x|=0.15), [6,7,8] cuff (|x|=0.24).
    const double xs[9] = {0.05, 0.06, 0.07, 0.14, 0.15, 0.16, 0.23, 0.24, 0.25};
    for (int i = 0; i < 9; ++i) sh_skin->verts.push_back(core::Vert{{xs[i], 0.40, -0.05}, {}});
    const uint16_t raw_ib[] = {0, 1, 2, 0xFFFF, 3, 4, 5, 0xFFFF, 6, 7, 8};
    for (uint16_t v : raw_ib) {
      sh_skin->ib.push_back(static_cast<uint8_t>(v >> 8));
      sh_skin->ib.push_back(static_cast<uint8_t>(v));
    }
    sh_skin->icount = static_cast<uint32_t>(std::size(raw_ib));
    tpr::Bytes mesh(0x40, 0);
    be::PackIntoU32(mesh, 0x10, 0);
    be::PackIntoU32(mesh, 0x14, sh_skin->icount);
    sh_skin->meshes.push_back(std::move(mesh));

    core::Part* sh_slv = arena.New();
    sh_slv->model = &f->suit;
    sh_slv->verts.push_back(core::Vert{{0.15, 0.40, -0.05}, {}});

    core::Part* arm_skin = arena.New();
    arm_skin->model = &f->body;
    arm_skin->verts.push_back(core::Vert{{0.25, 0.40, -0.05}, {}});

    core::Part* arm_cuff = arena.New();
    arm_cuff->model = &f->suit;
    arm_cuff->verts.push_back(core::Vert{{0.255, 0.40, -0.05}, {}});

    objs[8] = core::Object{{sh_skin, sh_slv}, {}};
    objs[9] = core::Object{{arm_skin, arm_cuff}, {}};
    chains::CullCoveredSleeveSkin(objs, c2i, f->body, f->suit);
    // 2 kept triangles (neck + cuff) -> 8 indices (2 * {a,b,c,0xFFFF}), interior tri [3,4,5] culled!
    CK(sh_skin->icount == 8 && sh_skin->ib.size() == 16);
    CK(core::U32(sh_skin->meshes[0], 0x10) == 0 && core::U32(sh_skin->meshes[0], 0x14) == 8);
    const auto out_ib = be::Reader(std::span<const uint8_t>(sh_skin->ib.data(), sh_skin->ib.size())).U16s(0, 8);
    CK(out_ib[0] == 0 && out_ib[1] == 1 && out_ib[2] == 2 && out_ib[3] == 0xFFFF);
    CK(out_ib[4] == 6 && out_ib[5] == 7 && out_ib[6] == 8 && out_ib[7] == 0xFFFF);
  }
}

void TestSailorKind2SheetsExact() {
  Group("sailor_kind2_sheets_exact");
  auto f = MakeChainFixture();
  // Add DOAX2 waist (40) + thigh/knee joints and maps so bone 23 waist ellipsoid ports onto DOA4 pelvis bone 2.
  f->body.joint.Set(40, {0.0, 1.00, 0.0});
  f->maps.maps.Set(40, Seg({0.0, 1.00, 0.0}, {0.0, 1.38, -0.002}, 1, 1.0));
  f->body.joint.Set(14, {-0.08, 0.85, 0.0});
  f->body.joint.Set(17, {-0.08, 0.45, 0.0});
  f->body.joint.Set(33, {0.08, 0.85, 0.0});
  f->body.joint.Set(36, {0.08, 0.45, 0.0});
  f->maps.maps.Set(14, Seg({-0.08, 0.85, 0.0}, {-0.085, 0.88, 0.005}, 1, 0.95));
  f->maps.maps.Set(33, Seg({0.08, 0.85, 0.0}, {0.085, 0.88, 0.005}, 1, 0.95));
  f->chan2id.Set(0x9006, 3);
  f->chan2id.Set(0x9007, 4);
  f->chan2id.Set(0x900C, 5);
  f->chan2id.Set(0x900D, 6);
  f->bind4.Set(3, {-0.085, 0.88, 0.005});
  f->bind4.Set(4, {-0.085, 0.50, 0.005});
  f->bind4.Set(5, {0.085, 0.88, 0.005});
  f->bind4.Set(6, {0.085, 0.50, 0.005});

  f->suit.geo.resize(10);
  f->suit.geo[7].decls.push_back(StrideDecl(0x20));
  f->suit.geo[9].decls.push_back(StrideDecl(0x20));
  // Christie-style doubled Hie translation on Obj 9: suit.joint[9].y = body.joint[0].y + 0.243.
  const core::Vec3 B0 = f->body.joint.At(0);
  const core::Vec3 B2 = f->body.joint.At(2);
  const core::Vec3 H0 = f->bind4.At(0);
  const core::Vec3 H2 = f->bind4.At(2);
  f->suit.joint.Set(9, {B0[0], B0[1] + 0.243, B0[2]});

  // Closed 4x2 pleated skirt on o2=hips with srcv populated, stretched DOA4 offsets/chords, unmapped top-ring
  // seam vertices at exact DOAX2 anchor, plus a 0.9 mm distractor vertex near col 0 to verify nearest-set matching.
  f->parts.push_back(std::make_unique<core::Part>());
  core::Part* p_skirt = f->parts.back().get();
  p_skirt->index = 10;
  p_skirt->has_model = true;
  p_skirt->model = &f->suit;
  p_skirt->obj_id = 7;
  p_skirt->decl_index = 0;
  p_skirt->owner = 2;
  p_skirt->has_srcv = true;
  const double xs[4] = {0.0, 0.10, 0.0, -0.10};
  const double zs[4] = {0.08, 0.0, -0.08, 0.0};
  for (int col = 0; col < 4; ++col) {
    for (int row = 0; row < 2; ++row) {
      const double sy = 0.04 - 0.05 * row;
      const double sc = 1.0 + 0.1 * row;
      const core::Vec3 s_out{B2[0] + xs[col] * sc, B2[1] + sy, B2[2] + zs[col] * sc};
      const core::Vec3 s_in{s_out[0] + 0.004, s_out[1], s_out[2] + 0.003};
      // Stretch DOA4 skirt by 1.2x laterally and 1.1x vertically, with stretched pleat offset (0.006, 0, 0.005).
      const core::Vec3 d_out{H2[0] + 1.2 * xs[col] * sc, H2[1] + 1.1 * sy, H2[2] + 1.2 * zs[col] * sc};
      const core::Vec3 d_in{d_out[0] + 0.006, d_out[1], d_out[2] + 0.005};
      core::Weights w;
      w.Put(2, 1.0);
      p_skirt->srcv.push_back({s_out, {}});
      p_skirt->verts.push_back({d_out, w});
      p_skirt->srcv.push_back({s_in, {}});
      p_skirt->verts.push_back({d_in, w});
    }
  }
  // Unmapped top-ring seam vertices (not at linear extrapolation; tucked 0.015 m inward at y = +0.08).
  const core::Vec3 seam_x2[4] = {
      {0.0, 0.08, 0.065}, {0.085, 0.08, 0.0}, {0.0, 0.08, -0.065}, {-0.085, 0.08, 0.0}};
  const core::Vec3 seam_d4[4] = {
      {0.0, 0.088, 0.078}, {0.102, 0.088, 0.0}, {0.0, 0.088, -0.078}, {-0.102, 0.088, 0.0}};
  for (int col = 0; col < 4; ++col) {
    core::Weights w;
    w.Put(2, 1.0);
    p_skirt->srcv.push_back({{B2[0] + seam_x2[col][0], B2[1] + seam_x2[col][1], B2[2] + seam_x2[col][2]}, {}});
    p_skirt->verts.push_back({{H2[0] + seam_d4[col][0], H2[1] + seam_d4[col][1], H2[2] + seam_d4[col][2]}, w});
  }
  // Add a nearby distractor vertex 0.9 mm away from seam_x2[0] whose DOA4 pos is shifted +5 mm in X.
  {
    core::Weights w;
    w.Put(2, 1.0);
    p_skirt->srcv.push_back({{B2[0] + seam_x2[0][0] + 0.0009, B2[1] + seam_x2[0][1], B2[2] + seam_x2[0][2]}, {}});
    p_skirt->verts.push_back({{H2[0] + seam_d4[0][0] + 0.005, H2[1] + seam_d4[0][1], H2[2] + seam_d4[0][2]}, w});
  }
  f->objects[2]->ps.push_back(p_skirt);

  // Christie-style skinned collar flap on o1 (pal non-empty), attach=true, floating +0.243 m too high before PrepSheets.
  f->parts.push_back(std::make_unique<core::Part>());
  core::Part* p_flap = f->parts.back().get();
  p_flap->index = 11;
  p_flap->has_model = true;
  p_flap->model = &f->suit;
  p_flap->obj_id = 9;
  p_flap->decl_index = 0;
  p_flap->owner = 1;
  p_flap->attach = core::AttachInfo{{}, {}, 1, {0.0, 0.0, 0.0}};
  p_flap->has_srcv = true;
  const core::Vec3 S9 = f->suit.joint.At(9);
  for (int col = 0; col < 3; ++col) {
    for (int row = 0; row < 2; ++row) {
      const core::Vec3 loc{-0.06 + 0.06 * col, 0.16 - 0.04 * row, -0.08};
      // Raw srcv was constructed with doubled suit.joint[9]: S9 + loc.
      p_flap->srcv.push_back({{S9[0] + loc[0], S9[1] + loc[1], S9[2] + loc[2]}, {}});
      // Pre-PrepSheets verts sit way too high (e.g. near neck/head +0.25 m above chest).
      core::Weights w;
      w.Put(1, 1.0);
      p_flap->verts.push_back({{H0[0] + loc[0], H0[1] + loc[1] + 0.25, H0[2] + loc[2]}, w});
    }
  }
  f->objects[1]->ps.push_back(p_flap);

  sheet::Kind2Sheet s0;
  s0.ring = 0;
  s0.axis = 1;
  s0.bone = 2;
  s0.obj = 7;
  s0.cols = 4;
  s0.segs = 2;
  s0.split = 255;
  s0.flags = 0x80;
  // Authored lateral ~0.85x raw chord (raw chord is ~0.128 / 0.141); segment[1] uses 99.0 sentinel.
  s0.lateral = {0.100, 0.110};
  s0.segment = {0.050, 99.0, 0.050, 0.050};
  s0.angle = {0, 16384, -32768, -16384};
  s0.anchor = {seam_x2[0], seam_x2[1], seam_x2[2], seam_x2[3]};
  for (int i = 0; i < 8; ++i) s0.offsets.push_back({{0.0, 0.0, 0.0}, {0.004, 0.0, 0.003}});
  for (uint32_t vi = 0; vi < 16; ++vi) s0.map_words.push_back(vi * 0x20u);
  s0.shapes = {
      {23, 4, {0.0, 0.01, 0.01, 0.13, 0.11, 0.09}},  // DOAX2 waist bone 23 -> must port onto DOA4 pelvis bone 2!
      {2, 4, {0.0, 0.01, 0.01, 0.14, 0.16, 0.10}},
  };

  sheet::Kind2Sheet s1;
  s1.ring = 1;
  s1.axis = 1;
  s1.bone = 0;
  s1.b3 = 1;
  s1.obj = 9;
  s1.cols = 3;
  s1.segs = 2;
  s1.split = 255;
  s1.flags = 0;
  s1.lateral = {0.055, 0.055};
  s1.segment = {0.04, 0.04, 0.04};
  s1.angle = {24000, -32768, -24000};
  s1.anchor = {{-0.06, 0.20, -0.08}, {0.0, 0.20, -0.08}, {0.06, 0.20, -0.08}};
  for (uint32_t vi = 0; vi < 6; ++vi) s1.map_words.push_back(vi * 0x20u);
  s1.shapes = {{0, 2, {0.0, 0.01, 0.13, 0.10, -0.07, 0.07}}};

  std::vector<uint8_t> x2cat(0x70 + 0x20, 0);
  x2cat[11] = 0x20;
  std::memcpy(x2cat.data() + 0x20, "tdpack", 6);
  const size_t base = 0x70;
  auto put_u32_cat = [&](size_t o, uint32_t v) {
    x2cat[o] = uint8_t(v >> 24);
    x2cat[o + 1] = uint8_t(v >> 16);
    x2cat[o + 2] = uint8_t(v >> 8);
    x2cat[o + 3] = uint8_t(v);
  };
  auto pad16_cat = [&]() { x2cat.resize(x2cat.size() + (16 - x2cat.size() % 16) % 16, 0); };
  pad16_cat();
  const uint32_t off0 = static_cast<uint32_t>(x2cat.size() - base);
  const auto b0 = sheet::EncodeSheet(s0, off0);
  x2cat.insert(x2cat.end(), b0.begin(), b0.end());
  pad16_cat();
  const uint32_t off1 = static_cast<uint32_t>(x2cat.size() - base);
  const auto b1 = sheet::EncodeSheet(s1, off1);
  x2cat.insert(x2cat.end(), b1.begin(), b1.end());
  pad16_cat();
  x2cat[base + 0] = 2;
  put_u32_cat(base + 4, off0);
  x2cat[base + 8] = 2;
  put_u32_cat(base + 12, off1);
  x2cat[base + 16] = 0xFF;

  // Add a static back-shirt part on chest (objects[0]) behind collar flap s1 so open-collar ellipsoid fitting runs.
  f->parts.push_back(std::make_unique<core::Part>());
  core::Part* p_shirt_back = f->parts.back().get();
  p_shirt_back->index = 12;
  p_shirt_back->has_model = true;
  p_shirt_back->model = &f->suit;
  p_shirt_back->obj_id = 0;
  p_shirt_back->owner = 0;
  {
    core::Weights w;
    w.Put(0, 1.0);
    // Chest-local (0, 0.16, -0.075) sits under row 0 of the collar flap (anchor y ~ 0.20, row 0 y ~ 0.16, row 1 y ~ 0.12).
    const core::Vec3 sb = f->maps.At(0)({B0[0], B0[1] + 0.16, B0[2] - 0.075});
    p_shirt_back->verts.push_back({sb, w});
  }
  f->objects[0]->ps.push_back(p_shirt_back);

  f->suit.cat = std::make_shared<const core::Bytes>(x2cat);
  const auto sheet_plan = chains::PrepSheets(f->suit, f->objects, f->chan2id, &f->body, &f->maps);
  CK(sheet_plan.has_value() && sheet_plan->size() == 2);

  // Christie-style flap must be re-mapped into chest-relative DOA4 space via maps.At(0), NOT left +0.25 m high!
  const core::Vec3 exp_flap0 = f->maps.At(0)({B0[0] - 0.06, B0[1] + 0.16, B0[2] - 0.08});
  CKF(std::fabs(p_flap->verts[0].pos[0] - exp_flap0[0]) < 1e-6 &&
          std::fabs(p_flap->verts[0].pos[1] - exp_flap0[1]) < 1e-6 &&
          std::fabs(p_flap->verts[0].pos[2] - exp_flap0[2]) < 1e-6,
      "PrepSheets did not re-map Christie-style collar flap: got (%.4f,%.4f,%.4f) exp (%.4f,%.4f,%.4f)",
      p_flap->verts[0].pos[0], p_flap->verts[0].pos[1], p_flap->verts[0].pos[2], exp_flap0[0], exp_flap0[1],
      exp_flap0[2]);

  tpr::Decl d_skirt = StrideDecl(0x38);
  d_skirt.head[8] = 1;
  tpr::Decl d_flap = StrideDecl(0x34);
  d_flap.head[8] = 1;
  f->geos[0].decls.resize(f->objects[0]->ps.size() - 1);
  f->geos[0].decls.push_back(d_flap);
  f->geos[2].decls.resize(f->objects[2]->ps.size() - 1);
  f->geos[2].decls.push_back(d_skirt);

  const auto sec =
      chains::BuildSection(nullptr, &*sheet_plan, f->objects, f->geos, f->bind4, f->chan2id, f->body, f->maps, false);
  const auto d0 = sheet::DecodeSheetAt(sec, 0, 0);
  const auto d1 = sheet::DecodeSheetAt(sec, 0, 1);

  // 1. bone 23 waist ellipsoid ported onto DOA4 pelvis bone 2 (so 2 shapes total, both bone 2, none bone 23).
  CK(d0.shapes.size() == 2 && d0.shapes[0].bone == 2 && d0.shapes[0].kind == 4);
  const core::Vec3 exp_w_c = f->maps.At(40)({0.0, 1.01, 0.01});
  CKF(std::fabs(d0.shapes[0].params[1] - (exp_w_c[1] - H2[1])) < 1e-4, "ported bone-23 waist cy wrong: %.4f vs %.4f",
      d0.shapes[0].params[1], exp_w_c[1] - H2[1]);

  // 2. Exact anchor match: col 0 matches seam_d4[0] (ignoring the 0.9 mm distractor!) and all 4 cols match seam_d4.
  for (int col = 0; col < 4; ++col) {
    CKF(std::fabs(d0.anchor[col][0] - seam_d4[col][0]) < 1e-5 &&
            std::fabs(d0.anchor[col][1] - seam_d4[col][1]) < 1e-5 &&
            std::fabs(d0.anchor[col][2] - seam_d4[col][2]) < 1e-5,
        "sheet[0] anchor[%d] mismatch: got (%.5f,%.5f,%.5f) exp (%.5f,%.5f,%.5f)", col, d0.anchor[col][0],
        d0.anchor[col][1], d0.anchor[col][2], seam_d4[col][0], seam_d4[col][1], seam_d4[col][2]);
  }

  // 3. Recomputed pleat offsets: zero stays {0,0,0}, non-zero reflects stretched DOA4 offset (0.006, 0, 0.005).
  CK(d0.offsets[0][0][0] == 0.0 && d0.offsets[0][0][1] == 0.0 && d0.offsets[0][0][2] == 0.0);
  CKF(std::fabs(d0.offsets[0][1][0] - 0.006) < 1e-5 && std::fabs(d0.offsets[0][1][2] - 0.005) < 1e-5,
      "recomputed pleat offset wrong: (%.5f,%.5f,%.5f)", d0.offsets[0][1][0], d0.offsets[0][1][1], d0.offsets[0][1][2]);

  // 4. Relaxed closed-ring lateral (floor 0.98 * max_rest_chord), fluid coeff[2/4/9], and proportional segment (sentinel 99.0 preserved).
  const double exp_lat0 = 0.98 * std::sqrt(0.12 * 0.12 + 0.096 * 0.096);
  const double exp_lat1 = 0.98 * std::sqrt(0.132 * 0.132 + 0.1056 * 0.1056);
  CKF(std::fabs(d0.lateral[0] - exp_lat0) < 1e-4 && std::fabs(d0.lateral[1] - exp_lat1) < 1e-4,
      "relaxed lateral wrong: %.4f %.4f (want %.4f %.4f)", d0.lateral[0], d0.lateral[1], exp_lat0, exp_lat1);
  CKF(std::fabs(d0.coeff[2] - 0.55) < 1e-5 && std::fabs(d0.coeff[4] - 0.020) < 1e-5 &&
          std::fabs(d0.coeff[9] - 0.012) < 1e-5,
      "fluid skirt coeff wrong: c2=%.4f c4=%.4f c9=%.4f", d0.coeff[2], d0.coeff[4], d0.coeff[9]);
  const double exp_seg0 = 0.050 * (std::sqrt(0.055 * 0.055 + 0.0096 * 0.0096) / std::sqrt(0.050 * 0.050 + 0.008 * 0.008));
  CKF(std::fabs(d0.segment[0] - exp_seg0) < 1e-4 && d0.segment[1] == 99.0, "proportional segment wrong: %.4f %.4f",
      d0.segment[0], d0.segment[1]);

  // 5. Collar sheet[1] anchor retargeted cleanly through maps.At(0) (fallback when no unmapped srcv in flap part),
  //    open-collar coeff drops outward radial flare (0.0) with stronger gravity/axial drape, and DOAX2's oversized
  //    horizontal X-capsule shape[0] is replaced by a tight bone-0 back ellipsoid (+1.5 mm behind p_shirt_back).
  const core::Vec3 exp_a1 = f->maps.At(0)({B0[0], B0[1] + 0.20, B0[2] - 0.08});
  CKF(std::fabs(d1.anchor[1][1] - (exp_a1[1] - H0[1])) < 1e-4, "sheet[1] anchor[1].y wrong: %.4f vs %.4f",
      d1.anchor[1][1], exp_a1[1] - H0[1]);
  CKF(std::fabs(d1.coeff[1] - 0.015) < 1e-5 && d1.coeff[4] == 0.0 && std::fabs(d1.coeff[5] - 0.025) < 1e-5,
      "open collar coeff wrong: c1=%.4f c4=%.4f c5=%.4f", d1.coeff[1], d1.coeff[4], d1.coeff[5]);
  CKF(d1.shapes.size() == 1 && d1.shapes[0].bone == 0 && d1.shapes[0].kind == 4,
      "open collar shape[0] must be fitted bone-0 kind-4 ellipsoid");
  const double sb_z = p_shirt_back->verts[0].pos[2] - H0[2];
  const double el_zb = d1.shapes[0].params[2] - d1.shapes[0].params[5];
  CKF(std::fabs(el_zb - (sb_z - 0.0015)) < 1e-4, "open collar ellipsoid z_back wrong: %.5f vs %.5f", el_zb,
      sb_z - 0.0015);

  // 6. PrepSheets with bind4 tucks thin/outward pleats inward (>= 2.8 mm) and switches glossy pow=50 crease mesh to matte pow=3.
  {
    core::Bytes glossy_mesh(0xC0, 0);
    // start=0, count=3 at +0x10/+0x14; spc=0.174 at +0xA0..+0xA8; pow=50.0 at +0xB0.
    be::PackIntoU32(glossy_mesh, 0x10, 0);
    be::PackIntoU32(glossy_mesh, 0x14, 3);
    be::PackIntoU32(glossy_mesh, 0xA0, std::bit_cast<uint32_t>(0.174f));
    be::PackIntoU32(glossy_mesh, 0xA4, std::bit_cast<uint32_t>(0.174f));
    be::PackIntoU32(glossy_mesh, 0xA8, std::bit_cast<uint32_t>(0.174f));
    be::PackIntoU32(glossy_mesh, 0xB0, std::bit_cast<uint32_t>(50.0f));
    p_skirt->meshes = {glossy_mesh};
    p_skirt->ib = {0, 0, 0, 1, 0, 2};  // references Z(0,0)=0, O(0,0)=1, Z(0,1)=2
    const auto plan_tuck = chains::PrepSheets(f->suit, f->objects, f->chan2id, &f->body, &f->maps, &f->bind4);
    CK(plan_tuck.has_value());
    const float new_spc = std::bit_cast<float>(be::Reader(p_skirt->meshes[0]).U32(0xA0));
    const float new_pow = std::bit_cast<float>(be::Reader(p_skirt->meshes[0]).U32(0xB0));
    CKF(std::fabs(new_spc - 0.08f) < 1e-4f && std::fabs(new_pow - 3.0f) < 1e-4f,
        "crease matte material wrong: spc=%.3f pow=%.1f", new_spc, new_pow);
    // Col 0 Z=(0, 0.044, +0.096) -> rad=(0,0,+1); old O had ov=(+0.006, 0, +0.005) (outward!); must now be tucked in (-z <= -2.8 mm).
    const double new_ov_z = p_skirt->verts[1].pos[2] - p_skirt->verts[0].pos[2];
    CKF(new_ov_z <= -0.00279, "thin pleat col 0 row 0 not tucked inward: ov_z=%.5f", new_ov_z);
  }
}

void TestExpandSailorBackSpares() {
  Group("expand_sailor_back_spares");
  auto put_f32 = [](std::vector<uint8_t>& b, size_t o, float v) {
    be::PackIntoU32(b, static_cast<int64_t>(o), std::bit_cast<uint32_t>(v));
  };
  // Build a minimal valid SPARE_CHUNK with 1 block: head t=8 bnd=1 (bone 0), upper-back t=4 (bone 0, z=-0.035), a shoulder
  // t=4 on each side of it (bone 0 too, x=-0.085 before it and +0.085 after it, behind the joint as well: Kokoro's and Lei
  // Fang's hair has them), arm t=2 (bone 8).
  std::vector<uint8_t> r_head(0x90, 0), r_back(0x70, 0), r_arm(0x60, 0), r_left(0x70, 0), r_right(0x70, 0);
  be::PackIntoU32(r_head, 0x00, 8);
  be::PackIntoU32(r_head, 0x04, 0);
  be::PackIntoU32(r_head, 0x08, 0x90);
  be::PackIntoU32(r_head, 0x0C, 0x90);
  be::PackIntoU32(r_head, 0x10, 1);
  be::PackIntoU32(r_head, 0x14, 1);
  be::PackIntoU32(r_head, 0x18, 0x1E0);
  put_f32(r_head, 0x34, 0.17f);
  put_f32(r_head, 0x38, 0.02f);
  put_f32(r_head, 0x60, 0.17f);

  be::PackIntoU32(r_back, 0x00, 4);
  be::PackIntoU32(r_back, 0x04, 0);
  be::PackIntoU32(r_back, 0x08, 0x170);
  be::PackIntoU32(r_back, 0x0C, 0x70);
  be::PackIntoU32(r_back, 0x10, 1);
  be::PackIntoU32(r_back, 0x1C, 2);
  put_f32(r_back, 0x34, 0.21f);
  put_f32(r_back, 0x38, -0.035f);
  put_f32(r_back, 0x40, 0.145f);
  put_f32(r_back, 0x44, 0.095f);
  put_f32(r_back, 0x48, 0.090f);

  for (auto* side : {&r_left, &r_right}) {
    be::PackIntoU32(*side, 0x00, 4);
    be::PackIntoU32(*side, 0x08, side == &r_left ? 0x100 : 0x1E0);
    be::PackIntoU32(*side, 0x0C, 0x70);
    be::PackIntoU32(*side, 0x10, 1);
    be::PackIntoU32(*side, 0x1C, side == &r_left ? 1 : 3);
    put_f32(*side, 0x30, side == &r_left ? -0.085f : 0.085f);
    put_f32(*side, 0x34, 0.18f);
    put_f32(*side, 0x38, -0.02f);
    put_f32(*side, 0x40, 0.05f);
    put_f32(*side, 0x44, 0.06f);
    put_f32(*side, 0x48, 0.07f);
  }

  be::PackIntoU32(r_arm, 0x00, 2);
  be::PackIntoU32(r_arm, 0x04, 8);
  be::PackIntoU32(r_arm, 0x08, 0);
  be::PackIntoU32(r_arm, 0x0C, 0x60);
  be::PackIntoU32(r_arm, 0x10, 1);
  be::PackIntoU32(r_arm, 0x1C, 4);

  std::vector<uint8_t> sp(0x30, 0);
  std::memcpy(sp.data(), "SPARE_CHUNK", 11);
  be::PackIntoU32(sp, 0x1C, 1);
  be::PackIntoU32(sp, 0x20, 0x24);
  be::PackIntoU32(sp, 0x24, 0x30);
  std::vector<uint8_t> bh(0x90, 0);
  be::PackIntoU32(bh, 0x10, 0x90);
  be::PackIntoU32(bh, 0x24, static_cast<uint32_t>(r_head.size() + r_left.size() + r_back.size() + r_right.size() + r_arm.size()));
  be::PackIntoU32(bh, 0x28, 0x90);
  sp.insert(sp.end(), bh.begin(), bh.end());
  sp.insert(sp.end(), r_head.begin(), r_head.end());
  sp.insert(sp.end(), r_left.begin(), r_left.end());
  sp.insert(sp.end(), r_back.begin(), r_back.end());
  sp.insert(sp.end(), r_right.begin(), r_right.end());
  sp.insert(sp.end(), r_arm.begin(), r_arm.end());

  const std::vector<uint8_t> out = hair::ExpandSailorBackSpares(sp);
  CKF(out.size() == sp.size() + 0x70, "expanded spare size=%zu want %zu", out.size(), sp.size() + 0x70);
  const be::Reader rd(out);
  const uint32_t bo = rd.U32(0x24);
  CK(rd.U32(bo + 0x24) == 0x90 + 3 * 0x70 + 0x60 + 0x70);
  const uint32_t r0 = bo + 0x90;
  CKF(std::fabs(rd.F32(r0 + 0x60) - 0.25) < 1e-5, "culling sphere R=%.3f", rd.F32(r0 + 0x60));
  CK(rd.U32(r0 + 0x18) == 0x1E0u);  // glink still points to first arm record!
  const uint32_t r1 = r0 + 0x100;
  CKF(std::fabs(rd.F32(r1 + 0x40) - 0.168) < 1e-5 && std::fabs(rd.F32(r1 + 0x44) - 0.148) < 1e-5,
      "upper back radii wrong: %.3f %.3f", rd.F32(r1 + 0x40), rd.F32(r1 + 0x44));
  // The shoulders keep every byte: only the shape on the spine grows.
  CK(std::equal(r_left.begin(), r_left.end(), out.begin() + r0 + 0x90));
  CK(std::equal(r_right.begin(), r_right.end(), out.begin() + r0 + 0x170));
  const uint32_t r2 = r0 + 0x1E0;
  CK(rd.U32(r2 + 0x08) == 0x240u);  // arm record now links to appended lower-back ellipsoid
  const uint32_t r3 = r0 + 0x240;
  CK(rd.U32(r3 + 0x00) == 4u && rd.U32(r3 + 0x04) == 0u && rd.U32(r3 + 0x08) == 0u && rd.U32(r3 + 0x1C) == 5u);
  CKF(std::fabs(rd.F32(r3 + 0x34) - 0.030) < 1e-5 && std::fabs(rd.F32(r3 + 0x48) - 0.100) < 1e-5,
      "lower back ellipsoid wrong: y=%.3f hz=%.3f", rd.F32(r3 + 0x34), rd.F32(r3 + 0x48));
}

void TestWeldChestClothAllObjects() {
  Group("weld_chest_cloth_all_objects");
  core::Model suit;
  auto make_case = [&](bool all_objects) {
    std::vector<std::unique_ptr<core::Part>> parts;
    std::vector<std::optional<core::Object>> objects(2);
    objects[0].emplace();  // rigid chest
    objects[1].emplace();  // skinned shoulder
    objects[1]->pal = {0, 1};

    // Cloth shirt_lower (obj_id=5) on chest: 8 front seam verts touching chest upper (delta 0) + 1 back seam vert
    // matching skinned shoulder srcv (shifted +5 mm in DOA4 verts on shoulder, 0 mm on shirt_lower before weld).
    parts.push_back(std::make_unique<core::Part>());
    core::Part* sl = parts.back().get();
    sl->model = &suit;
    sl->obj_id = 5;
    sl->has_srcv = true;
    sl->owner = 0;
    core::Weights w0;
    w0.Put(0, 1.0);
    for (int i = 0; i < 8; ++i) {
      const core::Vec3 p{-0.07 + 0.02 * i, 0.30, 0.09};
      sl->srcv.push_back({p, {}});
      sl->verts.push_back({p, w0});
    }
    sl->srcv.push_back({{0.08, 0.30, -0.09}, {}});
    sl->verts.push_back({{0.08, 0.30, -0.09}, w0});
    objects[0]->ps.push_back(sl);

    // Rigid upper shirt (obj_id=0) on chest: 8 front seam verts with zero shift.
    parts.push_back(std::make_unique<core::Part>());
    core::Part* su = parts.back().get();
    su->model = &suit;
    su->obj_id = 0;
    su->has_srcv = true;
    su->owner = 0;
    for (int i = 0; i < 8; ++i) {
      const core::Vec3 p{-0.07 + 0.02 * i, 0.30, 0.09};
      su->srcv.push_back({p, {}});
      su->verts.push_back({p, w0});
    }
    objects[0]->ps.push_back(su);

    // Skinned shoulder part (obj_id=1) on objects[1]: matches shirt_lower's back seam srcv, shifted +5 mm in Y.
    parts.push_back(std::make_unique<core::Part>());
    core::Part* sh = parts.back().get();
    sh->model = &suit;
    sh->obj_id = 1;
    sh->has_srcv = true;
    sh->owner = 1;
    sh->srcv = {{{0.08, 0.30, -0.09}, {}}};
    sh->verts = {{{0.08, 0.305, -0.09}, w0}};
    objects[1]->ps.push_back(sh);

    cloth::WeldChestCloth(objects, 0, suit, {5}, all_objects);
    return sl->verts.back().pos[1];
  };

  // Legacy (all_objects=false): skips objects[1], back seam vertex gets 0 shift from front chest anchors -> stays 0.300.
  const double y_legacy = make_case(false);
  CKF(std::fabs(y_legacy - 0.300) < 1e-9, "legacy WeldChestCloth moved unexpectedly: %.6f", y_legacy);
  // Sailor mode (all_objects=true): welds back seam vertex onto shoulder seam (+5 mm -> 0.305).
  const double y_all = make_case(true);
  CKF(std::fabs(y_all - 0.305) < 1e-9, "all_objects WeldChestCloth failed to weld: %.6f", y_all);
}

void TestBandMotionLockBorder() {
  Group("band_motion_lock_border");
  auto run_case = [](bool lock_border) -> std::pair<double, double> {
    core::Model suit;
    // Minimal .cat containing a CLOTH header at offset 0 whose +0x30 points to an empty GRID_WRITE chunk at offset 0x40.
    std::vector<uint8_t> cat(0x80, 0);
    cat[0x33] = 0x40;  // +0x30 -> GRID_WRITE at 0x40 (big-endian u32)
    std::memcpy(cat.data() + 0x40, "GRID_WRITE", 10);
    cat[0x40 + 0x17] = 0x30;  // +0x14 -> entries offset 0x30 (0 entries at +0x24, 0 chained at +0x28)
    suit.cat = std::make_shared<const std::vector<uint8_t>>(std::move(cat));

    std::vector<std::unique_ptr<core::Part>> parts;
    std::vector<std::optional<core::Object>> objects(2);
    objects[0].emplace();  // chest
    objects[1].emplace();  // shoulder sleeve

    core::Weights w0;
    w0.Put(0, 1.0);

    // Chest upper shirt (CH_UP) with 6 moving bust vertices.
    parts.push_back(std::make_unique<core::Part>());
    core::Part* up = parts.back().get();
    up->model = &suit;
    up->owner = 0;
    std::vector<core::Vec3> dn, upv;
    for (int i = 0; i < 6; ++i) {
      up->verts.push_back({{-0.10 + 0.01 * i, 0.34, 0.06}, w0});
      dn.push_back({0.0, -0.010, 0.0});
      upv.push_back({0.0, 0.012, 0.0});
    }
    up->bust = std::make_pair(std::move(dn), std::move(upv));
    objects[0]->ps.push_back(up);

    // Chest cloth (CH_MC): v0 sits right on shoulder sleeve seam (-0.12, 0.32, 0.0), v1 sits on front bust (-0.08, 0.34, 0.06).
    parts.push_back(std::make_unique<core::Part>());
    core::Part* mc = parts.back().get();
    mc->model = &suit;
    mc->owner = 0;
    mc->verts.push_back({{-0.12, 0.32, 0.00}, w0});
    mc->verts.push_back({{-0.08, 0.34, 0.06}, w0});
    objects[0]->ps.push_back(mc);

    // Shoulder sleeve (SH_SLV) on objects[1]: shares (-0.12, 0.32, 0.00) with CH_MC v0.
    parts.push_back(std::make_unique<core::Part>());
    core::Part* sh = parts.back().get();
    sh->model = &suit;
    sh->owner = 1;
    sh->verts.push_back({{-0.12, 0.32, 0.00}, w0});
    objects[1]->ps.push_back(sh);

    cloth::Spec sp;
    sp.owner = 0;
    cloth::SheetSpec sheet;
    sheet.off = 0;
    sheet.obj = 0;
    sheet.where.Set(0, cloth::WhereEntry{0, 1, mc});
    sp.sheets.push_back(std::move(sheet));

    cloth::BandMotion(sp, objects, 0, 0.04, 0.006, lock_border);
    return {mc->bust->first[0][1], mc->bust->first[1][1]};
  };

  // Legacy (lock_border=false): sleeve-seam band vert interpolates -10 mm down morph from CH_UP.
  const auto [seam_legacy, front_legacy] = run_case(false);
  CKF(std::fabs(seam_legacy - (-0.010)) < 1e-9, "legacy seam morph unexpected: %.6f", seam_legacy);
  CKF(std::fabs(front_legacy - (-0.010)) < 1e-9, "legacy front morph unexpected: %.6f", front_legacy);

  // Sailor mode (lock_border=true): sleeve-seam band vert stays locked at 0 while front bust keeps -10 mm.
  const auto [seam_locked, front_locked] = run_case(true);
  CKF(seam_locked == 0.0, "locked seam morph must be zero, got %.6f", seam_locked);
  CKF(std::fabs(front_locked - (-0.010)) < 1e-9, "locked front morph altered: %.6f", front_locked);
}

// ---- kX046: the chest cloth's seam with the shoulder and arm parts (Tina's vtn_sh_c, Helena's vhe_sh_a) ----
// In DOAX2 every top-edge vertex of a tee's hanging lower half sits on a vertex of the part above it: the chest piece at
// the front and the back, the SLEEVE under the arms. The converter moves the sleeve and the chest piece by different
// amounts, so a weld that only knows the chest piece leaves the underarm edge short of the sleeve (2.3 mm on vtn_sh_c, the
// split a player sees as a line of skin under the arm). ClothSeamGap measures that seam in the converted files: for every
// cloth vertex that shares its place with another part in DOAX2, how far the converted vertex is from the nearest vertex
// of any other converted part (the reflection copies, which repeat the cloth itself, are left out).
struct SeamGap {
  int pairs = 0;      // cloth vertices with a DOAX2 partner on another part
  int off_chest = 0;  // of those, the ones whose converted neighbour is on another object than the cloth
  double worst = 0.0, worst_off_chest = 0.0;  // metres
};
struct SeamVert {
  int64_t obj = 0, dk = 0, j = 0;
  core::Vec3 p{};
};
std::vector<SeamVert> SeamVerts(const core::Model& m, const std::set<int64_t>& objs) {
  std::vector<SeamVert> out;
  const auto vbs = m.x.OfType(tpr::MakeFourcc("VBUF"));
  const auto ibs = m.x.OfType(tpr::MakeFourcc("IBUF"));
  const be::Reader rd(m.x.data);
  for (int64_t o : objs) {
    if (o < 0 || static_cast<size_t>(o) >= m.geo.size() || !m.joint.Contains(o)) continue;
    const core::Vec3 own = m.joint.At(o);
    const auto& decls = m.geo[static_cast<size_t>(o)].decls;
    for (size_t k = 0; k < decls.size(); ++k) {
      const tpr::Decl& d = decls[k];
      if (d.head[5] <= 1 || d.elems.empty()) continue;
      const int64_t vb = tpr::BufSpan(m.x.res[vbs[d.Vb()]].blob).first;
      const int64_t ib = tpr::BufSpan(m.x.res[ibs[d.head[2]]].blob).first;
      std::set<int64_t> used;  // the drawn vertices
      for (uint32_t i = 0; i < d.head[3]; ++i) {
        const uint16_t v = rd.U16(ib + 2 * static_cast<int64_t>(i));
        if (v != 0xFFFF) used.insert(v);
      }
      for (int64_t j : used) {
        if (j >= static_cast<int64_t>(d.head[5])) continue;
        const int64_t at = vb + j * d.Stride() + d.elems[0].b;  // element 0 is the position (FLOAT3)
        out.push_back({o, static_cast<int64_t>(k), j,
                       {rd.F32(at) + own[0], rd.F32(at + 4) + own[1], rd.F32(at + 8) + own[2]}});
      }
    }
  }
  return out;
}
// The (object, decl) pairs the model's cloths write, in GRID_WRITE order.
std::vector<std::pair<int64_t, int64_t>> ClothDecls(const core::Model& m, const std::optional<std::set<int64_t>>& keep) {
  std::vector<std::pair<int64_t, int64_t>> out;
  const be::Reader rd(*m.cat);
  for (const cloth::Found& f : cloth::FindCloth(m, keep))
    for (const cloth::ClothEntry& ce : f.cloths) {
      const int64_t gw = ce.off + rd.U32(ce.off + 0x30);
      int64_t p = gw + rd.U32(gw + 0x14);
      for (uint32_t seen = 0; seen < rd.U32(gw + 0x24); p += 4) {
        const uint32_t w = rd.U32(p);
        if (w & 0x80000000u) continue;
        ++seen;
        const std::pair<int64_t, int64_t> key{ce.obj, (w >> 24) & 0x7F};
        if (std::find(out.begin(), out.end(), key) == out.end()) out.push_back(key);
      }
    }
  return out;
}
SeamGap ClothSeamGap(const SuitInputs& in, const SuitOutput& got) {
  const core::Model suit = core::LoadModel("suit", *in.suit_tpr, in.suit_cat);
  const core::Model body = core::LoadModel("body", *in.body_tpr, in.body_cat);
  const core::Model conv = core::LoadModel("converted", got.tpr, std::make_shared<const std::vector<uint8_t>>(got.cat));
  const auto keep = core::SelectCopy(suit, body);
  std::set<int64_t> src_objs, main_objs;
  for (const auto& [id, pos] : suit.joint.items())
    if (!keep || keep->count(id)) src_objs.insert(id);
  for (const auto& [code, id] : core::ChannelMapOf(conv).out.items()) main_objs.insert(id);  // no copies
  const auto cd2 = ClothDecls(suit, keep), cd4 = ClothDecls(conv, std::nullopt);
  SeamGap r;
  if (cd2.empty() || cd2.size() != cd4.size()) return r;
  const std::vector<SeamVert> v2 = SeamVerts(suit, src_objs), v4 = SeamVerts(conv, main_objs);
  const auto is_cloth = [](const std::vector<std::pair<int64_t, int64_t>>& cd, const SeamVert& v) {
    return std::find(cd.begin(), cd.end(), std::pair{v.obj, v.dk}) != cd.end();
  };
  const auto nearest = [&](const std::vector<SeamVert>& vs, const std::vector<std::pair<int64_t, int64_t>>& cd,
                           const core::Vec3& q) {
    std::pair<double, int64_t> best{1e9, -1};
    for (const SeamVert& v : vs) {
      if (is_cloth(cd, v)) continue;
      const double dx = v.p[0] - q[0], dy = v.p[1] - q[1], dz = v.p[2] - q[2];
      const double d = std::sqrt(dx * dx + dy * dy + dz * dz);
      if (d < best.first) best = {d, v.obj};
    }
    return best;
  };
  std::map<std::tuple<int64_t, int64_t, int64_t>, core::Vec3> at4;
  for (const SeamVert& v : v4) at4[{v.obj, v.dk, v.j}] = v.p;
  for (size_t i = 0; i < cd2.size(); ++i)
    for (const SeamVert& v : v2) {
      if (std::pair{v.obj, v.dk} != cd2[i] || nearest(v2, cd2, v.p).first > 2e-4) continue;
      const auto it = at4.find({cd4[i].first, cd4[i].second, v.j});  // a decl keeps its vertex order
      if (it == at4.end()) continue;
      const auto [d, obj] = nearest(v4, cd4, it->second);
      ++r.pairs;
      r.worst = (std::max)(r.worst, d);
      if (obj != cd4[i].first) {
        ++r.off_chest;
        r.worst_off_chest = (std::max)(r.worst_off_chest, d);
      }
    }
  return r;
}
void TestTeeSleeveSeamReal() {
  const std::string disc = GetEnvStr("DOA4_SUITCONV_DISC"), game = GetEnvStr("DOA4_SUITCONV_GAME_DIR");
  if (disc.empty() || game.empty()) {
    std::printf("tee_sleeve_seam: SKIPPED (DOA4_SUITCONV_DISC / DOA4_SUITCONV_GAME_DIR unset)\n");
    return;
  }
  Group("tee_sleeve_seam");
  std::string err;
  const auto set = InputSet::Open(disc, game, CheckedDiscEntries(), CheckedGameEntries(), &err);
  CKF(set != nullptr, "InputSet::Open failed: %s", err.c_str());
  if (!set) return;
  int seen = 0;
  for (const SuitRecipe& s : Suits()) {
    const std::string_view design = s.design;
    if (design != "vtn_sh_c" && design != "vhe_sh_a") continue;
    ++seen;
    const GirlRecipe* girl = FindGirl(s.girl);
    CK(girl != nullptr);
    if (!girl) continue;
    const SuitInputs in = ReadSuitInputs(*set, s, *girl);
    for (const Level level : {Level::kX045, Level::kX046}) {
      ConvertFailure f;
      const auto r = ConvertSuit(s, *girl, in, level, nullptr, nullptr, &f);
      CKF(r.has_value(), "%s c%d converted (%s: %s)", s.design, s.colour, f.stage.c_str(), f.what.c_str());
      if (!r) continue;
      const SeamGap g = ClothSeamGap(in, *r);
      std::printf("tee_sleeve_seam %s c%d %s: %d seam vertices (%d on a sleeve), worst gap %.3f mm (sleeve %.3f mm)\n",
                  s.design, s.colour, level == Level::kX045 ? "kX045" : "kX046", g.pairs, g.off_chest, g.worst * 1000.0,
                  g.worst_off_chest * 1000.0);
      CKF(g.pairs >= 100 && g.off_chest >= 6, "%s c%d: %d seam vertices, %d on a sleeve", s.design, s.colour, g.pairs,
          g.off_chest);
      // Below kX046 the split stands (the levels' outputs are pinned), which also shows the measure can see it.
      if (level == Level::kX045)
        CKF(g.worst > 0.001, "%s c%d kX045: worst gap %.3f mm", s.design, s.colour, g.worst * 1000.0);
      else
        CKF(g.worst < 5e-5, "%s c%d kX046: the cloth leaves the seam by %.3f mm", s.design, s.colour, g.worst * 1000.0);
    }
  }
  CKF(seen == 6, "%d of the 6 tees", seen);
}

// ---- kX046: the game's bone joints (core::SnapBoneNodes, core::SnapBoneJoints, core::SnapDoaxBody) ----
tpr::Node JointNode(int64_t id, int64_t parent, const std::vector<int64_t>& children, const core::Vec3& t, double yaw = 0.0) {
  const double c = std::cos(yaw), s = std::sin(yaw);
  const tpr::Node f = tpr::Node::FromFloats(
      std::vector<double>{c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, t[0], t[1], t[2], 1}, id, parent, children);
  return tpr::ParseHie(tpr::BuildHie({f}))[0];  // raw float32 bytes, as in a file
}
void TestSnapBoneNodes() {
  Group("snap_bone_nodes");
  // 0 root bone, 1 chest (0.185, 0.0052), 2 neck stored at 0.4864643 / -0.0210417 in model space, 3 a node on the neck that
  // is no bone, 4 a bone under a turned parent, 5 that parent (no bone, itself under the chest), 6 a bone already on the grid.
  std::vector<tpr::Node> n;
  n.push_back(JointNode(10, -1, {1}, {0.0, 0.0, 0.0}));
  n.push_back(JointNode(11, 0, {2, 5, 6}, {0.0, 0.185, 0.0052}));
  n.push_back(JointNode(12, 1, {3}, {0.0, 0.3014643, -0.0262417}));
  n.push_back(JointNode(13, 2, {}, {0.01, 0.0200333, 0.0300444}));
  n.push_back(JointNode(14, 5, {}, {0.100017, 0.0, 0.05}));
  n.push_back(JointNode(15, 1, {4}, {0.2, 0.1, 0.0}, 0.5));
  n.push_back(JointNode(16, 1, {}, {-0.1242, 0.2209, -0.0244}));
  const auto w0 = tpr::WorldMats(n);
  const auto got = core::SnapBoneNodes(n, {10, 11, 12, 14, 16});
  const auto w = tpr::WorldMats(got);
  const auto node_at = [&](size_t i, double x, double y, double z) {
    return std::fabs(w[i][12] - x) < 1e-7 && std::fabs(w[i][13] - y) < 1e-7 && std::fabs(w[i][14] - z) < 1e-7;
  };
  CK(got.size() == n.size());
  CKF(node_at(2, 0.0, 0.4865, -0.0210), "neck at %.7f %.7f", w[2][13], w[2][14]);
  // the node on the neck moves with it: its own offset keeps its bytes
  CK(got[3].mat_bytes == n[3].mat_bytes);
  CKF(std::fabs((w[3][13] - w0[3][13]) - 35.7e-6) < 1e-7 && std::fabs((w[3][14] - w0[3][14]) - 41.7e-6) < 1e-7,
      "the neck's child moved by %.2f / %.2f um", (w[3][13] - w0[3][13]) * 1e6, (w[3][14] - w0[3][14]) * 1e6);
  // under a turned parent the shift is taken into the parent's frame, and the turn itself stays
  for (int k = 0; k < 3; ++k) {
    const double g = w[4][12 + k] * 10000.0;
    CKF(std::fabs(g - std::floor(g + 0.5)) < 2e-3, "turned child, axis %d: %.7f is off the grid", k, w[4][12 + k]);
    CKF(std::fabs(w[4][12 + k] - w0[4][12 + k]) < 5.01e-5, "turned child, axis %d moved %.1f um", k,
        (w[4][12 + k] - w0[4][12 + k]) * 1e6);
  }
  CK(got[5].mat_bytes == n[5].mat_bytes);
  // on the grid already: not one byte changes, and a second run changes nothing at all
  CK(got[0].mat_bytes == n[0].mat_bytes && got[1].mat_bytes == n[1].mat_bytes && got[6].mat_bytes == n[6].mat_bytes);
  CK(tpr::BuildHie(core::SnapBoneNodes(got, {10, 11, 12, 14, 16})) == tpr::BuildHie(got));
  CK(tpr::BuildHie(core::SnapBoneNodes(n, {})) == tpr::BuildHie(n));
}

// How far apart two body objects' shared vertices are: for every vertex of one main object that has a vertex of another
// within 0.1 mm, the distance to it, as the median per object pair (a seam's shift is one constant vector). The worst pair.
struct JointSeams {
  int pairs = 0;         // object pairs with at least 8 shared vertices
  double worst = 0.0;    // m
  double neck = -1.0;    // m, the neck (0x9101) against the chest (0x9000); -1: no such pair
};
JointSeams MeasureJointSeams(const core::Model& m, bool doax2_body = false) {
  std::map<int64_t, std::vector<core::Vec3>> by;
  std::set<int64_t> objs;
  std::optional<int64_t> nk, c0;
  if (doax2_body) {  // its own code table: every node of the body
    for (const auto& [id, j] : m.joint.items()) objs.insert(id);
  } else {
    const auto ch = core::ChannelMapOf(m).out;
    for (const auto& [code, id] : ch.items()) objs.insert(id);
    nk = ch.At(0x9101);
    c0 = ch.At(0x9000);
  }
  for (const SeamVert& v : SeamVerts(m, objs)) by[v.obj].push_back(v.p);
  JointSeams r;
  for (const auto& [a, pa] : by)
    for (const auto& [b, pb] : by) {
      if (a >= b) continue;
      core::Vec3 lo = pb[0], hi = pb[0];
      for (const auto& q : pb)
        for (int k = 0; k < 3; ++k) lo[k] = (std::min)(lo[k], q[k]), hi[k] = (std::max)(hi[k], q[k]);
      std::vector<double> d;
      for (const auto& p : pa) {
        bool in = true;
        for (int k = 0; k < 3; ++k) in = in && p[k] > lo[k] - 1e-4 && p[k] < hi[k] + 1e-4;
        if (!in) continue;
        double best = 1.0;
        for (const auto& q : pb) {
          const double x = p[0] - q[0], y = p[1] - q[1], z = p[2] - q[2];
          best = (std::min)(best, x * x + y * y + z * z);
        }
        if (best < 1e-8) d.push_back(std::sqrt(best));
      }
      if (d.size() < 8) continue;
      std::sort(d.begin(), d.end());
      const double med = d[d.size() / 2];
      ++r.pairs;
      r.worst = (std::max)(r.worst, med);
      if ((a == nk && b == c0) || (a == c0 && b == nk)) r.neck = med;
    }
  return r;
}
// The converted neck against the retail one in the neck bone's own frame, where DOA4's head file meets it: the converted
// neck object's vertices within 0.1 mm of a retail neck vertex, and the worst of their distances (m).
struct NeckFit {
  int shared = 0;
  double worst = 0.0;
};
NeckFit MeasureNeckFit(const core::Model& ref, const core::Model& made) {
  const auto local = [](const core::Model& m) {
    const int64_t id = core::ChannelMapOf(m).out.At(0x9101);
    const core::Vec3 own = m.joint.At(id);
    std::vector<core::Vec3> r;
    for (const SeamVert& v : SeamVerts(m, {id})) r.push_back({v.p[0] - own[0], v.p[1] - own[1], v.p[2] - own[2]});
    return r;
  };
  const auto a = local(ref), b = local(made);
  NeckFit f;
  for (const auto& p : b) {
    double best = 1.0;
    for (const auto& q : a) {
      const double x = p[0] - q[0], y = p[1] - q[1], z = p[2] - q[2];
      best = (std::min)(best, x * x + y * y + z * z);
    }
    if (best >= 1e-8) continue;
    ++f.shared;
    f.worst = (std::max)(f.worst, std::sqrt(best));
  }
  return f;
}
// The game's own bodies are the oracle: their artists' seams close only under the joints the game uses. Then the converted
// suits, measured under those joints: below kX046 they show the cracks (the levels' outputs are pinned), from kX046 none.
void TestBoneJointSeamsReal() {
  const std::string disc = GetEnvStr("DOA4_SUITCONV_DISC"), game = GetEnvStr("DOA4_SUITCONV_GAME_DIR");
  if (disc.empty() || game.empty()) {
    std::printf("bone_joint_seams: SKIPPED (DOA4_SUITCONV_DISC / DOA4_SUITCONV_GAME_DIR unset)\n");
    return;
  }
  Group("bone_joint_seams");
  std::string err;
  const auto set = InputSet::Open(disc, game, CheckedDiscEntries(), CheckedGameEntries(), &err);
  CKF(set != nullptr, "InputSet::Open failed: %s", err.c_str());
  if (!set) return;
  // girl -> the worst seam of her retail DOA4 body and of her DOAX2 body under the files' joints (um, at least), and one of
  // her suits to convert
  struct Row {
    double doa4, doax2;
    const char* design;
  };
  const std::map<std::string, Row> want = {
      {"vtn", {50.0, 0.0, "vtn_ch_i"}}, {"vks", {39.0, 49.0, "vks_ch_d"}}, {"vhe", {0.0, 0.0, "vhe_on_d"}},
      {"vco", {54.0, 45.0, "vco_dl_h"}}, {"vle", {2.0, 45.0, "vle_on_i"}}, {"vay", {39.0, 49.0, "vay_on_k"}},
      {"vls", {38.0, 0.0, "vls_on_j"}}, {"vcr", {2.0, 49.0, "vcr_on_n"}},  {"vht", {37.0, 45.0, "vht_on_e"}}};
  int seen = 0;
  for (const GirlRecipe& g : Girls()) {
    const auto it = want.find(g.girl);
    CKF(it != want.end(), "a girl without a row: %s", g.girl);
    if (it == want.end()) continue;
    const SuitRecipe* suit = nullptr;
    for (const SuitRecipe& s : Suits())
      if (!suit && std::string_view(s.girl) == g.girl && std::string_view(s.design) == it->second.design) suit = &s;
    CKF(suit != nullptr, "%s: no suit %s", g.girl, it->second.design);
    if (!suit) continue;
    ++seen;
    const SuitInputs in = ReadSuitInputs(*set, *suit, g);
    const auto snapped = core::SnapBoneJoints(*in.ref_tpr, in.ref_cat);
    CK(snapped && snapped->size() == in.ref_tpr->size());
    if (!snapped) continue;
    const JointSeams f = MeasureJointSeams(core::LoadModel("ref", *in.ref_tpr, in.ref_cat));
    const JointSeams s = MeasureJointSeams(core::LoadModel("ref", *snapped, in.ref_cat));
    std::printf("bone_joint_seams %s retail: %d seams, worst %.2f um under the file's joints, %.2f um under the game's\n",
                g.girl, s.pairs, f.worst * 1e6, s.worst * 1e6);
    CKF(s.pairs >= 12, "%s: %d seams measured", g.girl, s.pairs);
    CKF(f.worst * 1e6 >= it->second.doa4 && f.worst < 6e-5, "%s: file joints %.2f um", g.girl, f.worst * 1e6);
    CKF(s.worst < 5e-7, "%s: a retail seam stays open by %.2f um", g.girl, s.worst * 1e6);
    CKF((*snapped == *in.ref_tpr) == (it->second.doa4 == 0.0), "%s: changed only where a joint is off the grid", g.girl);
    const auto body = core::SnapDoaxBody(*in.body_tpr);
    CK(body && body->size() == in.body_tpr->size());
    if (!body) continue;
    const JointSeams bf = MeasureJointSeams(core::LoadModel("body", *in.body_tpr, in.body_cat), true);
    const JointSeams bs = MeasureJointSeams(core::LoadModel("body", *body, in.body_cat), true);
    std::printf("bone_joint_seams %s DOAX2 body: %d seams, worst %.2f um under the file's joints, %.2f um snapped\n", g.girl,
                bs.pairs, bf.worst * 1e6, bs.worst * 1e6);
    CKF(bs.pairs >= 12, "%s: %d DOAX2 seams measured", g.girl, bs.pairs);
    CKF(bf.worst * 1e6 >= it->second.doax2 && bf.worst < 6e-5, "%s: DOAX2 file joints %.2f um", g.girl, bf.worst * 1e6);
    CKF(bs.worst < 5e-7, "%s: a DOAX2 seam stays open by %.2f um", g.girl, bs.worst * 1e6);
    CKF((*body == *in.body_tpr) == (it->second.doax2 == 0.0), "%s: the DOAX2 body changed only where a joint is off the grid",
        g.girl);
    for (const Level level : {Level::kX045, Level::kX046}) {
      ConvertFailure fail;
      const auto r = ConvertSuit(*suit, g, in, level, nullptr, nullptr, &fail);
      CKF(r.has_value(), "%s converted (%s: %s)", suit->design, fail.stage.c_str(), fail.what.c_str());
      if (!r) continue;
      const auto cat = std::make_shared<const std::vector<uint8_t>>(r->cat);
      const JointSeams c = MeasureJointSeams(core::LoadModel("converted", *core::SnapBoneJoints(r->tpr, cat), cat));
      std::printf("bone_joint_seams %s c%d %s: %d seams, worst %.2f um, neck %.2f um\n", suit->design, suit->colour,
                  level == Level::kX045 ? "kX045" : "kX046", c.pairs, c.worst * 1e6, c.neck * 1e6);
      CKF(c.pairs >= 10 && c.neck >= 0.0, "%s: %d seams, neck %.2f um", suit->design, c.pairs, c.neck * 1e6);
      if (level == Level::kX046) {
        const NeckFit n = MeasureNeckFit(core::LoadModel("ref", *in.ref_tpr, in.ref_cat), core::LoadModel("converted", r->tpr, cat));
        std::printf("bone_joint_seams %s c%d kX046: %d neck vertices shared with retail, worst %.2f um\n", suit->design,
                    suit->colour, n.shared, n.worst * 1e6);
        // the two girls whose DOAX2 neck is the retail mesh: the head file closes on it only if they coincide
        const bool same_mesh = it->first == "vco" || it->first == "vht";
        CKF(same_mesh ? n.shared >= 100 : n.shared < 10, "%s: %d shared neck vertices", suit->design, n.shared);
        CKF(n.worst < 1e-6, "%s: the neck is %.2f um off the head's edge", suit->design, n.worst * 1e6);
      }
      if (level == Level::kX045)
        CKF(c.worst * 1e6 >= it->second.doa4, "%s kX045: worst %.2f um", suit->design, c.worst * 1e6);
      else
        CKF(c.worst < 1e-6, "%s kX046: a seam is open by %.2f um in the game", suit->design, c.worst * 1e6);
    }
  }
  CKF(seen == 9, "%d of the 9 girls", seen);
}

void TestPruneUnusedTextures() {
  Group("prune_unused_textures");
  auto make_mesh = [](std::initializer_list<uint32_t> texs) {
    tpr::Bytes m(0x40 + 0x40 * texs.size(), 0);
    be::PackIntoU32(m, 0x18, static_cast<uint32_t>(texs.size()));
    size_t k = 0;
    for (uint32_t t : texs) {
      const size_t at = 0x40 + 0x40 * k++;
      be::PackIntoU32(m, at + 8, t);
    }
    return m;
  };
  std::vector<core::TexSpan> texs(5);
  for (size_t i = 0; i < texs.size(); ++i) texs[i].base = static_cast<uint32_t>((i + 1) * 0x1000);
  tpr::ObjGeo g;
  g.meshes.push_back(make_mesh({3, 0xFFFFFFFFu, 1}));
  g.meshes.push_back(make_mesh({1}));
  std::vector<tpr::ObjGeo> geos{g};

  core::PruneUnusedTextures(geos, texs);
  CKF(texs.size() == 2, "kept %zu textures, want 2", texs.size());
  CK(texs[0].base == 0x2000 && texs[1].base == 0x4000);
  const auto s0 = tpr::MeshTextures(geos[0].meshes[0]);
  const auto s1 = tpr::MeshTextures(geos[0].meshes[1]);
  CK(s0.size() == 3 && s0[0].texture == 1u && s0[1].texture == 0xFFFFFFFFu && s0[2].texture == 0u);
  CK(s1.size() == 1 && s1[0].texture == 0u);

  // Idempotent when all textures are used.
  core::PruneUnusedTextures(geos, texs);
  CK(texs.size() == 2 && tpr::MeshTextures(geos[0].meshes[0])[0].texture == 1u);

  // Out-of-range texture index fails cleanly.
  geos[0].meshes[0] = make_mesh({9});
  bool threw = false;
  try {
    core::PruneUnusedTextures(geos, texs);
  } catch (const ConvertError&) {
    threw = true;
  }
  CK(threw);
}

void TestHasCollarSheetAndShortSleeveCull() {
  Group("has_collar_sheet_and_short_sleeve_cull");
  chains::SheetPlan skirt_only;
  chains::SheetEntry s_skirt;
  s_skirt.s.ring = 0;
  s_skirt.s.bone = 2;
  skirt_only.push_back(s_skirt);
  CK(!chains::HasCollarSheet(skirt_only));

  chains::SheetPlan with_collar = skirt_only;
  chains::SheetEntry s_collar;
  s_collar.s.ring = 1;
  s_collar.s.bone = 0;
  with_collar.push_back(s_collar);
  CK(chains::HasCollarSheet(with_collar));

  // Short-sleeve fallback: arm_ob (oid 1) has no suit parts; cuff_x comes from sh_ob (oid 0) suit part (max |x|=0.22).
  core::Model suit, body;
  std::vector<std::optional<core::Object>> objects(2);
  objects[0].emplace();  // r_sh
  objects[1].emplace();  // r_arm (body only)

  auto make_part = [](const core::Model* m, std::initializer_list<core::Vec3> pts,
                      std::initializer_list<uint16_t> idx_list) {
    auto p = std::make_unique<core::Part>();
    p->model = m;
    for (const core::Vec3& v : pts) p->verts.push_back(core::Vert{v, {}});
    p->icount = static_cast<uint32_t>(idx_list.size());
    for (uint16_t i : idx_list) {
      p->ib.push_back(static_cast<uint8_t>(i >> 8));
      p->ib.push_back(static_cast<uint8_t>(i & 0xFF));
    }
    tpr::Bytes mesh(0x40, 0);
    be::PackIntoU32(mesh, 0x10, 0);
    be::PackIntoU32(mesh, 0x14, p->icount);
    be::PackIntoU32(mesh, 0x30, 5);  // triangle list
    p->meshes.push_back(std::move(mesh));
    return p;
  };
  // Body skin on sh_ob: 3 separated strip tris: neck (x=0.05..0.07), armpit covered (x=0.11..0.15), cuff (x=0.205..0.24).
  auto sh_skin = make_part(&body,
                           {{0.05, 0.40, 0.0}, {0.06, 0.41, 0.0}, {0.07, 0.40, 0.0},
                            {0.11, 0.37, 0.04}, {0.13, 0.37, 0.04}, {0.15, 0.37, 0.04},
                            {0.205, 0.36, 0.0}, {0.22, 0.36, 0.0}, {0.24, 0.36, 0.0}},
                           {0, 1, 2, 0xFFFF, 3, 4, 5, 0xFFFF, 6, 7, 8});
  // Short-sleeve suit part on sh_ob reaching x = 0.22 (cuff_x - 0.02 = 0.20).
  auto sh_sleeve = make_part(&suit, {{0.09, 0.38, 0.05}, {0.16, 0.38, 0.05}, {0.22, 0.37, 0.05}}, {0, 1, 2});
  auto arm_skin = make_part(&body, {{0.24, 0.36, 0.0}, {0.28, 0.36, 0.0}, {0.32, 0.36, 0.0}}, {0, 1, 2});
  objects[0]->ps = {sh_skin.get(), sh_sleeve.get()};
  objects[1]->ps = {arm_skin.get()};

  core::PyDict<int64_t, int64_t> chan2id;
  chan2id.Set(0x9108, 0);
  chan2id.Set(0x9008, 1);

  chains::CullCoveredSleeveSkin(objects, chan2id, body, suit);
  // Armpit tri (3,4,5) culled; neck (0,1,2) and cuff (6,7,8) kept as strip runs terminated by 0xFFFF -> 8 indices.
  CKF(sh_skin->icount == 8u, "expected 8 indices after short-sleeve cull, got %u", sh_skin->icount);
  const be::Reader ird(sh_skin->ib);
  CK(ird.U16(0) == 0u && ird.U16(2) == 1u && ird.U16(4) == 2u && ird.U16(6) == 0xFFFFu && ird.U16(8) == 6u &&
     ird.U16(10) == 7u && ird.U16(12) == 8u && ird.U16(14) == 0xFFFFu);
}

void TestTuckPelvisBack() {
  Group("tuck_pelvis_back");
  core::Model suit, body;
  // Minimal suit.cat with 1 CLOTH_DATA marking decl 1 vertex 1 as cloth-written (stride 12 -> off 12).
  std::vector<uint8_t> sc(0x100, 0);
  std::memcpy(sc.data() + 0x20, "GRID_WRITE", 10);
  be::PackIntoU32(sc, 0x30, 0x20);  // gw offset from C=0
  be::PackIntoU32(sc, 0x20 + 0x14, 0x30);  // write list rel to gw (at 0x50)
  be::PackIntoU32(sc, 0x20 + 0x24, 1);     // nwrite = 1
  be::PackIntoU32(sc, 0x50, (1u << 24) | 12u);  // decl 1, off 12 -> vertex 1
  suit.cat = std::make_shared<std::vector<uint8_t>>(std::move(sc));
  suit.geo.resize(1);
  tpr::Decl sdecl;
  tpr::Bytes tail(16, 0);
  be::PackIntoU32(tail, 4, 12);
  sdecl.tails = {tail};
  suit.geo[0].decls = {sdecl, sdecl};

  std::vector<std::optional<core::Object>> objects(1);
  objects[0].emplace();
  // Body pelvis skin: v0 back-hip interior (tucked -7mm), v1 border (untouched), v2 front (untouched).
  auto skin = std::make_unique<core::Part>();
  skin->model = &body;
  skin->verts = {core::Vert{{0.0, 0.02, -0.10}, {}}, core::Vert{{0.0, 0.02, -0.10}, {}},
                 core::Vert{{0.0, 0.02, +0.08}, {}}};
  skin->border = std::set<int64_t>{1};
  // Suit decl 1: mesh 0 = underwear (v0, untouched by cloth -> tucked), mesh 1 = cloth skirt (v1, written -> untouched).
  auto suit_p = std::make_unique<core::Part>();
  suit_p->model = &suit;
  suit_p->obj_id = 0;
  suit_p->decl_index = 1;
  suit_p->verts = {core::Vert{{0.0, 0.02, -0.10}, {}}, core::Vert{{0.0, 0.02, -0.105}, {}},
                   core::Vert{{0.0, -0.02, -0.10}, {}}, core::Vert{{0.0, 0.03, -0.10}, {}}};
  suit_p->icount = 6;
  for (uint16_t idx : {uint16_t(0), uint16_t(2), uint16_t(3), uint16_t(1), uint16_t(1), uint16_t(1)}) {
    suit_p->ib.push_back(static_cast<uint8_t>(idx >> 8));
    suit_p->ib.push_back(static_cast<uint8_t>(idx & 0xFF));
  }
  tpr::Bytes m0(0x40, 0), m1(0x40, 0);
  be::PackIntoU32(m0, 0x10, 0);
  be::PackIntoU32(m0, 0x14, 3);
  be::PackIntoU32(m1, 0x10, 3);
  be::PackIntoU32(m1, 0x14, 3);
  suit_p->meshes = {m0, m1};
  objects[0]->ps = {skin.get(), suit_p.get()};

  cloth::Spec sp;
  sp.owner = 0;
  cloth::SheetSpec sh;
  sh.off = 0;
  sh.obj = 0;
  sh.where.Set(1, cloth::WhereEntry{0, 1, suit_p.get()});
  sp.sheets.push_back(std::move(sh));

  // The skin the hip shapes are fitted to: the body's part, not the one the cloth is drawn with; nothing for no object.
  const std::vector<core::Vec3> seen = cloth::PelvisSkin(objects, 0, suit, {sp});
  CKF(seen.size() == 3 && seen[0] == skin->verts[0].pos && seen[2] == skin->verts[2].pos, "%zu skin points", seen.size());
  CK(cloth::PelvisSkin(objects, 0, suit, {}).size() == 7);  // no cloth: both parts
  CK(cloth::PelvisSkin(objects, -1, suit, {sp}).empty() && cloth::PelvisSkin(objects, 1, suit, {sp}).empty());

  cloth::TuckPelvisBack(objects, 0, suit, {sp});
  CKF(std::fabs(skin->verts[0].pos[2] - (-0.093)) < 1e-6, "skin back-hip not tucked: %.6f", skin->verts[0].pos[2]);
  CKF(skin->verts[1].pos[2] == -0.10, "border vert moved: %.6f", skin->verts[1].pos[2]);
  CKF(skin->verts[2].pos[2] == +0.08, "front vert moved: %.6f", skin->verts[2].pos[2]);
  CKF(std::fabs(suit_p->verts[0].pos[2] - (-0.093)) < 1e-6, "underwear vert not tucked: %.6f", suit_p->verts[0].pos[2]);
  CKF(suit_p->verts[1].pos[2] == -0.105, "cloth skirt vert moved: %.6f", suit_p->verts[1].pos[2]);
}

void TestFitPelvisBackColliders() {
  Group("fit_pelvis_back_colliders");
  // Build minimal 1-sheet MULTI_CLOTH chunk with 1 pinned node + 3 bone-2 ellipsoids (1 bounding, 2 repulsors: center & side).
  auto put_f32 = [](std::vector<uint8_t>& b, size_t o, float v) {
    uint32_t u = 0;
    std::memcpy(&u, &v, 4);
    be::PackIntoU32(b, o, u);
  };
  const size_t C = 0x30;
  const size_t gd = C + 0x40;          // 0x70
  const size_t fg = gd + 0x60;         // 0xD0 (1 node = 48B at gd+0x30..0x60)
  const size_t chain = fg + 0x40;      // 0x110 (1 pin = 32B at fg+0x20..0x40)
  const size_t total = chain + 3 * 0x50;
  std::vector<uint8_t> chunk(total, 0);
  be::PackIntoU32(chunk, 0x18, 1);     // 1 sheet
  be::PackIntoU32(chunk, 0x1C, 0x20);  // table at 0x20
  be::PackIntoU32(chunk, 0x20, static_cast<uint32_t>(C));
  be::PackIntoU32(chunk, C + 0x24, static_cast<uint32_t>(gd - C));
  be::PackIntoU32(chunk, C + 0x2C, static_cast<uint32_t>(fg - C));
  be::PackIntoU32(chunk, C + 0x38, static_cast<uint32_t>(chain - C));
  be::PackIntoU32(chunk, gd + 0x20, 0x30);
  be::PackIntoU32(chunk, gd + 0x24, 1);
  put_f32(chunk, gd + 0x30 + 8, -0.10f);
  put_f32(chunk, gd + 0x30 + 12, 1.0f);
  be::PackIntoU32(chunk, fg + 0x18, 0x20);
  be::PackIntoU32(chunk, fg + 0x1C, 1);
  be::PackIntoU32(chunk, fg + 0x20 + 0x14, 0x30);  // pin node 0

  auto set_ell = [&](size_t idx, uint32_t bnd, uint32_t nxt, float cx, float cy, float cz, float hx, float hy, float hz) {
    const size_t a = chain + idx * 0x50;
    be::PackIntoU32(chunk, a + 0x00, 4);
    be::PackIntoU32(chunk, a + 0x04, 2);
    be::PackIntoU32(chunk, a + 0x08, nxt);
    be::PackIntoU32(chunk, a + 0x14, bnd);
    put_f32(chunk, a + 0x30, cx);
    put_f32(chunk, a + 0x34, cy);
    put_f32(chunk, a + 0x38, cz);
    put_f32(chunk, a + 0x40, hx);
    put_f32(chunk, a + 0x44, hy);
    put_f32(chunk, a + 0x48, hz);
  };
  set_ell(0, 1, 0x50, 0.0f, 0.05f, -0.005f, 0.19f, 0.22f, 0.130f);   // bounding: back_z = -0.135
  set_ell(1, 0, 0xA0, 0.0f, 0.05f, -0.005f, 0.14f, 0.12f, 0.110f);   // center rep: back_z = -0.115
  set_ell(2, 0, 0x00, 0.06f, 0.01f, -0.020f, 0.09f, 0.13f, 0.100f);  // right rep: back_z = -0.120

  core::PyDict<int64_t, core::Vec3> bones;
  bones.Set(2, {0.0, 0.0, 0.0});
  // Center back point at (0, 0.05, -0.125) and right buttock point at (0.06, 0.01, -0.126).
  std::vector<core::Vec3> hips{{0.0, 0.05, -0.125}, {0.06, 0.01, -0.126}};
  const std::vector<uint8_t> out = cloth::FitClothChunk(chunk, bones, {0.0, 0.0, 0.0}, {}, hips, false, false, 0.0, true);
  const be::Reader rd(out);
  auto back_z = [&](size_t idx) { return rd.F32(chain + idx * 0x50 + 0x38) - rd.F32(chain + idx * 0x50 + 0x48); };
  auto front_z = [&](size_t idx) { return rd.F32(chain + idx * 0x50 + 0x38) + rd.F32(chain + idx * 0x50 + 0x48); };
  // Center rep clears -0.125 by 12 mm -> -0.137; right rep clears -0.126 by 12 mm -> -0.138 (not over-extended by center pt!).
  CKF(std::fabs(back_z(1) - (-0.137)) < 1e-4, "center rep back_z=%.5f want -0.137", back_z(1));
  CKF(std::fabs(back_z(2) - (-0.138)) < 1e-4, "right rep back_z=%.5f want -0.138", back_z(2));
  CKF(std::fabs(front_z(1) - 0.105) < 1e-4 && std::fabs(front_z(2) - 0.080) < 1e-4, "front faces must stay fixed");
  // Bounding ellipsoid extends to min_rep_zb - 0.025 = -0.163.
  CKF(std::fabs(back_z(0) - (-0.163)) < 1e-4, "bounding back_z=%.5f want -0.163", back_z(0));
}

// SuitFix::fit_hip_balls: each hip ball moves by the fewest whole millimetres that put the skin the pelvis's large shape
// leaves out 3 mm inside it. The numbers are worked out by hand below.
void TestFitHipBalls() {
  Group("fit_hip_balls");
  auto put_f32 = [](std::vector<uint8_t>& b, size_t o, float v) {
    uint32_t u = 0;
    std::memcpy(&u, &v, 4);
    be::PackIntoU32(b, o, u);
  };
  const size_t C = 0x30, gd = C + 0x40, fg = gd + 0x60, chain = fg + 0x40;  // as TestFitPelvisBackColliders
  std::vector<uint8_t> chunk(chain + 5 * 0x50, 0);
  be::PackIntoU32(chunk, 0x18, 1);
  be::PackIntoU32(chunk, 0x1C, 0x20);
  be::PackIntoU32(chunk, 0x20, static_cast<uint32_t>(C));
  be::PackIntoU32(chunk, C + 0x24, static_cast<uint32_t>(gd - C));
  be::PackIntoU32(chunk, C + 0x2C, static_cast<uint32_t>(fg - C));
  be::PackIntoU32(chunk, C + 0x38, static_cast<uint32_t>(chain - C));
  be::PackIntoU32(chunk, gd + 0x20, 0x30);
  be::PackIntoU32(chunk, gd + 0x24, 1);
  be::PackIntoU32(chunk, fg + 0x18, 0x20);
  be::PackIntoU32(chunk, fg + 0x1C, 1);
  be::PackIntoU32(chunk, fg + 0x20 + 0x14, 0x30);
  auto set_ell = [&](size_t idx, uint32_t bone, uint32_t bnd, float cx, float cy, float cz, float h) {
    const size_t a = chain + idx * 0x50;
    be::PackIntoU32(chunk, a + 0x00, 4);
    be::PackIntoU32(chunk, a + 0x04, bone);
    be::PackIntoU32(chunk, a + 0x08, idx == 4 ? 0u : static_cast<uint32_t>((idx + 1) * 0x50));
    be::PackIntoU32(chunk, a + 0x14, bnd);
    put_f32(chunk, a + 0x30, cx);
    put_f32(chunk, a + 0x34, cy);
    put_f32(chunk, a + 0x38, cz);
    for (size_t i = 0; i < 3; ++i) put_f32(chunk, a + 0x40 + 4 * i, h);
  };
  set_ell(0, 2, 1, 0.06f, 0.0f, 0.0f, 0.30f);    // a bound at a hip ball's place: no shape
  set_ell(1, 2, 0, 0.0f, 0.05f, 0.0f, 0.12f);    // the pelvis
  set_ell(2, 2, 0, 0.06f, 0.0f, -0.02f, 0.10f);  // the hip balls
  set_ell(3, 2, 0, -0.06f, 0.0f, -0.02f, 0.10f);
  set_ell(4, 6, 0, 0.06f, 0.0f, -0.02f, 0.10f);  // a thigh's shape

  core::PyDict<int64_t, core::Vec3> bones;
  const core::Vec3 b2{0.01, 0.9, 0.1};
  bones.Set(2, b2);
  auto at = [&](double x, double y, double z) { return core::Vec3{b2[0] + x, b2[1] + y, b2[2] + z}; };
  auto fit = [&](const std::vector<core::Vec3>* skin) {
    return cloth::FitClothChunk(chunk, bones, {0.0, 0.0, 0.0}, {}, {}, false, false, 0.0, false, skin);
  };
  CK(fit(nullptr) == chunk);
  // Right: 104.5 mm behind the ball's middle, 97 allowed: 8 mm back, none down. Left: 100 below and 40 behind (107.7 mm):
  // 10 down and 4 back is the shortest way in (90^2 + 36^2 = 9396 <= 97^2 = 9409; every shorter step pair stays outside).
  const std::vector<core::Vec3> skin{at(0.06, 0.0, -0.1245), at(-0.06, -0.10, -0.06),
                                     at(0.0, -0.12, -0.16),    // the middle: the cloth spans it
                                     at(0.03, 0.054, -0.108),  // inside the pelvis by more than 3 mm, outside the ball
                                     at(0.06, -0.14, -0.10),   // below the hips
                                     at(0.06, 0.0, 0.20)};     // in front
  const std::vector<uint8_t> out = fit(&skin);
  std::vector<uint8_t> want = chunk;
  put_f32(want, chain + 2 * 0x50 + 0x38, -0.028f);
  put_f32(want, chain + 3 * 0x50 + 0x34, -0.010f);
  put_f32(want, chain + 3 * 0x50 + 0x38, -0.024f);
  CK(out.size() == want.size());
  const be::Reader got(out), exp(want);
  for (size_t o = 0; o + 4 <= out.size() && out.size() == want.size(); o += 4) {
    const bool pos = o == chain + 2 * 0x50 + 0x38 || o == chain + 3 * 0x50 + 0x34 || o == chain + 3 * 0x50 + 0x38;
    if (pos) {
      CKF(std::fabs(got.F32(o) - exp.F32(o)) < 1e-6, "0x%zx: %.4f, want %.4f", o, got.F32(o), exp.F32(o));
    } else {
      CKF(got.U32(o) == exp.U32(o), "0x%zx changed", o);
    }
  }
  // Skin already inside: nothing moves. Skin no ball can reach: refused, not left as it is.
  const std::vector<core::Vec3> in{at(0.06, 0.0, -0.116), at(-0.06, 0.0, -0.116)}, beyond{at(0.06, 0.0, -0.20)};
  CK(fit(&in) == chunk);
  bool threw = false;
  try {
    fit(&beyond);
  } catch (const std::exception& e) {
    threw = std::string(e.what()).find("fit_hip_balls") != std::string::npos;
  }
  CK(threw);
}

void TestMultiCopyTdpackSubpack() {
  Group("multi_copy_tdpack_subpack");
  // Build a synthetic 2-copy DOAX2 .cat with sec2 entry 0x01000200 (copy_tab[0] -> obj 111/113, copy_tab[1] -> obj
  // 74/76) and a 2-subpack tdpack at +8 where sub[0] has kind-2 sheet on obj 113 and sub[1] has kind-2 sheet on obj 76.
  auto make_sub = [](uint16_t obj_id) -> std::vector<uint8_t> {
    sheet::Kind2Sheet s;
    s.ring = 0;
    s.axis = 1;
    s.bone = 2;
    s.obj = obj_id;
    s.cols = 3;
    s.segs = 2;
    s.split = 255;
    s.coeff = {0.0, 0.01, 0.05, 0.05, 0.003, 0.01, 0.4, 0.0, 0.3, 0.015};
    s.lateral = {0.03, 0.03};
    s.segment = {0.04, 0.04, 0.04};
    s.anchor = {{0.1, 0.0, 0.0}, {0.0, 0.0, 0.1}, {-0.1, 0.0, 0.0}};
    s.map_words = {0, 32, 64, 96, 128, 160};
    std::vector<uint8_t> sub(16, 0);
    sub[0] = 2;
    be::PackIntoU32(sub, 4, 16);
    sub[8] = 0xFF;
    const auto enc = sheet::EncodeSheet(s, 16);
    sub.insert(sub.end(), enc.begin(), enc.end());
    while (sub.size() % 16 != 0) sub.push_back(0);
    return sub;
  };
  const auto sub0 = make_sub(113);
  const auto sub1 = make_sub(76);
  // Layout: 0x00..0x18 header, 0x18..0x30 copy_tab[0], 0x30..0x48 copy_tab[1], 0x48..0x50 ptrs[2],
  // 0x50..0x60 sec2 dir, 0x60.. tdpack (0x50 hdr + sub0 + sub1).
  std::vector<uint8_t> cat(0x60 + 0x50, 0);
  std::memcpy(cat.data(), "CAT\0", 4);
  be::PackIntoU32(cat, 4, 0x50);  // sec2
  be::PackIntoU32(cat, 8, 0x60);  // tdpack
  // copy_tab[0]: bone 0->111, bone 2->113, term
  be::PackIntoU32(cat, 0x18, 0);
  be::PackIntoU32(cat, 0x1C, 111);
  be::PackIntoU32(cat, 0x20, 2);
  be::PackIntoU32(cat, 0x24, 113);
  be::PackIntoU32(cat, 0x28, 0xFFFFFFFFu);
  // copy_tab[1]: bone 0->74, bone 2->76, term
  be::PackIntoU32(cat, 0x30, 0);
  be::PackIntoU32(cat, 0x34, 74);
  be::PackIntoU32(cat, 0x38, 2);
  be::PackIntoU32(cat, 0x3C, 76);
  be::PackIntoU32(cat, 0x40, 0xFFFFFFFFu);
  // 0x01000200 pointer table at 0x48
  be::PackIntoU32(cat, 0x48, 0x18);
  be::PackIntoU32(cat, 0x4C, 0x30);
  // sec2 at 0x50
  be::PackIntoU32(cat, 0x50, 0x01000200u);
  be::PackIntoU32(cat, 0x54, 0x48);
  // tdpack header at 0x60
  std::memcpy(cat.data() + 0x60, "tdpack\0\0", 8);
  be::PackIntoU32(cat, 0x60 + 0x18, 2);  // cnt = 2
  be::PackIntoU32(cat, 0x60 + 0x30, 0x50);
  be::PackIntoU32(cat, 0x60 + 0x34, static_cast<uint32_t>(0x50 + sub0.size()));
  cat.insert(cat.end(), sub0.begin(), sub0.end());
  cat.insert(cat.end(), sub1.begin(), sub1.end());

  const auto s_def = chains::ReadDoax2Sheets(cat);
  const auto s_c0 = chains::ReadDoax2Sheets(cat, std::set<int64_t>{111, 113});
  const auto s_c1 = chains::ReadDoax2Sheets(cat, std::set<int64_t>{74, 76});
  CKF(s_def.size() == 1 && s_def[0].obj == 113, "default sub[0] obj=%u", unsigned(s_def.empty() ? 0 : s_def[0].obj));
  CKF(s_c0.size() == 1 && s_c0[0].obj == 113, "copy 0 obj=%u", unsigned(s_c0.empty() ? 0 : s_c0[0].obj));
  CKF(s_c1.size() == 1 && s_c1[0].obj == 76, "copy 1 obj=%u", unsigned(s_c1.empty() ? 0 : s_c1[0].obj));
}

void TestWave3SheetShapesAndMiniSkirtCoeff() {
  Group("wave3_sheet_shapes_and_miniskirt_coeff");
  // Identity retarget map on pelvis (2), R hip/knee (14,17), L hip/knee (33,36).
  core::Model body, suit;
  body.joint.Set(2, {0.0, 0.0, 0.0});
  body.joint.Set(14, {-0.08, -0.05, 0.0});
  body.joint.Set(17, {-0.08, -0.45, 0.0});
  body.joint.Set(33, {0.08, -0.05, 0.0});
  body.joint.Set(36, {0.08, -0.45, 0.0});
  core::Maps maps;
  for (int64_t bid : {2, 14, 17, 33, 36}) {
    core::RetargetMap rm;
    rm.kind = core::RetargetMap::kMove;
    rm.p0 = body.joint.At(bid);
    rm.q0 = body.joint.At(bid);
    maps.maps.Set(bid, rm);
  }
  core::PyDict<int64_t, core::Vec3> bind4;
  core::PyDict<int64_t, int64_t> chan2id;
  chan2id.Set(0x9002, 0);
  bind4.Set(0, {0.0, 0.0, 0.0});
  chan2id.Set(0x9006, 1);
  bind4.Set(1, {-0.08, -0.05, 0.0});
  chan2id.Set(0x9007, 2);
  bind4.Set(2, {-0.08, -0.45, 0.0});
  chan2id.Set(0x900C, 3);
  bind4.Set(3, {0.08, -0.05, 0.0});
  chan2id.Set(0x900D, 4);
  bind4.Set(4, {0.08, -0.45, 0.0});

  // Synthetic 1-decl pelvis object with 6 vertices (3 cols x 2 rows) and matching src_stride = dst_stride = 32.
  tpr::Decl d;
  d.head = {};
  d.head[5] = 6;
  d.head[8] = 1;
  d.tails = {std::vector<uint8_t>(16, 0)};
  be::PackIntoU32(d.tails[0], 4, 32);
  suit.geo.resize(1);
  suit.geo[0].decls.push_back(d);
  std::vector<tpr::ObjGeo> geos(1);
  geos[0].decls.push_back(d);

  core::Part part;
  part.model = &suit;
  part.obj_id = 0;
  part.decl_index = 0;
  part.has_srcv = true;
  const std::array<core::Vec3, 6> pts = {{{0.10, -0.04, 0.00},
                                          {0.11, -0.08, 0.00},
                                          {0.00, -0.04, 0.10},
                                          {0.00, -0.08, 0.11},
                                          {-0.10, -0.04, 0.00},
                                          {-0.11, -0.08, 0.00}}};
  for (const auto& pt : pts) {
    part.verts.push_back({pt, {}});
    part.srcv.push_back({pt, {}});
  }
  std::vector<std::optional<core::Object>> objects(1);
  objects[0] = core::Object{{&part}, {}};

  auto run_sheet = [&](double c0, double c2, double c4, double c9, std::vector<sheet::Shape> shapes,
                       const chains::SheetTuning& tuning = {}) {
    chains::SheetEntry se;
    se.oid = 0;
    se.frame = 0;
    se.kmap = {{0, &part}};
    se.s.ring = 0;
    se.s.axis = 1;
    se.s.bone = 2;
    se.s.obj = 0;
    se.s.cols = 3;
    se.s.segs = 2;
    se.s.split = 255;
    se.s.coeff = {c0, 0.01, c2, 0.05, c4, 0.01, 0.4, 0.0, 0.3, c9};
    se.s.lateral = {0.03, 0.03};
    se.s.segment = {0.04, 0.04, 0.04};
    se.s.anchor = {{0.10, 0.0, 0.0}, {0.0, 0.0, 0.10}, {-0.10, 0.0, 0.0}};
    se.s.map_words = {0, 32, 64, 96, 128, 160};
    se.s.shapes = std::move(shapes);
    chains::SheetPlan sp{se};
    const auto sec = chains::BuildSection(nullptr, &sp, objects, geos, bind4, chan2id, body, maps, false, tuning);
    return sheet::DecodeSheetAt(sec, 0, 0);
  };

  // 1. Fitted mini-skirt / sheer wrap with rear glute capsule (vks_hn_d): preserves stiffness, adds +8mm to bone 6/12
  //    k2 capsules, keeps rear glute k7 capsule untouched, and trims main thigh k7 to ly=+4mm, z0>=0.080, no +8mm bloat.
  const auto tight = run_sheet(0.005, 0.05, 0.003, 0.015,
                               {{6, 2, {1.0, 0.0, -0.003, 0.098, -0.22, -0.02}},
                                {130, 7, {0.0, 0.015, 0.094, 0.120, 0.01, 0.35}},
                                {130, 7, {0.045, -0.027, 0.045, 0.046, 0.0, 0.026}}});
  CKF(std::fabs(tight.coeff[2] - 0.05) < 1e-5 && std::fabs(tight.coeff[4] - 0.003) < 1e-5,
      "tight mini-skirt coeffs preserved: c2=%.4f c4=%.4f", tight.coeff[2], tight.coeff[4]);
  CKF(tight.shapes.size() == 3, "3 shapes");
  CKF(std::fabs(tight.shapes[0].params[3] - 0.106) < 1e-4, "bone 6 k2 r=%.4f want 0.106 (+8mm)",
      tight.shapes[0].params[3]);
  CKF(std::fabs(tight.shapes[1].params[1] - 0.004) < 1e-4 && std::fabs(tight.shapes[1].params[2] - 0.094) < 1e-4 &&
          std::fabs(tight.shapes[1].params[4] - 0.080) < 1e-4,
      "wrap-skirt main thigh k7 trimmed: ly=%.4f r0=%.4f z0=%.4f", tight.shapes[1].params[1],
      tight.shapes[1].params[2], tight.shapes[1].params[4]);
  CKF(std::fabs(tight.shapes[2].params[1] - (-0.027)) < 1e-4 && std::fabs(tight.shapes[2].params[2] - 0.045) < 1e-4,
      "rear glute k7 preserved: ly=%.4f r0=%.4f", tight.shapes[2].params[1], tight.shapes[2].params[2]);

  // 2. Standard flowy skirt (c0=0.02, c2=0.60, no rear glute): gets +8mm centered thigh k7 and retail fluidity boost.
  const auto flowy = run_sheet(0.02, 0.60, 0.015, 0.008, {{130, 7, {0.0, 0.015, 0.094, 0.120, 0.01, 0.35}}});
  CKF(std::fabs(flowy.coeff[4] - 0.020) < 1e-5 && std::fabs(flowy.coeff[9] - 0.012) < 1e-5,
      "flowy skirt boosted: c4=%.4f c9=%.4f", flowy.coeff[4], flowy.coeff[9]);
  CKF(std::fabs(flowy.shapes[0].params[1] - 0.0) < 1e-4 && std::fabs(flowy.shapes[0].params[2] - 0.102) < 1e-4,
      "standard main thigh k7 centered & +8mm: ly=%.4f r0=%.4f", flowy.shapes[0].params[1],
      flowy.shapes[0].params[2]);

  // 3. Sheer chiffon wrap skirt (c0=0.005, c2=0.50, no offsets): preserves authentic DOAX2 chiffon coeffs.
  const auto sheer = run_sheet(0.005, 0.50, 0.015, 0.008, {});
  CKF(std::fabs(sheer.coeff[4] - 0.015) < 1e-5 && std::fabs(sheer.coeff[9] - 0.008) < 1e-5,
      "sheer chiffon coeffs preserved: c4=%.4f c9=%.4f", sheer.coeff[4], sheer.coeff[9]);

  // 4. kX046 (SheetTuning::authored): the ring keeps DOAX2's own cinch (0.03 of a 0.14 chord here; the maps are the
  //    identity) and its coefficients. Without it the ring opens to 98 % of the chord.
  const std::vector<sheet::Shape> thighs = {{130, 7, {0.0, 0.015, 0.094, 0.120, 0.01, 0.35}},
                                            {6, 2, {1.0, 0.0, -0.003, 0.098, -0.22, -0.02}}};
  const auto authored = run_sheet(0.02, 0.45, 0.015, 0.008, thighs, {.authored = true});
  CKF(flowy.lateral.size() == 2 && authored.lateral.size() == 2, "two rows");
  if (flowy.lateral.size() == 2 && authored.lateral.size() == 2)
    CKF(std::fabs(authored.lateral[0] - 0.03) < 1e-6 && std::fabs(authored.lateral[1] - 0.03) < 1e-6 &&
            flowy.lateral[0] > 0.13 && flowy.lateral[1] > 0.13,
        "lateral authored %.4f %.4f (want 0.03), opened %.4f %.4f (want > 0.13)", authored.lateral[0],
        authored.lateral[1], flowy.lateral[0], flowy.lateral[1]);
  CKF(std::fabs(authored.coeff[2] - 0.45) < 1e-5 && std::fabs(authored.coeff[4] - 0.015) < 1e-5 &&
          std::fabs(authored.coeff[9] - 0.008) < 1e-5,
      "authored coeffs: c2=%.4f c4=%.4f c9=%.4f", authored.coeff[2], authored.coeff[4], authored.coeff[9]);
  // The 8 mm on the thigh colliders is its own switch: on with authored alone, off for vco_cs_j.
  const auto bare = run_sheet(0.02, 0.45, 0.015, 0.008, thighs, {.authored = true, .thigh_margin = false});
  CKF(authored.shapes.size() == 2 && bare.shapes.size() == 2, "two shapes");
  if (authored.shapes.size() == 2 && bare.shapes.size() == 2)
    CKF(std::fabs(authored.shapes[0].params[2] - 0.102) < 1e-4 && std::fabs(authored.shapes[1].params[3] - 0.106) < 1e-4 &&
            std::fabs(bare.shapes[0].params[2] - 0.094) < 1e-4 && std::fabs(bare.shapes[1].params[3] - 0.098) < 1e-4,
        "thigh radii with the margin %.4f %.4f, without %.4f %.4f", authored.shapes[0].params[2],
        authored.shapes[1].params[3], bare.shapes[0].params[2], bare.shapes[1].params[3]);
}

void TestTorsoFitNeckClamp() {
  Group("torso_fit_neck_clamp");
  core::TorsoFit tf{};
  tf.yh2 = 0.0;
  tf.yh4 = 0.0;
  tf.ys2 = 0.45;
  tf.ys4 = 0.46;
  tf.zh2 = 0.0;
  tf.zh4 = -0.015;
  tf.zs2 = 0.0;
  tf.zs4 = -0.001;
  tf.xh = 1.025;
  tf.xs = 1.115;
  tf.a = (tf.ys4 - tf.yh4) / (tf.ys2 - tf.yh2);
  tf.neck_clamp = true;
  tf.yb2 = 0.482;
  tf.yt2 = 0.595;
  tf.a_neck = (0.595 - tf.ys4) / (tf.yt2 - tf.ys2);

  core::RetargetMap m{};
  m.kind = core::RetargetMap::kTorso;
  m.torso = &tf;

  // Below shoulder height: exact legacy TorsoFit.
  const core::Vec3 lo = m(core::Vec3{0.10, 0.30, 0.02});
  const double t_lo = 0.30 / 0.45;
  CKF(std::fabs(lo[0] - 0.10 * (tf.xh + (tf.xs - tf.xh) * t_lo)) < 1e-9, "below-shoulder x unchanged");
  CKF(std::fabs(lo[1] - tf.a * 0.30) < 1e-9, "below-shoulder y unchanged");
  CKF(std::fabs(lo[2] - (0.02 + tf.zh4 + (tf.zs4 - tf.zh4) * t_lo)) < 1e-9, "below-shoulder z unchanged");

  // Neck top ring (|x| <= 0.065, y == yt2): 1.0x width, exact yt4 height, shoulder-clamped Z (no forward tilt).
  const core::Vec3 nk = m(core::Vec3{0.045, tf.yt2, -0.040});
  CKF(std::fabs(nk[0] - 0.045) < 1e-9, "neck x stays 1.0x: %.6f", nk[0]);
  CKF(std::fabs(nk[1] - 0.595) < 1e-9, "neck top y hits yt4: %.6f", nk[1]);
  CKF(std::fabs(nk[2] - (-0.040 + tf.zs4)) < 1e-9, "neck z clamped to shoulder shift: %.6f", nk[2]);

  // Shoulder-cap/arm seam (|x| >= 0.125, y > ys2): keeps shoulder scale xs, 1:1 Y, and shoulder-clamped Z.
  const core::Vec3 arm = m(core::Vec3{0.25, tf.ys2 + 0.025, 0.010});
  CKF(std::fabs(arm[0] - 0.25 * tf.xs) < 1e-9, "arm seam x stays xs: %.6f", arm[0]);
  CKF(std::fabs(arm[1] - (tf.ys4 + 0.025)) < 1e-9, "arm seam y stays 1:1: %.6f", arm[1]);
  CKF(std::fabs(arm[2] - (0.010 + tf.zs4)) < 1e-9, "arm seam z clamped to shoulder shift: %.6f", arm[2]);
}

// ---- kX046: hang maps, sheet tuning, waist origin (in TestChestColliderRetarget), node-target chains, specular means ----

// core::HangMaps: below the hip joints cloth follows the legs' own scales. Numbers chosen so that the torso fit's
// extrapolation (scale 1.2) and the legs' (1.1 above the knee, 0.975 below it) put every point somewhere else.
void TestHangMaps() {
  Group("hang_maps");
  core::Model body, ref;
  core::PyDict<int64_t, int64_t> chan2id;
  int64_t next = 100;
  // body id, DOA4 channel, DOAX2 joint, DOA4 joint. The knees' heights differ left to right: the fit takes their mean.
  auto joint = [&](int64_t bid, int64_t code, core::Vec3 x2, core::Vec3 d4) {
    body.joint.Set(bid, x2);
    chan2id.Set(code, next);
    ref.joint.Set(next++, d4);
  };
  joint(14, 0x9006, {-0.08, 0.90, 0.0}, {-0.084, 0.93, 0.01});
  joint(33, 0x900C, {0.08, 0.90, 0.0}, {0.084, 0.93, 0.01});
  joint(17, 0x9007, {-0.08, 0.52, 0.0}, {-0.084, 0.50, 0.01});
  joint(36, 0x900D, {0.08, 0.48, 0.0}, {0.084, 0.48, 0.01});
  joint(9, 0x9003, {-0.08, 0.10, 0.0}, {-0.084, 0.10, 0.01});
  joint(28, 0x9009, {0.08, 0.10, 0.0}, {0.084, 0.10, 0.01});

  core::Maps base;
  base.torso = std::make_unique<core::TorsoFit>(
      core::TorsoFit{0.90, 0.93, 1.40, 1.53, 0.0, 0.01, 0.0, 0.03, 1.05, 1.15, 1.2});
  core::RetargetMap torso;
  torso.kind = core::RetargetMap::kTorso;
  torso.torso = base.torso.get();
  base.maps.Set(2, torso);
  base.maps.Set(14, Seg({-0.08, 0.90, 0.0}, {-0.084, 0.93, 0.01}, 1, 1.1));

  const core::Maps hang = core::HangMaps(base, body, ref, chan2id);
  auto near3 = [](const core::Vec3& a, const core::Vec3& b) {
    return std::fabs(a[0] - b[0]) < 1e-12 && std::fabs(a[1] - b[1]) < 1e-12 && std::fabs(a[2] - b[2]) < 1e-12;
  };
  // At and above the hip line, and for a map that is not the torso's: the base maps to the bit.
  for (const core::Vec3& p : {core::Vec3{0.12, 0.90, 0.05}, core::Vec3{-0.10, 1.05, -0.08}, core::Vec3{0.05, 1.45, 0.0}})
    CK(hang.At(2)(p) == base.At(2)(p));
  CK(hang.At(14)(core::Vec3{-0.09, 0.70, 0.02}) == base.At(14)(core::Vec3{-0.09, 0.70, 0.02}));
  // Below: the thigh scale to the knee, the shin scale from it; x keeps the hip ratio between the hip joints and moves with
  // them outside; z keeps the hip shift (the torso fit's z would tilt to -0.002 at 0.30).
  struct Row {
    core::Vec3 in, out;
  };
  for (const Row& r : {Row{{0.05, 0.70, 0.03}, {0.0525, 0.71, 0.04}}, Row{{0.10, 0.70, 0.03}, {0.104, 0.71, 0.04}},
                       Row{{-0.10, 0.70, 0.03}, {-0.104, 0.71, 0.04}}, Row{{0.20, 0.50, 0.0}, {0.204, 0.49, 0.01}},
                       Row{{0.20, 0.30, 0.0}, {0.204, 0.295, 0.01}}}) {
    const core::Vec3 got = hang.At(2)(r.in);
    CKF(near3(got, r.out), "(%g %g %g) -> (%.6f %.6f %.6f), want (%.6f %.6f %.6f)", r.in[0], r.in[1], r.in[2], got[0],
        got[1], got[2], r.out[0], r.out[1], r.out[2]);
  }
  // No step at the hip line.
  const core::Vec3 above = hang.At(2)(core::Vec3{0.15, 0.90, 0.0}), below = hang.At(2)(core::Vec3{0.15, 0.90 - 1e-9, 0.0});
  CK(std::fabs(above[0] - below[0]) < 1e-8 && std::fabs(above[1] - below[1]) < 1e-8 && std::fabs(above[2] - below[2]) < 1e-8);
  // The base maps the other parts use are untouched: still the torso line below the hips.
  CKF(std::fabs(base.At(2)(core::Vec3{0.0, 0.70, 0.0})[1] - 0.69) < 1e-12, "base y %.6f", base.At(2)(core::Vec3{0.0, 0.70, 0.0})[1]);
}

// EffectiveRowsAt: every suit keeps its table rows below kX046; from kX046 exactly the ClothFixFor designs change.
void TestEffectiveRows() {
  Group("effective_rows");
  auto same = [](const SuitRecipe& s, const EffectiveRows& e) {
    const SuitFix& f = FixFor(s);
    const auto eq = [](const char* a, const char* b) { return a == b || (a && b && std::string_view(a) == b); };
    return e.recipe.gen_cloth == s.gen_cloth && e.recipe.port_cloth == s.port_cloth && eq(e.fix.port_chains, f.port_chains) &&
           e.fix.port_sheets == f.port_sheets && e.fix.soft_hem == f.soft_hem && e.fix.skirt_k1 == f.skirt_k1 &&
           e.fix.bust_cover == f.bust_cover && e.fix.retail_sheet_ayane == f.retail_sheet_ayane && !e.hang_sheet &&
           e.thigh_margin;
  };
  std::set<std::string> changed;
  int below = 0;
  for (const SuitRecipe& s : Suits()) {
    below += !same(s, EffectiveRowsAt(s, Level::kX045));
    if (!same(s, EffectiveRowsAt(s, Level::kX046))) changed.insert(std::string(s.design) + " c" + std::to_string(s.colour));
  }
  CKF(below == 0, "%d suits differ from their rows at kX045", below);
  std::string list;
  for (const std::string& c : changed) list += c + ", ";
  // vay_sk_d c0 and c1 have the skirt; its other colours carry no cloth and keep their rows.
  std::set<std::string> want;
  for (const SuitRecipe& s : Suits()) {
    const std::string_view d = s.design;
    if (d == "vks_on_o" || d == "vco_cs_j" || (d == "vay_sk_d" && (s.gen_cloth || FixFor(s).retail_sheet_ayane)))
      want.insert(std::string(d) + " c" + std::to_string(s.colour));
  }
  CKF(changed == want && want.size() >= 3, "changed at kX046: %s", list.c_str());

  auto rows = [](std::string_view design) -> std::optional<EffectiveRows> {
    for (const SuitRecipe& s : Suits())
      if (design == s.design && (design != "vay_sk_d" || s.gen_cloth || FixFor(s).retail_sheet_ayane))
        return EffectiveRowsAt(s, Level::kX046);
    return std::nullopt;
  };
  const auto o = rows("vks_on_o"), d = rows("vay_sk_d"), j = rows("vco_cs_j");
  CK(o && d && j);
  if (!o || !d || !j) return;
  for (const auto& e : {*o, *d})
    CK(e.fix.port_sheets && e.hang_sheet && e.thigh_margin && !e.recipe.gen_cloth && !e.fix.soft_hem && !e.fix.skirt_k1 &&
       !e.fix.retail_sheet_ayane);
  CK(o->fix.port_chains == nullptr);
  CK(d->fix.port_chains && std::string_view(d->fix.port_chains).empty());  // "": every chain (both hip chains)
  CK(j->fix.port_chains && std::string_view(j->fix.port_chains).empty() && !j->thigh_margin && !j->hang_sheet);
}

// A one-joint chain whose target word names a whole object (vco_cs_j's sleeve ribbons): Prep writes the vertex lists the
// game's vertex chains need. Fixture: the chain fixture's second record, on the right shoulder bone (8, body id 18).
void TestNodeTargetChain() {
  Group("node_target_chain");
  auto make = [](uint32_t target, uint8_t joints) {
    auto f = MakeChainFixture();
    core::Bytes cat = *f->suit.cat;
    const size_t base = 0x70, rec = base + 0x90;
    cat[base + 8] = 5;  // the first chain's directory kind: only the second record stays a kind-1 chain
    cat[rec] = joints;
    cat[rec + 1] = 8;
    be::PackIntoU32(cat, base + 0x230, target);
    be::PackIntoU32(cat, rec + 0x50, 0);  // no C list, no D list
    be::PackIntoU32(cat, rec + 0x54, 0);
    f->suit.cat = std::make_shared<const core::Bytes>(std::move(cat));
    // Object 5: decl 0 with four vertices at stride 0x20 (vertices 1 and 3 share a place), decl 1 empty.
    tpr::Decl d = StrideDecl(0x20);
    d.head[5] = 4;
    d.elems = {{0, 4, 0x2A23B9u, 0, 0, 0, 0}, {0xFF, 0, 0xFFFFFFFFu, 0, 0, 0, 0}};
    f->suit.geo[5].decls = {d};
    f->suit.x.data.assign(4 * 0x20, 0);
    const float v[4][3] = {{0.0f, 0.0f, 0.0f}, {0.0f, -0.0625f, 0.0f}, {0.03125f, -0.125f, 0.0f}, {0.0f, -0.0625f, 0.0f}};
    for (size_t i = 0; i < 4; ++i)
      for (size_t q = 0; q < 3; ++q) be::PackIntoU32(f->suit.x.data, i * 0x20 + 4 + 4 * q, std::bit_cast<uint32_t>(v[i][q]));
    core::Bytes vb(8, 0);
    be::PackIntoU32(vb, 4, 4 * 0x20);
    f->suit.vbs = {vb};
    f->body.joint.Set(18, {-0.15625, 0.9375, 0.0});
    f->chan2id.Set(0x9008, 0);
    return f;
  };
  auto f = make(0x00050000u, 1);
  std::optional<chains::Plan> plan;
  std::string what;
  try {
    plan = chains::Prep(f->suit, f->objects, "", f->maps, f->chan2id, f->body, false);
  } catch (const std::exception& e) {
    what = e.what();
  }
  CKF(what.empty() && plan && plan->size() == 1, "Prep: %zu chains (want 1) %s", plan ? plan->size() : 0, what.c_str());
  if (plan && plan->size() == 1) {
    const chains::Chain& ch = (*plan)[0].c;
    CK(ch.node_target && ch.obj == 5 && ch.blocks.size() == 1);
    CK((ch.words == std::vector<std::vector<uint32_t>>{{0x00u}, {0x20u, 0x60u}, {0x40u}}));
    // Pivot = the record's (0, -0.0625, -0.0625) + the shoulder joint; the node is at (0.0625, 0.875, -0.125); +y by the
    // record's segment length 0.05.
    const float len = std::bit_cast<float>(0x3d4ccccdu);
    const float want[3][3] = {{0.21875f, len, -0.0625f}, {0.21875f, len - 0.0625f, -0.0625f}, {0.25f, len - 0.125f, -0.0625f}};
    if (ch.blocks.size() == 1) {
      CKF(ch.blocks[0].size() == 3, "%zu list vertices (want 3: the seam pair shares one)", ch.blocks[0].size());
      for (size_t i = 0; i < ch.blocks[0].size() && i < 3; ++i) {
        const std::vector<uint8_t> b(ch.blocks[0][i].begin(), ch.blocks[0][i].end());
        for (size_t q = 0; q < 3; ++q) {
          const float got = std::bit_cast<float>(BeU32(b, 4 * q));
          CKF(std::fabs(got - want[i][q]) < 1e-6f, "vertex %zu axis %zu: %.6f, want %.6f", i, q, got, want[i][q]);
        }
      }
    }
  }
  // Only a one-joint chain is taken that way, and only a target that can be an object: the rest is still refused.
  for (const auto& [target, joints] : {std::pair<uint32_t, uint8_t>{0x00050000u, 2}, {0x10050000u, 1}, {0x00050005u, 1}}) {
    auto g = make(target, joints);
    what.clear();
    try {
      (void)chains::Prep(g->suit, g->objects, "", g->maps, g->chan2id, g->body, false);
    } catch (const std::exception& e) {
      what = e.what();
    }
    CKF(Has(what, "chain target word"), "target %08x with %u joints is refused: '%s'", target, unsigned(joints), what.c_str());
  }
}

// SpecularMapMeans / ScaleSpecularByMapMeans: the dropped specular map's mean over the surface that uses it, by area, read
// through TEXCOORD3.
void TestSpecularMapMeans() {
  Group("specular_map_means");
  constexpr uint32_t kVb = 0x400, kIb = 0x600;
  core::Model suit;
  // Texture 0: 4 x 4 8_8_8_8 (A R G B bytes), white but for texel (0, 0) = (255, 0, 51) and texel (2, 0) = (51, 102, 0).
  // Texture 1: a format the decoder does not read (Xenos 5_6_5, 4).
  auto tex = [](uint32_t fmt) {
    core::Bytes d(24, 0);
    be::PackIntoU32(d, 0, 0x80000000u);          // tiled
    be::PackIntoU32(d, 4, fmt | (2u << 6));      // base 0, 8-in-32
    be::PackIntoU32(d, 8, 3u | (3u << 13));      // 4 x 4
    be::PackIntoU32(d, 12, (2u << 1) | (1u << 4));  // R, G, B from bytes 1, 2, 3
    return tpr::Res{tpr::MakeFourcc("TX2D"), d};
  };
  suit.x.res = {tex(6), tex(4)};
  suit.x.data.assign(0x700, 0);
  std::fill(suit.x.data.begin(), suit.x.data.begin() + 0x200, uint8_t(255));
  auto texel = [&](size_t at, uint8_t r, uint8_t g, uint8_t b) {
    suit.x.data[at + 1] = r, suit.x.data[at + 2] = g, suit.x.data[at + 3] = b;
  };
  texel(0, 255, 0, 51);
  texel(8, 51, 102, 0);
  // Two triangles of areas 1 : 3 (vertices 0-2 over texel (0, 0), 3-5 over texel (2, 0)). Their TEXCOORD0 is over white.
  const float pos[6][3] = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 0}, {3, 0, 0}, {0, 1, 0}};
  tpr::Decl d = StrideDecl(0x1C);
  d.head[5] = 6;
  d.elems = {{0, 0, 0x2A23B9u, 0, 0, 0, 0}, {0, 0x0C, 0x2C23A5u, 0, 5, 3, 0}, {0, 0x14, 0x2C23A5u, 0, 5, 0, 0},
             {0xFF, 0, 0xFFFFFFFFu, 0, 0, 0, 0}};
  for (size_t i = 0; i < 6; ++i) {
    const size_t o = kVb + i * 0x1C;
    const float uv3[2] = {i < 3 ? 0.125f : 0.625f, 0.125f}, uv0[2] = {0.875f, 0.875f};
    for (size_t q = 0; q < 3; ++q) be::PackIntoU32(suit.x.data, o + 4 * q, std::bit_cast<uint32_t>(pos[i][q]));
    for (size_t q = 0; q < 2; ++q) be::PackIntoU32(suit.x.data, o + 12 + 4 * q, std::bit_cast<uint32_t>(uv3[q]));
    for (size_t q = 0; q < 2; ++q) be::PackIntoU32(suit.x.data, o + 20 + 4 * q, std::bit_cast<uint32_t>(uv0[q]));
  }
  const uint16_t idx[7] = {0, 1, 2, 0xFFFF, 3, 4, 5};
  for (size_t i = 0; i < 7; ++i) {
    suit.x.data[kIb + 2 * i] = uint8_t(idx[i] >> 8);
    suit.x.data[kIb + 2 * i + 1] = uint8_t(idx[i]);
  }
  auto buf = [](uint32_t at) {
    core::Bytes b(8, 0);
    be::PackIntoU32(b, 0, at);
    return b;
  };
  suit.vbs = {buf(kVb)};
  suit.ibs = {buf(kIb)};
  auto mesh = [](uint32_t shader, uint32_t map) {
    core::Bytes m(0x80 + 4 * 0x40, 0);
    be::PackIntoU32(m, 0x14, 7);       // index count
    be::PackIntoU32(m, 0x18, 4);       // stages
    be::PackIntoU32(m, 0x30, shader);
    be::PackIntoU32(m, 0x80 + 3 * 0x40 + 0, 3);
    be::PackIntoU32(m, 0x80 + 3 * 0x40 + 4, 7);
    be::PackIntoU32(m, 0x80 + 3 * 0x40 + 8, map);
    return m;
  };
  suit.geo.resize(1);
  suit.geo[0].decls = {d};
  suit.geo[0].meshes = {mesh(0x3B, 0), mesh(0x3B, 1), mesh(0x3B, 0xFFFFFFFFu)};
  const auto means = SpecularMapMeans(suit);
  CKF(means.size() == 1 && means.count(0) == 1, "%zu means (want one, texture 0's)", means.size());
  if (means.count(0)) {
    const auto& m = means.at(0);
    CKF(std::fabs(m[0] - 0.4) < 1e-12 && std::fabs(m[1] - 0.3) < 1e-12 && std::fabs(m[2] - 0.05) < 1e-12,
        "mean %.6f %.6f %.6f, want 0.4 0.3 0.05", m[0], m[1], m[2]);
  }
  suit.geo[0].meshes = {mesh(0x34, 0)};
  CK(SpecularMapMeans(suit).empty());  // another shader's stage 3 is no specular map

  auto mat_mesh = [] {
    core::Bytes m(0x80, 0);
    be::PackIntoU32(m, 0x20, 0x40);
    for (size_t i = 0; i < 13; ++i) be::PackIntoU32(m, 0x40 + 4 * i, std::bit_cast<uint32_t>(0.5f));
    return m;
  };
  core::Part p;
  p.meshes = {mat_mesh(), mat_mesh(), mat_mesh()};
  p.spec_maps = {-1, 0, 1};  // no map; texture 0; a map without a mean
  core::Part body;           // a DOA4 body part records no maps
  body.meshes = {mat_mesh()};
  core::Part* const parts[] = {&p, &body, nullptr};
  ScaleSpecularByMapMeans(parts, {{0, {0.5, 0.25, 0.125}}});
  CK(p.meshes[0] == mat_mesh() && p.meshes[2] == mat_mesh() && body.meshes[0] == mat_mesh());
  core::Bytes want = mat_mesh();
  be::PackIntoU32(want, 0x60, std::bit_cast<uint32_t>(0.25f));
  be::PackIntoU32(want, 0x64, std::bit_cast<uint32_t>(0.125f));
  be::PackIntoU32(want, 0x68, std::bit_cast<uint32_t>(0.0625f));
  CK(p.meshes[1] == want);  // the specular colour only: diffuse, ambient, its alpha and the power stay
}

}  // namespace

// Runs this file's groups; adds their counts to *checks and *failures.
void RunFixesGroups(int* checks, int* failures) {
  g_checks = 0;
  g_failures = 0;
  TestFixTableShape();
  TestFixForLookup();
  TestFixForDesignColour();
  TestT1LayoutDetect();
  TestT1WeightFormula();
  TestT1Refusals();
  TestT1ClipNegativeZero();
  TestT1PassThrows();
  TestW4FadeWidth();
  TestW3ZeroTuckSignedZero();
  TestW2Synth();
  TestW2Refusals();
  TestW2PlainSum();
  TestW2DotFused();
  TestE1PaletteOrder();
  TestPicksHelenaBows();
  TestNeckRingTies();
  TestNeckRoundKeys();
  TestNeckInterp();
  TestNeckOpenLoops();
  TestChainGroupKey();
  TestChainSumOrder();
  TestChainRestPullBytes();
  TestChainSynth();
  TestChainRefusals();
  TestChainPortShapeType1Box();
  TestChainVertexAnchorRemap();
  TestChestColliderRetarget();
  TestDoax2Kind2Sheets();
  TestSailorKind2SheetsExact();
  TestExpandSailorBackSpares();
  TestWeldChestClothAllObjects();
  TestBandMotionLockBorder();
  TestPruneUnusedTextures();
  TestHasCollarSheetAndShortSleeveCull();
  TestTuckPelvisBack();
  TestFitPelvisBackColliders();
  TestFitHipBalls();
  TestMultiCopyTdpackSubpack();
  TestWave3SheetShapesAndMiniSkirtCoeff();
  TestTorsoFitNeckClamp();
  TestHangMaps();
  TestEffectiveRows();
  TestNodeTargetChain();
  TestSpecularMapMeans();
  TestH2Box();
  TestH2Translation();
  TestH2Apply();
  TestEarWobbleSphere();
  TestHairArgmaxTie();
  TestHairJacStep();
  TestHairLinkGroups();
  TestHairClothFind();
  TestHairRebuildSynth();
  TestHairLinkBoundChest();
  TestHairRebuildVariants();
  TestHairSphereOrder();
  TestHairChainBound();
  TestHairRefusals();
  TestHairNodeOf();
  TestHairO4Channel();
  TestHairWithSparesSeam();
  TestK1SynthPins();
  TestK1SoftHemFlag();
  TestB2ClosestOnTri();
  TestB2OpenEdgeBlend();
  TestB3UnflipPins();
  for (const auto& [name, fn] : {std::pair{"s2f_frame8_push_out", &TestS2fFrame8PushOut},
                                 std::pair{"tee_sleeve_seam", &TestTeeSleeveSeamReal},
                                 std::pair{"snap_bone_nodes", &TestSnapBoneNodes},
                                 std::pair{"bone_joint_seams", &TestBoneJointSeamsReal},
                                 std::pair{"s2f_bend_props", &TestS2fBendProps},
                                 std::pair{"s2f_relax_free", &TestS2fRelaxFree},
                                 std::pair{"sarong_helena_guards", &TestSarongHelenaGuards},
                                 std::pair{"sarong_helena_kokoro", &TestSarongHelenaRealKokoro},
                                 std::pair{"leisheet_guards", &TestLeiSheetGuards},
                                 std::pair{"leisheet_vle_sk_h", &TestLeiSheetRealVleSkH},
                                 std::pair{"ayanesheet_guards", &TestAyaneSheetGuards},
                                 std::pair{"ayanesheet_vay_sk_d", &TestAyaneSheetRealVaySkD}}) {
    try {
      fn();
    } catch (const std::exception& e) {
      CKF(false, "%s threw: %s", name, e.what());
    }
  }
  std::printf("suitconv_fixes: %d checks, %d failures\n", g_checks, g_failures);
  *checks += g_checks;
  *failures += g_failures;
}

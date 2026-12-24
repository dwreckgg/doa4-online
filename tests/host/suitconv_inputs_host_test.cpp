// Host test for src/doa4_suitconv_recipe.cpp (the recipe tables) and src/doa4_suitconv_inputs.cpp (the checked disc and
// game-file inputs). Built and run by run_suitconv_inputs_test.bat with the converter's compile flags.
//
// Groups: recipe_matches_picks, entry_tables_complete, image_and_folder_agree, wrong_entry_named, size_and_toc_problems,
// missing_archive, not_xbox, read_error, cancel, read_after_change_throws, eight_threads_read_equal; and three groups
// gated by environment variables (each prints "<group>: SKIPPED (<VAR> unset)" when its variable is unset):
//   real_disc    DOA4_SUITCONV_DISC      one path: the DOAX2 USA ISO, or the folder it was extracted to; 134/134 entries
//   real_game    DOA4_SUITCONV_GAME_DIR  the DOA4 game folder (chrone.afs, chrtwo.afs, chrthree.afs); 21/21 entries
//   real_oracle  DOA4_SUITCONV_ORACLE042_DIR  the 0.4.2 oracle's folder (its SHA1SUMS.txt, pinned, and its manifest.txt,
//                                          checked against it): the reference sizes and SHA-1s of the 58 suits equal it;
//                                          with DOA4_SUITCONV_BUST_FILE (the reference converter's bust strengths, a JSON
//                                          file of <design>_<colour> -> [down, up]) also the bust strengths equal it
// The synthetic images and folders are made from seeded bytes under %TEMP%\doa4_suitconv_inputs\a b (c), <u umlaut>\ and
// deleted at the end. The real inputs are only read. Last lines: "skipped sections: K", then
// "PASSED: N checks, 0 failures" or "FAILED: N checks, M failures".

#include "../../src/doa4_suitconv_recipe.h"
#include "../../src/doa4_suitconv_inputs.h"
#include "../../src/doa4_costumes.h"
#include "../../src/doa4_suits_picks.h"
#include "suitconv_synth.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <charconv>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace doa4::suitconv;
namespace fs = std::filesystem;

static int g_checks = 0;
static int g_failures = 0;
static int g_skipped = 0;
static int g_printed = 0;
static constexpr int kPrintCap = 25;

static void Check(bool ok, const char* file, int line, const char* expr, const char* fmt = nullptr, ...) {
  ++g_checks;
  if (ok) return;
  ++g_failures;
  if (g_printed++ >= kPrintCap) return;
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

static void Group(const char* name) {
  g_printed = 0;
  std::printf("-- %s\n", name);
}

static std::string Narrow(const fs::path& p) { return p.string(); }

// ---------------------------------------------------------------------------------------------------------------
// recipe_matches_picks, entry_tables_complete
// ---------------------------------------------------------------------------------------------------------------

namespace pk = doa4::suits::picks;

// The charId -> girl code mapping, typed from the plan's table (vks = Kasumi 5, vay = Ayane 13, vht = Hitomi 21,
// vco = Kokoro 10, vhe = Helena 7, vls = Lisa 15, vcr = Christie 20, vle = Leifang 12, vtn = Tina 1).
static const char* GirlOfChar(int ch) {
  switch (ch) {
    case 5: return "vks";
    case 13: return "vay";
    case 21: return "vht";
    case 10: return "vco";
    case 7: return "vhe";
    case 15: return "vls";
    case 20: return "vcr";
    case 12: return "vle";
    case 1: return "vtn";
  }
  return "?";
}

static const EntryRef* FindIn(std::span<const EntryRef> t, ArcId a, uint32_t i) {
  for (const EntryRef& e : t)
    if (e.arc == a && e.index == i) return &e;
  return nullptr;
}
static bool SameEntry(const EntryRef& a, const EntryRef& b) {
  return a.arc == b.arc && a.index == b.index && a.size == b.size && std::string(a.sha1) == std::string(b.sha1);
}
static bool IsSha1(const char* s) {
  const std::string t(s);
  if (t.size() != 40) return false;
  for (char c : t)
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  return true;
}
static bool SameBits(double a, double b) { return std::bit_cast<uint64_t>(a) == std::bit_cast<uint64_t>(b); }

struct ExpectGirl {
  const char* girl;
  int character;
  uint32_t body;
  ArcId ref_arc;
  uint32_t ref_tpr;
  ArcId hand_arc;
  uint32_t hand_tpr;
  uint64_t budget_tpr, budget_cat;
  bool leg_midline, carry_head, head_physics, hair_spares;
};

static void TestRecipeMatchesPicks() {
  Group("recipe_matches_picks");
  const auto suits = Suits();
  CK(suits.size() == 367);
  CK(std::size(pk::kRows) == 367);
  CK(suits.size() == std::size(pk::kRows));
  for (size_t i = 0; i < suits.size() && i < std::size(pk::kRows); ++i) {
    const SuitRecipe& s = suits[i];
    const pk::Row& r = pk::kRows[i];
    CKF(std::string(s.design) == r.design, "row %zu: %s vs %s", i, s.design, r.design);
    CKF(s.colour == r.colour, "row %zu colour %d vs %d", i, s.colour, r.colour);
    // The girl is the picks table's character, not the design's prefix.
    CKF(std::string(s.girl) == GirlOfChar(r.character), "row %zu girl %s vs char %d", i, s.girl, r.character);
  }
  // Every suit is on the girl its design is named for (the seven copies on another girl were removed 2026-12-23), but for
  // the Chinese dress and the sailor uniform, which DOAX2 keeps as one file per body type: those are converted from the
  // named girl's own disc files. Item 228-232 and 203-204 of the shop table say who wears which.
  const std::map<std::pair<std::string, std::string>, int> shared = {
      {{"vay", "vks_on_p"}, 5}, {{"vay", "vks_sk_f"}, 2}, {{"vht", "vle_on_i"}, 5}, {{"vco", "vle_on_i"}, 5},
      {{"vco", "vht_sk_k"}, 2}, {{"vls", "vhe_on_r"}, 5}, {{"vls", "vhe_sk_i"}, 2}, {{"vle", "vht_sk_k"}, 2}};
  std::map<std::pair<std::string, std::string>, int> on_another;
  for (const SuitRecipe& s : suits) {
    if (std::string(s.design).substr(0, 3) == s.girl) continue;
    ++on_another[{s.girl, s.design}];
    const SuitRecipe* owner = nullptr;
    for (const SuitRecipe& o : suits) {
      if (std::string(o.design).substr(0, 3) == o.girl && std::string(o.design) == s.design && o.colour == s.colour) owner = &o;
    }
    CKF(owner && owner->arc == s.arc && owner->tpr_index == s.tpr_index, "%s c%d on %s is not the owner's disc file", s.design,
        s.colour, s.girl);
    // Fitted to the wearer: not the owner's bytes under another name.
    CKF(owner && std::string(owner->out_tpr_sha1) != s.out_tpr_sha1 && std::string(owner->out_cat_sha1) != s.out_cat_sha1,
        "%s c%d on %s is the owner's file", s.design, s.colour, s.girl);
  }
  CK(on_another == shared);
  // Every girl has both: five colours of the dress, two of the uniform.
  const std::set<std::string> dresses = {"vks_on_p", "vle_on_i", "vhe_on_r", "vcr_on_u", "vtn_on_s"};
  const std::set<std::string> sailors = {"vks_sk_f", "vht_sk_k", "vhe_sk_i", "vcr_sk_l", "vtn_sk_j"};
  for (const GirlRecipe& g : Girls()) {
    std::set<int> dress, sailor;
    for (const SuitRecipe& s : suits) {
      if (std::string(s.girl) != g.girl) continue;
      if (dresses.count(s.design)) dress.insert(s.colour);
      if (sailors.count(s.design)) sailor.insert(s.colour);
    }
    CKF((dress == std::set<int>{0, 1, 2, 3, 4} && sailor == std::set<int>{0, 1}), "%s: %zu dresses, %zu uniforms", g.girl,
        dress.size(), sailor.size());
  }
  const auto has_row = [&](const char* girl, const char* design, int colour) -> bool {
    for (const SuitRecipe& s : suits)
      if (std::string(s.girl) == girl && std::string(s.design) == design && s.colour == colour) return true;
    return false;
  };
  // The owners keep theirs, the same colours included.
  CK(has_row("vks", "vks_wi_b", 0) && has_row("vhe", "vhe_on_c", 0) && has_row("vhe", "vhe_on_l", 0) &&
     has_row("vls", "vls_on_b", 1) && has_row("vle", "vle_hn_a", 0) && has_row("vay", "vay_wi_c", 1) &&
     has_row("vtn", "vtn_on_m", 1));
  CK(std::string(suits[10].design) == "vco_cs_i" && std::string(suits[10].girl) == "vco");
  CK(std::string(suits[30].design) == "vtn_sh_c" && std::string(suits[31].design) == "vks_sp_d");
  CK(std::string(suits[0].design) == "vks_ch_d" && suits[0].arc == ArcId::kWertwo && suits[0].tpr_index == 26);
  CK(suits[18].colour == 1 && suits[25].colour == 2);  // vls_on_j, vle_on_i

  // The girls: nine, with the per-girl table's budgets and options.
  static const ExpectGirl kGirls[] = {
      {"vks", 5, 2, ArcId::kChrone, 51, ArcId::kChrone, 51, 0x1200000, 0x200000, false, false, false, true},
      {"vay", 13, 10, ArcId::kChrtwo, 116, ArcId::kChrtwo, 116, 0x1200000, 0x200000, false, false, false, false},
      {"vht", 21, 16, ArcId::kChrthree, 72, ArcId::kChrthree, 72, 0x1200000, 0x200000, false, false, false, false},
      {"vco", 10, 6, ArcId::kChrtwo, 40, ArcId::kChrtwo, 40, 0x1100000, 0x300000, false, false, false, true},
      {"vhe", 7, 4, ArcId::kChrtwo, 20, ArcId::kChrtwo, 20, 0x11A0000, 0x200000, false, false, false, false},
      {"vls", 15, 12, ArcId::kChrthree, 10, ArcId::kChrthree, 10, 0xE00000, 0x200000, false, false, false, false},
      {"vcr", 20, 14, ArcId::kChrthree, 54, ArcId::kChrthree, 54, 0x1200000, 0x200000, false, false, false, false},
      {"vle", 12, 8, ArcId::kChrtwo, 102, ArcId::kChrtwo, 102, 0x1200000, 0x200000, true, false, false, true},
      {"vtn", 1, 0, ArcId::kChrone, 11, ArcId::kChrone, 13, 0x1600000, 0x400000, false, true, true, false},
  };
  const auto girls = Girls();
  CK(girls.size() == 9);
  for (size_t i = 0; i < girls.size() && i < std::size(kGirls); ++i) {
    const GirlRecipe& g = girls[i];
    const ExpectGirl& e = kGirls[i];
    CKF(std::string(g.girl) == e.girl, "girl %zu", i);
    CKF(g.character == e.character, "%s character %d", g.girl, g.character);
    CKF(std::string(GirlOfChar(g.character)) == g.girl, "%s charId maps back", g.girl);
    CKF(g.body_index == e.body, "%s body %u", g.girl, g.body_index);
    CKF(g.ref_tpr.arc == e.ref_arc && g.ref_tpr.index == e.ref_tpr && g.ref_cat.arc == e.ref_arc &&
            g.ref_cat.index == e.ref_tpr + 1,
        "%s reference", g.girl);
    CKF(g.hand_tpr.arc == e.hand_arc && g.hand_tpr.index == e.hand_tpr && g.hand_cat.arc == e.hand_arc &&
            g.hand_cat.index == e.hand_tpr + 1,
        "%s hands", g.girl);
    CKF(g.budget_tpr == e.budget_tpr && g.budget_cat == e.budget_cat, "%s budgets", g.girl);
    CKF(g.leg_midline == e.leg_midline && g.carry_head == e.carry_head && g.head_physics == e.head_physics &&
            g.hair_spares == e.hair_spares,
        "%s options", g.girl);
  }
  // Only Tina's hands differ from her reference.
  for (const GirlRecipe& g : girls) {
    const bool same = SameEntry(g.ref_tpr, g.hand_tpr) && SameEntry(g.ref_cat, g.hand_cat);
    CKF(same == (std::string(g.girl) != "vtn"), "%s hand donor", g.girl);
  }
  // Every suit's girl is one of the nine, and her charId is the picks table's.
  for (size_t i = 0; i < suits.size() && i < std::size(pk::kRows); ++i) {
    const GirlRecipe* g = nullptr;
    for (const GirlRecipe& x : girls)
      if (std::string(x.girl) == suits[i].girl) g = &x;
    CKF(g && g->character == pk::kRows[i].character, "row %zu girl's charId", i);
  }

  // Per-design options (Wave 1: vco_sk_c and vhe_sk_a alternate cover-up on even colours vs bikini-only on odd colours;
  // Wave 2: 13 authored-cloth designs, with the 4 qipaos matching vle_on_i's leg collider / unstick / margin settings).
  const std::set<std::string> port = {"vhe_sk_a", "vco_sk_c", "vle_on_i", "vcr_cm_c", "vtn_sh_c",
                                      "vks_on_p", "vks_sk_f", "vht_sk_k", "vht_sp_g", "vco_cs_j",
                                      "vhe_on_r", "vhe_sh_a", "vhe_sk_i", "vcr_on_u", "vcr_sk_l",
                                      "vle_tk_d", "vtn_on_s", "vtn_sk_j"};
  const std::set<std::string> gen = {"vks_on_o", "vle_sk_h"};
  const std::set<std::string> unstick = {"vle_on_i", "vle_sk_h", "vcr_cm_c",
                                         "vks_on_p", "vhe_on_r", "vcr_on_u", "vtn_on_s"};
  const std::set<std::string> fit = {"vco_sk_c", "vle_on_i", "vcr_cm_c",
                                     "vks_on_p", "vhe_on_r", "vcr_on_u", "vtn_on_s"};
  const std::set<std::string> qipao = {"vle_on_i", "vks_on_p", "vhe_on_r", "vcr_on_u", "vtn_on_s"};
  int n_port = 0, n_gen = 0, n_unstick = 0, n_fit = 0;
  for (const SuitRecipe& s : suits) {
    const std::string d = s.design;
    const bool has_coverup = (d != "vco_sk_c" && d != "vhe_sk_a") || (s.colour % 2 == 0);
    CKF(s.port_cloth == (port.count(d) != 0 && has_coverup), "%s c%d port_cloth", s.design, s.colour);
    CKF(s.gen_cloth == (gen.count(d) != 0), "%s c%d gen_cloth", s.design, s.colour);
    CKF(s.unstick_cloth == (unstick.count(d) != 0), "%s c%d unstick_cloth", s.design, s.colour);
    CKF(s.fit_leg_colliders == (fit.count(d) != 0 && has_coverup), "%s c%d fit_leg_colliders", s.design, s.colour);
    CKF(SameBits(s.back_margin, qipao.count(d) ? 0.012 : 0.0), "%s back_margin", s.design);
    CKF(SameBits(s.sink_hamstrings, qipao.count(d) ? 0.008 : 0.0), "%s sink_hamstrings", s.design);
    CKF(SameBits(s.strap_fade, d == "vcr_cm_c" ? 0.035 : 0.0), "%s strap_fade", s.design);
    n_port += s.port_cloth;
    n_gen += s.gen_cloth;
    n_unstick += s.unstick_cloth;
    n_fit += s.fit_leg_colliders;
    CKF(s.bust_down > 0 && s.bust_up > 0, "%s bust", s.design);
    CKF(s.out_tpr_size > 0 && s.out_cat_size > 0 && IsSha1(s.out_tpr_sha1) && IsSha1(s.out_cat_sha1), "%s outputs",
        s.design);
  }
  CK(n_port == 87 && n_gen == 8 && n_unstick == 51 && n_fit == 52);  // the sets above across all 367 suits
  CK(kConverterWord == "proto-4e");  // proto-4d plus Kokoro's vco_cs_i ear fit, so proto-4d and older imports are told to re-import
}

// Every converted suit fits the room the running game gives it: her retail body / head-part split (the image's table at
// kSplitTable), raised where kSuitSplitOverrides has an entry. A suit over it is left out of her costume list with only a log
// line ("the model file is ... over her budget"), which no conversion check sees: proto-4c's vco_cs_j was 0xCCF000 and
// 0xCE0000 bytes against Kokoro's 0xCB0000. A raised split still leaves room for her largest retail head part.
static void TestSuitsFitTheGameBudgets() {
  Group("suits_fit_the_game_budgets");
  struct Retail {
    const char* girl;
    uint32_t character;
    uint64_t tpr, cat, largest_head;  // {0, 0} = no head part: the body has the whole budget
  };
  constexpr Retail kRetail[] = {
      {"vks", 5, 0xA00000, 0x200000, 5144576},  {"vay", 13, 0x900000, 0x200000, 2394112},
      {"vht", 21, 0xC00000, 0x200000, 3235840}, {"vco", 10, 0xCB0000, 0x300000, 7317504},
      {"vhe", 7, 0xFA0000, 0x200000, 0},        {"vls", 15, 0xC00000, 0x200000, 0},
      {"vcr", 20, 0xC40000, 0x200000, 3287040}, {"vtn", 1, 0, 0, 0},
      {"vle", 12, 0xC00000, 0x200000, 4200448},
  };
  namespace co = doa4::costumes;
  size_t checked = 0;
  for (const Retail& r : kRetail) {
    const GirlRecipe* girl = nullptr;
    for (const GirlRecipe& g : Girls()) {
      if (std::string(g.girl) == r.girl) girl = &g;
    }
    CKF(girl && uint32_t(girl->character) == r.character, "%s character", r.girl);
    const co::Split* raised = co::SuitSplitOverrideFor(r.character);
    uint64_t tpr = r.tpr ? r.tpr : co::kWholeTpr, cat = r.cat ? r.cat : co::kWholeCat;
    if (raised) {
      CKF(r.largest_head != 0, "%s: a raised split needs her largest head part here", r.girl);
      CKF(raised->tpr >= tpr && raised->cat >= cat, "%s: the raised split is smaller than retail's", r.girl);
      CKF(co::kWholeTpr - raised->tpr >= r.largest_head, "%s: no room for her largest head part", r.girl);
      tpr = raised->tpr;
      cat = raised->cat;
    }
    for (const SuitRecipe& s : Suits()) {
      if (std::string(s.girl) != r.girl) continue;
      ++checked;
      CKF(s.out_tpr_size <= tpr, "%s c%d: the model file is %llu bytes, her budget %llu", s.design, s.colour,
          (unsigned long long)s.out_tpr_size, (unsigned long long)tpr);
      CKF(s.out_cat_size <= cat, "%s c%d: the .cat file is %llu bytes, her budget %llu", s.design, s.colour,
          (unsigned long long)s.out_cat_size, (unsigned long long)cat);
    }
  }
  CKF(checked == Suits().size(), "%zu of %zu suits checked", checked, Suits().size());
}

static void TestEntryTablesComplete() {
  Group("entry_tables_complete");
  const auto disc = DiscEntries();
  const auto game = GameEntries();
  CK(disc.size() == 696);
  CK(CheckedDiscEntries().size() == 700);
  CK(game.size() == 21);
  std::set<std::pair<int, uint32_t>> seen;
  uint64_t bytes = 0;
  for (const EntryRef& e : disc) {
    CKF(ArcIsDisc(e.arc), "%s is a disc archive", EntryLabel(e).c_str());
    CKF(seen.insert({int(e.arc), e.index}).second, "%s repeated", EntryLabel(e).c_str());
    CKF(IsSha1(e.sha1), "%s sha1", EntryLabel(e).c_str());
    bytes += e.size;
  }
  CK(seen.size() == 696);
  CKF(bytes == 2339817908u, "disc bytes %llu", (unsigned long long)bytes);
  seen.clear();
  bytes = 0;
  for (const EntryRef& e : game) {
    CKF(!ArcIsDisc(e.arc), "%s is a game archive", EntryLabel(e).c_str());
    CKF(seen.insert({int(e.arc), e.index}).second, "%s repeated", EntryLabel(e).c_str());
    CKF(IsSha1(e.sha1), "%s sha1", EntryLabel(e).c_str());
    bytes += e.size;
  }
  CK(seen.size() == 21);
  CKF(bytes == 111611696u, "game bytes %llu", (unsigned long long)bytes);

  // The tables agree with each other: 18 bodies, then the .tpr/.cat pairs of the 339 disc files the 367 suits are made from
  // (696 total; the 28 shared costumes read another girl's pair, so they add none). The first 58 pairs are the
  // first import's, which also held seven suits on a second girl; their entries stay, since the owners' suits read them.
  const auto suits = Suits();
  const auto girls = Girls();
  std::set<std::pair<int, uint32_t>> unique_suit_tprs;
  for (const SuitRecipe& s : suits) unique_suit_tprs.insert({int(s.arc), s.tpr_index});
  CK(unique_suit_tprs.size() == 339);
  CK(disc.size() == 18 + 2 * unique_suit_tprs.size());
  size_t in_order = 0;  // the table's first 51 suits are in the pairs' order, with the seven removed ones' pairs between them
  for (size_t i = 0; i < 58 && in_order < 51 && 18 + 2 * i + 1 < disc.size(); ++i) {
    const EntryRef& t = disc[18 + 2 * i];
    const EntryRef& c = disc[18 + 2 * i + 1];
    CKF(c.arc == t.arc && c.index == t.index + 1, "pair %zu is no .tpr and .cat", i);
    if (t.arc == suits[in_order].arc && t.index == suits[in_order].tpr_index) ++in_order;
  }
  CKF(in_order == 51, "only %zu of the first 51 suits are in the pairs' order", in_order);
  for (const SuitRecipe& s : suits) {
    const EntryRef* t = FindIn(disc, s.arc, s.tpr_index);
    const EntryRef* c = FindIn(disc, s.arc, s.tpr_index + 1);
    CKF(t && c, "suit %s %d entries in the disc table", s.design, s.colour);
  }
  for (const GirlRecipe& g : girls) {
    const EntryRef* t = FindIn(disc, ArcId::kChr, g.body_index);
    const EntryRef* c = FindIn(disc, ArcId::kChr, g.body_index + 1);
    CKF(t && c, "%s body entries in the disc table", g.girl);
    for (const EntryRef* x : {&g.ref_tpr, &g.ref_cat, &g.hand_tpr, &g.hand_cat}) {
      const EntryRef* in = FindIn(game, x->arc, x->index);
      CKF(in && SameEntry(*in, *x), "%s donor %s in the game table", g.girl, EntryLabel(*x).c_str());
    }
  }
  for (const EntryRef& x : {WaistTemplate(true), WaistTemplate(false), GenBend()}) {
    const EntryRef* in = FindIn(game, x.arc, x.index);
    CKF(in && SameEntry(*in, x), "%s in the game table", EntryLabel(x).c_str());
  }
  {
    const EntryRef d = GenDonor();
    const EntryRef* in = FindIn(disc, d.arc, d.index);
    CK(in && SameEntry(*in, d));
  }
  // The named anchors, typed from Appendix A.
  CK(WaistTemplate(true).arc == ArcId::kChrtwo && WaistTemplate(true).index == 20);
  CK(WaistTemplate(false).arc == ArcId::kChrtwo && WaistTemplate(false).index == 21);
  CK(GenDonor().arc == ArcId::kWerone && GenDonor().index == 283 &&
     std::string(GenDonor().sha1) == "3e72583a2644dd21e60d2e54660f69220b1d395c");
  CK(GenBend().arc == ArcId::kChrthree && GenBend().index == 91 &&
     std::string(GenBend().sha1) == "00b02a74e4c93171b681e23daad29d9c5b2ad1c8" && GenBend().size == 650768);
  CK(EntryLabel(GenDonor()) == "werone 283");

  // X040 + X042: the fix entries live in tables of their own (so the layout above stays true), written out here by hand;
  // the X040 SHA-1s are from ledger X040-E40 and the X042 chrtwo sheet refs are verified against chrtwo.afs.
  const auto fg = FixGameEntries();
  const auto fd = FixDiscEntries();
  CK(fg.size() == 9 && fd.size() == 4);
  CK(CheckedGameEntries().size() == 30);
  const EntryRef want_g[] = {{ArcId::kChrthree, 104, 4048896, "a500f93524659c552873126e17c4e7eee66070e4"},
                             {ArcId::kChrthree, 138, 2394112, "e5159b5e1a12a2a8a7d961150006cb38b1719b99"},
                             {ArcId::kChrthree, 152, 3287040, "64a5378821ee649da9e0926a7bc67cbc644c84b1"},
                             {ArcId::kChrtwo, 94, 11364352, "793a96fe9b9b76fc7ed11b8480427812caae9214"},
                             {ArcId::kChrtwo, 95, 864912, "a75efa65c50513940df28f6949510e40f75e3dd2"},
                             {ArcId::kChrtwo, 125, 694112, "259ef60239cbc62935bcde7670a6ec989f2d7bae"},
                             {ArcId::kChrtwo, 122, 6715392, "c5513f2a9e6ce0ea262b0559d289f8ac76953a67"},
                             {ArcId::kChrtwo, 123, 730448, "b29d7afe686119360b2951add892f4c5ded7bced"},
                             {ArcId::kChrthree, 164, 7317504, "4d36c87cf6a3d9d621bd87d377717d48b6aba997"}};
  const EntryRef want_d[] = {{ArcId::kChr, 22, 5457920, "05e9c201ea125a18f86b1f9df127c03b14466e39"},
                             {ArcId::kChr, 72, 3971072, "5bb8bdf0e6cad300c1ce7eb0621631fa46a14b09"},
                             {ArcId::kChr, 53, 582176, "462c810dcc15ccab5bb0cf94408f812db8a90b54"},
                             {ArcId::kChr, 46, 7256064, "0ee76c6a414d6b944110cb08ebb319cf64e8a9db"}};
  for (size_t i = 0; i < 9; ++i) CKF(i < fg.size() && SameEntry(fg[i], want_g[i]), "fix game entry %zu", i);
  for (size_t i = 0; i < 4; ++i) CKF(i < fd.size() && SameEntry(fd[i], want_d[i]), "fix disc entry %zu", i);
  CK(SameEntry(LeiRefTpr(), want_g[3]));
  CK(SameEntry(LeiRefCat(), want_g[4]));
  CK(SameEntry(AyaCoeffCat(), want_g[5]));
  CK(SameEntry(AyaRefTpr(), want_g[6]));
  CK(SameEntry(AyaRefCat(), want_g[7]));
  for (const EntryRef& e : fg) {
    CKF(!ArcIsDisc(e.arc) && !FindIn(game, e.arc, e.index), "%s: a game archive, not in GameEntries()", EntryLabel(e).c_str());
  }
  for (const EntryRef& e : fd) {
    CKF(ArcIsDisc(e.arc) && !FindIn(disc, e.arc, e.index), "%s: a disc archive, not in DiscEntries()", EntryLabel(e).c_str());
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Synthetic inputs
// ---------------------------------------------------------------------------------------------------------------

struct Synth {
  synth::Archive chr, werone, wertwo, chrone, chrtwo, chrthree;
  synth::Table disc, game;
  Synth()
      : chr(synth::MakeArchive(ArcId::kChr, {100, 3000, 5000, 70000}, 1)),
        werone(synth::MakeArchive(ArcId::kWerone, {10, 2048, 4097, 300000, 33}, 2)),
        wertwo(synth::MakeArchive(ArcId::kWertwo, {0, 4096, 123457}, 3)),
        chrone(synth::MakeArchive(ArcId::kChrone, {20, 9000}, 4)),
        chrtwo(synth::MakeArchive(ArcId::kChrtwo, {5000, 1, 2049}, 5)),
        chrthree(synth::MakeArchive(ArcId::kChrthree, {40000}, 6)) {
    for (const synth::Archive* a : {&chr, &werone, &wertwo})
      for (uint32_t i = 0; i < a->entries.size(); ++i) disc.Add(*a, i);
    for (const synth::Archive* a : {&chrone, &chrtwo, &chrthree})
      for (uint32_t i = 0; i < a->entries.size(); ++i) game.Add(*a, i);
  }
};

// The offset of entry i inside an archive file, read from its TOC.
static size_t EntryOffset(const std::vector<uint8_t>& file, uint32_t i) {
  uint32_t v;
  std::memcpy(&v, &file[8 + 8 * size_t(i)], 4);
  return v;
}

static std::unique_ptr<InputSet> OpenSet(const fs::path& disc_path, const fs::path& game_path, const synth::Table& disc,
                                         const synth::Table& game) {
  std::string error;
  auto set = InputSet::Open(disc_path, game_path, disc.refs, game.refs, &error);
  CKF(set != nullptr, "Open: %s", error.c_str());
  return set;
}

// Read that reports a throw as null, so a failing Read is one failed check and the rest of the group still runs.
static std::shared_ptr<const std::vector<uint8_t>> TryRead(InputSet& set, const EntryRef& e) {
  try {
    return set.Read(e);
  } catch (const std::exception&) {
    return nullptr;
  }
}

struct Progress {
  std::vector<uint64_t> seen;
  std::function<void(uint64_t)> fn() {
    return [this](uint64_t b) { seen.push_back(b); };
  }
  bool monotonic() const {
    for (size_t i = 1; i < seen.size(); ++i)
      if (seen[i] < seen[i - 1]) return false;
    return true;
  }
};

static InputCheck RunDisc(InputSet& set, Progress* p = nullptr) {
  CancelToken never;
  Progress local;
  Progress& pr = p ? *p : local;
  return set.CheckDisc(never, pr.fn());
}

struct Files {
  fs::path root;        // %TEMP%\doa4_suitconv_inputs\a b (c), <umlaut>
  fs::path img0, img1;  // a volume at offset 0 and one at 0xFD90000
  fs::path disc_dir;    // the same three archives, upper-case names
  fs::path game_dir;
  uint64_t img0_on_disk = 0, img1_on_disk = 0;
};

static void WriteFolder(const fs::path& dir, const std::vector<std::pair<std::string, const synth::Archive*>>& files) {
  fs::create_directories(dir);
  for (const auto& [name, a] : files) synth::WriteFileBytes(dir / name, a->file);
}

static void TestImageAndFolderAgree(const Synth& s, const Files& f) {
  Group("image_and_folder_agree");
  for (const fs::path* p : {&f.img0, &f.img1, &f.disc_dir}) {
    const std::string which = p == &f.img0 ? "image at 0" : p == &f.img1 ? "image at 0xFD90000" : "folder";
    auto set = OpenSet(*p, f.game_dir, s.disc, s.game);
    if (!set) continue;
    Progress pr;
    const InputCheck c = RunDisc(*set, &pr);
    CKF(c.status == InputStatus::kOk, "%s: status %d (%s)", which.c_str(), int(c.status), c.detail.c_str());
    CKF(c.mismatched.empty(), "%s: mismatched %zu", which.c_str(), c.mismatched.size());
    CKF(c.bytes_checked == s.disc.total(), "%s: bytes %llu vs %llu", which.c_str(), (unsigned long long)c.bytes_checked,
        (unsigned long long)s.disc.total());
    CK(!pr.seen.empty());
    CK(pr.monotonic());
    CK(!pr.seen.empty() && pr.seen.back() == s.disc.total());
    // Read gives the entry's own bytes, for every entry.
    const synth::Archive* arcs[] = {&s.chr, &s.werone, &s.wertwo};
    int read = 0;
    for (const EntryRef& e : s.disc.refs) {
      const synth::Archive& a = *arcs[int(e.arc)];
      const auto bytes = TryRead(*set, e);
      CKF(bytes && *bytes == a.entries[e.index], "%s: Read %s", which.c_str(), EntryLabel(e).c_str());
      ++read;
    }
    CK(read == 12);
    // The game folder (mixed-case names) through the same set.
    CancelToken never;
    const InputCheck g = set->CheckGame(never, {});
    CKF(g.status == InputStatus::kOk && g.bytes_checked == s.game.total(), "%s: game status %d %s", which.c_str(),
        int(g.status), g.detail.c_str());
  }
  // The two images and the folder give equal bytes for the same entry (checked above against the seeded source; this
  // pins the three to each other through a Read of one entry each).
  auto a = OpenSet(f.img0, f.game_dir, s.disc, s.game);
  auto b = OpenSet(f.img1, f.game_dir, s.disc, s.game);
  auto c = OpenSet(f.disc_dir, f.game_dir, s.disc, s.game);
  if (a && b && c) {
    const EntryRef e = s.disc.refs[8];
    const auto x = TryRead(*a, e), y = TryRead(*b, e), z = TryRead(*c, e);
    CK(x && y && z && *x == *y && *y == *z && !x->empty());
  }
}

static void TestWrongEntryNamed(const Synth& s, const Files& f) {
  Group("wrong_entry_named");
  const fs::path dir = f.root / "flip";
  // One payload byte of werone entry 3 flipped, in a folder and in an image.
  synth::Archive bad = s.werone;
  const size_t at = EntryOffset(bad.file, 3) + 17;
  bad.file[at] ^= 0x01;
  bad.entries[3][17] ^= 0x01;
  WriteFolder(dir / "folder", {{"CHR.AFS", &s.chr}, {"WERONE.AFS", &bad}, {"WERTWO.AFS", &s.wertwo}});
  synth::WriteSparseImage(dir / "flip.iso", synth::BuildVolume({{"chr.afs", &s.chr}, {"werone.afs", &bad}, {"wertwo.afs", &s.wertwo}}, 0));
  for (const fs::path& p : {dir / "folder", dir / "flip.iso"}) {
    auto set = OpenSet(p, f.game_dir, s.disc, s.game);
    if (!set) continue;
    const InputCheck c = RunDisc(*set);
    CKF(c.status != InputStatus::kOk, "the flipped byte went unnoticed: %s", Narrow(p).c_str());
    CKF(c.status == InputStatus::kMismatch, "status %d", int(c.status));
    CKF(c.mismatched == std::vector<std::string>{"werone 3"}, "mismatched: %zu entries, first '%s'", c.mismatched.size(),
        c.mismatched.empty() ? "" : c.mismatched[0].c_str());
    // Read refuses that entry and still serves the others.
    bool threw = false;
    try {
      set->Read(s.disc.refs[7]);  // werone 3 is the 8th entry: chr 0-3, werone 0-3
    } catch (const InputChanged&) {
      threw = true;
    }
    CK(threw);
    CK(TryRead(*set, s.disc.refs[6]) != nullptr);
  }
  // Two bad entries in different archives are both listed, in table order. One is the right size with a wrong hash,
  // the other the wrong size.
  synth::Table t;
  t.refs = s.disc.refs;
  t.sha = s.disc.sha;
  t.sha[1] = std::string(40, '0');  // chr 1: a hash that is not the entry's
  t.refs[10].size += 1;             // wertwo 1: the table's size is not the entry's
  for (size_t i = 0; i < t.refs.size(); ++i) t.refs[i].sha1 = t.sha[i].c_str();  // after the assignment above
  auto set = OpenSet(f.disc_dir, f.game_dir, t, s.game);
  if (set) {
    const InputCheck c = RunDisc(*set);
    CK(c.status == InputStatus::kMismatch);
    CKF((c.mismatched == std::vector<std::string>{"chr 1", "wertwo 1"}), "mismatched: %zu entries, first '%s'", c.mismatched.size(),
        c.mismatched.empty() ? "" : c.mismatched[0].c_str());
    // A size mismatch costs no hash: wertwo 1 (4096) was not hashed.
    CKF(c.bytes_checked == s.disc.total() - 4096, "bytes_checked %llu", (unsigned long long)c.bytes_checked);
  }
}

static void TestSizeAndTocProblems(const Synth& s, const Files& f) {
  Group("size_and_toc_problems");
  const fs::path dir = f.root / "toc";
  // An entry index past the archive's count: named, the others still checked.
  synth::Table t;
  t.refs = s.disc.refs;
  t.sha = s.disc.sha;
  for (size_t i = 0; i < t.refs.size(); ++i) t.refs[i].sha1 = t.sha[i].c_str();
  t.AddRaw(ArcId::kChr, 9, 5, std::string(40, 'a'));
  {
    auto set = OpenSet(f.disc_dir, f.game_dir, t, s.game);
    if (set) {
      const InputCheck c = RunDisc(*set);
      CK(c.status == InputStatus::kMismatch);
      CKF((c.mismatched == std::vector<std::string>{"chr 9"}), "mismatched %zu", c.mismatched.size());
      CKF(c.bytes_checked == s.disc.total(), "the other entries were checked: %llu", (unsigned long long)c.bytes_checked);
      bool threw = false;
      try {
        set->Read(t.refs.back());
      } catch (const InputChanged&) {
        threw = true;
      }
      CK(threw);
    }
  }
  // An archive whose TOC does not parse: every table entry in it is named, the other archives are fine.
  synth::Archive junk{ArcId::kWerone, {}, synth::Seeded(77, 9000)};
  WriteFolder(dir / "junk", {{"CHR.AFS", &s.chr}, {"WERONE.AFS", &junk}, {"WERTWO.AFS", &s.wertwo}});
  {
    auto set = OpenSet(dir / "junk", f.game_dir, s.disc, s.game);
    if (set) {
      const InputCheck c = RunDisc(*set);
      CK(c.status == InputStatus::kMismatch);
      CKF((c.mismatched == std::vector<std::string>{"werone 0", "werone 1", "werone 2", "werone 3", "werone 4"}),
          "mismatched %zu", c.mismatched.size());
      CK(!c.detail.empty());
    }
  }
  // A non-existent path.
  {
    auto set = OpenSet(f.root / "no such image.iso", f.root / "no such game dir", s.disc, s.game);
    if (set) {
      CKF(RunDisc(*set).status == InputStatus::kNotFound, "disc not found");
      CancelToken never;
      CK(set->CheckGame(never, {}).status == InputStatus::kNotFound);
    }
  }
  // Tables that do not fit: a game archive in the disc table.
  {
    std::string error;
    auto set = InputSet::Open(f.disc_dir, f.game_dir, s.game.refs, s.game.refs, &error);
    CK(set == nullptr && !error.empty());
  }
}

// X040 Task 2. Exercises InputSet only (the same check loop the fix entries go through): a table entry past the archive's
// count is named and refuses the side; the same table over an archive that has it is kOk. The real six entries and their
// wiring into the import are pinned by real_disc / real_game and by suitconv_job's defaults_are_production.
static void TestFixEntryMissingSynthetic(const Files& f) {
  Group("fix_entry_missing_synthetic");
  const fs::path dir = f.root / "fixmiss";
  const synth::Archive chr4 = synth::MakeArchive(ArcId::kChr, {300, 5000, 2049, 7000}, 41);
  synth::Archive chr3{ArcId::kChr, {chr4.entries[0], chr4.entries[1], chr4.entries[2]}, {}};
  chr3.file = synth::BuildAfs(chr3.entries);
  const synth::Archive th3 = synth::MakeArchive(ArcId::kChrthree, {4000, 100, 9000}, 42);
  synth::Archive th2{ArcId::kChrthree, {th3.entries[0], th3.entries[1]}, {}};
  th2.file = synth::BuildAfs(th2.entries);
  synth::Table disc, game;
  for (uint32_t i = 0; i < 3; ++i) disc.Add(chr4, i);
  const std::string sha3 = doa4::gamefiles::Sha1Hex(chr4.entries[3].data(), chr4.entries[3].size());
  disc.AddRaw(ArcId::kChr, 3, chr4.entries[3].size(), sha3);
  for (uint32_t i = 0; i < 2; ++i) game.Add(th3, i);
  const std::string gsha2 = doa4::gamefiles::Sha1Hex(th3.entries[2].data(), th3.entries[2].size());
  game.AddRaw(ArcId::kChrthree, 2, th3.entries[2].size(), gsha2);
  const uint64_t present_d = 300 + 5000 + 2049, present_g = 4000 + 100;
  WriteFolder(dir / "short_disc", {{"CHR.AFS", &chr3}});
  WriteFolder(dir / "short_game", {{"CHRTHREE.AFS", &th2}});
  WriteFolder(dir / "full_disc", {{"CHR.AFS", &chr4}});
  WriteFolder(dir / "full_game", {{"CHRTHREE.AFS", &th3}});
  CancelToken never;
  if (auto set = OpenSet(dir / "short_disc", dir / "short_game", disc, game)) {
    const InputCheck c = RunDisc(*set);
    CKF(c.status == InputStatus::kMismatch, "disc status %d", int(c.status));
    CKF((c.mismatched == std::vector<std::string>{"chr 3"}), "disc mismatched %zu", c.mismatched.size());
    CKF(c.bytes_checked == present_d, "disc bytes_checked %llu", (unsigned long long)c.bytes_checked);
    const InputCheck g = set->CheckGame(never, {});
    CKF(g.status == InputStatus::kMismatch, "game status %d", int(g.status));
    CKF((g.mismatched == std::vector<std::string>{"chrthree 2"}), "game mismatched %zu", g.mismatched.size());
    CKF(g.bytes_checked == present_g, "game bytes_checked %llu", (unsigned long long)g.bytes_checked);
  }
  // Positive companion: the same tables, the archives with the entry present.
  if (auto set = OpenSet(dir / "full_disc", dir / "full_game", disc, game)) {
    const InputCheck c = RunDisc(*set);
    CKF(c.status == InputStatus::kOk && c.mismatched.empty(), "disc status %d", int(c.status));
    CKF(c.bytes_checked == present_d + 7000, "disc bytes_checked %llu", (unsigned long long)c.bytes_checked);
    const InputCheck g = set->CheckGame(never, {});
    CKF(g.status == InputStatus::kOk && g.mismatched.empty(), "game status %d", int(g.status));
    CKF(g.bytes_checked == present_g + 9000, "game bytes_checked %llu", (unsigned long long)g.bytes_checked);
  }
}

static void TestMissingArchive(const Synth& s, const Files& f) {
  Group("missing_archive");
  const fs::path dir = f.root / "missing";
  WriteFolder(dir / "disc", {{"CHR.AFS", &s.chr}, {"WERONE.AFS", &s.werone}});  // no wertwo
  WriteFolder(dir / "game", {{"CHRONE.AFS", &s.chrone}, {"CHRTWO.AFS", &s.chrtwo}});  // no chrthree
  fs::create_directories(dir / "empty");
  // A lookup that finds nothing scans every name in the folder, including one with no ANSI form; it must not throw.
  const std::wstring katakana = L"\x30C6\x30B9\x30C8.txt";
  synth::WriteFileBytes(dir / "disc" / katakana, synth::Seeded(9, 50));
  synth::WriteFileBytes(dir / "game" / katakana, synth::Seeded(10, 50));
  synth::WriteFileBytes(dir / "empty" / katakana, synth::Seeded(11, 50));
  synth::WriteSparseImage(dir / "no_wertwo.iso", synth::BuildVolume({{"chr.afs", &s.chr}, {"werone.afs", &s.werone}}, 0));
  synth::WriteSparseImage(dir / "no_wertwo_far.iso",
                          synth::BuildVolume({{"chr.afs", &s.chr}, {"werone.afs", &s.werone}}, 0xFD90000));
  for (const fs::path& p : {dir / "disc", dir / "empty", dir / "no_wertwo.iso", dir / "no_wertwo_far.iso"}) {
    auto set = OpenSet(p, f.game_dir, s.disc, s.game);
    if (!set) continue;
    const InputCheck c = RunDisc(*set);
    CKF(c.status == InputStatus::kNoArchives, "%s: status %d", Narrow(p.filename()).c_str(), int(c.status));
    CKF(c.status != InputStatus::kOk && c.bytes_checked == 0, "%s", Narrow(p.filename()).c_str());
    CK(!c.detail.empty());
  }
  {
    auto set = OpenSet(f.disc_dir, dir / "game", s.disc, s.game);
    if (set) {
      CancelToken never;
      const InputCheck c = set->CheckGame(never, {});
      CKF(c.status == InputStatus::kNoArchives, "game folder: status %d", int(c.status));
      CK(RunDisc(*set).status == InputStatus::kOk);  // the disc side is independent
    }
  }
}

static void TestNotXbox(const Synth& s, const Files& f) {
  Group("not_xbox");
  const fs::path dir = f.root / "notxbox";
  fs::create_directories(dir);
  synth::WriteFileBytes(dir / "random.iso", synth::Seeded(5, 70000));
  synth::WriteFileBytes(dir / "empty.iso", {});
  synth::WriteFileBytes(dir / "afs_file.iso", s.chr.file);  // an AFS archive is not a disc image
  for (const char* name : {"random.iso", "empty.iso", "afs_file.iso"}) {
    auto set = OpenSet(dir / name, f.game_dir, s.disc, s.game);
    if (!set) continue;
    const InputCheck c = RunDisc(*set);
    CKF(c.status == InputStatus::kNotXbox, "%s: status %d", name, int(c.status));
    CK(c.status != InputStatus::kOk && c.bytes_checked == 0);
  }
}

// An archive source that fails reads from one offset on, once armed.
class FlakySource final : public doa4::afs::Source {
 public:
  explicit FlakySource(std::shared_ptr<synth::MemArchive> inner) : inner_(std::move(inner)) {}
  uint64_t size() const override { return inner_->size(); }
  bool Read(uint64_t offset, void* dst, size_t n) const override {
    if (armed.load() && offset < fail_to && offset + n > fail_from) return false;
    return inner_->Read(offset, dst, n);
  }
  mutable std::atomic<bool> armed{false};
  uint64_t fail_from = 0;
  uint64_t fail_to = UINT64_MAX;  // reads overlapping [fail_from, fail_to) fail

 private:
  std::shared_ptr<synth::MemArchive> inner_;
};

static InputSet::ArchiveSources MemSources(const std::vector<std::pair<ArcId, std::shared_ptr<const doa4::afs::Source>>>& v) {
  return v;
}

static void TestReadError(const Synth& s) {
  Group("read_error");
  auto chr = std::make_shared<synth::MemArchive>(s.chr.file);
  auto flaky = std::make_shared<FlakySource>(std::make_shared<synth::MemArchive>(s.werone.file));
  auto wertwo = std::make_shared<synth::MemArchive>(s.wertwo.file);
  std::string error;
  auto set = InputSet::OpenSources(MemSources({{ArcId::kChr, chr}, {ArcId::kWerone, flaky}, {ArcId::kWertwo, wertwo}}),
                                   MemSources({}), s.disc.refs, {}, &error);
  CKF(set != nullptr, "OpenSources: %s", error.c_str());
  if (!set) return;
  flaky->fail_from = EntryOffset(s.werone.file, 2);
  flaky->armed = true;
  const InputCheck c = RunDisc(*set);
  CKF(c.status == InputStatus::kReadError, "status %d", int(c.status));
  CK(!c.detail.empty());
  CK(c.status != InputStatus::kOk);
  bool threw = false;
  try {
    set->Read(s.disc.refs[6]);  // werone 2
  } catch (const InputChanged&) {
    threw = true;
  }
  CK(threw);
}

// An I/O failure while reading the image's volume descriptor is a read error, not "not an Xbox image".
static void TestImageReadError(const Synth& s, const Files& f) {
  Group("image_read_error");
  const auto built = synth::BuildVolume({{"chr.afs", &s.chr}, {"werone.afs", &s.werone}, {"wertwo.afs", &s.wertwo}}, 0);
  const auto make = [&](std::vector<uint8_t> bytes) {
    return std::make_shared<FlakySource>(std::make_shared<synth::MemArchive>(std::move(bytes)));
  };
  const auto open = [&](const std::shared_ptr<FlakySource>& img) {
    std::string error;
    auto set = InputSet::OpenImageSource(img, "fake.iso", f.game_dir, s.disc.refs, s.game.refs, &error);
    CKF(set != nullptr, "OpenImageSource: %s", error.c_str());
    return set;
  };
  // Positive control: the same image, no fault.
  {
    auto img = make(built.bytes);
    auto set = open(img);
    if (set) {
      const InputCheck c = RunDisc(*set);
      CKF(c.status == InputStatus::kOk, "unfaulted image: status %d (%s)", int(c.status), c.detail.c_str());
      CK(c.bytes_checked == s.disc.total());
    }
  }
  // The descriptor sector (sector 32 of the volume at offset 0) cannot be read.
  {
    auto img = make(built.bytes);
    img->fail_from = 32 * 2048;
    img->fail_to = 33 * 2048;
    img->armed = true;
    auto set = open(img);
    if (set) {
      const InputCheck c = RunDisc(*set);
      CKF(c.status == InputStatus::kReadError, "descriptor read failed: status %d (%s)", int(c.status), c.detail.c_str());
      CK(c.status != InputStatus::kNotXbox);
      CK(c.detail.find("fake.iso") != std::string::npos);
      CK(c.bytes_checked == 0);
    }
  }
  // A directory table sector cannot be read: the root table is the sector after the three archives' data.
  {
    auto img = make(built.bytes);
    img->fail_from = 33 * 2048;  // everything after the descriptor: file data and tables
    img->armed = true;
    auto set = open(img);
    if (set) CKF(RunDisc(*set).status == InputStatus::kReadError, "table read failed");
  }
  // Control for the other direction: bytes that are not an image, with every read working, stay kNotXbox.
  {
    auto img = make(synth::Seeded(5, 70000));
    auto set = open(img);
    if (set) CK(RunDisc(*set).status == InputStatus::kNotXbox);
  }
}

static void TestCancel(const Synth& s) {
  Group("cancel");
  // A 20 MB entry: the token is checked inside the hash, not only between entries.
  synth::Archive big = synth::MakeArchive(ArcId::kChr, {20u << 20, 100}, 9);
  synth::Table t;
  t.Add(big, 0);
  t.Add(big, 1);
  auto mem = std::make_shared<synth::MemArchive>(big.file);
  std::string error;
  auto set = InputSet::OpenSources(MemSources({{ArcId::kChr, mem}}), MemSources({}), t.refs, {}, &error);
  CKF(set != nullptr, "OpenSources: %s", error.c_str());
  if (!set) return;
  {
    CancelToken token;
    std::vector<uint64_t> seen;
    const InputCheck c = set->CheckDisc(token, [&](uint64_t b) {
      seen.push_back(b);
      token.Cancel();
    });
    CK(c.status == InputStatus::kCancelled);
    CKF(seen.size() == 1, "callbacks after cancel: %zu", seen.size());
    CKF(c.bytes_checked <= (8u << 20) && c.bytes_checked > 0, "bytes before the cancel took: %llu",
        (unsigned long long)c.bytes_checked);
    CK(c.mismatched.empty());
  }
  {
    CancelToken token;
    token.Cancel();
    int calls = 0;
    const InputCheck c = set->CheckDisc(token, [&](uint64_t) { ++calls; });
    CK(c.status == InputStatus::kCancelled && c.bytes_checked == 0 && calls == 0);
  }
  {
    CancelToken never;
    const InputCheck c = set->CheckDisc(never, {});  // no callback is allowed
    CK(c.status == InputStatus::kOk && c.bytes_checked == t.total());
  }
  (void)s;
}

static void TestReadAfterChangeThrows(const Synth& s, const Files& f) {
  Group("read_after_change_throws");
  // The files an InputSet reads are held open with writing refused, so a checked file cannot be changed through the
  // file system (that is the first line of defence; asserted here). Read re-hashes anyway: shown on a source whose
  // bytes change after the check.
  {
    auto set = OpenSet(f.disc_dir, f.game_dir, s.disc, s.game);
    if (set) {
      CK(RunDisc(*set).status == InputStatus::kOk);
      HANDLE h = CreateFileW((f.disc_dir / "WERONE.AFS").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
      CKF(h == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION, "a checked archive could be opened for writing");
      if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    }
  }
  {
    // Control: with the set gone, the same open succeeds, so the refusal above came from the set.
    HANDLE h = CreateFileW((f.disc_dir / "WERONE.AFS").c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    CK(h != INVALID_HANDLE_VALUE);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  }
  auto chr = std::make_shared<synth::MemArchive>(s.chr.file);
  auto werone = std::make_shared<synth::MemArchive>(s.werone.file);
  auto wertwo = std::make_shared<synth::MemArchive>(s.wertwo.file);
  std::string error;
  auto set = InputSet::OpenSources(MemSources({{ArcId::kChr, chr}, {ArcId::kWerone, werone}, {ArcId::kWertwo, wertwo}}),
                                   MemSources({}), s.disc.refs, {}, &error);
  CKF(set != nullptr, "OpenSources: %s", error.c_str());
  if (!set) return;
  CK(RunDisc(*set).status == InputStatus::kOk);
  const EntryRef& e = s.disc.refs[7];  // werone 3
  CK(TryRead(*set, e) != nullptr);
  werone->bytes()[EntryOffset(s.werone.file, 3) + 100] ^= 0x40;  // a byte changes after the check
  bool threw = false;
  std::string what;
  try {
    set->Read(e);
  } catch (const InputChanged& x) {
    threw = true;
    what = x.what();
  }
  CK(threw);
  CKF(what.find("werone 3") != std::string::npos, "message: %s", what.c_str());
  CK(TryRead(*set, s.disc.refs[6]) != nullptr);  // werone 2 is untouched
  // The change is undone: Read serves the entry again (no latch).
  werone->bytes()[EntryOffset(s.werone.file, 3) + 100] ^= 0x40;
  CK(TryRead(*set, e) != nullptr);
  // A change of the last byte of the entry is caught as well as one in the middle.
  werone->bytes()[EntryOffset(s.werone.file, 3) + s.werone.entries[3].size() - 1] ^= 0x01;
  threw = false;
  try {
    set->Read(e);
  } catch (const InputChanged&) {
    threw = true;
  }
  CK(threw);
}

static void TestEightThreads(const Synth& s, const Files& f) {
  Group("eight_threads_read_equal");
  for (const fs::path* p : {&f.img1, &f.disc_dir}) {
    auto set = OpenSet(*p, f.game_dir, s.disc, s.game);
    if (!set) continue;
    CK(RunDisc(*set).status == InputStatus::kOk);
    // The single-threaded reads, each shown non-empty (except the zero-length entry).
    std::vector<std::shared_ptr<const std::vector<uint8_t>>> want;
    for (const EntryRef& e : s.disc.refs) want.push_back(TryRead(*set, e));
    for (size_t i = 0; i < want.size(); ++i) CK(want[i] && (s.disc.refs[i].size == 0 || !want[i]->empty()));
    std::atomic<int> reads{0}, bad{0}, threw{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
      threads.emplace_back([&, t] {
        for (int round = 0; round < 30; ++round) {
          for (size_t k = 0; k < s.disc.refs.size(); ++k) {
            const size_t i = (k + size_t(t) * 3 + size_t(round)) % s.disc.refs.size();
            try {
              const auto got = set->Read(s.disc.refs[i]);
              if (!got || *got != *want[i]) ++bad;
            } catch (...) {
              ++threw;
            }
            ++reads;
          }
        }
      });
    }
    for (auto& th : threads) th.join();
    CKF(reads == 8 * 30 * 12, "reads %d", reads.load());
    CKF(bad == 0, "%d reads differed", bad.load());
    CKF(threw == 0, "%d reads threw", threw.load());
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Real inputs (read only)
// ---------------------------------------------------------------------------------------------------------------

static const char* Env(const char* name) {
  static std::map<std::string, std::string> cache;  // _dupenv_s copies; keep the copy alive
  char* buf = nullptr;
  size_t len = 0;
  if (_dupenv_s(&buf, &len, name) != 0 || !buf) return nullptr;
  cache[name] = buf;
  free(buf);
  return cache[name].empty() ? nullptr : cache[name].c_str();
}

static void SkipGroup(const char* group, const char* var) {
  ++g_skipped;
  std::printf("%s: SKIPPED (%s unset)\n", group, var);
}

static double Seconds(std::chrono::steady_clock::time_point a) {
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
}

static void TestRealDisc() {
  const char* disc = Env("DOA4_SUITCONV_DISC");
  if (!disc) return SkipGroup("real_disc", "DOA4_SUITCONV_DISC");
  Group("real_disc");
  std::printf("disc: %s\n", disc);
  std::string error;
  auto set = InputSet::Open(fs::path(disc), fs::path(), DiscEntries(), {}, &error);
  CKF(set != nullptr, "Open: %s", error.c_str());
  if (!set) return;
  CancelToken never;
  const auto t0 = std::chrono::steady_clock::now();
  uint64_t last = 0;
  bool monotonic = true;
  const InputCheck c = set->CheckDisc(never, [&](uint64_t b) {
    monotonic = monotonic && b >= last;
    last = b;
  });
  const double secs = Seconds(t0);
  int n = int(DiscEntries().size()) - int(c.mismatched.size());
  std::printf("real_disc: %d/%zu entries ok, %llu bytes checked, %.1f s\n", n, DiscEntries().size(),
              (unsigned long long)c.bytes_checked, secs);
  for (const std::string& m : c.mismatched) std::printf("  mismatched: %s\n", m.c_str());
  CKF(c.status == InputStatus::kOk, "status %d (%s)", int(c.status), c.detail.c_str());
  CK(c.mismatched.empty());
  CK(n == 696);
  CKF(c.bytes_checked == 2339817908u, "bytes %llu", (unsigned long long)c.bytes_checked);
  CK(monotonic && last == c.bytes_checked);
  // Read of one entry (re-hashed) and of the donor of the generated cloth.
  const auto d = TryRead(*set, GenDonor());
  CK(d && d->size() == GenDonor().size);
  // X040: the 0.4.0 fixes' disc entries, through the same check.
  auto fset = InputSet::Open(fs::path(disc), fs::path(), FixDiscEntries(), {}, &error);
  CKF(fset != nullptr, "Open (fix entries): %s", error.c_str());
  if (!fset) return;
  const InputCheck fc = fset->CheckDisc(never, {});
  const int fn = int(FixDiscEntries().size()) - int(fc.mismatched.size());
  std::printf("real_disc: fix entries %d/%zu ok, %llu bytes checked\n", fn, FixDiscEntries().size(),
              (unsigned long long)fc.bytes_checked);
  for (const std::string& m : fc.mismatched) std::printf("  mismatched: %s\n", m.c_str());
  CKF(fc.status == InputStatus::kOk && fc.mismatched.empty(), "fix status %d (%s)", int(fc.status), fc.detail.c_str());
  CK(fn == 4 && FixDiscEntries().size() == 4);
  CKF(fc.bytes_checked == 5457920u + 3971072u + 582176u + 7256064u, "fix bytes %llu", (unsigned long long)fc.bytes_checked);
}

static void TestRealGame() {
  const char* dir = Env("DOA4_SUITCONV_GAME_DIR");
  if (!dir) return SkipGroup("real_game", "DOA4_SUITCONV_GAME_DIR");
  Group("real_game");
  std::printf("game: %s\n", dir);
  std::string error;
  auto set = InputSet::Open(fs::path(), fs::path(dir), {}, GameEntries(), &error);
  CKF(set != nullptr, "Open: %s", error.c_str());
  if (!set) return;
  CancelToken never;
  const auto t0 = std::chrono::steady_clock::now();
  const InputCheck c = set->CheckGame(never, {});
  const double secs = Seconds(t0);
  int n = int(GameEntries().size()) - int(c.mismatched.size());
  std::printf("real_game: %d/%zu entries ok, %llu bytes checked, %.1f s\n", n, GameEntries().size(),
              (unsigned long long)c.bytes_checked, secs);
  for (const std::string& m : c.mismatched) std::printf("  mismatched: %s\n", m.c_str());
  CKF(c.status == InputStatus::kOk, "status %d (%s)", int(c.status), c.detail.c_str());
  CK(c.mismatched.empty());
  CK(n == 21);
  CKF(c.bytes_checked == 111611696u, "bytes %llu", (unsigned long long)c.bytes_checked);
  const auto b = TryRead(*set, GenBend());
  CK(b && b->size() == GenBend().size);
  // X040: the 0.4.0 fixes' game entries, through the same check.
  auto fset = InputSet::Open(fs::path(), fs::path(dir), {}, FixGameEntries(), &error);
  CKF(fset != nullptr, "Open (fix entries): %s", error.c_str());
  if (!fset) return;
  const InputCheck fc = fset->CheckGame(never, {});
  const int fn = int(FixGameEntries().size()) - int(fc.mismatched.size());
  std::printf("real_game: fix entries %d/%zu ok, %llu bytes checked\n", fn, FixGameEntries().size(),
              (unsigned long long)fc.bytes_checked);
  for (const std::string& m : fc.mismatched) std::printf("  mismatched: %s\n", m.c_str());
  CKF(fc.status == InputStatus::kOk && fc.mismatched.empty(), "fix status %d (%s)", int(fc.status), fc.detail.c_str());
  CK(fn == 9 && FixGameEntries().size() == 9);
  CKF(fc.bytes_checked ==
          4048896u + 2394112u + 3287040u + 11364352u + 864912u + 694112u + 6715392u + 730448u + 7317504u,
      "fix bytes %llu", (unsigned long long)fc.bytes_checked);
}

static bool ReadText(const fs::path& p, std::string* out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  std::stringstream ss;
  ss << f.rdbuf();
  *out = ss.str();
  return true;
}

// Just enough JSON for the bust strengths file: an object of "name": [number, number].
static bool ParseBust(const std::string& text, std::map<std::string, std::pair<double, double>>* out) {
  size_t i = 0;
  const auto skip = [&] {
    while (i < text.size() && (text[i] == ' ' || text[i] == '\n' || text[i] == '\r' || text[i] == '\t' || text[i] == ',' ||
                               text[i] == ':'))
      ++i;
  };
  const auto number = [&](double* v) {
    skip();
    const size_t start = i;
    while (i < text.size() && std::string("+-0123456789.eE").find(text[i]) != std::string::npos) ++i;
    if (i == start) return false;
    return std::from_chars(text.data() + start, text.data() + i, *v).ec == std::errc();
  };
  skip();
  if (i >= text.size() || text[i] != '{') return false;
  ++i;
  for (;;) {
    skip();
    if (i < text.size() && text[i] == '}') return true;
    if (i >= text.size() || text[i] != '"') return false;
    const size_t end = text.find('"', i + 1);
    if (end == std::string::npos) return false;
    const std::string name = text.substr(i + 1, end - i - 1);
    i = end + 1;
    skip();
    if (i >= text.size() || text[i] != '[') return false;
    ++i;
    double a, b;
    if (!number(&a) || !number(&b)) return false;
    skip();
    if (i >= text.size() || text[i] != ']') return false;
    ++i;
    (*out)[name] = {a, b};
  }
}

static constexpr const char* kOracle042Sums =
    "d29d9db07ffa8d09bf9dc9d53318dc2dc9bcce23";  // oracle_042: 58 suits at kX042 (Stage 2)

// name -> SHA-1 of <dir>/SHA1SUMS.txt ("<sha1> *<name>" lines), after its own SHA-1 is checked against `pinned`. Empty on a
// miss.
static std::map<std::string, std::string> ReadSums(const fs::path& dir, const char* pinned) {
  std::map<std::string, std::string> m;
  std::string text;
  CKF(ReadText(dir / "SHA1SUMS.txt", &text), "%s: no SHA1SUMS.txt", Narrow(dir).c_str());
  const std::string got = doa4::gamefiles::Sha1Hex(text.data(), text.size());
  CKF(got == pinned, "%s/SHA1SUMS.txt is %s, pinned %s", Narrow(dir).c_str(), got.c_str(), pinned);
  if (got != pinned) return m;
  std::istringstream in(text);
  for (std::string line; std::getline(in, line);) {
    CKF(line.size() > 42 && line.compare(40, 2, " *") == 0, "SHA1SUMS line '%s'", line.c_str());
    if (line.size() > 42) m[line.substr(42)] = line.substr(0, 40);
  }
  CKF(m.size() == 117, "%zu SHA1SUMS lines (117: 116 suit files and manifest.txt)", m.size());
  return m;
}

static void TestRealOracle() {
  const char* dir = Env("DOA4_SUITCONV_ORACLE042_DIR");
  if (!dir) return SkipGroup("real_oracle", "DOA4_SUITCONV_ORACLE042_DIR");
  Group("real_oracle");
  std::printf("oracle: %s\n", dir);
  const fs::path oracle(dir);
  const std::map<std::string, std::string> sums = ReadSums(oracle, kOracle042Sums);
  const auto sum_of = [&](const std::string& name) {
    const auto it = sums.find(name);
    return it == sums.end() ? std::string() : it->second;
  };
  std::string manifest;
  CKF(ReadText(oracle / "manifest.txt", &manifest), "cannot read manifest.txt");
  const std::string manifest_sha = doa4::gamefiles::Sha1Hex(manifest.data(), manifest.size());
  const bool manifest_ok = manifest_sha == sum_of("manifest.txt");
  if (!sums.empty())
    CKF(manifest_ok, "manifest.txt is %s, SHA1SUMS.txt says %s", manifest_sha.c_str(), sum_of("manifest.txt").c_str());
  if (const char* bust_file = Env("DOA4_SUITCONV_BUST_FILE")) {
    std::string bust_text;
    CKF(ReadText(fs::path(bust_file), &bust_text), "cannot read %s", bust_file);
    std::map<std::string, std::pair<double, double>> bust;
    CK(ParseBust(bust_text, &bust));
    CKF(bust.size() == 58, "the bust file holds %zu suits", bust.size());
    int matched = 0;
    for (const SuitRecipe& s : Suits()) {
      const std::string key = std::string(s.design) + "_" + std::to_string(s.colour);
      const auto it = bust.find(key);
      CKF(it != bust.end(), "%s missing from the bust file", key.c_str());
      if (it == bust.end()) continue;
      const bool same = SameBits(it->second.first, s.bust_down) && SameBits(it->second.second, s.bust_up);
      CKF(same, "%s strengths: json [%.17g, %.17g] vs table [%.17g, %.17g]", key.c_str(), it->second.first, it->second.second,
          s.bust_down, s.bust_up);
      matched += same;
    }
    CK(matched == 58);
    std::printf("real_oracle: bust strengths: %d of %zu keys equal the table\n", matched, bust.size());
  } else {
    std::printf("real_oracle: bust strengths SKIPPED (DOA4_SUITCONV_BUST_FILE unset)\n");
  }
  if (!manifest_ok) return;  // a folder that fails its sums is not read any further
  // The manifest: header, then 58 suit lines; the reference sizes and SHA-1s of the Python converter's outputs.
  std::istringstream in(manifest);
  std::string line;
  std::getline(in, line);
  CK(line == "doax2-suits 1");
  std::getline(in, line);
  // The converter line is the one line not compared with the importer (Task 6c): the word is a build marker, not converter
  // output, and the oracle's word (x042-oracle) is not kConverterWord. It must still be one well-formed
  // "converter <word>" line; every suit line below is compared field by field.
  CKF(line.rfind("converter ", 0) == 0 && line.size() > 10 && line.find_first_of(" \t\r", 10) == std::string::npos,
      "oracle converter line '%s'", line.c_str());
  size_t i = 0;
  while (std::getline(in, line)) {
    if (line.empty()) continue;
    std::istringstream ls(line);
    std::vector<std::string> w;
    for (std::string x; ls >> x;) w.push_back(x);
    CKF(w.size() == 15 && i < Suits().size(), "manifest line %zu has %zu words", i, w.size());
    if (w.size() != 15 || i >= Suits().size()) break;
    const SuitRecipe& s = Suits()[i];
    CKF(w[7] == s.design && std::stoi(w[8]) == s.colour, "manifest line %zu is %s %s", i, w[7].c_str(), w[8].c_str());
    CKF(w[9] == std::string(s.design) + "_" + std::to_string(s.colour) + ".tpr" &&
            w[12] == std::string(s.design) + "_" + std::to_string(s.colour) + ".cat",
        "%s file names", s.design);
    CKF(sum_of(w[9]) == w[11] && sum_of(w[12]) == w[14], "%s: manifest SHA-1s differ from SHA1SUMS.txt", s.design);
    CKF(std::stoull(w[10]) == s.out_tpr_size && w[11] == s.out_tpr_sha1, "%s .tpr size/sha1", s.design);
    CKF(std::stoull(w[13]) == s.out_cat_size && w[14] == s.out_cat_sha1, "%s .cat size/sha1", s.design);
    ++i;
  }
  CKF(i == 58, "manifest has %zu suit lines", i);
  std::printf("real_oracle: %zu suit lines of the oracle's manifest compared\n", i);
}

int main() {
  SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
  Files f;
  f.root = fs::temp_directory_path() / L"doa4_suitconv_inputs" / L"a b (c), \u00FC";
  std::error_code ec;
  fs::remove_all(f.root, ec);  // a leftover of this test's own earlier run
  bool made = false;
  try {
    TestRecipeMatchesPicks();
    TestSuitsFitTheGameBudgets();
    TestEntryTablesComplete();
    const Synth s;
    fs::create_directories(f.root);
    made = true;
    f.img0 = f.root / "disc_at_0.iso";
    f.img1 = f.root / "disc_at_FD90000.iso";
    f.disc_dir = f.root / "disc_folder";
    f.game_dir = f.root / "game_folder";
    f.img0_on_disk = synth::WriteSparseImage(
        f.img0, synth::BuildVolume({{"chr.afs", &s.chr}, {"WerOne.afs", &s.werone}, {"WERTWO.AFS", &s.wertwo}}, 0));
    f.img1_on_disk = synth::WriteSparseImage(
        f.img1, synth::BuildVolume({{"chr.afs", &s.chr}, {"WerOne.afs", &s.werone}, {"WERTWO.AFS", &s.wertwo}}, 0xFD90000));
    WriteFolder(f.disc_dir, {{"CHR.AFS", &s.chr}, {"WERONE.AFS", &s.werone}, {"WERTWO.AFS", &s.wertwo}});
    WriteFolder(f.game_dir, {{"CHRONE.AFS", &s.chrone}, {"ChrTwo.afs", &s.chrtwo}, {"chrthree.AFS", &s.chrthree}});
    // A sibling whose name has no form in the ANSI code page (katakana, written through wide APIs): looking up the
    // archives in these folders must not depend on it. (Mutation: comparing filename().string() throws.)
    const std::wstring katakana = L"\x30C6\x30B9\x30C8.txt";
    synth::WriteFileBytes(f.disc_dir / katakana, synth::Seeded(7, 100));
    synth::WriteFileBytes(f.game_dir / katakana, synth::Seeded(8, 100));
    std::printf("synthetic images: volume at 0 is %llu bytes on disk, volume at 0xFD90000 is %llu bytes on disk (file size %llu)\n",
                (unsigned long long)f.img0_on_disk, (unsigned long long)f.img1_on_disk,
                (unsigned long long)fs::file_size(f.img1));
    TestImageAndFolderAgree(s, f);
    TestWrongEntryNamed(s, f);
    TestSizeAndTocProblems(s, f);
    TestFixEntryMissingSynthetic(f);
    TestMissingArchive(s, f);
    TestNotXbox(s, f);
    TestReadError(s);
    TestImageReadError(s, f);
    TestCancel(s);
    TestReadAfterChangeThrows(s, f);
    TestEightThreads(s, f);
    {
      using namespace doa4::suitconv;
      const auto check = [&](bool cond, const char* msg) {
        ++g_checks;
        if (!cond) {
          ++g_failures;
          std::printf("FAIL optional_itm: %s\n", msg);
        }
      };
      const auto write_bin = [&](const fs::path& p, const std::vector<uint8_t>& data) {
        fs::create_directories(p.parent_path());
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        check(static_cast<bool>(out), "open temp archive");
        if (!data.empty()) {
          out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        }
        out.flush();
        check(static_cast<bool>(out), "flush temp archive");
      };
      const auto put32 = [](std::vector<uint8_t>& dst, size_t off, uint32_t v) {
        for (size_t i = 0; i < 4; ++i) dst[off + i] = static_cast<uint8_t>((v >> (8 * i)) & 0xFFu);
      };
      const auto make_single_afs = [&](const std::string& payload) {
        const size_t data_off = 0x800;
        const size_t padded = ((payload.size() + 2047u) / 2048u) * 2048u;
        const size_t names_off = data_off + (padded == 0 ? 2048u : padded);
        const size_t total = ((names_off + 48u + 2047u) / 2048u) * 2048u;
        std::vector<uint8_t> buf(total, 0);
        buf[0] = 'A';
        buf[1] = 'F';
        buf[2] = 'S';
        buf[3] = 0;
        put32(buf, 4, 1u);
        put32(buf, 8, static_cast<uint32_t>(data_off));
        put32(buf, 12, static_cast<uint32_t>(payload.size()));
        for (size_t i = 0; i < payload.size(); ++i) buf[data_off + i] = static_cast<uint8_t>(payload[i]);
        put32(buf, 16, static_cast<uint32_t>(names_off));
        put32(buf, 20, 48u);
        buf[names_off] = 'e';
        buf[names_off + 1] = '0';
        return buf;
      };

      const fs::path opt_root = fs::temp_directory_path() / "doa4_suitconv_inputs_optional_itm";
      std::error_code opt_ec;
      fs::remove_all(opt_root, opt_ec);

      const std::string kPayload = "DOAX2_OPT_ITM";
      constexpr const char* kPayloadSha1 = "7abcaad64808ca223343c8d6d744d09b8f855273";
      const std::vector<uint8_t> afs_bytes = make_single_afs(kPayload);
      const std::vector<EntryRef> disc_refs{
          EntryRef{ArcId::kChr, 0, kPayload.size(), kPayloadSha1},
          EntryRef{ArcId::kWerone, 0, kPayload.size(), kPayloadSha1},
          EntryRef{ArcId::kWertwo, 0, kPayload.size(), kPayloadSha1},
      };
      const std::vector<EntryRef> game_refs{
          EntryRef{ArcId::kChrone, 0, kPayload.size(), kPayloadSha1},
      };
      const std::vector<EntryRef> itm_refs{
          EntryRef{ArcId::kItm, 0, kPayload.size(), kPayloadSha1},
      };
      const fs::path game_dir = opt_root / "game";
      write_bin(game_dir / "chrone.afs", afs_bytes);

      // 1) Absent itm.afs: CheckDisc succeeds, HasArchive(kItm) is false, CheckOptionalArchive is kNoArchives.
      {
        const fs::path d = opt_root / "absent";
        write_bin(d / "chr.afs", afs_bytes);
        write_bin(d / "werone.afs", afs_bytes);
        write_bin(d / "wertwo.afs", afs_bytes);
        std::string open_err;
        auto opt_set = InputSet::Open(d, game_dir, disc_refs, game_refs, &open_err);
        check(opt_set != nullptr, open_err.c_str());
        if (opt_set) {
          check(opt_set->HasArchive(ArcId::kChr), "absent: has chr");
          check(!opt_set->HasArchive(ArcId::kItm), "absent: !has itm");
          CancelToken cancel;
          check(opt_set->CheckDisc(cancel, {}).status == InputStatus::kOk, "absent: CheckDisc ok");
          const InputCheck ic = opt_set->CheckOptionalArchive(ArcId::kItm, itm_refs, cancel, {});
          check(ic.status == InputStatus::kNoArchives, "absent: CheckOptionalArchive kNoArchives");
        }
      }

      // 2) Present valid itm.afs + bad-arc check.
      {
        const fs::path d = opt_root / "present";
        write_bin(d / "chr.afs", afs_bytes);
        write_bin(d / "werone.afs", afs_bytes);
        write_bin(d / "wertwo.afs", afs_bytes);
        write_bin(d / "itm.afs", afs_bytes);
        std::string open_err;
        auto opt_set = InputSet::Open(d, game_dir, disc_refs, game_refs, &open_err);
        check(opt_set != nullptr, open_err.c_str());
        if (opt_set) {
          check(opt_set->HasArchive(ArcId::kItm), "present: has itm");
          CancelToken cancel;
          uint64_t last_bytes = 0;
          const InputCheck ic = opt_set->CheckOptionalArchive(
              ArcId::kItm, itm_refs, cancel, [&](uint64_t b) {
                check(b >= last_bytes, "present: monotonic");
                last_bytes = b;
              });
          check(ic.status == InputStatus::kOk, "present: CheckOptionalArchive ok");
          check(ic.bytes_checked == kPayload.size(), "present: bytes_checked");

          const std::vector<EntryRef> bad_arc{EntryRef{ArcId::kChr, 0, kPayload.size(), kPayloadSha1}};
          const InputCheck bad = opt_set->CheckOptionalArchive(ArcId::kItm, bad_arc, cancel, {});
          check(bad.status == InputStatus::kMismatch, "bad-arc: kMismatch");
          check(!bad.mismatched.empty(), "bad-arc: mismatched populated");
          check(bad.detail.find("does not belong to") != std::string::npos, "bad-arc: detail");
        }
      }

      // 3) Corrupt entry bytes inside itm.afs: CheckDisc still kOk, CheckOptionalArchive is kMismatch.
      {
        const fs::path d = opt_root / "corrupt";
        write_bin(d / "chr.afs", afs_bytes);
        write_bin(d / "werone.afs", afs_bytes);
        write_bin(d / "wertwo.afs", afs_bytes);
        std::vector<uint8_t> corrupt_itm = afs_bytes;
        corrupt_itm[0x800] ^= 0x42u;
        write_bin(d / "itm.afs", corrupt_itm);
        std::string open_err;
        auto opt_set = InputSet::Open(d, game_dir, disc_refs, game_refs, &open_err);
        check(opt_set != nullptr, open_err.c_str());
        if (opt_set) {
          check(opt_set->HasArchive(ArcId::kItm), "corrupt: has itm");
          CancelToken cancel;
          check(opt_set->CheckDisc(cancel, {}).status == InputStatus::kOk, "corrupt: CheckDisc ok");
          const InputCheck ic = opt_set->CheckOptionalArchive(ArcId::kItm, itm_refs, cancel, {});
          check(ic.status == InputStatus::kMismatch, "corrupt: CheckOptionalArchive kMismatch");
          check(!ic.mismatched.empty(), "corrupt: mismatched non-empty");
        }
      }

      // 4) Malformed/truncated itm.afs: CheckDisc still kOk, CheckOptionalArchive reports TOC kMismatch.
      {
        const fs::path d = opt_root / "malformed";
        write_bin(d / "chr.afs", afs_bytes);
        write_bin(d / "werone.afs", afs_bytes);
        write_bin(d / "wertwo.afs", afs_bytes);
        write_bin(d / "itm.afs", std::vector<uint8_t>{'N', 'O', 'T', 'A'});
        std::string open_err;
        auto opt_set = InputSet::Open(d, game_dir, disc_refs, game_refs, &open_err);
        check(opt_set != nullptr, open_err.c_str());
        if (opt_set) {
          check(opt_set->HasArchive(ArcId::kItm), "malformed: has itm");
          CancelToken cancel;
          check(opt_set->CheckDisc(cancel, {}).status == InputStatus::kOk, "malformed: CheckDisc ok");
          const InputCheck ic = opt_set->CheckOptionalArchive(ArcId::kItm, itm_refs, cancel, {});
          check(ic.status == InputStatus::kMismatch, "malformed: CheckOptionalArchive kMismatch");
          check(!ic.mismatched.empty(), "malformed: mismatched non-empty");
          check(ic.detail.find("table of contents") != std::string::npos, "malformed: TOC detail");
        }
      }

      fs::remove_all(opt_root, opt_ec);
    }
    TestRealDisc();
    TestRealGame();
    TestRealOracle();
  } catch (const std::exception& e) {
    ++g_checks;
    ++g_failures;
    std::printf("FAIL threw: %s\n", e.what());
  }
  if (made) fs::remove_all(f.root, ec);
  std::error_code ec2;
  fs::remove(f.root.parent_path(), ec2);  // only if empty
  std::printf("skipped sections: %d\n", g_skipped);
  if (g_failures) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  return 0;
}

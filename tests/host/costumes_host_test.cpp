// Host test for src/doa4_costumes.cpp on the image's real costume tables, read from your own image (DOA4_TEST_IMAGE,
// doa4_test_image.h; no game byte is in this repository). With the variable unset the checks that need the tables
// print SKIPPED and the rest run: the guard and model-set checks and the image reader's own checks; set but unreadable or
// failing a pin, they FAIL. Built and run by run_costumes_test.bat.

#include "../../src/doa4_costumes.h"
#include "../../src/doa4_file_rows.h"
#include "../../src/doa4_suits_extra.h"
#include "../../src/doa4_suits_picks.h"
#include "../../src/doa4_tweaks.h"

#include <cstdio>
#include <cstdlib>
#include <utility>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "doa4_test_image.h"

static int g_failures = 0;
static int g_checks = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

using namespace doa4::costumes;
using doa4::suits::kNoPart;
using doa4::suits::Suit;

// The image's three costume ranges and its maximum-costume table, loaded once in main; the tests that use FakeGuest run
// only when they are there.
static const doa4_test::CostumeImage* g_image = nullptr;
static std::vector<uint8_t> g_max_costumes;

// Guest memory from the image's ranges; unset bytes read 0. Records every written address.
struct FakeGuest {
  std::map<uint32_t, uint8_t> bytes;
  std::set<uint32_t> written;
  uint32_t next_block = 0x40000000;
  int allocs = 0;
  int fail_alloc_at = -1;  // the allocation (0-based) that returns 0
  doa4::GuestBytes guest{[this](uint32_t a) { return Get(a); },
                         [this](uint32_t a, uint8_t v) {
                           bytes[a] = v;
                           written.insert(a);
                         }};
  AllocFn alloc = [this](uint32_t size) -> uint32_t {
    if (allocs++ == fail_alloc_at) return 0;
    const uint32_t block = next_block;
    next_block += (size + 31) / 32 * 32;
    return block;
  };
  FakeGuest() {
    Load(doa4_test::kCostumeTablesRange.address, g_image->tables);
    Load(doa4_test::kCostumeRecordsRange.address, g_image->records);
    Load(doa4_test::kCostumeFilesRange.address, g_image->files);
  }
  void Load(uint32_t start, const std::vector<uint8_t>& data) {
    for (size_t i = 0; i < data.size(); ++i) bytes[start + uint32_t(i)] = data[i];
  }
  uint8_t Get(uint32_t a) const {
    auto it = bytes.find(a);
    return it == bytes.end() ? 0 : it->second;
  }
  uint32_t Be32(uint32_t a) const { return guest.ReadBe32(a); }
  uint16_t Be16(uint32_t a) const { return uint16_t(Get(a) << 8 | Get(a + 1)); }
};

// The game's lookup sub_82526B78 as read from its code (.19.cpp:39404-39472): signed arithmetic;
// the variant is raised to at least 0, then lowered to var[costume] - 1 (which is -1 when that
// byte is 0); index = sum of var[0..costume) + variant; model 0 when the index is outside
// [0, len - 1]. A costume at or past max over zero padding therefore gives list[len - 1].
static uint32_t GameLookup(const FakeGuest& g, uint32_t c, uint32_t costume, uint32_t variant) {
  if (c > 24) return 0;
  const uint32_t var = g.Be32(kVarTable + 4 * c), list = g.Be32(kListTable + 4 * c);
  const int last = int(g.Get(var + costume)) - 1;
  int v = int(variant);
  if (v < 0) v = 0;
  if (last < v) v = last;
  int sum = 0;
  for (uint32_t k = 0; k < costume; ++k) sum += g.Get(var + k);
  const int index = sum + v;
  if (index < 0 || index > int(g.Get(kLenTable + c)) - 1) return 0;
  return g.Get(list + uint32_t(index));
}

static Suit MakeSuit(uint8_t c, int own, uint16_t tpr, uint16_t cat, uint16_t ptpr, uint16_t pcat,
                     const char* design, uint64_t size = 0x400000) {
  Suit s;
  s.character = c;
  s.own_model = own;
  s.body_tpr = tpr;
  s.body_cat = cat;
  s.part_tpr = ptpr;
  s.part_cat = pcat;
  s.design = design;
  s.tpr = {std::string(design) + ".tpr", size, std::string(40, 'a')};
  s.cat = {std::string(design) + ".cat", 0x800, std::string(40, 'b')};
  return s;
}

static void TestFixturesAgree() {
  FakeGuest g;
  bool same = true;
  CHECK(g_max_costumes.size() == kCharCount);
  for (uint32_t c = 0; c < kCharCount && c < g_max_costumes.size(); ++c) same = same && g.Get(kMaxTable + c) == g_max_costumes[c];
  CHECK(same);  // the tables range and the maximum-costume range come from the same image
}

static void TestRecordCounts() {
  FakeGuest g;
  CHECK(RecordCount(g.guest, 13) == 6);   // Ayane: round 1d copied her 6 records
  CHECK(RecordCount(g.guest, 15) == 10);  // Lisa: round 1d copied her 10 records
  CHECK(RecordCount(g.guest, 5) == 31);   // Kasumi: 0x82C5E160 .. 0x82C5E258
  CHECK(RecordCount(g.guest, 24) == 0);   // the last block: no next block, unknown
  CHECK(RecordCount(g.guest, 25) == 0);
  const GuardState s = ReadGuardState(g.guest);
  CHECK(s.records[13] == 6 && s.records[5] == 31 && s.records[24] == 0);
}

static void TestFileLocation() {
  FakeGuest g;
  auto loc = FileLocation(g.guest, 269);
  CHECK(loc && std::string(loc->archive) == "chrone.afs" && loc->entry == 65);
  loc = FileLocation(g.guest, 349);
  CHECK(loc && std::string(loc->archive) == "chrtwo.afs" && loc->entry == 72);
  loc = FileLocation(g.guest, 481);
  CHECK(loc && std::string(loc->archive) == "chrthree.afs" && loc->entry == 76);
  CHECK(!FileLocation(g.guest, 23));    // mot.afs (archive 7)
  // Past the retail table with no second table installed (file_rows::Installed() is Second{} here): no row, so no place.
  // The meaning holds from before the second table (Task 2): FileLocation must not report kSafeFile's place (avt.afs 38,
  // the row RowAddress reads for 1640) as file 1640's own.
  CHECK(doa4::file_rows::Installed().count == 0);  // precondition
  CHECK(!FileLocation(g.guest, 1640));
  // kSafeFile (ruling C13, census Q6) on the image: avt.afs entry 38, retail row 0x82C3C1C8, the row RowAddress gives for a
  // file number past both tables.
  loc = FileLocation(g.guest, doa4::file_rows::kSafeFile);
  CHECK(loc && std::string(loc->archive) == "avt.afs" && loc->entry == 38);
  CHECK(doa4::file_rows::kSafeFile == 952);
  CHECK(doa4::file_rows::RowAddress({}, 1640) == 0x82C3C1C8u);
  CHECK(g.Get(0x82C3C1C8u) == 0 && g.Get(0x82C3C1C9u) == 0 && g.Be16(0x82C3C1CAu) == 38);  // the image's row bytes
}

// FileLocation with a second file table installed (Task 2), on a map guest: no image needed. Every test that installs a
// table puts back Second{} before it returns (ruling C21).
static void TestFileLocationSecondTable() {
  namespace fr = doa4::file_rows;
  std::map<uint32_t, uint8_t> mem;
  const doa4::GuestBytes g{[&mem](uint32_t a) {
                             const auto it = mem.find(a);
                             return it == mem.end() ? uint8_t(0) : it->second;
                           },
                           [&mem](uint32_t a, uint8_t v) { mem[a] = v; }};
  const auto put = [&mem](uint32_t at, uint8_t archive, uint16_t entry) {
    const std::vector<uint8_t> row = fr::RowBytes(archive, entry);
    for (size_t i = 0; i < row.size(); ++i) mem[at + uint32_t(i)] = row[i];
  };
  const auto is = [](const std::optional<FileLoc>& l, const char* archive, uint32_t entry) {
    return l && std::string(l->archive) == archive && l->entry == entry;
  };
  constexpr uint32_t kT = 0x40002000;
  // kSafeFile's retail row holds its real place, so a FileLocation that read RowAddress's answer past the tables would
  // report avt.afs 38: every "no place" below excludes that.
  put(fr::kRetailTable + 4 * fr::kSafeFile, 0, 38);
  put(fr::kRetailTable + 4 * 269, 3, 65);
  CHECK(fr::Installed().count == 0);                                    // precondition: none installed
  CHECK(is(FileLocation(g, fr::kSafeFile), "avt.afs", 38));            // precondition: the safe row reads as a place
  // None installed: 1640 and up have no row (TestFileEdges checks file 1640 the same way, with Second{}).
  CHECK(!FileLocation(g, 1640));
  CHECK(!FileLocation(g, fr::kNoFile));
  // A table of two rows: file 1640 = row 0 (archive 3 entry 80), 1641 = row 1.
  put(kT, 3, 80);
  put(kT + 4, 4, 81);
  fr::Install(fr::Second{kT, 2});
  CHECK(is(FileLocation(g, 1640), "chrone.afs", 80));
  CHECK(is(FileLocation(g, 1641), "chrtwo.afs", 81));  // excludes reading row 0 for every file
  CHECK(!FileLocation(g, 1642));                        // past its rows: no place, not the safe row's avt.afs 38
  CHECK(!FileLocation(g, fr::kNoFile));
  // A number from our own code is not masked (ruling C21): 65536 + 1641 is no file, though row 1 is set.
  CHECK(!FileLocation(g, 65536 + 1641));
  CHECK(!FileLocation(g, 65536 + 269));
  // Retail rows still read retail with a table installed.
  CHECK(is(FileLocation(g, 269), "chrone.afs", 65));
  CHECK(is(FileLocation(g, fr::kSafeFile), "avt.afs", 38));
  // A second-table row in an archive FileLocation does not name: no place, as for a retail row.
  put(kT + 4, 7, 81);
  CHECK(!FileLocation(g, 1641));
  // Back to none: 1640 has no place again, though row 0 is still in memory.
  fr::Install(fr::Second{});
  CHECK(!FileLocation(g, 1640));
}

static void ExpectCheck(const Suit& s, const std::string& want) {
  FakeGuest g;
  const std::string why = CheckSuit(g.guest, s);
  const bool ok = want.empty() ? why.empty() : why.find(want) != std::string::npos;
  if (!ok) std::printf("  %s: want '%s', got '%s'\n", s.design.c_str(), want.c_str(), why.c_str());
  CHECK(ok);
}

// As ExpectCheck, but the whole reason is compared (ExpectCheck and ExpectCheckOn look for a part of it).
static void ExpectCheckExactOn(const FakeGuest& g, const Suit& s, const std::string& want) {
  const std::string why = CheckSuit(g.guest, s);
  if (why != want) std::printf("  %s: want exactly '%s', got '%s'\n", s.design.c_str(), want.c_str(), why.c_str());
  CHECK(why == want);
}

static void TestCheckSuit() {
  ExpectCheck(MakeSuit(5, 7, 269, 270, 509, 510, "ka7"), "");
  ExpectCheck(MakeSuit(13, -1, 275, 276, 543, 544, "ay"), "");
  ExpectCheck(MakeSuit(0, -1, 211, 212, kNoPart, kNoPart, "ti"), "");
  ExpectCheck(MakeSuit(10, 2, 321, 322, 569, 570, "kk2"), "");  // Kokoro m2: part already set
  ExpectCheck(MakeSuit(10, 2, 321, 322, 545, 546, "kk2b"), "already has head part 569/570");
  ExpectCheck(MakeSuit(5, 7, 271, 272, 509, 510, "kaw"), "holds files 269/270");
  ExpectCheck(MakeSuit(5, 40, 269, 270, 509, 510, "ka40"), "does not exist (she has 31)");
  ExpectCheck(MakeSuit(5, 7, 269, 270, kNoPart, kNoPart, "kanp"), "a head part is needed");
  ExpectCheck(MakeSuit(0, -1, 211, 212, 509, 510, "tip"), "she has no head part");
  ExpectCheck(MakeSuit(5, 7, 269, 270, 509, 510, "kabig", 0xA00001), "over her budget");
  ExpectCheck(MakeSuit(22, -1, 211, 212, kNoPart, kNoPart, "c22"), "no costume list");
  ExpectCheck(MakeSuit(5, -1, 23, 24, 509, 510, "mot"), "not character archive files");
}

static void TestApplyKasumi() {
  FakeGuest g;
  const uint32_t old_records = g.Be32(kModelTable + 8 * 5 + 4);
  const uint32_t old_list = g.Be32(kListTable + 4 * 5);
  std::vector<uint8_t> list_before;
  for (uint32_t i = 0; i < 28; ++i) list_before.push_back(g.Get(old_list + i));
  const std::vector<Suit> suits = {
      MakeSuit(5, 7, 269, 270, 509, 510, "vks_ch_d"), MakeSuit(5, 8, 271, 272, 509, 510, "vks_cs_a"),
      MakeSuit(5, 9, 273, 274, 509, 510, "vks_on_o"), MakeSuit(5, -1, 349, 350, 509, 510, "vks_hn_i")};
  const ApplyResult r = Apply(g.guest, g.alloc, suits);
  CHECK(r.errors.empty());
  CHECK(r.applied.size() == 4);
  // R253: a suit, in her own record or an appended one, takes no list entry: no `before`
  CHECK(r.applied.size() == 4 && r.applied[0].before == -1 && r.applied[3].before == -1);
  const uint32_t records = g.Be32(kModelTable + 8 * 5 + 4);
  CHECK(records != old_records && records >= 0x40000000);  // moved to a heap copy
  bool copied = true;
  for (uint32_t i = 0; i < 8 * 31; ++i) {
    if (i >= 56 && i < 80 && (i % 8) >= 4) continue;  // m7..m9 parts are filled below
    copied = copied && g.Get(records + i) == g.Get(old_records + i);
  }
  CHECK(copied);
  CHECK(g.Be16(records + 8 * 31) == 349 && g.Be16(records + 8 * 31 + 2) == 350);
  CHECK(g.Be16(records + 8 * 31 + 4) == 509 && g.Be16(records + 8 * 31 + 6) == 510);
  for (uint32_t m : {7u, 8u, 9u}) {
    CHECK(g.Be16(records + 8 * m + 4) == 509 && g.Be16(records + 8 * m + 6) == 510);
    CHECK(g.Be16(old_records + 8 * m + 4) == 0xFFFF);  // the image's block is left alone
  }
  CHECK(g.Get(kMaxTable + 5) == 11);
  CHECK(g.Get(kLenTable + 5) == 32);
  const uint32_t list = g.Be32(kListTable + 4 * 5);
  bool list_kept = true;
  for (uint32_t i = 0; i < 28; ++i) list_kept = list_kept && g.Get(list + i) == list_before[i];
  CHECK(list_kept);
  CHECK(g.Get(list + 28) == 7 && g.Get(list + 29) == 8 && g.Get(list + 30) == 9 &&
        g.Get(list + 31) == 31);
  const uint32_t var = g.Be32(kVarTable + 4 * 5);
  CHECK(g.Get(var + 7) == 1 && g.Get(var + 10) == 1);
  CHECK(GameLookup(g, 5, 7, 0) == 7);
  CHECK(GameLookup(g, 5, 10, 0) == 31);
  CHECK(GameLookup(g, 5, 10, 3) == 31);  // the variant clamps to the costume's only one
  bool padded = true;
  for (uint32_t i = 11; i < 256; ++i) padded = padded && g.written.count(var + i) && g.Get(var + i) == 0;
  for (uint32_t i = 32; i < 256; ++i) padded = padded && g.written.count(list + i) && g.Get(list + i) == 0;
  CHECK(padded);  // costume numbers past max read written zeros inside the block (Task 1 limit 3)
  CHECK(GameLookup(g, 5, 200, 0) == g.Get(list + 31));  // past max: the last listed model (31)
  CHECK(GameLookup(g, 5, 200, 0) == 31);
  CHECK(r.applied.size() == 4 && r.applied[3].costume == 10 && r.applied[3].model == 31 &&
        r.applied[3].label == "vks_hn_i c0");
  CHECK(r.guard.records[5] == 32);
  CHECK(g.Be32(kModelTable + 8 * 23 + 4) == old_records);  // charId 23 shares the old block
}

static void TestApplyAyane() {
  FakeGuest g;
  const ApplyResult r = Apply(g.guest, g.alloc, {MakeSuit(13, -1, 275, 276, 543, 544, "vay_cs_b")});
  CHECK(r.errors.empty() && r.applied.size() == 1);
  CHECK(r.applied.size() == 1 && r.applied[0].model == 6 && r.applied[0].costume == 6);
  CHECK(GameLookup(g, 13, 6, 0) == 6);
  const uint32_t records = g.Be32(kModelTable + 8 * 13 + 4);
  CHECK(g.Be16(records + 48) == 275 && g.Be16(records + 52) == 543);
  CHECK(g.Get(kMaxTable + 13) == 7 && g.Get(kLenTable + 13) == 7);
}

static void TestAllOrNothing() {
  FakeGuest g;
  g.fail_alloc_at = 1;  // Kasumi's second block (list) fails
  const std::vector<Suit> suits = {MakeSuit(5, -1, 349, 350, 509, 510, "vks_hn_i"),
                                   MakeSuit(13, -1, 275, 276, 543, 544, "vay_cs_b")};
  const ApplyResult r = Apply(g.guest, g.alloc, suits);
  CHECK(r.errors.size() == 1 && r.errors[0].find("no guest memory") != std::string::npos);
  bool kasumi_untouched = true;
  for (uint32_t a : {kMaxTable + 5, kLenTable + 5}) kasumi_untouched = kasumi_untouched && !g.written.count(a);
  for (uint32_t i = 0; i < 4; ++i) {
    kasumi_untouched = kasumi_untouched && !g.written.count(kListTable + 20 + i) &&
                       !g.written.count(kVarTable + 20 + i) &&
                       !g.written.count(kModelTable + 8 * 5 + 4 + i);
  }
  CHECK(kasumi_untouched);
  CHECK(r.applied.size() == 1 && r.applied[0].character == 13);  // Ayane still applied
}

// Task 1 limit 2, raised to 255 by the costume library's Task 9: at most 255 costumes per character. Apply has three limits
// (list length <= 255, max <= kMaxCostumesLimit, records <= 255) and one refusal text for them, so the input lets ONLY the
// costume maximum fire: Hitomi's tables poked to two costumes over one list entry (a costume with no variant, as the image's
// charIds 22 and 23 have: max 2, len 1), and suits on her own model 0 (no record appended). n suits: max 2 + n, len 1 + n,
// records unchanged. n = 253: max 255, len 254 (accepted, the maximum reached exactly); n = 254: max 256 refused, while
// len 255 and the records would still fit.
static void PokeTables(FakeGuest& g, uint32_t c, const std::vector<uint8_t>& var, const std::vector<uint8_t>& list);
static void TestMaxLimit() {
  const auto poked = [](FakeGuest& g) { PokeTables(g, 21, {1, 0}, {0}); };
  std::vector<Suit> suits;
  for (int j = 0; j < 254; ++j) {
    suits.push_back(MakeSuit(21, 0, 345, 346, 559, 560, ("vht_" + std::to_string(j)).c_str()));
  }
  FakeGuest g;
  poked(g);
  CHECK(g.Get(kMaxTable + 21) == 2 && g.Get(kLenTable + 21) == 1);  // precondition: her list is shorter than her maximum
  const ApplyResult r = Apply(g.guest, g.alloc, suits);  // 2 + 254 = 256: the last suit is past the limit
  CHECK(r.applied.size() == 253 && r.errors.size() == 1 && r.errors[0].find("at most 255") != std::string::npos);
  CHECK(r.refused.size() == 1 && r.refused.count("vht_253 c0") == 1);  // the last one, by name
  CHECK(g.Get(kMaxTable + 21) == 255 && g.Get(kLenTable + 21) == 254);  // NOT left at 2, NOT wrapped to 0
  suits.pop_back();  // 2 + 253 = 255: allowed
  FakeGuest g2;
  poked(g2);
  const ApplyResult r2 = Apply(g2.guest, g2.alloc, suits);
  CHECK(r2.applied.size() == 253 && r2.refused.empty());
  CHECK(g2.Get(kMaxTable + 21) == 255);
}

// ---- The Extras boxes and the suits on the same tables (v1.0.9's doa4_tweaks, applied first) ----

static bool AnyAddress(uint32_t, uint32_t, bool) { return true; }

// Every box on, through the real patcher, as SetUpExtras does before SetUpSuits.
static void AllBoxesOn(FakeGuest& g, doa4::tweaks::TweakPatcher& patcher) {
  namespace tw = doa4::tweaks;
  patcher.CaptureOriginals(g.guest, g.alloc);
  for (size_t i = 0; i < tw::AllTweaks().size(); ++i) {
    CHECK(patcher.Apply(g.guest, i, true, AnyAddress).empty());
    CHECK(patcher.IsOn(g.guest, i));
  }
}

// Kokoro's and Kasumi's suits as the import names them (the manifest of the 34-suit import the author converted, not in this repository).
static std::vector<Suit> KokoroSuits() {
  return {MakeSuit(10, 2, 321, 322, 569, 570, "vco_cs_i"), MakeSuit(10, -1, 319, 320, 569, 570, "vco_sk_c"),
          MakeSuit(10, 9, 335, 336, 569, 570, "vhe_on_c"), MakeSuit(10, 13, 343, 344, 569, 570, "vco_ch_f")};
}
static std::vector<Suit> KasumiSuits() {
  return {MakeSuit(5, 7, 269, 270, 509, 510, "vks_ch_d"), MakeSuit(5, 8, 271, 272, 509, 510, "vks_cs_a"),
          MakeSuit(5, -1, 273, 274, 509, 510, "vks_on_o"), MakeSuit(5, -1, 349, 350, 509, 510, "vks_hn_i")};
}

static uint32_t AppliedCount(const ApplyResult& r, uint32_t character) {
  uint32_t n = 0;
  for (const Applied& a : r.applied) n += a.character == character ? 1u : 0u;
  return n;
}

static void TweaksThenSuitsStayWithinLimit() {
  namespace tw = doa4::tweaks;
  // The brief's Kokoro and Kasumi: only Kokoro has a box (Kasumi's tables are the "no box" half of the fixture).
  {
    FakeGuest g;
    tw::TweakPatcher patcher;
    AllBoxesOn(g, patcher);
    const uint32_t tweak_list = g.Be32(kListTable + 4 * 10);
    CHECK(g.Get(kMaxTable + 10) == 9 && g.Get(kLenTable + 10) == 9);  // precondition: 7 of hers + the 2 kimonos
    CHECK(tweak_list >= 0x40000000);                                   // precondition: the box moved her list
    std::vector<Suit> suits = KokoroSuits();
    for (const Suit& s : KasumiSuits()) suits.push_back(s);
    for (const Suit& s : suits) {
      const std::string why = CheckSuit(g.guest, s);
      if (!why.empty()) std::printf("  %s: %s\n", s.design.c_str(), why.c_str());
      CHECK(why.empty());  // precondition: the fixture's suits are valid on the boxed tables
    }
    const ApplyResult r = Apply(g.guest, g.alloc, suits);
    CHECK(r.errors.empty());
    CHECK(r.applied.size() == 8);
    CHECK(g.Get(kMaxTable + 10) == 13 && g.Get(kLenTable + 10) == 13);  // the tweaks' 9 plus 4, NOT 7 + 4 = 11
    CHECK(g.Get(kMaxTable + 5) == 11 && g.Get(kLenTable + 5) == 32);    // her own 7 (28 list entries) plus 4
    static const int vanilla[7] = {0, 4, 6, 5, 7, 10, 11};
    for (uint32_t i = 0; i < 7; ++i) CHECK(GameLookup(g, 10, i, 0) == uint32_t(vanilla[i]));
    // The kimonos keep their costume numbers; an Apply that read the image's table would put the first suit at #7.
    CHECK(GameLookup(g, 10, 7, 0) == 8);
    CHECK(GameLookup(g, 10, 8, 0) == 3);
    CHECK(GameLookup(g, 10, 9, 0) == 2);    // own:2
    CHECK(GameLookup(g, 10, 10, 0) == 20);  // appended after her 20 records
    CHECK(GameLookup(g, 10, 11, 0) == 9);   // own:9
    CHECK(GameLookup(g, 10, 12, 0) == 13);  // own:13
    // Each suit's place in the list is past the tweaks' (own: models can be numerically below the kimonos' 8 and 3).
    for (const Applied& a : r.applied) {
      if (a.character == 10) CHECK(a.costume >= 9 && a.costume <= 12);
      if (a.character == 5) CHECK(a.costume >= 7 && a.costume <= 10);
    }
    CHECK(GameLookup(g, 5, 9, 0) == 31 && GameLookup(g, 5, 10, 0) == 32);
    // The other two boxes are untouched by suits on other girls.
    CHECK(GameLookup(g, 7, 5, 0) == 3);   // Helena's opera dress
    CHECK(GameLookup(g, 20, 4, 0) == 5);  // Christie's cutscene costume
  }
  // The limit at 255 (Task 9). Kokoro's list length equals her maximum, so for her the RECORD limit is the one a row can fire
  // alone: her 20 records + vco_sk_c + k appended extras <= 255 gives k <= 234, while her costumes are 9 (box on) + 4 + k.
  // Exactly at it: k = 234 makes 255 records and 247 costumes, nothing refused. One past it: k = 235 would make record 256
  // (model 255 means "none") while max and len 248 still fit, so only the record limit fires.
  std::vector<Suit> many = KokoroSuits();
  for (int j = 0; j < 235; ++j) {
    many.push_back(MakeSuit(10, -1, uint16_t(211 + j), uint16_t(212 + j), 569, 570, ("extra" + std::to_string(j + 1)).c_str()));
  }
  {
    FakeGuest g;
    tw::TweakPatcher patcher;
    AllBoxesOn(g, patcher);
    std::vector<Suit> fits(many.begin(), many.end() - 1);
    CHECK(20 + 1 + (fits.size() - 4) == 255 && 9 + fits.size() == 247);  // precondition: exactly at the record limit
    const ApplyResult r = Apply(g.guest, g.alloc, fits);
    CHECK(r.errors.empty() && AppliedCount(r, 10) == 238);
    CHECK(g.Get(kMaxTable + 10) == 247 && g.Get(kLenTable + 10) == 247 && r.guard.records[10] == 255);
  }
  // One past it. The last extra is refused by name, her first 247 stand, and another girl is not affected.
  {
    FakeGuest g;
    tw::TweakPatcher patcher;
    AllBoxesOn(g, patcher);
    std::vector<Suit> suits = many;
    CHECK(20 + 1 + (suits.size() - 4) == 256 && 9 + suits.size() == 248);  // precondition: past the record limit by one only
    for (const Suit& s : KasumiSuits()) suits.push_back(s);
    const ApplyResult r = Apply(g.guest, g.alloc, suits);
    CHECK(AppliedCount(r, 10) == 238);
    CHECK(AppliedCount(r, 5) == 4);
    CHECK(r.errors.size() == 1);
    const std::string error = r.errors.empty() ? std::string() : r.errors[0];
    CHECK(error.find("extra235 c0") != std::string::npos);  // the suit, by the label the import's list shows
    CHECK(error.find("at most 255") != std::string::npos);  // and why
    CHECK(error.find("extra234") == std::string::npos);     // only that one
    CHECK(g.Get(kMaxTable + 10) == 247 && g.Get(kLenTable + 10) == 247);  // NOT 248, NOT left at the tweaks' 9
    static const int first17[17] = {0, 4, 6, 5, 7, 10, 11, 8, 3, 2, 20, 9, 13, 21, 22, 23, 24};
    for (uint32_t i = 0; i < 17; ++i) CHECK(GameLookup(g, 10, i, 0) == uint32_t(first17[i]));
    CHECK(GameLookup(g, 10, 246, 0) == 254);  // extra234 = model 254, her last
    const uint32_t list = g.Be32(kListTable + 4 * 10), var = g.Be32(kVarTable + 4 * 10);
    CHECK(g.Get(var + 246) == 1 && g.Get(var + 247) == 0);  // no 248th costume
    CHECK(g.Get(list + 247) == 0);
    CHECK(r.guard.records[10] == 255);  // 20 + vco_sk_c + extra1..234: the refused append made no record
    CHECK(g.Get(kMaxTable + 5) == 11);
  }
}

// What SetUpSuits does after Apply so a box toggled later keeps her suits.
static void CarrySuits(FakeGuest& g, doa4::tweaks::TweakPatcher& patcher, const ApplyResult& r, std::string* error = nullptr) {
  std::map<uint32_t, std::vector<uint8_t>> models;
  for (const Applied& a : r.applied) models[a.character].push_back(uint8_t(a.model));
  for (const auto& [character, list] : models) {
    const std::string why = patcher.CarrySuits(g.guest, g.alloc, character, list);
    if (error) {
      *error += why;
    } else {
      CHECK(why.empty());
    }
  }
}

static void ExpectKokoro(const FakeGuest& g, const std::vector<int>& models) {
  const uint32_t n = uint32_t(models.size());
  CHECK(g.Get(kMaxTable + 10) == n && g.Get(kLenTable + 10) == n);
  for (uint32_t i = 0; i < n; ++i) {
    const uint32_t got = GameLookup(g, 10, i, 0);
    if (got != uint32_t(models[i])) std::printf("  costume #%u: model %u, want %d\n", i, got, models[i]);
    CHECK(got == uint32_t(models[i]));
  }
  // Written zeros after her last costume, so a stale costume number reads nothing (Task 1 limit 3).
  const uint32_t var = g.Be32(kVarTable + 4 * 10);
  bool padded = true;
  for (uint32_t i = n; i < 256; ++i) padded = padded && g.Get(var + i) == 0;
  CHECK(padded);
}

// The boxes are live ("Re-enter character select to see the change"): a box toggled after the suits went in must keep them.
static void TestBoxToggledAfterSuits() {
  namespace tw = doa4::tweaks;
  const size_t box = tw::kKokoroKimonos;
  const std::vector<int> off = {0, 4, 6, 5, 7, 10, 11, 2, 20, 9, 13};
  const std::vector<int> on = {0, 4, 6, 5, 7, 10, 11, 8, 3, 2, 20, 9, 13};
  {  // On at start, then off, then on again.
    FakeGuest g;
    tw::TweakPatcher patcher;
    AllBoxesOn(g, patcher);
    const ApplyResult r = Apply(g.guest, g.alloc, KokoroSuits());
    CarrySuits(g, patcher, r);
    ExpectKokoro(g, on);
    CHECK(patcher.IsOn(g.guest, box));
    CHECK(patcher.Apply(g.guest, box, false, AnyAddress).empty());
    ExpectKokoro(g, off);  // NOT the image's 7: her suits stay
    CHECK(!patcher.IsOn(g.guest, box));
    CHECK(patcher.Apply(g.guest, box, true, AnyAddress).empty());
    ExpectKokoro(g, on);
    CHECK(patcher.IsOn(g.guest, box));
    CHECK(g.Get(kMaxTable + 5) == 7);  // nobody else moved
  }
  {  // Off at start, then on, then off again.
    FakeGuest g;
    tw::TweakPatcher patcher;
    patcher.CaptureOriginals(g.guest, g.alloc);
    const ApplyResult r = Apply(g.guest, g.alloc, KokoroSuits());
    CarrySuits(g, patcher, r);
    ExpectKokoro(g, off);
    CHECK(!patcher.IsOn(g.guest, box));
    CHECK(patcher.Apply(g.guest, box, true, AnyAddress).empty());
    ExpectKokoro(g, on);  // NOT the box's own 9
    CHECK(patcher.IsOn(g.guest, box));
    CHECK(patcher.Apply(g.guest, box, false, AnyAddress).empty());
    ExpectKokoro(g, off);
    CHECK(!patcher.IsOn(g.guest, box));
  }
  {  // Off at start, suits up to 254: the box would make 256, so it is refused by name and nothing moves; 253 + 2 fits.
     // The suits past KokoroSuits sit on her own models (no record appended), so Apply's record limit (20 + 1 <= 255) and its
     // other two (7 + 247 = 254 <= 255) cannot refuse any of them: only CarrySuits' "at most 255" for the box's on state can.
    std::vector<Suit> suits = KokoroSuits();
    for (int j = 0; j < 243; ++j) {
      suits.push_back(MakeSuit(10, 1 + j % 19, 321, 322, 569, 570, ("extra" + std::to_string(j + 1)).c_str()));
    }
    FakeGuest g;
    tw::TweakPatcher patcher;
    patcher.CaptureOriginals(g.guest, g.alloc);
    CHECK(7 + suits.size() == 254);  // precondition
    const ApplyResult applied = Apply(g.guest, g.alloc, suits);
    CHECK(applied.refused.empty() && applied.guard.records[10] == 21);  // precondition: Apply took all 247
    CarrySuits(g, patcher, applied);
    const uint32_t list = g.Be32(kListTable + 4 * 10);
    const std::string refused = patcher.Apply(g.guest, box, true, AnyAddress);
    CHECK(refused.find("at most 255") != std::string::npos);
    CHECK(g.Get(kMaxTable + 10) == 254 && g.Get(kLenTable + 10) == 254);
    CHECK(g.Be32(kListTable + 4 * 10) == list);
    CHECK(patcher.Apply(g.guest, box, false, AnyAddress).empty());  // off is always there
    CHECK(g.Get(kMaxTable + 10) == 254);
    suits.pop_back();  // 253 + 2 = 255: allowed
    FakeGuest h;
    tw::TweakPatcher fits;
    fits.CaptureOriginals(h.guest, h.alloc);
    CarrySuits(h, fits, Apply(h.guest, h.alloc, suits));
    CHECK(fits.Apply(h.guest, box, true, AnyAddress).empty());
    CHECK(h.Get(kMaxTable + 10) == 255 && h.Get(kLenTable + 10) == 255);
    // m20 vco_sk_c at #10 (after the kimonos), then extra1..242 on models 1 + j % 19: extra242 (j = 241) = model 14, at #254.
    CHECK(GameLookup(h, 10, 7, 0) == 8 && GameLookup(h, 10, 10, 0) == 20 && GameLookup(h, 10, 254, 0) == 14);
  }
  {  // A girl with no box: nothing to carry, no memory taken. A box with no suits on its girl: as it was.
    FakeGuest g;
    tw::TweakPatcher patcher;
    patcher.CaptureOriginals(g.guest, g.alloc);
    const ApplyResult r = Apply(g.guest, g.alloc, KasumiSuits());
    const int allocs = g.allocs;
    CarrySuits(g, patcher, r);
    CHECK(g.allocs == allocs);
    CHECK(patcher.Apply(g.guest, tw::kHelenaOpera, true, AnyAddress).empty());
    CHECK(g.Get(kMaxTable + 7) == 6 && GameLookup(g, 7, 5, 0) == 3);
    CHECK(patcher.Apply(g.guest, tw::kHelenaOpera, false, AnyAddress).empty());
    CHECK(g.Get(kMaxTable + 7) == 5);
    CHECK(g.Be32(kListTable + 4 * 7) == 0x82C34758);  // back on the image's own list
    CHECK(g.Get(kMaxTable + 5) == 11 && g.Get(kLenTable + 5) == 32);  // Kasumi's suits, untouched by Helena's box
  }
  // The same two blocks whichever state the box is in: the heap of two players with suits differs only by their imports.
  int allocs_on = 0, allocs_off = 0;
  {
    FakeGuest g;
    tw::TweakPatcher patcher;
    AllBoxesOn(g, patcher);
    const ApplyResult r = Apply(g.guest, g.alloc, KokoroSuits());
    const int before = g.allocs;
    CarrySuits(g, patcher, r);
    allocs_on = g.allocs - before;
  }
  {
    FakeGuest g;
    tw::TweakPatcher patcher;
    patcher.CaptureOriginals(g.guest, g.alloc);
    const ApplyResult r = Apply(g.guest, g.alloc, KokoroSuits());
    const int before = g.allocs;
    CarrySuits(g, patcher, r);
    allocs_off = g.allocs - before;
  }
  CHECK(allocs_on == 2 && allocs_off == 2);
  {  // No memory for the other state: the box stays as it is with its reason, and her suits stay in the tables.
    FakeGuest g;
    tw::TweakPatcher patcher;
    AllBoxesOn(g, patcher);
    const ApplyResult r = Apply(g.guest, g.alloc, KokoroSuits());
    g.fail_alloc_at = g.allocs;
    std::string error;
    CarrySuits(g, patcher, r, &error);
    CHECK(error.find("no guest memory") != std::string::npos);
    const std::string refused = patcher.Apply(g.guest, box, false, AnyAddress);
    CHECK(refused.find("no guest memory") != std::string::npos);
    ExpectKokoro(g, on);
  }
  // With no suits the boxes take what they took in v1.0.9: two 32-byte blocks per addition, three additions, so a session
  // with no suits has the same heap and the same frame-0 tables.
  {
    FakeGuest g;
    tw::TweakPatcher patcher;
    patcher.CaptureOriginals(g.guest, g.alloc);
    CHECK(g.allocs == 6);
    CHECK(g.next_block == 0x40000000 + 6 * 32);
  }
  // Each box names its own girl: two boxes on one girl would need four states, not two (TweakPatcher::CarrySuits).
  {
    std::set<uint32_t> seen;
    size_t additions = 0;
    for (const tw::Tweak& t : tw::AllTweaks()) {
      for (const tw::CostumeAddition& a : t.additions) {
        seen.insert(a.character);
        ++additions;
      }
    }
    CHECK(additions == 3 && seen.size() == additions);
  }
}

// Task 5: a session's tables come from the picks, so two PCs build the same bytes whatever each holds. With every box on, the host's
// settings apply first on both PCs and then the picks (SetUpExtras, then SetUpSuits). Both guests go through the whole sequence;
// the comparison is over every byte of each, and the fixture's preconditions show something was written.
static std::map<uint32_t, uint8_t> SessionTables(bool boxes, ApplyResult* out) {
  namespace tw = doa4::tweaks;
  FakeGuest g;
  tw::TweakPatcher patcher;
  if (boxes) {
    AllBoxesOn(g, patcher);
  } else {
    patcher.CaptureOriginals(g.guest, g.alloc);
  }
  std::vector<std::string> refused;
  const std::vector<Suit> fit = doa4::costumes::Fitting(g.guest, doa4::suits::PickSuits(), &refused);
  CHECK(refused.empty());  // all 367 pass CheckSuit on the image's real tables, boxes or not
  CHECK(fit.size() == 367);
  *out = Apply(g.guest, g.alloc, fit);
  CarrySuits(g, patcher, *out);
  return g.bytes;
}

static constexpr uint32_t g_table_bytes_list_at = 30;  // inside Kasumi's list of 28 + 7 models

// Ruling C60 (Task 9): the limit is shared by Apply and TweakPatcher::CarrySuits in a match process too, so raising it must
// change nothing for 0.3.8's largest match input: every Extras box on (as SetUpExtras), every pick (the 58 PickSuits through
// Fitting, as SetUpSuits in a session) and every colour slot (the 7 rows of src/doa4_colour_costumes.cpp:21-27, as
// TableExtras builds them: character, tpr_file, cat_file, replaces, "colour <name>"), then CarrySuits with AppendedModels.
static Extra MakeExtra(uint8_t c, uint16_t tpr, uint16_t cat, int replaces, const char* label);
static std::vector<Extra> ColourSlotExtras() {
  return {MakeExtra(16, 1287, 428, 1, "colour alpha_red"),         MakeExtra(16, 1288, 428, -1, "colour alpha_blue"),
          MakeExtra(16, 1289, 428, -1, "colour alpha_lilac"),      MakeExtra(18, 1290, 440, -1, "colour spartan_h3_pink"),
          MakeExtra(18, 1291, 446, -1, "colour spartan_h3_orchid"), MakeExtra(18, 1292, 438, -1, "colour spartan_h2_orange"),
          MakeExtra(18, 1293, 448, -1, "colour spartan_h2_cyan")};
}

struct MatchRun {
  ApplyResult result;
  std::vector<uint8_t> tables;           // TableBytes after Apply
  std::map<uint32_t, uint8_t> bytes;     // every guest byte at the end
  std::string carried;                   // CarrySuits' errors, concatenated
  std::vector<std::string> box_on;       // each costume box switched on again afterwards: its refusal, or empty
};

// `second_table` (X040 Task 10d): the match process with the extra block on, which installs the second file table (files
// 1640-1687 = chrone.afs entries 73-120, suits::extra::SecondTable) after the Extras boxes and before Fitting and Apply, its
// rows in a block from the same allocator. The run uninstalls it before returning; `table_took` says FileLocation read file
// 1640 through it while it was installed (the install's positive control).
static MatchRun RunMatchInput(uint32_t costume_limit, bool second_table = false, bool* table_took = nullptr) {
  namespace tw = doa4::tweaks;
  namespace fr = doa4::file_rows;
  FakeGuest g;
  tw::TweakPatcher patcher;
  AllBoxesOn(g, patcher);
  CHECK(fr::Installed().count == 0);  // precondition: no table left over from another test
  if (second_table) {
    const std::vector<uint8_t> rows = doa4::suits::extra::SecondTable();
    const uint32_t at = g.alloc(uint32_t(rows.size()));
    for (size_t i = 0; i < rows.size(); ++i) g.bytes[at + uint32_t(i)] = rows[i];
    fr::Install(fr::Second{at, doa4::suits::extra::kFiles});
    const std::optional<FileLoc> loc = FileLocation(g.guest, 1640);
    const std::optional<FileLoc> last = FileLocation(g.guest, 2319);
    const bool took = at != 0 && loc && std::string(loc->archive) == "chrone.afs" && loc->entry == 73 && last &&
                      std::string(last->archive) == "chrone.afs" && last->entry == 752;
    CHECK(took);
    if (table_took) *table_took = took;
  }
  std::vector<std::string> refused;
  const std::vector<Suit> fit = doa4::costumes::Fitting(g.guest, doa4::suits::PickSuits(), &refused);
  CHECK(refused.empty() && fit.size() == 367);  // precondition: every pick goes to Apply
  MatchRun m;
  m.result = Apply(g.guest, g.alloc, ColourSlotExtras(), fit, costume_limit);
  m.tables = TableBytes(g.guest, m.result.guard);
  for (const auto& [character, list] : AppendedModels(m.result.applied)) {
    m.carried += patcher.CarrySuits(g.guest, g.alloc, character, list);
  }
  for (const size_t box : {tw::kHelenaOpera, tw::kKokoroKimonos, tw::kChristieCostume}) {
    m.box_on.push_back(patcher.Apply(g.guest, box, true, AnyAddress));
  }
  m.bytes = g.bytes;
  fr::Install(fr::Second{});  // uninstalled after, on the one return
  return m;
}

static bool SameApplied(const std::vector<Applied>& a, const std::vector<Applied>& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (a[i].character != b[i].character || a[i].model != b[i].model || a[i].costume != b[i].costume ||
        a[i].label != b[i].label || a[i].replaced != b[i].replaced) {
      return false;
    }
  }
  return true;
}

static uint64_t Fnv1a(const std::vector<uint8_t>& bytes) {
  uint64_t h = 1469598103934665603ull;
  for (uint8_t b : bytes) h = (h ^ b) * 1099511628211ull;
  return h;
}

static void TestMatchInputSameAt17And255() {
  CHECK(kMaxCostumesLimit == 255);
  // The 367 suits: both runs as the match process with the extra block on (the second table installed, uninstalled
  // after). Kokoro reaches 60 ungrouped costumes (7 own + 2 kimonos + 51 suits), so comparing at 60 vs 255 checks that
  // raising the limit past the highest character count changes nothing.
  bool took60 = false, took255 = false;
  const MatchRun at60 = RunMatchInput(60, true, &took60);
  const MatchRun at255 = RunMatchInput(kMaxCostumesLimit, true, &took255);
  CHECK(took60 && took255);
  CHECK(doa4::file_rows::Installed().count == 0);  // uninstalled after
  // Up to 60 nothing is refused: no refusal, no box refused, every character's maximum at most 60 (Kokoro's exactly 60:
  // 7 of her own, 2 kimonos, 51 suits).
  CHECK((at255.bytes.count(kMaxTable + 10) ? at255.bytes.at(kMaxTable + 10) : 0) == 60);
  CHECK(at60.result.refused.empty() && at60.result.errors.empty() && at60.carried.empty());
  for (const std::string& why : at60.box_on) CHECK(why.empty());
  for (const std::string& why : at255.box_on) CHECK(why.empty());
  uint32_t top = 0, top_char = 0;
  std::string maxima;
  for (uint32_t c = 0; c < kCharCount; ++c) {
    const uint32_t max = at255.bytes.count(kMaxTable + c) ? at255.bytes.at(kMaxTable + c) : 0;
    maxima += (c ? " " : "") + std::to_string(max);
    if (max > top) top = max, top_char = c;
  }
  std::printf("  C60: maxima by charId after the largest match input: %s (highest %u, charId %u)\n", maxima.c_str(), top, top_char);
  CHECK(top == 60);
  // The non-vacuity of the comparison: something went in (367 picks + 7 colour rows) and the tables moved.
  CHECK(at255.result.applied.size() == 374);
  CHECK(at255.tables.size() > 25 * 14);
  // EQUAL at 60 and at 255: Apply's result, the table bytes, and every guest byte after CarrySuits and the boxes.
  CHECK(SameApplied(at60.result.applied, at255.result.applied));
  CHECK(at60.result.refused == at255.result.refused && at60.result.errors == at255.result.errors);
  CHECK(at60.result.guard.records == at255.result.guard.records);
  CHECK(at60.tables == at255.tables);
  CHECK(at60.carried == at255.carried);
  CHECK(at60.bytes == at255.bytes);
  // The control: the call's limit reaches Apply. One below the highest maximum, that character's last costume is refused, so
  // "equal at 60 and 255" is not two calls that ignore the argument.
  const MatchRun below = RunMatchInput(top - 1);
  CHECK(!below.result.refused.empty() && !SameApplied(below.result.applied, at255.result.applied));
  // Direct-IP grouped swimsuits (Task 3 / Wave 2): GroupSuitsAsExtras(fit) + ColourSlotExtras() at kMaxCostumesLimit applies
  // cleanly with multi-colour designs folded into consecutive variants (var[c][cos] == R) and carried across box toggles.
  {
    namespace tw = doa4::tweaks;
    FakeGuest g;
    tw::TweakPatcher patcher;
    AllBoxesOn(g, patcher);
    std::vector<std::string> refused;
    const std::vector<Suit> fit = doa4::costumes::Fitting(g.guest, doa4::suits::PickSuits(), &refused);
    CHECK(refused.empty() && fit.size() == 367);
    const std::vector<Extra> colour_extras = ColourSlotExtras();
    const std::vector<Extra> suit_extras = GroupSuitsAsExtras(fit);
    CHECK(suit_extras.size() == 113);  // 367 picks collapse into 113 per-character (char, design) grouped COS slots
    // What a player scrolls through: each of the nine girls' lists ends with her animal suit, her Chinese dress and her
    // sailor uniform, in that order, whoever's name the shared files carry.
    std::map<uint8_t, std::vector<std::string>> menu;
    for (const Extra& e : suit_extras) menu[e.character].push_back(e.label + " x" + std::to_string(e.records.size()));
    const std::map<uint8_t, std::vector<std::string>> want_last = {
        {1, {"vtn_cs_e x1", "vtn_on_s x5", "vtn_sk_j x2"}},  {5, {"vks_cs_a x1", "vks_on_p x5", "vks_sk_f x2"}},
        {7, {"vhe_cs_d x1", "vhe_on_r x5", "vhe_sk_i x2"}},  {10, {"vco_cs_i x1", "vle_on_i x5", "vht_sk_k x2"}},
        {12, {"vle_cs_c x1", "vle_on_i x5", "vht_sk_k x2"}}, {13, {"vay_cs_b x1", "vks_on_p x5", "vks_sk_f x2"}},
        {15, {"vls_cs_h x1", "vhe_on_r x5", "vhe_sk_i x2"}}, {20, {"vcr_cs_g x1", "vcr_on_u x5", "vcr_sk_l x2"}},
        {21, {"vht_cs_f x1", "vle_on_i x5", "vht_sk_k x2"}}};
    CHECK(menu.size() == 9);
    for (const auto& [character, last] : want_last) {
      const std::vector<std::string>& all = menu[character];
      const bool ok = all.size() >= 12 && std::vector<std::string>(all.end() - 3, all.end()) == last;
      if (!ok) std::printf("  (menu order: charId %d ends with %s)\n", character, all.empty() ? "nothing" : all.back().c_str());
      CHECK(ok);
    }
    std::vector<Extra> all_extras = colour_extras;
    all_extras.insert(all_extras.end(), suit_extras.begin(), suit_extras.end());
    const ApplyResult r = Apply(g.guest, g.alloc, all_extras, {}, kMaxCostumesLimit);
    CHECK(r.refused.empty() && r.errors.empty() && r.applied.size() == colour_extras.size() + suit_extras.size());
    bool saw_kokoro_3 = false, saw_kasumi_3 = false;
    for (const Applied& a : r.applied) {
      if (a.character == 10 && a.label == "vco_ch_f") saw_kokoro_3 = (a.variants == 3 && a.key == "doax2_suits/c10/vco_ch_f");
      if (a.character == 5 && a.label == "vks_ch_d") saw_kasumi_3 = (a.variants == 3 && a.key == "doax2_suits/c5/vks_ch_d");
    }
    CHECK(saw_kokoro_3 && saw_kasumi_3);
    auto carried_var = AppendedVariants(r.applied);
    for (const auto& [character, list] : AppendedModels(r.applied)) {
      CHECK(patcher.CarrySuits(g.guest, g.alloc, character, list, carried_var[character]).empty());
    }
    for (const size_t box : {tw::kHelenaOpera, tw::kKokoroKimonos, tw::kChristieCostume}) {
      CHECK(patcher.Apply(g.guest, box, true, AnyAddress).empty());
    }
  }
  // The same input without the second table (a match process with the block off, as before 10d): the picks and the tables'
  // contents are the same, because an extra pair is never looked up in a file table (CheckSuit, doa4_costumes.cpp). The guest
  // bytes are not compared: the table's block moves every later allocation. A CheckSuit that looked an extra pair up would
  // refuse the 252 here (no row) while the run with the table fits them.
  const MatchRun no_table = RunMatchInput(kMaxCostumesLimit);
  CHECK(SameApplied(no_table.result.applied, at255.result.applied));
  CHECK(no_table.result.refused == at255.result.refused && no_table.result.errors == at255.result.errors);
  CHECK(no_table.result.guard.records == at255.result.guard.records);
  for (uint32_t c = 0; c < kCharCount; ++c) {
    const auto max_of = [&](const MatchRun& m) { return m.bytes.count(kMaxTable + c) ? m.bytes.at(kMaxTable + c) : 0; };
    CHECK(max_of(no_table) == max_of(at255));
  }
  std::printf("  C60: table bytes %zu, digest %016llx at 60, %016llx at 255\n", at255.tables.size(),
              static_cast<unsigned long long>(Fnv1a(at60.tables)), static_cast<unsigned long long>(Fnv1a(at255.tables)));
}

static void TestFitting() {
  FakeGuest g;
  // Ayane has a head part, so a suit that names none is refused; the next one stays, and the order holds.
  const Suit bad = MakeSuit(13, -1, 275, 276, kNoPart, kNoPart, "vay_cs_b");
  const Suit good = MakeSuit(5, 7, 269, 270, 509, 510, "vks_ch_d");
  const Suit good2 = MakeSuit(5, 8, 271, 272, 509, 510, "vks_cs_a");
  CHECK(!CheckSuit(g.guest, bad).empty() && CheckSuit(g.guest, good).empty());
  std::vector<std::string> refused;
  const std::vector<Suit> fit = doa4::costumes::Fitting(g.guest, {good, bad, good2}, &refused);
  CHECK(fit.size() == 2);
  if (fit.size() == 2) CHECK(fit[0].design == "vks_ch_d" && fit[1].design == "vks_cs_a");
  CHECK(refused.size() == 1);
  if (refused.size() == 1) CHECK(refused[0].rfind("vay_cs_b c0: ", 0) == 0);
  CHECK(doa4::costumes::Fitting(g.guest, {bad}, nullptr).empty());  // no list asked for: still refused, and no crash
}

static void TestPicksMakeTheSameTables() {
  for (const bool boxes : {false, true}) {
    ApplyResult a, b;
    const auto host = SessionTables(boxes, &a);
    const auto joiner = SessionTables(boxes, &b);
    CHECK(host == joiner);
    CHECK(a.applied.size() == b.applied.size());
    CHECK(a.errors == b.errors);
    // non-vacuous: every suit went in (no girl is over the limit with the boxes on), and the tables moved
    CHECK(a.applied.size() == 367);
    CHECK(a.errors.empty());
    FakeGuest vanilla;
    CHECK(host != vanilla.bytes);
  }
  // TableBytes: what the session's log line digests. Two peers agree; a byte in a moved block (outside .data) shows.
  {
    FakeGuest h, j;
    const std::vector<Suit> picks = doa4::suits::PickSuits();
    const ApplyResult ra = Apply(h.guest, h.alloc, doa4::costumes::Fitting(h.guest, picks, nullptr));
    const ApplyResult rb = Apply(j.guest, j.alloc, doa4::costumes::Fitting(j.guest, picks, nullptr));
    const std::vector<uint8_t> ta = doa4::costumes::TableBytes(h.guest, ra.guard);
    CHECK(ta.size() > 2000);
    CHECK(ta == doa4::costumes::TableBytes(j.guest, rb.guard));
    const uint32_t list = j.Be32(kListTable + 4 * 5), var = j.Be32(kVarTable + 4 * 5), records = j.Be32(kModelTable + 8 * 5 + 4);
    CHECK(list >= 0x40000000 && var >= 0x40000000 && records >= 0x40000000);  // Kasumi's three blocks moved
    for (const uint32_t a : {list + g_table_bytes_list_at, var + 10, records + 8 * 32 + 7}) {
      const uint8_t was = j.Get(a);
      j.bytes[a] = uint8_t(was + 1);
      CHECK(ta != doa4::costumes::TableBytes(j.guest, rb.guard));
      j.bytes[a] = was;
    }
    CHECK(ta == doa4::costumes::TableBytes(j.guest, rb.guard));
    j.bytes[kMaxTable + 5] = uint8_t(j.Get(kMaxTable + 5) + 1);  // a table in the image
    CHECK(ta != doa4::costumes::TableBytes(j.guest, rb.guard));
    FakeGuest vanilla;
    CHECK(doa4::costumes::TableBytes(vanilla.guest, ReadGuardState(vanilla.guest)) != ta);
  }
  // A control the comparison can fail on: boxes on one side only.
  ApplyResult a, b;
  const auto with = SessionTables(true, &a);
  const auto without = SessionTables(false, &b);
  CHECK(with != without);

  // Kasumi's list holds her own 7 and her 7 suits, in the picks' order, and an append is past her records; Kokoro with her box
  // on has her two kimonos first. Numbers from the manifest.
  namespace tw = doa4::tweaks;
  FakeGuest g;
  tw::TweakPatcher patcher;
  AllBoxesOn(g, patcher);
  const std::vector<Suit> fit = doa4::costumes::Fitting(g.guest, doa4::suits::PickSuits(), nullptr);
  const ApplyResult r = Apply(g.guest, g.alloc, fit);
  CHECK(g.Get(kMaxTable + 5) == 48);     // Kasumi: 7 own + 41 suits
  CHECK(GameLookup(g, 5, 7, 0) == 7);    // vks_ch_d own:7
  CHECK(GameLookup(g, 5, 8, 0) == 8);    // vks_cs_a own:8
  CHECK(GameLookup(g, 5, 9, 0) == 31);   // vks_on_o append: past her 31 records (RecordCount, pinned in TestRecordCounts)
  CHECK(GameLookup(g, 5, 10, 0) == 32);  // vks_hn_i append
  CHECK(GameLookup(g, 5, 11, 0) == 33);  // vks_sp_d append: the first extra suit, after her old ones
  CHECK(GameLookup(g, 5, 13, 0) == 35);  // her first Wave 1 suit, where Lei Fang's vle_hn_a stood until 2026-12-23
  CHECK(g.Get(kMaxTable + 10) == 60);    // Kokoro: 7 + 2 kimonos + 51 suits
  CHECK(GameLookup(g, 10, 9, 0) == 2);   // vco_cs_i own:2, after the kimonos
}

static void TestGuardModel() {
  GuardState s;
  s.records[5] = 32;
  CHECK(GuardModel(s, 5, 31, 0) == 31);
  CHECK(GuardModel(s, 5, 32, 4) == 4);
  CHECK(GuardModel(s, 5, 255, 4) == 255);   // 255 = "none" to the loader (sub_823FE870): passes through
  CHECK(GuardModel(s, 5, 254, 4) == 4);     // 254 >= 32: still guarded
  CHECK(GuardModel(s, 24, 200, 4) == 200);  // unknown count: unguarded
  CHECK(GuardModel(s, 30, 200, 4) == 200);  // not a character
}

// ---- Edge checks added after the executed mutation probe (Task 5, round 1 survivors) ----
// Each names the mutant it kills (see the commit message). Expected counts and file numbers come
// from an independent read of the image, not from the code under test. Poked bytes go straight
// into the fake's memory (not into `written`), to build the inputs the real image never holds.

static void PokeBe32(FakeGuest& g, uint32_t a, uint32_t v) {
  for (int i = 0; i < 4; ++i) g.bytes[a + uint32_t(i)] = uint8_t(v >> (24 - 8 * i));
}

static void PokeBe16(FakeGuest& g, uint32_t a, uint16_t v) {
  g.bytes[a] = uint8_t(v >> 8);
  g.bytes[a + 1] = uint8_t(v);
}

static void ExpectCheckOn(const FakeGuest& g, const Suit& s, const std::string& want) {
  const std::string why = CheckSuit(g.guest, s);
  const bool ok = want.empty() ? why.empty() : why.find(want) != std::string::npos;
  if (!ok) std::printf("  %s: want '%s', got '%s'\n", s.design.c_str(), want.c_str(), why.c_str());
  CHECK(ok);
}

static Suit WithSizes(Suit s, uint64_t tpr, uint64_t cat) {
  s.tpr.size = tpr;
  s.cat.size = cat;
  return s;
}

static void TestRecordCountsAll() {
  FakeGuest g;
  static const uint32_t want[25] = {5, 6, 5, 5, 4, 31, 5, 7, 4, 4, 20, 5, 48, 6, 5, 10, 2, 3, 8, 4, 7, 10, 5, 31, 0};
  const GuardState s = ReadGuardState(g.guest);
  bool all = true;
  for (uint32_t c = 0; c < kCharCount; ++c) {
    all = all && s.records[c] == want[c] && RecordCount(g.guest, c) == want[c];
  }
  CHECK(all);  // every character, 22 and 23 included (a guard state that stops short)
  // Char 24 is the last block only because no block lies above it: raise char 0's block above it.
  FakeGuest h;
  PokeBe32(h, kModelTable + 4, 0x82C5E800);
  CHECK(RecordCount(h.guest, 24) == 28);  // (0x82C5E800 - 0x82C5E720) / 8
  CHECK(ReadGuardState(h.guest).records[24] == 28);
  // c == 25 reads the split table's first word (0 in the image): make it look like a block pointer.
  FakeGuest p;
  PokeBe32(p, kModelTable + 8 * 25 + 4, 0x82C5E000);
  CHECK(RecordCount(p.guest, 25) == 0);
}

// A patched character's record block lives on the heap; RecordCount reads blocks inside the image.
static void TestRecordCountOutsideImage() {
  FakeGuest g;  // heap below the image
  Apply(g.guest, g.alloc, {MakeSuit(5, -1, 349, 350, 509, 510, "vks_hn_i")});
  const uint32_t low = g.Be32(kModelTable + 8 * 5 + 4);
  CHECK(low >= 0x40000000 && low < kImageStart);  // precondition: the block moved below the image
  CHECK(RecordCount(g.guest, 5) == 0);            // a heap start would count up to the next image block
  FakeGuest h;
  h.next_block = 0xA0000000;  // physical heap, above the image
  Apply(h.guest, h.alloc, {MakeSuit(5, -1, 349, 350, 509, 510, "vks_hn_i")});
  CHECK(h.Be32(kModelTable + 8 * 5 + 4) == 0xA0000000);  // precondition
  CHECK(RecordCount(h.guest, 24) == 0);  // a heap block above the image must not end char 24's block
  CHECK(RecordCount(h.guest, 13) == 6);
}

static void ExpectFile(const FakeGuest& g, uint32_t file, const char* archive, uint32_t entry) {
  const auto loc = FileLocation(g.guest, file);
  const bool ok = loc && std::string(loc->archive) == archive && loc->entry == entry;
  if (!ok) std::printf("  file %u: want %s entry %u\n", file, archive, entry);
  CHECK(ok);
}

static void ExpectNoFile(const FakeGuest& g, uint32_t file) {
  const bool none = !FileLocation(g.guest, file);
  if (!none) std::printf("  file %u is not a character archive file\n", file);
  CHECK(none);
}

static void TestFileEdges() {
  FakeGuest g;
  // The character archives hold files 204-276 (archive 3), 277-404 (4) and 405-592 (5).
  ExpectFile(g, 204, "chrone.afs", 0);
  ExpectFile(g, 276, "chrone.afs", 72);
  ExpectFile(g, 277, "chrtwo.afs", 0);
  ExpectFile(g, 404, "chrtwo.afs", 127);
  ExpectFile(g, 405, "chrthree.afs", 0);
  ExpectFile(g, 592, "chrthree.afs", 187);
  ExpectNoFile(g, 203);   // archive 7
  ExpectNoFile(g, 593);   // archive 1
  ExpectNoFile(g, 0);     // archive 6 (next to 5)
  ExpectNoFile(g, 6);     // archive 6
  ExpectNoFile(g, 1614);  // archive 2 (next to 3)
  ExpectNoFile(g, 1639);  // the last file
  // With no second table installed (Second{}), file 1640 has no place even when the 4 bytes after the retail table read as an
  // archive-3 row.
  CHECK(doa4::file_rows::Installed().count == 0);  // precondition
  g.bytes[kFileTable + 4 * 1640] = 3;
  g.bytes[kFileTable + 4 * 1640 + 3] = 5;
  ExpectNoFile(g, 1640);
}

static void TestCheckSuitEdges() {
  // Character bounds: 24 is the last character, 25 is none.
  ExpectCheck(MakeSuit(24, -1, 503, 504, kNoPart, kNoPart, "c24"), "");
  ExpectCheck(MakeSuit(25, -1, 211, 212, kNoPart, kNoPart, "c25"), "no such character");
  ExpectCheck(MakeSuit(255, -1, 211, 212, kNoPart, kNoPart, "c255"), "no such character");
  // The costume list needs BOTH pointers inside the image.
  {
    FakeGuest g;
    PokeBe32(g, kVarTable, 0x831A649F);  // charId 0's variant pointer, outside
    ExpectCheckOn(g, MakeSuit(0, -1, 211, 212, kNoPart, kNoPart, "tvar"), "no costume list");
  }
  struct Edge {
    uint32_t ptr;
    const char* want;
  };
  for (const Edge& e : {Edge{0x81FFFFFF, "no costume list"}, Edge{0x82000000, ""}, Edge{0x82FFFFFF, ""},
                        // a block an Extras box moved her list to, in either kind of heap; never 0, never the rest of the XEX heap
                        Edge{0x10000000, ""}, Edge{0x7FFFFFFF, ""}, Edge{0xA0000000, ""}, Edge{0, "no costume list"},
                        Edge{0x80000000, "no costume list"}, Edge{0x9FFFFFFF, "no costume list"},
                        Edge{0x83000000, "no costume list"}}) {
    FakeGuest g;
    PokeBe32(g, kListTable, e.ptr);  // charId 0's list pointer at the edges of [0x82000000, 0x83000000)
    ExpectCheckOn(g, MakeSuit(0, -1, 211, 212, kNoPart, kNoPart, "tlist"), e.want);
  }
  // Each of the two body files must be a character archive file.
  ExpectCheck(MakeSuit(0, -1, 211, 23, kNoPart, kNoPart, "bcat"), "not character archive files");
  ExpectCheck(MakeSuit(0, -1, 23, 212, kNoPart, kNoPart, "btpr"), "not character archive files");
  // 211/1640: refused because the pair touches 1640 and is not one of the extra block's pairs, whatever second table is
  // installed (10b review M3); the missing-row case itself is FileLocation's rows (ExpectNoFile and the Second{} rows).
  ExpectCheck(MakeSuit(0, -1, 211, 1640, kNoPart, kNoPart, "bend"), "not character archive files");
  // Budgets, Kasumi (0xA00000 / 0x200000): the exact budget fits, one byte more does not.
  ExpectCheck(WithSizes(MakeSuit(5, 7, 269, 270, 509, 510, "kt0"), 0xA00000, 0x200000), "");
  ExpectCheck(WithSizes(MakeSuit(5, 7, 269, 270, 509, 510, "kc1"), 0xA00000, 0x200001),
              "the .cat file is 0x200001 bytes, over her budget of 0x200000");
  // Budgets, charId 0 (no head part: the whole 0x1400000 / 0x400000).
  ExpectCheck(WithSizes(MakeSuit(0, -1, 211, 212, kNoPart, kNoPart, "tw0"), 0x1400000, 0x400000), "");
  ExpectCheck(WithSizes(MakeSuit(0, -1, 211, 212, kNoPart, kNoPart, "tw1"), 0x1400001, 0x800),
              "the model file is 0x1400001 bytes, over her budget of 0x1400000");
  ExpectCheck(WithSizes(MakeSuit(0, -1, 211, 212, kNoPart, kNoPart, "tw2"), 0x400000, 0x400001),
              "the .cat file is 0x400001 bytes, over her budget of 0x400000");
  // A split with only one zero half is not the whole budget (0/0 is).
  {
    FakeGuest g;
    PokeBe32(g, kSplitTable + 8 * 5 + 4, 0);
    ExpectCheckOn(g, MakeSuit(5, 7, 269, 270, 509, 510, "ksplit"), "the .cat file is 0x800 bytes, over her budget of 0x0");
  }
  // Model record bounds: Kasumi has m0..m30.
  ExpectCheck(MakeSuit(5, 30, 267, 268, 515, 516, "k30"), "");
  ExpectCheck(MakeSuit(5, 31, 255, 256, 509, 510, "k31"), "does not exist (she has 31)");
  // Both body files must match the record (m7 holds 269/270).
  ExpectCheck(MakeSuit(5, 7, 269, 272, 509, 510, "kbc"), "holds files 269/270");
  ExpectCheck(MakeSuit(5, 7, 271, 270, 509, 510, "kbt"), "holds files 269/270");
  // Both halves of an existing head part must match (Kokoro m2 holds 569/570).
  ExpectCheck(MakeSuit(10, 2, 321, 322, 569, 546, "kkp"), "already has head part 569/570");
  ExpectCheck(MakeSuit(10, 2, 321, 322, 545, 570, "kkc"), "already has head part 569/570");
  // A record with only one empty half is not empty.
  {
    FakeGuest g;
    const uint32_t m7 = g.Be32(kModelTable + 8 * 5 + 4) + 8 * 7;
    PokeBe16(g, m7 + 4, 0xFFFF);
    PokeBe16(g, m7 + 6, 509);
    ExpectCheckOn(g, MakeSuit(5, 7, 269, 270, 509, 510, "khalf"), "already has head part 65535/509");
  }
}

// check_suit_extra: a body pair of the extra swimsuits' block (doa4_suits_extra.h) needs no file table row, so the answer is
// the same with no second table and with any second table; a pair that touches 1640 or more and is not one of the block's 24
// pairs is refused whatever second table is installed; an extra pair needs an appended record; every other check is as it was.
static void TestCheckSuitExtra() {
  namespace fr = doa4::file_rows;
  struct PutBackNone {  // ruling C21, also when a check fails
    ~PutBackNone() { fr::Install(fr::Second{}); }
  } put_back;
  CHECK(fr::Installed().count == 0);  // precondition
  constexpr uint32_t kT = 0x50000000;
  FakeGuest g;
  // kFiles + 12 rows, so 1640 .. kFirst + kFiles + 11 all have one. Rows 0 and 1 (files 1640, 1641) name archives a suit may
  // not use (0 = avt.afs, and 7, which FileLocation does not name); every other row names chrone.afs, so a look-up would
  // accept the pairs refused below.
  constexpr uint32_t kRows = doa4::suits::extra::kFiles + 12;
  constexpr uint16_t kPast = uint16_t(doa4::suits::extra::kFirst + doa4::suits::extra::kFiles);
  for (uint32_t i = 0; i < kRows; ++i) {
    PokeBe32(g, kT + 4 * i, (i == 0 ? 0x00000000u : i == 1 ? 0x07000000u : 0x03000000u) | (73 + i));
  }
  for (const bool table : {false, true}) {
    fr::Install(table ? fr::Second{kT, kRows} : fr::Second{});
    CHECK(FileLocation(g.guest, 1642).has_value() == table && FileLocation(g.guest, kPast + 1).has_value() == table);  // precondition
    ExpectCheckExactOn(g, MakeSuit(5, -1, 1640, 1641, 509, 510, "xfirst"), "");
    ExpectCheckExactOn(g, MakeSuit(13, -1, 1642, 1643, 543, 544, "xsecond"), "");
    ExpectCheckExactOn(g, MakeSuit(0, -1, uint16_t(kPast - 2), uint16_t(kPast - 1), kNoPart, kNoPart, "xlast"), "");
    struct Pair {
      uint16_t tpr, cat;
    };
    for (const Pair& p : {Pair{1640, 270}, Pair{269, 1641}, Pair{1642, 270}, Pair{269, 1643}, Pair{1639, 1640},
                          Pair{1641, 1640}, Pair{1640, 1643},
                          Pair{1640, 1640}, Pair{1641, 1641}, Pair{1641, 1642}, Pair{1643, 1644}, Pair{1687, 1688},
                          Pair{uint16_t(kPast - 1), kPast}, Pair{kPast, uint16_t(kPast + 1)},
                          Pair{uint16_t(kPast + 2), uint16_t(kPast + 3)}, Pair{1640, uint16_t(kPast + 1)},
                          Pair{1686, uint16_t(kPast + 1)}}) {
      ExpectCheckExactOn(g, MakeSuit(5, -1, p.tpr, p.cat, 509, 510, "xbad"),
                         "files " + std::to_string(p.tpr) + "/" + std::to_string(p.cat) + " are not character archive files");
    }
    // An extra pair with a record of her own: refused before any record is read (m7 exists and is empty; she has no m40).
    ExpectCheckExactOn(g, MakeSuit(5, 7, 1640, 1641, 509, 510, "xown7"), "an extra file needs an appended record");
    ExpectCheckExactOn(g, MakeSuit(5, 40, 1640, 1641, 509, 510, "xown40"), "an extra file needs an appended record");
    ExpectCheckExactOn(g, MakeSuit(5, 0, 1640, 1641, 509, 510, "xown0"), "an extra file needs an appended record");
    // The checks around it keep their order and texts: the character and her list before the files, the budgets before the
    // record, the head part after it. The last one's 1640/1641 is a head part, refused here because row 0 of this guest's
    // table is avt.afs, not by a rule that block files are never a part (the head-part check still looks such a file up;
    // ParseManifest keeps parts below 1640: 10b review M5).
    ExpectCheckExactOn(g, MakeSuit(25, -1, 1640, 1641, kNoPart, kNoPart, "xc25"), "no such character");
    ExpectCheckExactOn(g, MakeSuit(22, -1, 1640, 1641, kNoPart, kNoPart, "xc22"),
                       "this character has no costume list in the game data");
    ExpectCheckExactOn(g, MakeSuit(5, 7, 1640, 1641, 509, 510, "xbig", 0xA00001),
                       "the model file is 0xA00001 bytes, over her budget of 0xA00000");
    ExpectCheckExactOn(g, MakeSuit(5, -1, 1640, 1641, kNoPart, kNoPart, "xnopart"),
                       "a head part is needed (her budget is split with one)");
    ExpectCheckExactOn(g, MakeSuit(5, -1, 1640, 1641, 543, 544, "xpart"), "head part 543/544 is not one of her head parts");
    ExpectCheckExactOn(g, MakeSuit(5, -1, 1642, 1643, 1640, 1641, "xpartx"),
                       "head part files 1640/1641 are not character archive files");
  }
  // A retail suit is judged as before with the table installed, and a retail pair still reads the retail rows.
  ExpectCheckExactOn(g, MakeSuit(5, 7, 269, 270, 509, 510, "xka7"), "");
  ExpectCheckExactOn(g, MakeSuit(5, -1, 23, 24, 509, 510, "xmot"), "files 23/24 are not character archive files");
}

// Fix round 1 (I1): the head-part pair a suit names must be a pair one of HER records already uses, and
// both part files must be character archive files; otherwise a hand-edited manifest loads another girl's
// head (or a motion file) as hers at fight time. Her pairs, from the image: Kasumi 509/510 (m0..m6),
// 511/512, 513/514, 515/516 (m24..m30); Ayane 543/544; Kokoro 569/570 among others.
static void TestHeadPartPair() {
  // Accepted: pairs her own records use.
  ExpectCheck(MakeSuit(5, -1, 349, 350, 509, 510, "hp509"), "");
  ExpectCheck(MakeSuit(5, -1, 349, 350, 515, 516, "hp515"), "");
  ExpectCheck(MakeSuit(10, 2, 321, 322, 569, 570, "hpkk"), "");  // Kokoro own:2, as before
  ExpectCheck(MakeSuit(13, -1, 275, 276, 543, 544, "hpay"), "");
  // Refused: both files are character archive files, but the pair is not one of hers.
  ExpectCheck(MakeSuit(5, -1, 349, 350, 543, 544, "hpother"), "head part 543/544 is not one of her head parts");
  ExpectCheck(MakeSuit(5, -1, 349, 350, 510, 509, "hpswap"), "head part 510/509 is not one of her head parts");
  ExpectCheck(MakeSuit(5, -1, 349, 350, 509, 512, "hphalfa"), "head part 509/512 is not one of her head parts");
  ExpectCheck(MakeSuit(5, -1, 349, 350, 511, 510, "hphalfb"), "head part 511/510 is not one of her head parts");
  ExpectCheck(MakeSuit(5, 7, 269, 270, 543, 544, "hpown"), "head part 543/544 is not one of her head parts");
  // Ayane's block ends where charId 14's begins, and charId 14's first record holds 567/568.
  ExpectCheck(MakeSuit(13, -1, 275, 276, 567, 568, "hpnext"), "head part 567/568 is not one of her head parts");
  // Refused: a part file is not a character archive file. This check runs before the pair test, so these
  // give the "head part files" message, not the "not one of her head parts" one.
  ExpectCheck(MakeSuit(5, -1, 349, 350, 23, 24, "hpmot"), "head part files 23/24 are not character archive files");
  ExpectCheck(MakeSuit(5, -1, 349, 350, 1639, 1639, "hplast"),
              "head part files 1639/1639 are not character archive files");
  ExpectCheck(MakeSuit(5, -1, 349, 350, 23, 510, "hptpr"), "head part files 23/510 are not character archive files");
  ExpectCheck(MakeSuit(5, -1, 349, 350, 509, 24, "hpcat"), "head part files 509/24 are not character archive files");
  ExpectCheck(MakeSuit(5, -1, 349, 350, 509, kNoPart, "hpnone"),
              "head part files 509/65535 are not character archive files");
  // Poked records: the scan covers her first and last record, and the file test does not lean on the pair test.
  {
    FakeGuest g;
    const uint32_t rec = g.Be32(kModelTable + 8 * 5 + 4);
    PokeBe16(g, rec + 4, 407);
    PokeBe16(g, rec + 6, 408);  // m0
    PokeBe16(g, rec + 8 * 30 + 4, 405);
    PokeBe16(g, rec + 8 * 30 + 6, 406);  // m30, her last record
    ExpectCheckOn(g, MakeSuit(5, -1, 349, 350, 407, 408, "hpfirst"), "");
    ExpectCheckOn(g, MakeSuit(5, -1, 349, 350, 405, 406, "hplastrec"), "");
  }
  {
    FakeGuest g;
    const uint32_t rec = g.Be32(kModelTable + 8 * 5 + 4);
    PokeBe16(g, rec + 4, 23);
    PokeBe16(g, rec + 6, 24);  // one of her records holds a pair that is not character files
    ExpectCheckOn(g, MakeSuit(5, -1, 349, 350, 23, 24, "hpmotrec"),
                  "head part files 23/24 are not character archive files");
  }
}

// Whichever allocation fails, nothing is written and no later block is asked for.
static void TestAllocFailures() {
  for (int fail = 0; fail < 3; ++fail) {  // Kasumi appends: record, list and variant blocks
    FakeGuest g;
    g.fail_alloc_at = fail;
    const ApplyResult r = Apply(g.guest, g.alloc, {MakeSuit(5, -1, 349, 350, 509, 510, "vks_hn_i")});
    CHECK(r.applied.empty() && r.errors.size() == 1 && r.errors[0].find("no guest memory") != std::string::npos);
    CHECK(g.written.empty());
    CHECK(g.allocs == fail + 1);
    CHECK(r.guard.records[5] == 31);
  }
  for (int fail = 0; fail < 2; ++fail) {  // Ayane fills her empty m5 in place: list and variant blocks
    FakeGuest g;
    g.fail_alloc_at = fail;
    const uint32_t m5 = g.Be32(kModelTable + 8 * 13 + 4) + 8 * 5;
    const ApplyResult r = Apply(g.guest, g.alloc, {MakeSuit(13, 5, 403, 404, 543, 544, "vay_x")});
    CHECK(r.applied.empty() && r.errors.size() == 1 && r.errors[0].find("no guest memory") != std::string::npos);
    CHECK(g.written.empty());  // the head part is not filled before the blocks exist
    CHECK(g.allocs == fail + 1);
    CHECK(g.Be16(m5 + 4) == 0xFFFF && g.Be16(m5 + 6) == 0xFFFF);
  }
}

// The blocks asked for have the sizes the tables need, and every byte of each is written (a real
// heap block is not zero). The fake allocator above rounds sizes up to 32 and leaves no gap, so
// this one hands out exact blocks with a gap after each: a write past a block lands in the gap.
static void TestAllocBlocks() {
  struct Case {
    int character;
    int own;
    uint16_t tpr, cat, ptpr, pcat;
    std::vector<uint32_t> sizes;
  };
  for (const Case& c : {Case{13, -1, 275, 276, 543, 544, {56, 256, 256}},   // 7 records of 8 bytes
                        Case{5, -1, 349, 350, 509, 510, {256, 256, 256}},   // 32 records
                        Case{13, 5, 403, 404, 543, 544, {256, 256}}}) {     // in place: no record block
    FakeGuest g;
    std::vector<std::pair<uint32_t, uint32_t>> blocks;
    uint32_t next = 0x40000000;
    const AllocFn exact = [&](uint32_t size) -> uint32_t {
      blocks.push_back({next, size});
      const uint32_t block = next;
      next += size + 64;
      return block;
    };
    const ApplyResult r =
        Apply(g.guest, exact, {MakeSuit(uint8_t(c.character), c.own, c.tpr, c.cat, c.ptpr, c.pcat, "vx")});
    CHECK(r.errors.empty() && r.applied.size() == 1);
    bool sizes = blocks.size() == c.sizes.size();
    for (size_t i = 0; sizes && i < blocks.size(); ++i) sizes = blocks[i].second == c.sizes[i];
    CHECK(sizes);
    bool inside = true, whole = true;
    for (uint32_t a : g.written) {
      if (a >= kImageStart) continue;  // the image's own tables (the heap blocks lie below it)
      bool in = false;
      for (const auto& b : blocks) in = in || (a >= b.first && a < b.first + b.second);
      inside = inside && in;
    }
    for (const auto& b : blocks) {
      for (uint32_t i = 0; i < b.second; ++i) whole = whole && g.written.count(b.first + i);
    }
    CHECK(inside);  // nothing is written past a block
    CHECK(whole);   // every byte of every block is written
  }
}

// A suit that fills one of her own empty records appends no record: the block stays in the image.
static void TestApplyInPlace() {
  FakeGuest g;
  const uint32_t records = g.Be32(kModelTable + 8 * 13 + 4);
  CHECK(g.Be16(records + 8 * 5 + 4) == 0xFFFF && g.Be16(records + 8 * 5 + 6) == 0xFFFF);  // Ayane m5 is empty
  const ApplyResult r = Apply(g.guest, g.alloc, {MakeSuit(13, 5, 403, 404, 543, 544, "vay_x")});
  CHECK(r.errors.empty() && r.applied.size() == 1);
  CHECK(r.applied.size() == 1 && r.applied[0].model == 5 && r.applied[0].costume == 6);
  CHECK(g.Be32(kModelTable + 8 * 13 + 4) == records);  // no copy: the pointer stays
  CHECK(g.Be16(records + 8 * 5 + 4) == 543 && g.Be16(records + 8 * 5 + 6) == 544);
  CHECK(r.guard.records[13] == 6);  // no record was appended
  CHECK(GameLookup(g, 13, 6, 0) == 5);
  CHECK(g.Get(kMaxTable + 13) == 7 && g.Get(kLenTable + 13) == 7);
  // A record that already has a head part keeps it, even for a suit CheckSuit would refuse.
  FakeGuest k;
  const uint32_t kk = k.Be32(kModelTable + 8 * 10 + 4);
  Apply(k.guest, k.alloc, {MakeSuit(10, 2, 321, 322, 545, 546, "kk2b")});
  CHECK(k.Be16(kk + 8 * 2 + 4) == 569 && k.Be16(kk + 8 * 2 + 6) == 570);
  // A suit without a head part (charId 0, whole budget) rewrites no byte of her record.
  FakeGuest t;
  const uint32_t tr = t.Be32(kModelTable + 4);
  Apply(t.guest, t.alloc, {MakeSuit(0, 3, 211, 212, kNoPart, kNoPart, "ti3")});
  bool untouched = true;
  for (uint32_t i = 0; i < 8 * 5; ++i) untouched = untouched && !t.written.count(tr + i);
  CHECK(untouched);
  CHECK(GameLookup(t, 0, 4, 0) == 3 && t.Get(kMaxTable) == 5);
}

// Nine appended records on a character with several variants: distinct models, old costumes intact.
static void TestApplyManyAppends() {
  const FakeGuest before;
  FakeGuest g;
  std::vector<Suit> suits;
  for (int j = 0; j < 9; ++j) {
    suits.push_back(MakeSuit(21, -1, uint16_t(345 + 2 * j), uint16_t(346 + 2 * j), 559, 560, "vht_x"));
  }
  const ApplyResult r = Apply(g.guest, g.alloc, suits);
  CHECK(r.errors.empty() && r.applied.size() == 9);
  const uint32_t records = g.Be32(kModelTable + 8 * 21 + 4);
  bool ok = r.applied.size() == 9;
  for (uint32_t j = 0; ok && j < 9; ++j) {
    const uint32_t at = records + 8 * (10 + j);
    ok = r.applied[j].model == 10 + j && r.applied[j].costume == 8 + j && g.Be16(at) == 345 + 2 * j &&
         g.Be16(at + 2) == 346 + 2 * j && g.Be16(at + 4) == 559 && g.Be16(at + 6) == 560 &&
         GameLookup(g, 21, 8 + j, 0) == 10 + j;
  }
  CHECK(ok);
  CHECK(g.Get(kMaxTable + 21) == 17 && g.Get(kLenTable + 21) == 20);
  CHECK(r.guard.records[21] == 19);
  bool same = true, varied = false;
  for (uint32_t k = 0; k < 8; ++k) {
    for (uint32_t v = 0; v < 4; ++v) same = same && GameLookup(g, 21, k, v) == GameLookup(before, 21, k, v);
    varied = varied || GameLookup(before, 21, k, 1) != GameLookup(before, 21, k, 0);
  }
  CHECK(same);    // her eight costumes look up as before
  CHECK(varied);  // non-vacuity: some costume of hers has more than one variant
  CHECK(GameLookup(g, 21, 12, 3) == GameLookup(g, 21, 12, 0));  // the new ones have one
}

// Refusals and the edges of the two u8 limits (a model index and a list length are bytes).
static void TestApplyRefusals() {
  {  // Char 24's block is the last in the image: no count, so no record can be appended.
    FakeGuest g;
    const ApplyResult r = Apply(g.guest, g.alloc, {MakeSuit(24, -1, 503, 504, kNoPart, kNoPart, "c24")});
    CHECK(r.applied.empty() && r.errors.size() == 1 && r.errors[0].find("cannot be counted") != std::string::npos);
    CHECK(g.written.empty() && g.allocs == 0);
  }
  for (uint32_t len : {254u, 255u}) {  // list length + 1 must stay within the 255 entries a block holds
    FakeGuest g;
    g.bytes[kLenTable + 21] = uint8_t(len);
    const ApplyResult r = Apply(g.guest, g.alloc, {MakeSuit(21, -1, 345, 346, 559, 560, "vht_x")});
    if (len == 254) {
      CHECK(r.errors.empty() && r.applied.size() == 1 && g.Get(kLenTable + 21) == 255);
    } else {
      CHECK(r.applied.empty() && r.errors.size() == 1 && r.errors[0].find("too many costumes") != std::string::npos);
      CHECK(g.written.empty());
    }
  }
  // Model index 255 means "none" to the loader (sub_823FE870 returns without loading, .9.cpp:53983-53987),
  // so the highest index an append may produce is 254: records + appended <= 255.
  for (uint32_t blocks : {254u, 255u}) {
    FakeGuest g;
    PokeBe32(g, kModelTable + 4, 0x82C5E720 + 8 * blocks);  // char 0's block above char 24's
    CHECK(RecordCount(g.guest, 24) == blocks);               // precondition
    const ApplyResult r = Apply(g.guest, g.alloc, {MakeSuit(24, -1, 503, 504, kNoPart, kNoPart, "c24")});
    if (blocks == 254) {
      CHECK(r.errors.empty() && r.applied.size() == 1 && r.applied[0].model == 254);
      CHECK(GameLookup(g, 24, 3, 0) == 254);
    } else {
      CHECK(r.applied.empty() && r.errors.size() == 1 && r.errors[0].find("too many costumes") != std::string::npos);
      CHECK(g.written.empty());
    }
  }
}

// ---- Fix round 1 (F1): the empty-slot rule of the load-request guard ----

static void TestModelSet() {
  ModelSet s;
  CHECK(!s.contains(0) && !s.contains(255) && s.size() == 0);
  for (uint32_t m : {0u, 31u, 32u, 255u}) s.insert(m);
  s.insert(256);   // past the set: ignored (not wrapped onto bit 0 or 1)
  s.insert(1000);
  CHECK(s.contains(0) && s.contains(31) && s.contains(32) && s.contains(255));
  CHECK(!s.contains(1) && !s.contains(30) && !s.contains(33) && !s.contains(254));
  CHECK(!s.contains(256) && !s.contains(1000) && !s.contains(0xFFFFFFFFu));
  CHECK(s.size() == 4);
  s.insert(32);  // again: still four
  CHECK(s.size() == 4);
  ModelSet t;
  t.insert(256);
  t.insert(257);
  CHECK(!t.contains(0) && !t.contains(1) && t.size() == 0);
}

static void TestGuardEmptySlot() {
  GuardState s;
  s.records[5] = 32;
  s.empty_slot[5].insert(7);
  s.empty_slot[5].insert(31);
  CHECK(GuardModel(s, 5, 7, 4) == 4);   // an empty slot: her first listed model
  CHECK(GuardModel(s, 5, 31, 4) == 4);  // the last record, marked
  CHECK(GuardModel(s, 5, 6, 4) == 6);   // the neighbours of a marked model: unchanged
  CHECK(GuardModel(s, 5, 8, 4) == 8);
  CHECK(GuardModel(s, 5, 30, 4) == 30);
  CHECK(GuardModel(s, 5, 32, 4) == 4);  // the count rule, unchanged
  CHECK(GuardModel(s, 5, 254, 4) == 4);
  s.empty_slot[5].insert(255);
  CHECK(GuardModel(s, 5, 255, 4) == 255);  // 255 passes even when marked: "none" to the loader
  // Another character's marks change nothing for her, and hers nothing for them.
  s.records[6] = 32;
  s.empty_slot[6].insert(9);
  CHECK(GuardModel(s, 5, 9, 4) == 9);
  CHECK(GuardModel(s, 6, 9, 4) == 4);
  CHECK(GuardModel(s, 6, 7, 4) == 7);
  // An unknown record count (0) does not switch the empty-slot rule off; a model past the set is
  // read as not marked (no read past the set).
  s.empty_slot[24].insert(3);
  CHECK(GuardModel(s, 24, 3, 4) == 4);
  CHECK(GuardModel(s, 24, 200, 4) == 200);
  CHECK(GuardModel(s, 24, 300, 4) == 300);
  CHECK(GuardModel(s, 25, 7, 4) == 7);  // 25 is not a character
  // The rule that fired: first match wins, so a marked model past her records is the count rule.
  CHECK(RuleFor(s, 5, 7) == GuardRule::kEmptySlot);
  CHECK(RuleFor(s, 5, 32) == GuardRule::kPastRecords);
  CHECK(RuleFor(s, 5, 8) == GuardRule::kNone);
  CHECK(RuleFor(s, 5, 255) == GuardRule::kNone);
  s.empty_slot[5].insert(40);
  CHECK(RuleFor(s, 5, 40) == GuardRule::kPastRecords);
}

static void SetBe32(const FakeGuest& g, uint32_t a, uint32_t v) {
  for (int i = 0; i < 4; ++i) g.guest.Write(a + uint32_t(i), uint8_t(v >> (24 - 8 * i)));
}

static void TestDecideLoad() {
  FakeGuest g;
  // Kasumi's and Ayane's lists start with models 9 and 13; the image's own first models are
  // different, so a read of the wrong list, entry or character shows.
  const uint32_t kasumi_list = 0x40000000, ayane_list = 0x40000100;
  const uint8_t kasumi_bytes[] = {9, 4, 6}, ayane_bytes[] = {13, 2, 3};
  for (size_t i = 0; i < 3; ++i) {
    g.guest.Write(kasumi_list + uint32_t(i), kasumi_bytes[i]);
    g.guest.Write(ayane_list + uint32_t(i), ayane_bytes[i]);
  }
  SetBe32(g, kListTable + 4 * 5, kasumi_list);
  SetBe32(g, kListTable + 4 * 13, ayane_list);
  GuardState s;
  s.records[5] = 32;
  s.records[13] = 6;
  s.empty_slot[5].insert(7);
  s.empty_slot[13].insert(4);

  LoadDecision d = DecideLoad(&s, g.guest, 5, 7);  // an empty slot: Kasumi's first listed model
  CHECK(d.character == 5 && d.asked == 7 && d.use == 9 && d.rule == GuardRule::kEmptySlot);
  d = DecideLoad(&s, g.guest, 0x105, 0xAB07);  // r4 and r5 carry more than the byte
  CHECK(d.character == 5 && d.asked == 7 && d.use == 9 && d.rule == GuardRule::kEmptySlot);
  d = DecideLoad(&s, g.guest, 5, 40);  // past her 32 records
  CHECK(d.character == 5 && d.asked == 40 && d.use == 9 && d.rule == GuardRule::kPastRecords);
  d = DecideLoad(&s, g.guest, 0x205, 0x1028);  // the same, with garbage above the byte
  CHECK(d.character == 5 && d.asked == 40 && d.use == 9 && d.rule == GuardRule::kPastRecords);
  d = DecideLoad(&s, g.guest, 13, 4);  // her own list, not Kasumi's
  CHECK(d.character == 13 && d.asked == 4 && d.use == 13 && d.rule == GuardRule::kEmptySlot);
  d = DecideLoad(&s, g.guest, 13, 7);  // 7 is marked for Kasumi only; Ayane has 6 records
  CHECK(d.character == 13 && d.asked == 7 && d.use == 13 && d.rule == GuardRule::kPastRecords);
  d = DecideLoad(&s, g.guest, 5, 8);  // an unmarked model inside her records: nothing changes
  CHECK(d.character == 5 && d.asked == 8 && d.use == 8 && d.rule == GuardRule::kNone);
  d = DecideLoad(&s, g.guest, 5, 255);  // "none" passes
  CHECK(d.asked == 255 && d.use == 255 && d.rule == GuardRule::kNone);
  d = DecideLoad(&s, g.guest, 25, 7);  // not a character
  CHECK(d.character == 25 && d.use == 7 && d.rule == GuardRule::kNone);
  d = DecideLoad(&s, g.guest, 0x1FF, 40);  // 0xFF is not a character either
  CHECK(d.character == 0xFF && d.use == 40 && d.rule == GuardRule::kNone);
  d = DecideLoad(nullptr, g.guest, 5, 7);  // no guard installed yet
  CHECK(d.character == 5 && d.asked == 7 && d.use == 7 && d.rule == GuardRule::kNone);

  // The list table is read only when a rule fires (a list pointer the guard never needs is never
  // dereferenced), and then it is read.
  int list_reads = 0;
  const doa4::GuestBytes counting{[&](uint32_t a) {
                                    if (a >= kListTable && a < kListTable + 4 * kCharCount) ++list_reads;
                                    if (a >= kasumi_list && a < ayane_list + 3) ++list_reads;
                                    return g.Get(a);
                                  },
                                  [&](uint32_t, uint8_t) {}};
  d = DecideLoad(&s, counting, 5, 8);
  CHECK(d.use == 8 && list_reads == 0);
  d = DecideLoad(&s, counting, 5, 255);
  CHECK(d.use == 255 && list_reads == 0);
  d = DecideLoad(&s, counting, 25, 7);
  CHECK(d.use == 7 && list_reads == 0);
  d = DecideLoad(&s, counting, 5, 7);
  CHECK(d.use == 9 && list_reads > 0);
}

// ForceFullReload: slot 2 holds Kasumi (5); her previous record is model 1, the new one model 3 with the same body and another part.
// Every other case is that fixture with one change, and nothing but row + 32 may ever be written. Needs no image (its own guest).
// Ids: body (0x0110, 0x0211), previous part (0x0320, 0x0421), new part (0x0530, 0x0631): both bytes of every id carry meaning.
static void TestForceFullReload() {
  CHECK(kLoadSlotBodies == 0x830B5340 && kLoadSlotPrevious == 32 && kModelTable + 4 == 0x82C5E73C);
  const uint32_t block = 0x40002000;
  struct Fixture {
    uint32_t slot = 2;
    uint8_t status = 0, character = 5, model = 3;
    uint32_t previous = block + 8 * 1, table = block, body = 0x4019FFD0;
    uint16_t new_record[4] = {0x0110, 0x0211, 0x0530, 0x0631};
  };
  struct PlainGuest {
    std::map<uint32_t, uint8_t> bytes;
    std::set<uint32_t> written;
    doa4::GuestBytes guest{[this](uint32_t a) { return Get(a); },
                           [this](uint32_t a, uint8_t v) {
                             bytes[a] = v;
                             written.insert(a);
                           }};
    uint8_t Get(uint32_t a) const {
      auto it = bytes.find(a);
      return it == bytes.end() ? 0 : it->second;
    }
    uint32_t Be32(uint32_t a) const { return guest.ReadBe32(a); }
  };
  const auto run = [&](const Fixture& f, bool expect, int line) {
    PlainGuest g;
    const auto set16 = [&](uint32_t a, uint16_t v) {
      g.guest.Write(a, uint8_t(v >> 8));
      g.guest.Write(a + 1, uint8_t(v));
    };
    const auto SetBe32 = [](const PlainGuest& p, uint32_t a, uint32_t v) {
      for (int i = 0; i < 4; ++i) p.guest.Write(a + uint32_t(i), uint8_t(v >> (24 - 8 * i)));
    };
    const auto set_record = [&](uint32_t model, uint16_t a, uint16_t b, uint16_t c, uint16_t d) {
      const uint16_t v[4] = {a, b, c, d};
      for (uint32_t i = 0; i < 4; ++i) set16(block + 8 * model + 2 * i, v[i]);
    };
    // Rows 0 to 4 all hold the same request, so only the slot argument tells them apart; the body word is bound for slot 0 and
    // for f.slot alone (a read of another slot's word shows in the "unbound" case).
    for (uint32_t s = 0; s < 5; ++s) {
      const uint32_t row = kLoadSlots + s * kLoadSlotBytes;
      g.guest.Write(row, f.status);
      g.guest.Write(row + 3, f.character);
      g.guest.Write(row + 4, f.model);
      SetBe32(g, row + kLoadSlotPrevious, f.previous);
      SetBe32(g, kLoadSlotBodies + 4 * s, s == 0 ? 0x40111110 : 0);
    }
    SetBe32(g, kLoadSlotBodies + 4 * f.slot, f.body);
    // Her neighbours' record blocks are absent, and the models beside hers equal the previous record: a wrong index reads "no".
    for (uint32_t c = 0; c < kCharCount; ++c) SetBe32(g, kModelTable + 4 + 8 * c, 0);
    SetBe32(g, kModelTable + 4 + 8 * 5, f.table);
    for (uint32_t m = 0; m < 6; ++m) set_record(m, 0x0110, 0x0211, 0x0320, 0x0421);
    set_record(3, f.new_record[0], f.new_record[1], f.new_record[2], f.new_record[3]);
    // What a read through a 0 pointer would find: a previous record at address 0 and model 3's record at 0 + 8 * 3, both shaped
    // to say "force", so the two null tests decide those cases and not the bytes that happen to lie there.
    const uint16_t at_zero[4] = {0x0110, 0x0211, 0x0320, 0x0421}, at_24[4] = {0x0110, 0x0211, 0x0530, 0x0631};
    for (uint32_t i = 0; i < 4; ++i) {
      set16(2 * i, at_zero[i]);
      set16(24 + 2 * i, at_24[i]);
    }
    g.written.clear();
    const std::map<uint32_t, uint8_t> before = g.bytes;
    const bool forced = ForceFullReload(g.guest, f.slot);
    const uint32_t field = kLoadSlots + f.slot * kLoadSlotBytes + kLoadSlotPrevious;
    std::map<uint32_t, uint8_t> after = before;
    if (expect) {
      for (uint32_t i = 0; i < 4; ++i) after[field + i] = 0;
    }
    const bool ok = forced == expect && g.bytes == after && (expect ? g.Be32(field) == 0 : g.written.empty());
    ++g_checks;
    if (!ok) {
      std::printf("FAIL %s:%d: ForceFullReload case (forced %d, expected %d, %zu address(es) written)\n", __FILE__, line, int(forced),
                  int(expect), g.written.size());
      ++g_failures;
    }
  };
  Fixture f;
  run(f, true, __LINE__);  // same body, another part, body bound, state 0: forced
  f = {}; f.new_record[2] = 0x0320; run(f, true, __LINE__);   // only the part's second id differs
  f = {}; f.new_record[3] = 0x0421; run(f, true, __LINE__);   // only the part's first id differs
  f = {}; f.new_record[2] = 0x0920; f.new_record[3] = 0x0421; run(f, true, __LINE__);  // a part id differs in its high byte only
  f = {}; f.new_record[2] = 0x0329; f.new_record[3] = 0x0421; run(f, true, __LINE__);  // ... in its low byte only
  f = {}; f.new_record[2] = 0xFFFF; run(f, true, __LINE__);   // one id 0xFFFF is still a part (the game tests both)
  f = {}; f.new_record[3] = 0xFFFF; run(f, true, __LINE__);
  f = {}; f.slot = 0; run(f, true, __LINE__);                 // each slot reads its own row and body word
  f = {}; f.slot = 3; run(f, true, __LINE__);
  f = {}; f.status = 1; run(f, false, __LINE__);              // not state 0: the tick does not compare
  f = {}; f.status = 11; run(f, false, __LINE__);
  f = {}; f.status = 255; run(f, false, __LINE__);            // idle
  f = {}; f.previous = 0; run(f, false, __LINE__);            // nothing loaded before: the tick loads all already
  f = {}; f.table = 0; run(f, false, __LINE__);               // no record block: the game's own business
  f = {}; f.new_record[0] = 0x0910; run(f, false, __LINE__);  // another body (first id, high byte only): a full reload already
  f = {}; f.new_record[0] = 0x0119; run(f, false, __LINE__);  // ... low byte only
  f = {}; f.new_record[1] = 0x0911; run(f, false, __LINE__);  // another body (second id, high byte only)
  f = {}; f.new_record[1] = 0x0219; run(f, false, __LINE__);  // ... low byte only
  f = {}; f.new_record[2] = 0xFFFF; f.new_record[3] = 0xFFFF; run(f, false, __LINE__);  // no part: the tick reloads nothing
  f = {}; f.new_record[2] = 0x0320; f.new_record[3] = 0x0421; run(f, false, __LINE__);  // the same part: nothing reloads
  f = {}; f.body = 0; run(f, false, __LINE__);                // body not bound: the owner setup is already off
  f = {}; f.slot = 4; f.body = 0x4019FFD0; run(f, false, __LINE__);  // past the four slots: other data
  f = {}; f.model = 2; run(f, false, __LINE__);               // the model picks the record (model 2 equals the previous one)
  f = {}; f.character = 4; run(f, false, __LINE__);           // the character picks the block (4 has none here)
}

// A mixed session: the game's load slots keep the model it asked for, on both PCs; only the loader's tick reads the files' model.
static void TestMixedSlotKey() {
  FakeGuest g;
  const uint32_t kasumi_list = 0x40000000;
  g.guest.Write(kasumi_list, 9);
  SetBe32(g, kListTable + 4 * 5, kasumi_list);
  GuardState s;
  s.records[5] = 32;
  s.empty_slot[5].insert(7);

  CHECK(kLoadSlots == 0x830ADBEC && kLoadSlotBytes == 44);  // read from sub_823FE870 and a dump: rows at base 0x830ADBE8 + 4, stride 44

  // The request: only an empty slot in a mixed session keeps what was asked.
  const LoadDecision empty = DecideLoad(&s, g.guest, 5, 7), past = DecideLoad(&s, g.guest, 5, 40), plain = DecideLoad(&s, g.guest, 5, 8);
  CHECK(RequestModel(empty, true) == 7);
  CHECK(RequestModel(empty, false) == 9);  // kNone, kSame, offline: today's rewrite
  CHECK(RequestModel(past, true) == 9);    // past her records is not a matter of who has which file: it stays rewritten
  CHECK(RequestModel(past, false) == 9);
  CHECK(RequestModel(plain, true) == 8);
  CHECK(RequestModel(plain, false) == 8);

  // A row: slot 2, loading (5, 7). Its neighbours must stay as they are.
  const uint32_t row = kLoadSlots + 2 * kLoadSlotBytes;
  const auto set_row = [&](uint8_t status, uint8_t character, uint8_t model, uint8_t c2, uint8_t m2) {
    g.guest.Write(row, status);
    g.guest.Write(row + 3, character);
    g.guest.Write(row + 4, model);
    g.guest.Write(row + 5, c2);
    g.guest.Write(row + 6, m2);
  };
  const uint32_t neighbour_a = kLoadSlots + 1 * kLoadSlotBytes + 4, neighbour_b = kLoadSlots + 3 * kLoadSlotBytes + 4;
  g.guest.Write(neighbour_a, 7);
  g.guest.Write(neighbour_b, 7);

  set_row(1, 5, 7, 255, 255);
  LoaderTick t = BeginLoaderTick(&s, g.guest, 2, true);
  CHECK(t.swapped && g.Get(row + 4) == 9);  // the tick reads the model whose files this PC has
  CHECK(g.Get(neighbour_a) == 7 && g.Get(neighbour_b) == 7);
  EndLoaderTick(t, g.guest, 2);
  CHECK(g.Get(row + 4) == 7);               // the row reads what was asked again
  CHECK(g.Get(row + 6) == 255);             // the tick did not finish: nothing to correct

  set_row(1, 5, 7, 255, 255);
  t = BeginLoaderTick(&s, g.guest, 2, true);
  g.guest.Write(row, 255);  // the tick finished: sub_823FE150 copies +3, +4 to +5, +6 and goes idle
  g.guest.Write(row + 5, g.Get(row + 3));
  g.guest.Write(row + 6, g.Get(row + 4));
  EndLoaderTick(t, g.guest, 2);
  CHECK(g.Get(row + 4) == 7 && g.Get(row + 5) == 5 && g.Get(row + 6) == 7);  // the game's matcher now finds (5, 7) here, as on the PC with the suit

  set_row(1, 5, 7, 255, 255);
  t = BeginLoaderTick(&s, g.guest, 2, true);
  g.guest.Write(row + 3, 255);  // the tick reset the row (sub_823FEB30): nothing to put back
  g.guest.Write(row + 4, 255);
  EndLoaderTick(t, g.guest, 2);
  CHECK(g.Get(row + 4) == 255);

  set_row(1, 5, 7, 4, 9);  // +5, +6 hold another fighter's (4, 9): the word 9 is not this row's to correct
  t = BeginLoaderTick(&s, g.guest, 2, true);
  EndLoaderTick(t, g.guest, 2);
  CHECK(g.Get(row + 5) == 4 && g.Get(row + 6) == 9);

  set_row(1, 5, 7, 5, 4);  // the same fighter's other model still loaded: +6 says what is there, not what this tick is after
  t = BeginLoaderTick(&s, g.guest, 2, true);
  EndLoaderTick(t, g.guest, 2);
  CHECK(g.Get(row + 5) == 5 && g.Get(row + 6) == 4);

  // Task 7c, fix 3: a cached row (5, the real file model 9), asked again for the suit 7. The swap puts 9 in +4; the tick takes the "same files"
  // shortcut (sub_823FE150, loc_823FE240: +0 becomes 11, +5 and +6 are not touched), so End rewrites +6 to 7 though the tick did not write it. That is
  // safe: the matcher sub_823FE9D0 reads +5/+6 only when +0 is 255, and the next tick (status 11, loc_823FE83C) copies +3/+4 into +5/+6 and goes idle,
  // where End puts +4 and +6 back to 7 whichever value the swap left in them, so both PCs' idle rows end (5, 7).
  set_row(0, 5, 7, 5, 9);
  t = BeginLoaderTick(&s, g.guest, 2, true);
  CHECK(t.swapped && g.Get(row + 4) == 9);
  g.guest.Write(row, 11);  // the shortcut
  EndLoaderTick(t, g.guest, 2);
  CHECK(g.Get(row) == 11 && g.Get(row + 4) == 7 && g.Get(row + 5) == 5 && g.Get(row + 6) == 7);  // +6 rewritten, +0 still not idle
  t = BeginLoaderTick(&s, g.guest, 2, true);  // the next tick: status 11 is not idle, so the swap happens again
  CHECK(t.swapped && g.Get(row + 4) == 9);
  g.guest.Write(row + 5, g.Get(row + 3));  // loc_823FE83C
  g.guest.Write(row + 6, g.Get(row + 4));
  g.guest.Write(row, 255);
  EndLoaderTick(t, g.guest, 2);
  CHECK(g.Get(row) == 255 && g.Get(row + 4) == 7 && g.Get(row + 5) == 5 && g.Get(row + 6) == 7);  // idle (5, 7), as on the PC with the suit

  // Task 7c, fix 1: the game has four rows (kLoadSlotCount). A slot past them is no row: untouched, not swapped, whatever the session says. An
  // empty-slot row is planted where slot 4 (and 5, and 255) would be, so that a missing bound shows as a swap.
  CHECK(kLoadSlotCount == 4u);  // sub_823FBE18 ticks slots 0 to 3, and the table has 4 rows: the literals below do not follow the constant
  for (const uint32_t past : {4u, 5u, 255u}) {
    const uint32_t r = kLoadSlots + past * kLoadSlotBytes;
    g.guest.Write(r, 1);
    g.guest.Write(r + 3, 5);
    g.guest.Write(r + 4, 7);
    g.guest.Write(r + 5, 5);
    g.guest.Write(r + 6, 9);
    t = BeginLoaderTick(&s, g.guest, past, true);
    CHECK(!t.swapped && g.Get(r + 4) == 7);
    EndLoaderTick(t, g.guest, past);
    CHECK(g.Get(r + 4) == 7 && g.Get(r + 6) == 9);
    // the same row asked about as slot 3 would swap: the row is what makes the difference, so the planted row is a real empty-slot row
    const uint32_t r3 = kLoadSlots + 3 * kLoadSlotBytes;
    g.guest.Write(r3, 1);
    g.guest.Write(r3 + 3, 5);
    g.guest.Write(r3 + 4, 7);
    t = BeginLoaderTick(&s, g.guest, 3, true);
    CHECK(t.swapped && g.Get(r3 + 4) == 9);
    EndLoaderTick(t, g.guest, 3);
    CHECK(g.Get(r3 + 4) == 7);
  }

  // Not swapped: every other session, an idle row, a model this PC has, a model past the records, no guard.
  const struct { uint8_t status, model; bool mixed; const GuardState* state; } quiet[] = {
      {1, 7, false, &s}, {255, 7, true, &s}, {1, 8, true, &s}, {1, 40, true, &s}, {1, 7, true, nullptr}};
  for (const auto& q : quiet) {
    set_row(q.status, 5, q.model, 255, 255);
    t = BeginLoaderTick(q.state, g.guest, 2, q.mixed);
    CHECK(!t.swapped && g.Get(row + 4) == q.model);
    g.guest.Write(row + 6, q.model);  // whatever the tick does
    EndLoaderTick(t, g.guest, 2);
    CHECK(g.Get(row + 4) == q.model && g.Get(row + 6) == q.model);
  }
}

static void TestGuardModelEdge() {
  // GuardState has no padding after `records`: the planted neighbour below sits at records[25].
  static_assert(sizeof(GuardState) == sizeof(uint32_t) * kCharCount * 9);
  struct {
    GuardState s;
    uint32_t after;  // sits right after records[24]: a read of records[25] would see this 1
  } w{{}, 1};
  w.s.records[5] = 32;
  CHECK(GuardModel(w.s, 25, 200, 4) == 200);  // 25 is not a character
  CHECK(GuardModel(w.s, 5, 31, 0) == 31);
}

// ---- Task 3: the select screen offers every suit with no change to the save ----

// VisibleCount(save_count, list_length, has_suits). The wrong versions: "always the list length" (shows 5 for a girl
// with no suits on an import that has other girls' suits) and "the save's count" (hides the suits).
static void TestVisibleCount() {
  CHECK(VisibleCount(2, 8, true) == 8);
  CHECK(VisibleCount(2, 8, false) == 2);
  CHECK(VisibleCount(8, 8, true) == 8);
  CHECK(VisibleCount(2, 5, false) == 2);  // NOT 5: a girl without suits keeps her count
  CHECK(VisibleCount(9, 8, true) == 9);   // never below the count
  CHECK(VisibleCount(0, 8, true) == 8);
  CHECK(VisibleCount(255, 8, false) == 255);
}

static const SuitCounts& NoSuits() {
  static const SuitCounts none{};
  return none;
}

// A fresh save's copy: 2 for every girl (the profile's starting counts), one row per player.
static void FillRows(FakeGuest& g, uint8_t count) {
  for (uint32_t p = 0; p < kCountCopyPlayers; ++p) {
    for (uint32_t c = 0; c < kCharCount; ++c) g.bytes[kCountCopy + p * kCountCopyRow + c] = count;
  }
  g.written.clear();
}

static void TestCountSuits() {
  FakeGuest g;
  std::vector<Suit> suits = KokoroSuits();
  for (const Suit& s : KasumiSuits()) suits.push_back(s);
  const ApplyResult r = Apply(g.guest, g.alloc, suits);
  CHECK(r.applied.size() == 8);
  const SuitCounts n = CountSuits(r.applied);
  CHECK(n[10] == 4 && n[5] == 4);
  uint32_t others = 0;
  for (uint32_t c = 0; c < kCharCount; ++c) others += (c == 10 || c == 5) ? 0u : n[c];
  CHECK(others == 0);
  CHECK(CountSuits({}) == NoSuits());
}

// The copy: a fresh save (2 each) with Kokoro's and Kasumi's suits imported. Both girls show all their costumes in every
// player's row; Ayane (charId 13, in the fixture with a normal maximum, no suit here) stays at her 2.
static void TestRaiseCountRow() {
  FakeGuest g;
  std::vector<Suit> suits = KokoroSuits();
  for (const Suit& s : KasumiSuits()) suits.push_back(s);
  const SuitCounts counts = CountSuits(Apply(g.guest, g.alloc, suits).applied);
  FillRows(g, 2);
  CHECK(g.Get(kMaxTable + 5) == 11 && g.Get(kMaxTable + 10) == 11 && g.Get(kMaxTable + 13) == 6);  // preconditions
  const uint32_t row = kCountCopy + 1 * kCountCopyRow;  // player 1
  const std::vector<Raised> raised = RaiseCountRow(g.guest, row, counts);
  CHECK(raised.size() == 2);  // exactly the two girls with suits, in charId order
  if (raised.size() == 2) {
    CHECK(raised[0].character == 5 && raised[0].save == 2 && raised[0].shows == 11 && raised[0].of == 11);
    CHECK(raised[1].character == 10 && raised[1].save == 2 && raised[1].shows == 11);
  }
  CHECK(g.Get(row + 5) == 11 && g.Get(row + 10) == 11);
  CHECK(g.Get(row + 13) == 2);  // a girl without suits: her count, NOT her 6
  CHECK(g.Get(row + 0) == 2 && g.Get(row + 24) == 2);
  // Only that row, and only those two bytes: another player's row and every byte around are as they were.
  CHECK(g.written.size() == 2 && g.written.count(row + 5) == 1 && g.written.count(row + 10) == 1);
  CHECK(g.Get(kCountCopy + 5) == 2 && g.Get(kCountCopy + 2 * kCountCopyRow + 10) == 2);
  // Nothing more to raise the second time: no write at all (the writers run every refresh).
  g.written.clear();
  CHECK(RaiseCountRow(g.guest, row, counts).empty());
  CHECK(g.written.empty());
  // A save that already earned more than the list (a count at or above the maximum) is left alone.
  g.bytes[row + 5] = 11;
  g.bytes[row + 10] = 12;
  CHECK(RaiseCountRow(g.guest, row, counts).empty());
  CHECK(g.Get(row + 10) == 12);
  // A row the game did not fill (0): not made up. A girl the writer filled with 0 stays 0 as well.
  FakeGuest unfilled;
  std::vector<Suit> some = KokoroSuits();
  const SuitCounts some_counts = CountSuits(Apply(unfilled.guest, unfilled.alloc, some).applied);
  FillRows(unfilled, 0);
  CHECK(RaiseCountRow(unfilled.guest, kCountCopy, some_counts).empty());
  CHECK(unfilled.written.empty() && unfilled.Get(kCountCopy + 10) == 0);
  // No suits anywhere: nothing is raised whatever the maxima are (the import without a girl's suits, or none).
  FakeGuest none;
  FillRows(none, 2);
  CHECK(RaiseCountRow(none.guest, kCountCopy, NoSuits()).empty());
  CHECK(none.written.empty());
}

// A box on a girl with suits: the maximum follows the box live, so the copy follows it too.
static void TestRaiseCountRowFollowsBox() {
  namespace tw = doa4::tweaks;
  FakeGuest g;
  tw::TweakPatcher patcher;
  AllBoxesOn(g, patcher);
  const ApplyResult r = Apply(g.guest, g.alloc, KokoroSuits());
  CarrySuits(g, patcher, r);
  const SuitCounts counts = CountSuits(r.applied);
  FillRows(g, 2);
  CHECK(RaiseCountRow(g.guest, kCountCopy, counts).size() == 1);
  CHECK(g.Get(kCountCopy + 10) == 13);  // the box's 9 and her 4 suits
  CHECK(patcher.Apply(g.guest, tw::kKokoroKimonos, false, AnyAddress).empty());
  FillRows(g, 2);
  CHECK(RaiseCountRow(g.guest, kCountCopy, counts).size() == 1);
  CHECK(g.Get(kCountCopy + 10) == 11);  // the box off: 7 and 4
}

// ---- Colour costumes (plan 2026-11-20, Task 4): extras before the suits, in one pass; FileLocation takes avt.afs ----

// The file table as the image holds it (read with Python from the decrypted image, 2026-11-20): archive 0 = avt.afs is files
// 914-1613 (entries 0-699, file = 914 + entry), file 913 is archive 8 entry 200, file 1614 is archive 2 entry 0.
static void TestFileLocationAvt() {
  FakeGuest g;
  // Fixture preconditions, read from the raw table: the rows below sit on the archive edges they claim.
  const auto raw = [&](uint32_t file) { return std::pair<uint32_t, uint32_t>{g.Get(kFileTable + 4 * file), g.Be16(kFileTable + 4 * file + 2)}; };
  CHECK(raw(913) == std::make_pair(8u, 200u));
  CHECK(raw(914) == std::make_pair(0u, 0u));
  CHECK(raw(1287) == std::make_pair(0u, 373u));
  CHECK(raw(1613) == std::make_pair(0u, 699u));
  CHECK(raw(1614) == std::make_pair(2u, 0u));
  ExpectFile(g, 914, "avt.afs", 0);
  ExpectFile(g, 1287, "avt.afs", 373);  // Alpha red (Task 2's entry 373)
  ExpectFile(g, 1293, "avt.afs", 379);
  ExpectFile(g, 1613, "avt.afs", 699);  // the last avt file
  ExpectNoFile(g, 1614);                // the next archive's first entry (archive 2): not avt.afs
  ExpectNoFile(g, 913);                 // the archive before (8): not avt.afs
  // The character archives as before.
  ExpectFile(g, 269, "chrone.afs", 65);
  // A suit naming an avt file stays refused (only the character archives hold suits), body or head part.
  ExpectCheck(MakeSuit(16, -1, 1287, 428, kNoPart, kNoPart, "avtbody"), "files 1287/428 are not character archive files");
  ExpectCheck(MakeSuit(16, -1, 427, 1287, kNoPart, kNoPart, "avtcat"), "files 427/1287 are not character archive files");
  ExpectCheck(MakeSuit(5, -1, 349, 350, 1287, 510, "avtpart"), "head part files 1287/510 are not character archive files");
  ExpectCheck(MakeSuit(5, -1, 349, 350, 509, 1287, "avtpcat"), "head part files 509/1287 are not character archive files");
}

// A synthetic costume table for character c: her list and variant pointers moved to free image bytes holding `var` and
// `list`, her maximum and length set to match. Her records stay the image's.
static void PokeTables(FakeGuest& g, uint32_t c, const std::vector<uint8_t>& var, const std::vector<uint8_t>& list) {
  const uint32_t var_at = 0x82F00000, list_at = 0x82F00100;
  for (size_t i = 0; i < var.size(); ++i) g.bytes[var_at + uint32_t(i)] = var[i];
  for (size_t i = 0; i < list.size(); ++i) g.bytes[list_at + uint32_t(i)] = list[i];
  PokeBe32(g, kVarTable + 4 * c, var_at);
  PokeBe32(g, kListTable + 4 * c, list_at);
  g.bytes[kMaxTable + c] = uint8_t(var.size());
  g.bytes[kLenTable + c] = uint8_t(list.size());
  g.written.clear();
}

static Extra MakeExtra(uint8_t c, uint16_t tpr, uint16_t cat, int replaces, const char* label) {
  Extra e;
  e.character = c;
  e.body_tpr = tpr;
  e.body_cat = cat;
  e.replaces = replaces;
  e.label = label;
  return e;
}

static std::vector<uint8_t> ListOf(const FakeGuest& g, uint32_t c) {
  std::vector<uint8_t> out;
  const uint32_t list = g.Be32(kListTable + 4 * c);
  for (uint32_t i = 0; i < g.Get(kLenTable + c); ++i) out.push_back(g.Get(list + i));
  return out;
}

static std::vector<uint8_t> VariantsOf(const FakeGuest& g, uint32_t c) {
  std::vector<uint8_t> out;
  const uint32_t var = g.Be32(kVarTable + 4 * c);
  for (uint32_t i = 0; i < g.Get(kMaxTable + c); ++i) out.push_back(g.Get(var + i));
  return out;
}

static bool RecordIs(const FakeGuest& g, uint32_t c, uint32_t m, uint16_t tpr, uint16_t cat, uint16_t ptpr, uint16_t pcat) {
  const uint32_t r = g.Be32(kModelTable + 8 * c + 4) + 8 * m;
  return g.Be16(r) == tpr && g.Be16(r + 2) == cat && g.Be16(r + 4) == ptpr && g.Be16(r + 6) == pcat;
}

static bool AppliedIs(const ApplyResult& r, size_t i, uint8_t c, uint32_t model, uint32_t costume, bool replaced,
                      const std::string& label) {
  if (i >= r.applied.size()) return false;
  const Applied& a = r.applied[i];
  return a.character == c && a.model == model && a.costume == costume && a.replaced == replaced && a.label == label;
}

// Alpha-152 (charId 16): red replaces COS. 2 (her retail duplicate of model 1), blue and lilac are appended.
static std::vector<Extra> AlphaExtras() {
  return {MakeExtra(16, 901, 902, 1, "alpha red"), MakeExtra(16, 903, 904, -1, "alpha blue"),
          MakeExtra(16, 905, 906, -1, "alpha lilac")};
}

static void TestExtrasAlpha() {
  FakeGuest g;
  const FakeGuest before;
  CHECK(g.Get(kMaxTable + 16) == 2 && g.Get(kLenTable + 16) == 2);  // before
  CHECK(ListOf(g, 16) == std::vector<uint8_t>({1, 1}));
  CHECK(RecordCount(g.guest, 16) == 2);
  const ApplyResult r = Apply(g.guest, g.alloc, AlphaExtras(), {});
  CHECK(r.errors.empty() && r.refused.empty());
  CHECK(ListOf(g, 16) == std::vector<uint8_t>({1, 2, 3, 4}));  // vanilla, red, blue, lilac
  CHECK(VariantsOf(g, 16) == std::vector<uint8_t>({1, 1, 1, 1}));
  CHECK(g.Get(kMaxTable + 16) == 4 && g.Get(kLenTable + 16) == 4);  // NOT 5: the replacement adds no costume
  CHECK(r.guard.records[16] == 5);
  CHECK(RecordIs(g, 16, 0, 425, 426, 0xFFFF, 0xFFFF));
  CHECK(RecordIs(g, 16, 1, 427, 428, 0xFFFF, 0xFFFF));  // vanilla's record is NOT overwritten by red
  CHECK(RecordIs(g, 16, 2, 901, 902, 0xFFFF, 0xFFFF));
  CHECK(RecordIs(g, 16, 3, 903, 904, 0xFFFF, 0xFFFF));
  CHECK(RecordIs(g, 16, 4, 905, 906, 0xFFFF, 0xFFFF));
  CHECK(r.applied.size() == 3);
  CHECK(AppliedIs(r, 0, 16, 2, 1, true, "alpha red"));
  CHECK(AppliedIs(r, 1, 16, 3, 2, false, "alpha blue"));
  CHECK(AppliedIs(r, 2, 16, 4, 3, false, "alpha lilac"));
  // R253: red's `before` is the model COS. 2's list entry held before Apply (1); the appended ones have none
  CHECK(r.applied.size() == 3 && r.applied[0].before == 1 && r.applied[1].before == -1 && r.applied[2].before == -1);
  CHECK(CountSuits(r.applied)[16] == 2);  // the save's own maximum stays retail: 4 - 2 = 2
  CHECK(GameLookup(g, 16, 0, 0) == 1 && GameLookup(g, 16, 1, 0) == 2 && GameLookup(g, 16, 3, 0) == 4);
  // The image's blocks are left alone, and nobody else's tables move.
  CHECK(ListOf(before, 16) == std::vector<uint8_t>({1, 1}) && g.Get(before.Be32(kListTable + 4 * 16) + 1) == 1);
  bool others = true;
  for (uint32_t c = 0; c < kCharCount; ++c) {
    if (c == 16) continue;
    others = others && g.Be32(kListTable + 4 * c) == before.Be32(kListTable + 4 * c) &&
             g.Be32(kModelTable + 8 * c + 4) == before.Be32(kModelTable + 8 * c + 4) &&
             g.Get(kMaxTable + c) == before.Get(kMaxTable + c);
  }
  CHECK(others);
}

// Spartan-458 (charId 18): four appended slots (COS. 8-11).
static std::vector<Extra> SpartanExtras() {
  return {MakeExtra(18, 911, 912, -1, "spartan h3 red"), MakeExtra(18, 913, 914, -1, "spartan h3 blue"),
          MakeExtra(18, 915, 916, -1, "spartan h2 orange"), MakeExtra(18, 917, 918, -1, "spartan h2 cyan")};
}

static void TestExtrasSpartan() {
  FakeGuest g;
  const FakeGuest before;
  const uint32_t old_records = g.Be32(kModelTable + 8 * 18 + 4);
  CHECK(g.Get(kMaxTable + 18) == 7 && g.Get(kLenTable + 18) == 7 && RecordCount(g.guest, 18) == 8);  // before
  const ApplyResult r = Apply(g.guest, g.alloc, SpartanExtras(), {});
  CHECK(r.errors.empty() && r.refused.empty());
  CHECK(ListOf(g, 18) == std::vector<uint8_t>({0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 11}));
  CHECK(g.Get(kMaxTable + 18) == 11 && g.Get(kLenTable + 18) == 11);
  CHECK(r.guard.records[18] == 12);
  const uint32_t records = g.Be32(kModelTable + 8 * 18 + 4);
  bool same = records != old_records;
  for (uint32_t i = 0; i < 8 * 8; ++i) same = same && g.Get(records + i) == before.Get(old_records + i);
  CHECK(same);  // records 0-7 byte-equal to the image's
  for (uint32_t j = 0; j < 4; ++j) {
    CHECK(RecordIs(g, 18, 8 + j, uint16_t(911 + 2 * j), uint16_t(912 + 2 * j), 0xFFFF, 0xFFFF));
    CHECK(AppliedIs(r, j, 18, 8 + j, 7 + j, false, SpartanExtras()[j].label));
  }
  CHECK(CountSuits(r.applied)[18] == 4);
}

static std::vector<Suit> SpartanSuits(int n) {
  std::vector<Suit> out;
  for (int j = 0; j < n; ++j) {
    out.push_back(MakeSuit(18, -1, uint16_t(951 + 2 * j), uint16_t(952 + 2 * j), kNoPart, kNoPart,
                           ("vsp_" + std::to_string(j)).c_str()));
  }
  return out;
}

// Extras first, then her suits, in the same pass: the suits come after the extras in the list and the costume numbers.
static void TestExtrasThenSuits() {
  FakeGuest g;
  const ApplyResult r = Apply(g.guest, g.alloc, SpartanExtras(), SpartanSuits(3));
  CHECK(r.errors.empty() && r.refused.empty());
  CHECK(ListOf(g, 18) == std::vector<uint8_t>({0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12, 13, 14}));
  CHECK(g.Get(kMaxTable + 18) == 14 && g.Get(kLenTable + 18) == 14 && r.guard.records[18] == 15);
  CHECK(r.applied.size() == 7);
  for (uint32_t j = 0; j < 3; ++j) {
    CHECK(AppliedIs(r, 4 + j, 18, 12 + j, 11 + j, false, "vsp_" + std::to_string(j) + " c0"));  // costumes 11, 12, 13
    CHECK(RecordIs(g, 18, 12 + j, uint16_t(951 + 2 * j), uint16_t(952 + 2 * j), kNoPart, kNoPart));
  }
  CHECK(AppliedIs(r, 0, 18, 8, 7, false, "spartan h3 red"));
  CHECK(CountSuits(r.applied)[18] == 7);
}

// The limits count extras and suits together; a suit past one is refused by name and the extras stay.
static void TestExtrasLimit() {
  {  // At 255 (Task 9) Spartan's RECORD limit fires first: her 8 records + 4 extras + n appended suits <= 255 gives n <= 243,
     // while max 7 + 4 + n and len (= max) reach 255 only at n = 244. So 244 suits: the 244th would be record 256, and its
     // costume number 254 (max 255) would still fit: only the record limit refuses it.
    FakeGuest g;
    const std::vector<Suit> suits = SpartanSuits(244);
    CHECK(RecordCount(g.guest, 18) + SpartanExtras().size() + suits.size() == 256);  // past the record limit by one
    CHECK(g.Get(kMaxTable + 18) + SpartanExtras().size() + suits.size() == 255);      // not past the costume limit
    const ApplyResult r = Apply(g.guest, g.alloc, SpartanExtras(), suits);
    CHECK(r.applied.size() == 247);
    CHECK(r.refused.size() == 1 && r.refused.count("vsp_243 c0") == 1);  // the 244th suit
    CHECK(r.errors.size() == 1 && r.errors[0].find("vsp_243 c0") != std::string::npos);
    CHECK(g.Get(kMaxTable + 18) == 254 && g.Get(kLenTable + 18) == 254 && r.guard.records[18] == 255);
    uint32_t extras_in = 0;
    for (const Applied& a : r.applied) extras_in += a.label.rfind("spartan ", 0) == 0 ? 1u : 0u;
    CHECK(extras_in == 4);  // every extra in
    // The accept edge: 243 suits make exactly 255 records.
    FakeGuest h;
    const ApplyResult r6 = Apply(h.guest, h.alloc, SpartanExtras(), SpartanSuits(243));
    CHECK(r6.applied.size() == 247 && r6.refused.empty() && h.Get(kMaxTable + 18) == 254 && r6.guard.records[18] == 255);
  }
  {  // A replacement adds no costume, so it does not count toward 17: Alpha 2 + red (replaces) + 15 appended suits = 17.
    FakeGuest g;
    std::vector<Suit> suits;
    for (int j = 0; j < 15; ++j) suits.push_back(MakeSuit(16, -1, uint16_t(951 + 2 * j), uint16_t(952 + 2 * j), kNoPart, kNoPart, "va"));
    const ApplyResult r = Apply(g.guest, g.alloc, {AlphaExtras()[0]}, suits);
    CHECK(r.applied.size() == 16 && r.refused.empty() && g.Get(kMaxTable + 16) == 17 && g.Get(kLenTable + 16) == 17);
  }
  {  // 255 records: every extra appends one, replacing or not. Char 24's block poked to 253 records.
    FakeGuest g;
    PokeBe32(g, kModelTable + 4, 0x82C5E720 + 8 * 253);  // char 0's block above char 24's (as TestApplyRefusals)
    CHECK(RecordCount(g.guest, 24) == 253);              // precondition
    const std::vector<Suit> suits = {MakeSuit(24, -1, 503, 504, kNoPart, kNoPart, "c24a"),
                                     MakeSuit(24, -1, 503, 504, kNoPart, kNoPart, "c24b")};
    const ApplyResult r = Apply(g.guest, g.alloc, {MakeExtra(24, 901, 902, 1, "c24 extra")}, suits);
    CHECK(r.applied.size() == 2 && AppliedIs(r, 0, 24, 253, 1, true, "c24 extra") && AppliedIs(r, 1, 24, 254, 3, false, "c24a c0"));
    CHECK(r.refused.size() == 1 && r.refused.count("c24b c0") == 1);  // m255 would mean "none"
    CHECK(r.guard.records[24] == 255);
  }
  for (uint32_t blocks : {254u, 255u}) {  // A replacing extra needs a record too: m254 is the last one it may take.
    FakeGuest g;
    PokeBe32(g, kModelTable + 4, 0x82C5E720 + 8 * blocks);
    CHECK(RecordCount(g.guest, 24) == blocks);  // precondition
    const ApplyResult r = Apply(g.guest, g.alloc, {MakeExtra(24, 901, 902, 1, "c24 red")}, {});
    if (blocks == 254) {
      CHECK(r.refused.empty() && AppliedIs(r, 0, 24, 254, 1, true, "c24 red") && r.guard.records[24] == 255);
    } else {
      CHECK(r.applied.empty() && r.refused.count("c24 red") == 1 && g.written.empty());
    }
  }
  {  // An appending extra past a limit is refused by name too: 254 records take one more, not two.
    FakeGuest g;
    PokeBe32(g, kModelTable + 4, 0x82C5E720 + 8 * 254);
    CHECK(RecordCount(g.guest, 24) == 254);  // precondition
    const ApplyResult r =
        Apply(g.guest, g.alloc, {MakeExtra(24, 901, 902, -1, "c24 one"), MakeExtra(24, 903, 904, -1, "c24 two")}, {});
    CHECK(r.applied.size() == 1 && AppliedIs(r, 0, 24, 254, 3, false, "c24 one"));
    CHECK(r.refused.size() == 1 && r.refused.count("c24 two") == 1);
  }
  {  // Extras only, at 255: Spartan's 8 records + 247 appending extras = 255 fit, the 248th is refused by name by the record
     // limit alone (its costume would be her 255th: max 7 + 248 = 255 still fits).
    FakeGuest g;
    std::vector<Extra> extras;
    for (int j = 0; j < 248; ++j) {
      extras.push_back(MakeExtra(18, uint16_t(961 + 2 * j), uint16_t(962 + 2 * j), -1, ("x" + std::to_string(j)).c_str()));
    }
    CHECK(g.Get(kMaxTable + 18) + extras.size() == 255 && RecordCount(g.guest, 18) + extras.size() == 256);  // precondition
    const ApplyResult r = Apply(g.guest, g.alloc, extras, {});
    CHECK(r.applied.size() == 247 && r.refused.size() == 1 && r.refused.count("x247") == 1);
    CHECK(g.Get(kMaxTable + 18) == 254 && g.Get(kLenTable + 18) == 254 && r.guard.records[18] == 255);
  }
}

// Lei Fang's list holds 70 entries for her 7 costumes (Task 1 Q3), so the LIST LENGTH is her limit: 255 - 70 = 185
// appended costumes fit, the 186th is refused by name. The other two limits cannot fire there: max 7 + 186 = 193 <= 255,
// records 48 + 186 = 234 <= 255. La Mariposa (len 20 for 5, records 10; census C12) the same way: 235 fit (records
// 10 + 236 = 246, max 5 + 236 = 241). Both read live from the image and asserted first.
static void TestListLengthLimit() {
  struct Row {
    uint8_t c;
    uint32_t len, max, records;
    const char* design;
  };
  for (const Row& row : {Row{12, 70, 7, 48, "vlf_"}, Row{15, 20, 5, 10, "vlm_"}}) {
    FakeGuest g;
    CHECK(g.Get(kLenTable + row.c) == row.len && g.Get(kMaxTable + row.c) == row.max);  // Task 1 Q3's figures, live
    CHECK(RecordCount(g.guest, row.c) == row.records);
    const uint32_t fit = 255 - row.len;
    std::vector<Suit> suits;
    for (uint32_t j = 0; j <= fit; ++j) {
      suits.push_back(MakeSuit(row.c, -1, uint16_t(300 + j), uint16_t(301 + j), kNoPart, kNoPart,
                               (row.design + std::to_string(j)).c_str()));
    }
    CHECK(row.max + suits.size() <= 255 && row.records + suits.size() <= 255);  // only the list length can fire
    const ApplyResult r = Apply(g.guest, g.alloc, suits);
    CHECK(g.Get(kLenTable + row.c) == 255);  // the fixture is at the limit
    CHECK(r.applied.size() == fit);
    const std::string last = row.design + std::to_string(fit) + " c0";
    CHECK(r.refused.size() == 1 && r.refused.count(last) == 1);
    CHECK(r.errors.size() == 1 && r.errors[0].find("too many costumes (at most 255)") != std::string::npos);
    CHECK(g.Get(kMaxTable + row.c) == row.max + fit && r.guard.records[row.c] == row.records + fit);
    CHECK(GameLookup(g, row.c, row.max + fit - 1, 0) == row.records + fit - 1);  // her last costume is the last append
  }
}

// The record limit alone: char 24's block poked to 250 records (char 0's block above it, as TestExtrasLimit). Six appended
// suits: records 250 + 5 = 255 fit (model 254 is the last index; 255 means "none"), the 6th would be record 256. Her max
// 3 + 6 = 9 and len 3 + 6 = 9 cannot fire.
static void TestRecordLimit250() {
  FakeGuest g;
  PokeBe32(g, kModelTable + 4, 0x82C5E720 + 8 * 250);
  CHECK(RecordCount(g.guest, 24) == 250);                             // precondition
  CHECK(g.Get(kMaxTable + 24) == 3 && g.Get(kLenTable + 24) == 3);  // precondition
  std::vector<Suit> suits;
  for (int j = 0; j < 6; ++j) suits.push_back(MakeSuit(24, -1, uint16_t(503 + j), 504, kNoPart, kNoPart, ("c24_" + std::to_string(j)).c_str()));
  const ApplyResult r = Apply(g.guest, g.alloc, suits);
  CHECK(r.applied.size() == 5 && r.refused.size() == 1 && r.refused.count("c24_5 c0") == 1);
  CHECK(r.guard.records[24] == 255 && g.Get(kMaxTable + 24) == 8);
  CHECK(AppliedIs(r, 4, 24, 254, 7, false, "c24_4 c0"));
}

// Format 1 duplicate labels in one source (Task 4 ruling Q4.2; pinned at BASE c157714, np_runs/d2u2/t4/logs/pin_base.log):
// two library rows of one source with one label, the first accepted and the second refused by the record limit. The app
// (dead_or_alive_4_app.h, the "[doa4][LIBRARY] {}/{} refused" loop) looks each row up in `refused`: at BASE by label, so
// BOTH rows read as refused. Keyed by source/label the two rows share the key, so the result must stay the same.
// After Task 4 the app looks each row up by KeyOf(row) (the row's key, "s/dup" for both here); the pinned result is BASE's.
static std::string FlaggedRows(const ApplyResult& r, const std::vector<Extra>& rows) {
  std::string out;
  for (const Extra& e : rows) out += r.refused.count(KeyOf(e)) ? '1' : '0';
  return out;
}

static void TestFormat1DuplicateLabels() {
  FakeGuest g;
  PokeBe32(g, kModelTable + 4, 0x82C5E720 + 8 * 254);
  CHECK(RecordCount(g.guest, 24) == 254);  // precondition: one record left
  std::vector<Extra> rows = {MakeExtra(24, 901, 902, -1, "dup"), MakeExtra(24, 903, 904, -1, "dup")};
  rows[0].key = rows[1].key = "s/dup";
  const ApplyResult r = Apply(g.guest, g.alloc, rows, {});
  std::printf("PIN format1 dup: flagged=%s applied=%zu refused=%zu errors=%zu\n", FlaggedRows(r, rows).c_str(),
              r.applied.size(), r.refused.size(), r.errors.size());
  CHECK(FlaggedRows(r, rows) == "11");
  CHECK(r.applied.size() == 1 && AppliedIs(r, 0, 24, 254, 3, false, "dup"));
  CHECK(r.refused.size() == 1 && r.errors.size() == 1 &&
        r.errors[0] == "charId 24: dup: too many costumes (at most 255); not added");
}

// ---- format 2 outfits (Task 4): U x R records per list entry -----------------------------------------------------------

// An outfit row of `n` records: record v = {base + 2v, base + 2v + 1, 0x4000 + v, 0x5000 + v}; record 0 also in the fields.
static Extra OutfitExtra(uint8_t c, const std::string& label, const std::string& key, uint32_t n, uint16_t base) {
  Extra e = MakeExtra(c, base, uint16_t(base + 1), -1, label.c_str());
  e.key = key;
  for (uint32_t v = 0; v < n; ++v) {
    e.records.push_back({uint16_t(base + 2 * v), uint16_t(base + 2 * v + 1), uint16_t(0x4000 + v), uint16_t(0x5000 + v)});
  }
  e.part_tpr = 0x4000;
  e.part_cat = 0x5000;
  return e;
}

// v2_records_fold: an outfit of U x R = 4 (U 2, R 2) is one list entry with 4 variants: records count..count+3 in variant
// order, list bytes the same models, var byte 4, len += 4, max += 1; the lookup gives record count + v for variant v; one
// Applied (first model, variants 4); the guard and TableBytes cover all 4 records.
static void TestV2RecordsFold() {
  FakeGuest g;
  const uint32_t c = 18;  // Spartan: 8 records, max 7, len 7
  CHECK(RecordCount(g.guest, c) == 8 && g.Get(kMaxTable + c) == 7 && g.Get(kLenTable + c) == 7);  // precondition
  const Extra o = OutfitExtra(uint8_t(c), "fold", "d/fold", 4, 0x6100);
  const Extra after = OutfitExtra(uint8_t(c), "after", "d/after", 1, 0x6200);
  const ApplyResult r = Apply(g.guest, g.alloc, {o, after}, {});
  CHECK(r.errors.empty() && r.refused.empty());
  CHECK(r.applied.size() == 2);
  if (r.applied.size() != 2) return;
  CHECK(AppliedIs(r, 0, uint8_t(c), 8, 7, false, "fold") && r.applied[0].variants == 4);
  CHECK(AppliedIs(r, 1, uint8_t(c), 12, 8, false, "after") && r.applied[1].variants == 1);
  for (uint32_t v = 0; v < 4; ++v) {
    CHECK(RecordIs(g, c, 8 + v, uint16_t(0x6100 + 2 * v), uint16_t(0x6101 + 2 * v), uint16_t(0x4000 + v), uint16_t(0x5000 + v)));
    CHECK(GameLookup(g, c, 7, v) == 8 + v);
  }
  CHECK(RecordIs(g, c, 12, 0x6200, 0x6201, 0x4000, 0x5000) && GameLookup(g, c, 8, 0) == 12);
  CHECK(g.Get(kLenTable + c) == 12 && g.Get(kMaxTable + c) == 9);
  const std::vector<uint8_t> var = VariantsOf(g, c), list = ListOf(g, c);
  CHECK(var.size() == 9 && var[7] == 4 && var[8] == 1);
  CHECK(list.size() == 12 && list[7] == 8 && list[8] == 9 && list[9] == 10 && list[10] == 11 && list[11] == 12);
  CHECK(r.guard.records[c] == 13);
  // TableBytes reads state.records[c] records: the last outfit record's 8 bytes are in it, and a guard one short leaves
  // exactly 8 bytes out.
  GuardState shorter = r.guard;
  shorter.records[c] = 12;
  CHECK(TableBytes(g.guest, r.guard).size() == TableBytes(g.guest, shorter).size() + 8);
  // The counts: one costume per outfit (CountSuits), and its (first model, variant count) for CarrySuits.
  CHECK(CountSuits(r.applied)[c] == 2);
  const auto models = AppendedModels(r.applied);
  const auto variants = AppendedVariants(r.applied);
  CHECK(models.count(c) == 1 && models.at(c) == (std::vector<uint8_t>{8, 12}));
  CHECK(variants.count(c) == 1 && variants.at(c) == (std::vector<uint8_t>{4, 1}));
}

// v2_len_limit_counts_variants: Lei Fang (len 70, max 7, records 48) brought to len 250 by 180 one-record extras; then an
// outfit of 8 or 6 records is refused by the LIST LENGTH (250 + 6 > 255) and one of 5 accepted (250 + 5 = 255). Only the
// len limit can fire: max 187 + 1 <= 255, records 228 + 8 <= 255 (asserted). Then three outfits of 64: the third would
// make len 70 + 192 = 262 (counting list entries instead of records would accept it: 70 + 2 + 64 = 136).
static void TestV2LenLimitCountsVariants() {
  const uint8_t c = 12;
  for (const uint32_t n : {8u, 6u, 5u}) {
    FakeGuest g;
    CHECK(g.Get(kLenTable + c) == 70 && g.Get(kMaxTable + c) == 7 && RecordCount(g.guest, c) == 48);  // precondition
    std::vector<Extra> extras;
    for (int j = 0; j < 180; ++j) extras.push_back(MakeExtra(c, uint16_t(2000 + 2 * j), uint16_t(2001 + 2 * j), -1, ("one" + std::to_string(j)).c_str()));
    extras.push_back(OutfitExtra(c, "lf", "d/lf", n, 0x6300));
    CHECK(7 + 180 + 1 <= 255 && 48 + 180 + n <= 255);  // precondition: only the len limit can fire
    const ApplyResult r = Apply(g.guest, g.alloc, extras, {});
    if (n > 5) {
      CHECK(r.applied.size() == 180 && r.refused.size() == 1 && r.refused.count("d/lf") == 1 && r.refused.count("lf") == 0);
      CHECK(r.errors.size() == 1 && r.errors[0] == "charId 12: lf: too many costumes (at most 255); not added");
      CHECK(g.Get(kLenTable + c) == 250 && g.Get(kMaxTable + c) == 187 && r.guard.records[c] == 228);
    } else {
      CHECK(r.applied.size() == 181 && r.refused.empty());
      CHECK(g.Get(kLenTable + c) == 255 && g.Get(kMaxTable + c) == 188 && r.guard.records[c] == 233);
    }
  }
  {
    FakeGuest g;
    const std::vector<Extra> extras = {OutfitExtra(c, "w1", "d/w1", 64, 0x7000), OutfitExtra(c, "w2", "d/w2", 64, 0x7100),
                                       OutfitExtra(c, "w3", "d/w3", 64, 0x7200)};
    CHECK(48 + 3 * 64 <= 255 && 7 + 3 <= 255);  // precondition: records and costumes fit all three
    const ApplyResult r = Apply(g.guest, g.alloc, extras, {});
    CHECK(r.applied.size() == 2 && r.refused.size() == 1 && r.refused.count("d/w3") == 1);
    CHECK(g.Get(kLenTable + c) == 198 && g.Get(kMaxTable + c) == 9 && r.guard.records[c] == 176);
  }
}

// v2_records_limit: Bayman (char 24) poked to 251 records, max 3 and len 3 far from theirs: an outfit of 4 lands exactly
// on 255 records (models 251..254) and is accepted; one of 5 is refused by the record limit, taking nothing.
static void TestV2RecordsLimit() {
  for (const uint32_t n : {4u, 5u}) {
    FakeGuest g;
    PokeBe32(g, kModelTable + 4, 0x82C5E720 + 8 * 251);
    CHECK(RecordCount(g.guest, 24) == 251 && g.Get(kMaxTable + 24) == 3 && g.Get(kLenTable + 24) == 3);  // precondition
    const ApplyResult r = Apply(g.guest, g.alloc, {OutfitExtra(24, "by", "d/by", n, 0x6400)}, {});
    if (n == 4) {
      CHECK(r.refused.empty() && r.applied.size() == 1 && AppliedIs(r, 0, 24, 251, 3, false, "by") && r.applied[0].variants == 4);
      CHECK(r.guard.records[24] == 255 && g.Get(kLenTable + 24) == 7 && g.Get(kMaxTable + 24) == 4);
      CHECK(RecordIs(g, 24, 254, 0x6406, 0x6407, 0x4003, 0x5003));
    } else {
      CHECK(r.applied.empty() && r.refused.size() == 1 && r.refused.count("d/by") == 1);
      CHECK(r.errors.size() == 1 && r.errors[0] == "charId 24: by: too many costumes (at most 255); not added");
      CHECK(g.written.empty());
    }
  }
}

// same_label_two_sources_distinct (Apply half): two rows labelled "same" from sources a and b; at 254 records the first
// takes the last record and the second is refused: refused holds "b/same" only, and each Applied carries its row's key.
static void TestSameLabelTwoSourcesDistinct() {
  FakeGuest g;
  PokeBe32(g, kModelTable + 4, 0x82C5E720 + 8 * 254);
  CHECK(RecordCount(g.guest, 24) == 254);  // precondition
  std::vector<Extra> rows = {MakeExtra(24, 901, 902, -1, "same"), MakeExtra(24, 903, 904, -1, "same")};
  rows[0].key = "a/same";
  rows[1].key = "b/same";
  const ApplyResult r = Apply(g.guest, g.alloc, rows, {});
  CHECK(r.refused.size() == 1 && r.refused.count("b/same") == 1 && r.refused.count("a/same") == 0 &&
        r.refused.count("same") == 0);
  CHECK(r.applied.size() == 1 && r.applied[0].key == "a/same" && r.applied[0].label == "same");
  CHECK(r.errors.size() == 1 && r.errors[0] == "charId 24: same: too many costumes (at most 255); not added");
  CHECK(FlaggedRows(r, rows) == "01");
  // A colour slot (key empty) keys by its label, as before.
  Extra slot = MakeExtra(24, 905, 906, -1, "colour x");
  CHECK(KeyOf(slot) == "colour x" && KeyOf(rows[1]) == "b/same");
  // The app's swimsuit status asks by label: the refused row's reason, never an accepted row's.
  const std::string* why = RefusedLabel(r, rows, "same");
  CHECK(why && *why == "too many costumes (at most 255); not added");
  CHECK(RefusedLabel(r, rows, "other") == nullptr);
}

// Bayman's block (char 24) is the last: RecordCount gives 0. The bounded count ends it at the model table's start
// (0x82C5E738): 3 records (census C16). Every other character's equals RecordCount.
static void TestRecordCountBounded() {
  FakeGuest g;
  CHECK(RecordCount(g.guest, 24) == 0);  // the unbounded count does not know
  CHECK(RecordCountBounded(g.guest, 24) == 3);
  bool same = true;
  for (uint32_t c = 0; c < 24; ++c) same = same && RecordCountBounded(g.guest, c) == RecordCount(g.guest, c);
  CHECK(same);
  CHECK(RecordCountBounded(g.guest, 25) == 0);
  FakeGuest h;  // a block moved to the heap: no count, as RecordCount
  Apply(h.guest, h.alloc, {MakeSuit(5, -1, 349, 350, 509, 510, "vks_hn_i")});
  CHECK(RecordCountBounded(h.guest, 5) == 0);
}

// Task 10, ruling C64: the library path counts a character's records with RecordCountBounded (Apply's
// `bounded_records`). Bayman's block (charId 24) is the last: RecordCount gives 0, so the match path's Apply cannot
// count his records and adds nothing for him; the bounded count ends his block at the model table (3 records), so a
// library row for him appends model 3 after his three. Another character is the same either way.
static void TestApplyBoundedRecords() {
  const Extra lib{24, 1640, 1641, -1, "lib24", 0xFFFF, 0xFFFF};
  {
    FakeGuest g;
    CHECK(RecordCount(g.guest, 24) == 0 && RecordCountBounded(g.guest, 24) == 3);  // precondition
    CHECK(g.Get(kMaxTable + 24) == 3);                                              // precondition
    const ApplyResult r = Apply(g.guest, g.alloc, {lib}, {}, kMaxCostumesLimit, true);
    CHECK(r.errors.empty() && r.refused.empty());
    CHECK(r.applied.size() == 1 && AppliedIs(r, 0, 24, 3, 3, false, "lib24"));
    CHECK(r.guard.records[24] == 4 && g.Get(kMaxTable + 24) == 4);
    const uint32_t block = g.guest.ReadBe32(kModelTable + 8 * 24 + 4);
    CHECK(block != 0x82C5E720 && g.Be16(block + 8 * 3) == 1640 && g.Be16(block + 8 * 3 + 2) == 1641);
    CHECK(g.Be16(block) == 503 && g.Be16(block + 8 * 2 + 2) == 508);  // his three records copied
  }
  {
    FakeGuest g;  // the default (the match path): RecordCount, which gives 0 for him
    const ApplyResult r = Apply(g.guest, g.alloc, {lib}, {});
    CHECK(r.applied.empty() && r.errors.size() == 1 &&
          r.errors[0].find("her model records cannot be counted") != std::string::npos);
    CHECK(g.guest.ReadBe32(kModelTable + 8 * 24 + 4) == 0x82C5E720 && g.Get(kMaxTable + 24) == 3);
  }
  {
    const Extra kasumi{5, 1640, 1641, -1, "lib5", 1642, 1643};
    FakeGuest a, b;
    const ApplyResult ra = Apply(a.guest, a.alloc, {kasumi}, {}, kMaxCostumesLimit, true);
    const ApplyResult rb = Apply(b.guest, b.alloc, {kasumi}, {});
    CHECK(ra.applied.size() == 1 && SameApplied(ra.applied, rb.applied) && ra.guard.records == rb.guard.records);
    CHECK(a.bytes == b.bytes);
  }
}

// A library costume's record carries its head part (Extra::part_tpr/part_cat); a colour slot's keeps 0xFFFF, 0xFFFF.
static void TestExtraPartWords() {
  FakeGuest g;
  Extra lib = MakeExtra(5, 269, 270, -1, "lib kasumi");
  lib.part_tpr = 509;
  lib.part_cat = 510;
  const ApplyResult r = Apply(g.guest, g.alloc, {lib, MakeExtra(5, 271, 272, -1, "colour kasumi")}, {});
  CHECK(r.applied.size() == 2 && r.refused.empty());
  CHECK(RecordIs(g, 5, 31, 269, 270, 509, 510));
  CHECK(RecordIs(g, 5, 32, 271, 272, 0xFFFF, 0xFFFF));
}

static void TestReplaceRefusals() {
  {  // replaces = max (2 for Alpha, even after an earlier append in the same pass) and replaces = -2: refused by name.
    FakeGuest g;
    const std::vector<Extra> extras = {MakeExtra(16, 903, 904, -1, "blue"), MakeExtra(16, 921, 922, 2, "at max"),
                                       MakeExtra(16, 923, 924, -2, "minus two"), MakeExtra(16, 905, 906, -1, "lilac")};
    const ApplyResult r = Apply(g.guest, g.alloc, extras, {});
    CHECK(r.refused.size() == 2 && r.refused.count("at max") == 1 && r.refused.count("minus two") == 1);
    CHECK(r.errors.size() == 2);
    CHECK(r.applied.size() == 2 && AppliedIs(r, 0, 16, 2, 2, false, "blue") && AppliedIs(r, 1, 16, 3, 3, false, "lilac"));
    CHECK(r.guard.records[16] == 2 + 2);  // the refused ones add no record
    CHECK(ListOf(g, 16) == std::vector<uint8_t>({1, 1, 2, 3}) && g.Get(kMaxTable + 16) == 4);
  }
  {  // A costume with 2 variants cannot be replaced (synthetic table: var [2, 1, 1], list [0x21, 0x22, 0x23, 0x24]).
    FakeGuest g;
    PokeTables(g, 16, {2, 1, 1}, {0x21, 0x22, 0x23, 0x24});
    const ApplyResult r =
        Apply(g.guest, g.alloc, {MakeExtra(16, 921, 922, 0, "two variants"), MakeExtra(16, 903, 904, -1, "blue")}, {});
    CHECK(r.refused.size() == 1 && r.refused.count("two variants") == 1);
    CHECK(r.applied.size() == 1 && AppliedIs(r, 0, 16, 2, 3, false, "blue"));
    CHECK(r.guard.records[16] == 3);
    CHECK(ListOf(g, 16) == std::vector<uint8_t>({0x21, 0x22, 0x23, 0x24, 2}));
  }
  {  // replaces = max is refused by the costume range itself, even where the bytes past her variants and list would let
     // the variant and index checks pass (poked: var [1, 1, 1] with max 2, list of 3).
    FakeGuest g;
    PokeTables(g, 16, {1, 1, 1}, {0x21, 0x22, 0x23});
    g.bytes[kMaxTable + 16] = 2;
    const ApplyResult r = Apply(g.guest, g.alloc, {MakeExtra(16, 921, 922, 2, "at max")}, {});
    CHECK(r.refused.size() == 1 && r.refused.count("at max") == 1 && r.applied.empty() && g.written.empty());
  }
  {  // The index past her list (a table whose length is short of its variants): refused, nothing written past the list.
    FakeGuest g;
    PokeTables(g, 16, {1, 1}, {0x21});
    const ApplyResult r = Apply(g.guest, g.alloc, {MakeExtra(16, 921, 922, 1, "past the list")}, {});
    CHECK(r.refused.size() == 1 && r.refused.count("past the list") == 1 && r.applied.empty());
    CHECK(g.written.empty());
  }
  {  // A second extra replacing the same costume in one pass is refused (the first keeps it).
    FakeGuest g;
    const ApplyResult r =
        Apply(g.guest, g.alloc, {MakeExtra(16, 901, 902, 1, "red"), MakeExtra(16, 931, 932, 1, "red again")}, {});
    CHECK(r.refused.size() == 1 && r.refused.count("red again") == 1);
    CHECK(r.applied.size() == 1 && AppliedIs(r, 0, 16, 2, 1, true, "red"));
    CHECK(ListOf(g, 16) == std::vector<uint8_t>({1, 2}) && r.guard.records[16] == 3 && g.Get(kMaxTable + 16) == 2);
  }
}

// P1 F3: the replacement's list index is sum(var[0..replaces)), not `replaces`: on var [2, 1, 1] costume 1 starts at index 2.
static void TestReplaceAfterMultiVariant() {
  FakeGuest g;
  PokeTables(g, 16, {2, 1, 1}, {0x21, 0x22, 0x23, 0x24});
  CHECK(g.Get(kMaxTable + 16) == 3 && g.Get(kLenTable + 16) == 4);  // precondition
  const ApplyResult r = Apply(g.guest, g.alloc, {MakeExtra(16, 901, 902, 1, "red")}, {});
  CHECK(r.errors.empty() && AppliedIs(r, 0, 16, 2, 1, true, "red"));
  // R253: `before` is the entry at the index it took (2 = var[0]), as the list held it: 0x23; not list[replaces] (0x22),
  // not list[0] (0x21), not the new model (2)
  CHECK(!r.applied.empty() && r.applied[0].before == 0x23);
  const std::vector<uint8_t> list = ListOf(g, 16);
  CHECK(list == std::vector<uint8_t>({0x21, 0x22, 2, 0x24}));     // index 2 = var[0]
  CHECK(list != std::vector<uint8_t>({0x21, 2, 0x23, 0x24}));     // NOT index 1 = replaces
  CHECK(VariantsOf(g, 16) == std::vector<uint8_t>({2, 1, 1}));
  CHECK(g.Get(kMaxTable + 16) == 3 && g.Get(kLenTable + 16) == 4);
  CHECK(GameLookup(g, 16, 1, 0) == 2 && GameLookup(g, 16, 0, 1) == 0x22);
}

// Models are numbered in the extras' input order, whether they replace or append.
static void TestExtrasInputOrder() {
  FakeGuest g;
  const std::vector<Extra> extras = {AlphaExtras()[1], AlphaExtras()[0], AlphaExtras()[2]};  // blue, red, lilac
  const ApplyResult r = Apply(g.guest, g.alloc, extras, {});
  CHECK(r.errors.empty() && r.applied.size() == 3);
  CHECK(AppliedIs(r, 0, 16, 2, 2, false, "alpha blue") && AppliedIs(r, 1, 16, 3, 1, true, "alpha red") &&
        AppliedIs(r, 2, 16, 4, 3, false, "alpha lilac"));
  CHECK(ListOf(g, 16) == std::vector<uint8_t>({1, 3, 2, 4}));
  CHECK(RecordIs(g, 16, 2, 903, 904, 0xFFFF, 0xFFFF) && RecordIs(g, 16, 3, 901, 902, 0xFFFF, 0xFFFF));
}

// Design 5.4: after a block moved, RecordCount gives 0, so a second pass cannot append: one pass, extras first.
static void TestOneApplyPass() {
  FakeGuest g;
  const ApplyResult first = Apply(g.guest, g.alloc, AlphaExtras(), {});
  CHECK(first.applied.size() == 3 && RecordCount(g.guest, 16) == 0);  // precondition: her block moved
  const uint32_t list = g.Be32(kListTable + 4 * 16), records = g.Be32(kModelTable + 8 * 16 + 4);
  const int allocs = g.allocs;
  const ApplyResult second = Apply(g.guest, g.alloc, {MakeExtra(16, 941, 942, -1, "again")}, {});
  CHECK(second.applied.empty());
  CHECK(second.errors.size() == 1 && second.errors[0].find("charId 16") != std::string::npos &&
        second.errors[0].find("cannot be counted") != std::string::npos);
  CHECK(g.allocs == allocs && g.Be32(kListTable + 4 * 16) == list && g.Be32(kModelTable + 8 * 16 + 4) == records);
  CHECK(g.Get(kMaxTable + 16) == 4 && g.Get(kLenTable + 16) == 4);
  const ApplyResult suit = Apply(g.guest, g.alloc, {MakeSuit(16, -1, 951, 952, kNoPart, kNoPart, "va")});
  CHECK(suit.applied.empty() && suit.errors.size() == 1 && suit.errors[0].find("charId 16") != std::string::npos);
}

// Whichever of her blocks cannot be had, nothing of hers is written (extras and suits alike).
static void TestExtrasAllocFailure() {
  for (int fail = 0; fail < 3; ++fail) {
    FakeGuest g;
    g.fail_alloc_at = fail;
    const ApplyResult r = Apply(g.guest, g.alloc, AlphaExtras(), {});
    CHECK(r.applied.empty() && r.errors.size() == 1 && r.errors[0].find("no guest memory") != std::string::npos);
    CHECK(g.written.empty() && r.guard.records[16] == 2);
  }
}

// The old overload is the new one with no extras.
static void TestOldOverloadNoExtras() {
  FakeGuest g, h;
  const ApplyResult a = Apply(g.guest, g.alloc, KasumiSuits());
  const ApplyResult b = Apply(h.guest, h.alloc, {}, KasumiSuits());
  CHECK(a.applied.size() == b.applied.size() && !a.applied.empty() && g.bytes == h.bytes);
  bool none_replaced = true;
  for (const Applied& x : a.applied) none_replaced = none_replaced && !x.replaced;
  CHECK(none_replaced);
}

// ---- doa4_test_image.h itself: always run, with no image ----

// A file of 0x300 bytes of a known pattern standing for an image: guest address 0x82000000 + n is file offset n.
static std::filesystem::path WriteFakeImage(std::vector<uint8_t>* bytes) {
  // One name per process: a second run at the same time must not delete this one's file.
  const std::filesystem::path path = std::filesystem::temp_directory_path() /
#ifdef _WIN32
                                     ("doa4_test_image_reader_check_" + std::to_string(unsigned(_getpid())) + ".bin");
#else
                                     ("doa4_test_image_reader_check_" + std::to_string(unsigned(getpid())) + ".bin");
#endif
  bytes->resize(0x300);
  for (size_t i = 0; i < bytes->size(); ++i) (*bytes)[i] = uint8_t(i * 7 + 3);
  std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes->data()), std::streamsize(bytes->size()));
  return path;
}

static void SetImageVariable(const std::filesystem::path* value) {
#ifdef _WIN32
  _wputenv_s(L"DOA4_TEST_IMAGE", value ? value->c_str() : L"");
#else
  if (value) {
    setenv("DOA4_TEST_IMAGE", value->c_str(), 1);
  } else {
    unsetenv("DOA4_TEST_IMAGE");
  }
#endif
}

static void TestImageReader() {
  using namespace doa4_test;
  // SHA-1 known answers (FIPS 180-1 examples and the empty message).
  CHECK(Sha1Hex(nullptr, 0) == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
  const std::string abc = "abc";
  CHECK(Sha1Hex(reinterpret_cast<const uint8_t*>(abc.data()), abc.size()) == "a9993e364706816aba3e25717850c26c9cd0d89d");
  const std::string two_blocks = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
  CHECK(Sha1Hex(reinterpret_cast<const uint8_t*>(two_blocks.data()), two_blocks.size()) ==
        "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
  // The padding boundaries: 55 bytes fill one block with the length, 56 and 63 need a second block, 64 is a whole block.
  for (const auto& [length, want] : {std::pair<size_t, const char*>{55, "c1c8bbdc22796e28c0e15163d20899b65621d65a"},
                                      {56, "c2db330f6083854c99d4b5bfb6e8f29f201be699"},
                                      {63, "03f09f5b158a7a8cdad920bddc29b81c18a551f5"},
                                      {64, "0098ba824b5c16427bd7a1122a5a442a25ec644d"}}) {
    const std::vector<uint8_t> a(length, uint8_t('a'));
    CHECK(Sha1Hex(a.data(), a.size()) == want);
  }
  const std::vector<uint8_t> million(1000000, uint8_t('a'));
  CHECK(Sha1Hex(million.data(), million.size()) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");

  std::vector<uint8_t> file;
  const std::filesystem::path path = WriteFakeImage(&file);
  const std::string name = PathText(path);
  const auto pin = [](const std::vector<uint8_t>& v) { return Sha1Hex(v.data(), v.size()); };
  const std::vector<uint8_t> plain(file.begin() + 0x40, file.begin() + 0x50);
  const std::string plain_pin = pin(plain);
  std::vector<uint8_t> strided;
  for (int k = 0; k < 5; ++k) strided.push_back(file[size_t(0x10 + 8 * k)]);
  const std::string strided_pin = pin(strided);

  std::string why;
  // The right bytes at the right offset; a stride takes every stride-th byte.
  CHECK(ReadRangeFromFile(path, ImageRange{0x82000040, 16, plain_pin.c_str()}, &why) == plain);
  CHECK(ReadRangeFromFile(path, ImageRange{0x82000010, 5, strided_pin.c_str(), 8}, &why) == strided);
  // Wrong pin: refused, and the reason names the file, the address, what was there and what was expected.
  why.clear();
  CHECK(!ReadRangeFromFile(path, ImageRange{0x82000041, 16, plain_pin.c_str()}, &why));
  CHECK(why.rfind(name + ": 0x82000041 has SHA-1 ", 0) == 0 && why.find(", expected " + plain_pin) != std::string::npos);
  why.clear();
  CHECK(!ReadRangeFromFile(path, ImageRange{0x82000010, 5, strided_pin.c_str()}, &why));  // the stride matters
  CHECK(why.find("has SHA-1 ") != std::string::npos);
  // Unreadable: no such file, and a range past the end of the file.
  why.clear();
  CHECK(!ReadRangeFromFile(path.string() + ".missing", ImageRange{0x82000040, 16, plain_pin.c_str()}, &why));
  CHECK(why == name + ".missing: cannot read");
  why.clear();
  CHECK(!ReadRangeFromFile(path, ImageRange{0x820002F8, 16, plain_pin.c_str()}, &why));
  CHECK(why == name + ": cannot read");

  // Through the environment variable (Windows: set and read as UTF-16; elsewhere: setenv and getenv, the path's bytes).
  const std::optional<std::filesystem::path> before = ImagePath();
  SetImageVariable(nullptr);
  why.clear();
  CHECK(!ReadImageRange(ImageRange{0x82000040, 16, plain_pin.c_str()}, &why) && why == "DOA4_TEST_IMAGE unset");
  SetImageVariable(&path);
  CHECK(ReadImageRange(ImageRange{0x82000040, 16, plain_pin.c_str()}, &why) == plain);
  std::filesystem::path missing = path;
  missing += ".missing";
  SetImageVariable(&missing);
  why.clear();
  CHECK(!ReadImageRange(ImageRange{0x82000040, 16, plain_pin.c_str()}, &why) && why == name + ".missing: cannot read");
  SetImageVariable(before ? &*before : nullptr);
  CHECK(ImagePath() == before);
  std::error_code ec;
  std::filesystem::remove(path, ec);
}

// ---- Head-part splits (DOA2U Task 5) on the image's table --------------------------------------------------------------

static std::vector<uint8_t> SplitBytes(const FakeGuest& g) {
  std::vector<uint8_t> out;
  for (uint32_t i = 0; i < 8 * kCharCount; ++i) out.push_back(g.Get(kSplitTable + i));
  return out;
}

static SplitRecord LeonOutfitWithPart() {
  SplitRecord r;
  r.key = "d/glasses";
  r.character = kLeonCharacter;
  r.bodies.push_back({{"b.tpr", 0xFA2800}, {"b.cat", 0xE8D10}});
  r.parts.push_back({{"p.tpr", 0x100000}, {"p.cat", 0x10000}});
  r.without_part = true;  // its `none` row
  r.outfit_part = true;
  return r;
}

// Ruling Q5.1's pin: the characters whose split is {0, 0} in the image (the list the plan names; 22 and 23 take no
// costumes), and ReadSplits equal to the table's be32 pairs for all 25.
static void TestSplitTablePin() {
  std::printf("group: split_table_pin\n");
  FakeGuest g;
  const Splits s = ReadSplits(g.guest);
  std::string zero;
  bool equal = true;
  for (uint32_t c = 0; c < kCharCount; ++c) {
    if (s[c].tpr == 0 && s[c].cat == 0) zero += (zero.empty() ? "" : " ") + std::to_string(c);
    equal = equal && s[c].tpr == g.Be32(kSplitTable + 8 * c) && s[c].cat == g.Be32(kSplitTable + 8 * c + 4);
  }
  CHECK(zero == "0 1 4 6 8 9 11 16 17 18 19 22 23 24");
  CHECK(equal);
  CHECK(s[3].tpr != 0 || s[3].cat != 0);  // a split character, so the list above is not an all-zero read
  std::printf("  split {0, 0}: %s\n", zero.c_str());
}

// leon_split_written_only_with_leon_part: a Leon outfit with a `part` row writes {0x1000000, 0x200000} at 8 * 8 (8 bytes,
// nothing else), and its part is then checked against that split (accepted: the write comes before the check). A part
// outfit of another character, a Leon outfit without a part and a format 1 Leon own head write nothing.
static void TestLeonSplitWrittenOnlyWithLeonPart() {
  std::printf("group: leon_split_written_only_with_leon_part\n");
  {
    FakeGuest g;
    const auto refused = WriteSplitsAndCheck(g.guest, {LeonOutfitWithPart()});
    CHECK(refused.empty());
    CHECK(g.written.size() == 8);
    const std::vector<uint8_t> want = {0x01, 0, 0, 0, 0, 0x20, 0, 0};
    std::vector<uint8_t> got;
    for (uint32_t i = 0; i < 8; ++i) got.push_back(g.Get(kSplitTable + 64 + i));
    CHECK(got == want);
  }
  {
    FakeGuest g;
    SplitRecord other = LeonOutfitWithPart();
    other.character = 3;
    other.key = "d/other";
    WriteSplitsAndCheck(g.guest, {other});
    CHECK(g.written.empty());
  }
  {
    FakeGuest g;
    SplitRecord no_part = LeonOutfitWithPart();
    no_part.parts.clear();
    no_part.outfit_part = false;
    CHECK(WriteSplitsAndCheck(g.guest, {no_part}).empty());
    CHECK(g.written.empty());
  }
  {
    FakeGuest g;
    SplitRecord own = LeonOutfitWithPart();
    own.outfit_part = false;  // a format 1 `own` head
    own.without_part = false;
    own.key = "s/own";
    const auto refused = WriteSplitsAndCheck(g.guest, {own});
    CHECK(refused.size() == 1 && refused.count("s/own") && refused.at("s/own") == "character 8 has no room for a head part");
    CHECK(g.written.empty());
  }
}

// leon_split_not_written_without_library: no records, nothing written, nothing refused.
static void TestLeonSplitNotWrittenWithoutLibrary() {
  std::printf("group: leon_split_not_written_without_library\n");
  FakeGuest g;
  CHECK(WriteSplitsAndCheck(g.guest, {}).empty());
  CHECK(g.written.empty());
}

// kasumi_split_gate (X041 Task 2): ShouldWriteKasumiSplit truth table across all 8 (session, vanilla, session_has_suits) rows.
static void TestKasumiSplitGate() {
  std::printf("group: kasumi_split_gate\n");
  struct Row {
    bool session, vanilla, session_has_suits, want;
  };
  const Row rows[] = {
      {false, false, false, true},   // offline/lobby, not vanilla
      {false, false, true, true},    // offline/lobby, not vanilla (with suits)
      {false, true, false, false},   // vanilla mode, no session suits: keep retail 0xA00000
      {false, true, true, true},     // session_has_suits overrides
      {true, false, false, false},   // online session without swimsuits: keep retail 0xA00000
      {true, false, true, true},     // online session with swimsuits: write 0xB00000
      {true, true, false, false},    // online session, vanilla, no swimsuits
      {true, true, true, true},      // online session with swimsuits
  };
  for (const Row& r : rows) {
    CHECK(ShouldWriteKasumiSplit(r.session, r.vanilla, r.session_has_suits) == r.want);
  }
}

// write_kasumi_split (X041 Task 2; Wave 2 raised to 0xE00000): WriteKasumiSplit writes exactly 8 bytes
// {0xE00000, 0x200000} at kSplitTable + 40 (char 5), leaving every other character's split untouched; CheckSuit then
// accepts 0xA50000 and 0xE00000 Kasumi bodies and rejects 0xE00001; WriteSplitsAndCheck accepts kasDA.tpr (5144576 B)
// and 0x600000 inside the remaining 0x600000 head budget while rejecting 0x600001.
static void TestWriteKasumiSplit() {
  std::printf("group: write_kasumi_split\n");
  CHECK(kKasumiCharacter == 5 && kKasumiSplit.tpr == 0xE00000u && kKasumiSplit.cat == 0x200000u);
  FakeGuest g;
  const std::vector<uint8_t> before = SplitBytes(g);
  WriteKasumiSplit(g.guest);
  CHECK(g.written.size() == 8);
  const std::vector<uint8_t> want = {0x00, 0xE0, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00};
  std::vector<uint8_t> got;
  for (uint32_t i = 0; i < 8; ++i) got.push_back(g.Get(kSplitTable + 40 + i));
  CHECK(got == want);
  const std::vector<uint8_t> after = SplitBytes(g);
  bool others_equal = before.size() == after.size();
  for (size_t i = 0; others_equal && i < before.size(); ++i) others_equal = (i / 8 == 5) || before[i] == after[i];
  CHECK(others_equal);
  // CheckSuit sees the raised 0xE00000 body budget (accepts 0xA50000 and 0xE00000, rejects 0xE00001).
  ExpectCheckExactOn(g, WithSizes(MakeSuit(5, 7, 269, 270, 509, 510, "ks_a5"), 0xA50000, 0x200000), "");
  ExpectCheckExactOn(g, WithSizes(MakeSuit(5, 7, 269, 270, 509, 510, "ks_e0"), 0xE00000, 0x200000), "");
  ExpectCheckExactOn(g, WithSizes(MakeSuit(5, 7, 269, 270, 509, 510, "ks_e1"), 0xE00001, 0x200000),
                     "the model file is 0xE00001 bytes, over her budget of 0xE00000");
  // WriteSplitsAndCheck checks Kasumi's head part against remaining 0x1400000 - 0xE00000 = 0x600000.
  auto kas_rec = [](const char* key, uint64_t part_tpr) {
    SplitRecord r;
    r.key = key;
    r.character = kKasumiCharacter;
    r.bodies.push_back({{"vks_sp_d_0.tpr", 0xA50000}, {"vks_sp_d_0.cat", 0x100000}});
    r.parts.push_back({{"kasDA.tpr", part_tpr}, {"kasDA.cat", 0x10000}});
    return r;
  };
  CHECK(WriteSplitsAndCheck(g.guest, {kas_rec("k/da", 5144576u), kas_rec("k/max", 0x600000u)}).empty());
  const auto refused = WriteSplitsAndCheck(g.guest, {kas_rec("k/over", 0x600001u)});
  CHECK(refused.size() == 1 && refused.count("k/over") &&
        refused.at("k/over") == "head part tpr kasDA.tpr is 0x600001 bytes, over the room left 0x600000");
}

// check_suit_kasumi_split_override (X041 + Wave 2): CheckSuit(..., /*suit_split_override=*/true) on an untouched retail
// FakeGuest (kSplitTable[5] == 0xA00000, [20] == 0xC40000) accepts up to the override budgets (Kasumi 0xE00000,
// Lei Fang 0xE00000, Ayane 0xE00000, Christie 0xE00000, Hitomi 0xE00000), rejects budget+1, and leaves guest memory untouched.
static void TestCheckSuitKasumiSplitOverride() {
  std::printf("group: check_suit_kasumi_split_override\n");
  FakeGuest g;
  CHECK(g.Be32(kSplitTable + 8 * kKasumiCharacter) == 0xA00000u);  // precondition: retail Kasumi split
  const Suit s_a31 = WithSizes(MakeSuit(5, -1, 1640, 1641, 509, 510, "vks_sp_d"), 0xA31000, 0x200000);
  const Suit s_e0 = WithSizes(MakeSuit(5, -1, 1640, 1641, 509, 510, "ks_e0"), 0xE00000, 0x200000);
  const Suit s_e1 = WithSizes(MakeSuit(5, -1, 1640, 1641, 509, 510, "ks_e1"), 0xE00001, 0x200000);
  const Suit ay_over = WithSizes(MakeSuit(13, -1, 275, 276, 543, 544, "ay_over"), 0xE00001, 0x100000);
  // Default / override=false: retail 0xA00000 rejects 0xA31000.
  CHECK(CheckSuit(g.guest, s_a31) == "the model file is 0xA31000 bytes, over her budget of 0xA00000");
  CHECK(CheckSuit(g.guest, s_a31, false) == "the model file is 0xA31000 bytes, over her budget of 0xA00000");
  // override=true: accepts 0xA31000 and 0xE00000, rejects 0xE00001, leaves guest untouched.
  CHECK(CheckSuit(g.guest, s_a31, true).empty());
  CHECK(CheckSuit(g.guest, s_e0, true).empty());
  CHECK(CheckSuit(g.guest, s_e1, true) == "the model file is 0xE00001 bytes, over her budget of 0xE00000");
  // Non-overridden character keeps her own retail split (Lisa: 0xC00000) even with override=true;
  // Ayane (0x900000 -> 0xE00000), Hitomi and Lei Fang (0xC00000 -> 0xE00000), and Christie (0xC40000 -> 0xE00000) get overrides.
  const Suit ls_over = WithSizes(MakeSuit(15, -1, 355, 356, 545, 546, "ls_over"), 0xC00001, 0x100000);
  const Suit ht_fit = WithSizes(MakeSuit(21, -1, 347, 348, 559, 560, "vle_on_i"), 0xD55000, 0x100000);
  const Suit ht_over = WithSizes(MakeSuit(21, -1, 347, 348, 559, 560, "ht_over"), 0xE00001, 0x100000);
  const Suit ay_fit = WithSizes(MakeSuit(13, -1, 275, 276, 543, 544, "vks_on_p"), 0xD7B000, 0x100000);
  const Suit le_fit = WithSizes(MakeSuit(12, -1, 1688, 1689, 517, 518, "vle_on_i"), 0xD53000, 0x100000);
  const Suit le_over = WithSizes(MakeSuit(12, -1, 1688, 1689, 517, 518, "le_over"), 0xE00001, 0x100000);
  const Suit hk_fit = WithSizes(MakeSuit(10, -1, 1846, 1847, 569, 570, "vco_cs_j"), 0xCE0000, 0x100000);
  const Suit hk_over = WithSizes(MakeSuit(10, -1, 1846, 1847, 569, 570, "hk_over"), 0xD00001, 0x100000);
  CHECK(CheckSuit(g.guest, hk_fit, false) == "the model file is 0xCE0000 bytes, over her budget of 0xCB0000");
  CHECK(CheckSuit(g.guest, hk_fit, true).empty());
  CHECK(CheckSuit(g.guest, hk_over, true) == "the model file is 0xD00001 bytes, over her budget of 0xD00000");
  const Suit cr_fit = WithSizes(MakeSuit(20, -1, 1670, 1671, 557, 558, "vcr_sk_l"), 0xD53000, 0x100000);
  const Suit cr_over = WithSizes(MakeSuit(20, -1, 1670, 1671, 557, 558, "cr_over"), 0xE00001, 0x100000);
  CHECK(CheckSuit(g.guest, ay_fit, false) == "the model file is 0xD7B000 bytes, over her budget of 0x900000");
  CHECK(CheckSuit(g.guest, ay_fit, true).empty());
  CHECK(CheckSuit(g.guest, ay_over, true) == "the model file is 0xE00001 bytes, over her budget of 0xE00000");
  CHECK(CheckSuit(g.guest, le_fit, false) == "the model file is 0xD53000 bytes, over her budget of 0xC00000");
  CHECK(CheckSuit(g.guest, le_fit, true).empty());
  CHECK(CheckSuit(g.guest, le_over, true) == "the model file is 0xE00001 bytes, over her budget of 0xE00000");
  CHECK(CheckSuit(g.guest, cr_fit, false) == "the model file is 0xD53000 bytes, over her budget of 0xC40000");
  CHECK(CheckSuit(g.guest, cr_fit, true).empty());
  CHECK(CheckSuit(g.guest, cr_over, true) == "the model file is 0xE00001 bytes, over her budget of 0xE00000");
  CHECK(CheckSuit(g.guest, ht_fit, false) == "the model file is 0xD55000 bytes, over her budget of 0xC00000");
  CHECK(CheckSuit(g.guest, ht_fit, true).empty());
  CHECK(CheckSuit(g.guest, ht_over, true) == "the model file is 0xE00001 bytes, over her budget of 0xE00000");
  CHECK(CheckSuit(g.guest, ls_over, true) == "the model file is 0xC00001 bytes, over her budget of 0xC00000");
  CHECK(g.written.empty());
  CHECK(g.Be32(kSplitTable + 8 * kKasumiCharacter) == 0xA00000u);
  CHECK(g.Be32(kSplitTable + 8 * kKokoroCharacter) == 0xCB0000u && g.Be32(kSplitTable + 8 * kKokoroCharacter + 4) == 0x300000u);
  CHECK(g.Be32(kSplitTable + 8 * kLeifangCharacter) == 0xC00000u);
  CHECK(g.Be32(kSplitTable + 8 * kAyaneCharacter) == 0x900000u);
  CHECK(g.Be32(kSplitTable + 8 * kChristieCharacter) == 0xC40000u);
  CHECK(g.Be32(kSplitTable + 8 * kHitomiCharacter) == 0xC00000u);
}

// write_suit_splits (Wave 1 Task 5 + Wave 2 Task 1): WriteSuitSplits writes all six kSuitSplitOverrides entries
// (Kasumi 5, Kokoro 10, Lei Fang 12, Ayane 13, Christie 20, Hitomi 21), leaving every other character untouched, and preserves
// kWholeTpr - split.tpr >= 0x600000 (>= max retail head tpr; Kokoro 0x700000, hers is the largest) for each.
static void TestWriteSuitSplits() {
  std::printf("group: write_suit_splits\n");
  CHECK(kKasumiCharacter == 5 && kKasumiSplit.tpr == 0xE00000u && kKasumiSplit.cat == 0x200000u);
  CHECK(kKokoroCharacter == 10 && kKokoroSplit.tpr == 0xD00000u && kKokoroSplit.cat == 0x300000u);
  CHECK(kLeifangCharacter == 12 && kLeifangSplit.tpr == 0xE00000u && kLeifangSplit.cat == 0x200000u);
  CHECK(kAyaneCharacter == 13 && kAyaneSplit.tpr == 0xE00000u && kAyaneSplit.cat == 0x200000u);
  CHECK(kHitomiCharacter == 21 && kHitomiSplit.tpr == 0xE00000u && kHitomiSplit.cat == 0x200000u);
  // Lisa keeps retail's: her two largest retail head parts leave no room for a larger body.
  CHECK(kLisaCharacter == 15 && SuitSplitOverrideFor(kLisaCharacter) == nullptr);
  CHECK(kChristieCharacter == 20 && kChristieSplit.tpr == 0xE00000u && kChristieSplit.cat == 0x200000u);
  CHECK(SuitSplitOverrideFor(kKasumiCharacter) != nullptr &&
        SuitSplitOverrideFor(kKasumiCharacter)->tpr == 0xE00000u);
  CHECK(SuitSplitOverrideFor(kChristieCharacter) != nullptr &&
        SuitSplitOverrideFor(kChristieCharacter)->tpr == 0xE00000u);
  CHECK(std::size(kSuitSplitOverrides) == 6);
  for (const SuitSplitEntry& e : kSuitSplitOverrides) {
    CHECK(kWholeTpr - e.split.tpr >= 0x600000u);
  }
  FakeGuest g;
  const std::vector<uint8_t> before = SplitBytes(g);
  WriteSuitSplits(g.guest);
  CHECK(g.written.size() == 48);
  CHECK(g.Be32(kSplitTable + 8 * kHitomiCharacter) == 0xE00000u &&
        g.Be32(kSplitTable + 8 * kHitomiCharacter + 4) == 0x200000u);
  CHECK(g.Be32(kSplitTable + 8 * kKasumiCharacter) == 0xE00000u &&
        g.Be32(kSplitTable + 8 * kKasumiCharacter + 4) == 0x200000u);
  CHECK(g.Be32(kSplitTable + 8 * kKokoroCharacter) == 0xD00000u &&
        g.Be32(kSplitTable + 8 * kKokoroCharacter + 4) == 0x300000u);
  CHECK(g.Be32(kSplitTable + 8 * kLeifangCharacter) == 0xE00000u &&
        g.Be32(kSplitTable + 8 * kLeifangCharacter + 4) == 0x200000u);
  CHECK(g.Be32(kSplitTable + 8 * kAyaneCharacter) == 0xE00000u &&
        g.Be32(kSplitTable + 8 * kAyaneCharacter + 4) == 0x200000u);
  CHECK(g.Be32(kSplitTable + 8 * kChristieCharacter) == 0xE00000u &&
        g.Be32(kSplitTable + 8 * kChristieCharacter + 4) == 0x200000u);
  const std::vector<uint8_t> after = SplitBytes(g);
  bool others_equal = before.size() == after.size();
  for (size_t i = 0; others_equal && i < before.size(); ++i) {
    const uint32_t ch = uint32_t(i / 8);
    others_equal = (ch == 5 || ch == 10 || ch == 12 || ch == 13 || ch == 20 || ch == 21) || before[i] == after[i];
  }
  CHECK(others_equal);
  // Head-part room checks against each girl's largest retail head .tpr:
  //   Kasumi kasDA.tpr = 5144576 B <= 0x600000; Kokoro hakAA.tpr = 7317504 B <= 0x700000; Lei Fang leiDA.tpr = 4200448 B <= 0x600000;
  //   Ayane ayaAA.tpr = 2394112 B <= 0x600000; Christie criAA.tpr = 3287040 B <= 0x600000; Hitomi korAA.tpr = 3235840 B <= 0x600000.
  auto mk = [](uint8_t ch, const char* key, uint64_t body_tpr, uint64_t part_tpr) {
    SplitRecord r;
    r.key = key;
    r.character = ch;
    r.bodies.push_back({{"b.tpr", body_tpr}, {"b.cat", 0x100000}});
    r.parts.push_back({{"h.tpr", part_tpr}, {"h.cat", 0x90000}});
    return r;
  };
  CHECK(WriteSplitsAndCheck(g.guest, {mk(5, "k/da", 0xD53000, 5144576u), mk(5, "k/max", 0xE00000, 0x600000u),
                                      mk(10, "h/aa", 0xCE0000, 7317504u), mk(10, "h/max", 0xD00000, 0x700000u),
                                      mk(12, "l/da", 0xD53000, 4200448u), mk(12, "l/max", 0xE00000, 0x600000u),
                                      mk(13, "a/aa", 0xD7B000, 2394112u), mk(13, "a/max", 0xE00000, 0x600000u),
                                      mk(21, "t/aa", 0xD55000, 3235840u), mk(21, "t/max", 0xE00000, 0x600000u),
                                      mk(20, "c/aa", 0xD53000, 3287040u), mk(20, "c/max", 0xE00000, 0x600000u)})
            .empty());
  const auto refused = WriteSplitsAndCheck(g.guest, {mk(5, "k/over", 0xD53000, 0x600001u),
                                                     mk(10, "h/over", 0xCE0000, 0x700001u),
                                                     mk(12, "l/over", 0xD53000, 0x600001u),
                                                     mk(13, "a/over", 0xD7B000, 0x600001u),
                                                     mk(21, "t/over", 0xD55000, 0x600001u),
                                                     mk(20, "c/over", 0xD53000, 0x600001u)});
  CHECK(refused.size() == 6 && refused.count("t/over") && refused.count("k/over") && refused.count("h/over") && refused.count("l/over") && refused.count("a/over") &&
        refused.count("c/over"));
}

// retail_leon_unaffected: the table's bytes for every character but 8 are equal before and after the Leon write; 8's are
// {0, 0} before (retail Leon has no part, so his records take the whole budget at :160-167 of the loader either way).
static void TestRetailLeonUnaffected() {
  std::printf("group: retail_leon_unaffected\n");
  FakeGuest g;
  const std::vector<uint8_t> before = SplitBytes(g);
  WriteSplitsAndCheck(g.guest, {LeonOutfitWithPart()});
  const std::vector<uint8_t> after = SplitBytes(g);
  bool others_equal = before.size() == after.size();
  for (size_t i = 0; others_equal && i < before.size(); ++i) others_equal = (i / 8 == 8) || before[i] == after[i];
  CHECK(others_equal);
  CHECK(before.size() == 200 && std::vector<uint8_t>(before.begin() + 64, before.begin() + 72) == std::vector<uint8_t>(8, 0));
  CHECK(after.size() == 200 && after[64] == 0x01 && after[69] == 0x20);
}

// ApplyExcept: an extra whose key is refused before Apply takes no record (the next one gets the model it would have had)
// and is in the result's refused map with its reason.
static void TestApplyExcept() {
  std::printf("group: apply_except\n");
  FakeGuest g0, g1;
  Extra a;
  a.character = 3;
  a.body_tpr = 2000;
  a.body_cat = 2001;
  a.label = "A";
  a.key = "s/A";
  Extra b = a;
  b.label = "B";
  b.key = "s/B";
  const ApplyResult plain = Apply(g0.guest, g0.alloc, {b}, {});
  const ApplyResult r = ApplyExcept(g1.guest, g1.alloc, {a, b}, {{"s/A", "why"}});
  CHECK(r.applied.size() == 1 && plain.applied.size() == 1 && r.applied[0].key == "s/B" &&
        r.applied[0].model == plain.applied[0].model);
  CHECK(r.refused.size() == 1 && r.refused.count("s/A") && r.refused.at("s/A") == "why");
}

// ---- DOA2U Task 6: the limit counted by priority (ruling Q6.2) --------------------------------------------------------

// "k1:why|k2:why" over a refused map (key order), and every applied key joined, for exact comparisons.
static std::string RefusedKeys(const ApplyResult& r) {
  std::string out;
  for (const auto& [k, why] : r.refused) out += (out.empty() ? "" : "|") + k + ":" + why;
  return out;
}

static bool SameResult(const ApplyResult& a, const ApplyResult& b) {
  if (a.applied.size() != b.applied.size() || a.refused != b.refused || a.errors != b.errors ||
      a.guard.records != b.guard.records) {
    return false;
  }
  for (size_t i = 0; i < a.applied.size(); ++i) {
    const Applied &x = a.applied[i], &y = b.applied[i];
    if (x.character != y.character || x.model != y.model || x.costume != y.costume || x.label != y.label ||
        x.replaced != y.replaced || x.variants != y.variants || x.key != y.key) {
      return false;
    }
  }
  return true;
}

// `n` one-record extras of character c, keys "x/f<j>" (non-yielding: format 1 rows, as the swimsuits).
static void AddFillers(std::vector<Extra>* out, uint8_t c, int n, uint16_t base) {
  for (int j = 0; j < n; ++j) {
    Extra e = MakeExtra(c, uint16_t(base + 2 * j), uint16_t(base + 2 * j + 1), -1, ("f" + std::to_string(j)).c_str());
    e.key = "x/f" + std::to_string(j);
    out->push_back(e);
  }
}

static Extra Swim(uint8_t c, uint16_t base) {
  Extra e = MakeExtra(c, base, uint16_t(base + 1), -1, "S");
  e.key = "doax2_suits/S";
  return e;
}

static bool HasApplied(const ApplyResult& r, const std::string& key) {
  for (const Applied& a : r.applied)
    if (a.key == key) return true;
  return false;
}

// limit_drops_doa2u_first: per character her doa2u outfits (listed first, D1) give way to her other costumes when a limit
// binds: the longest prefix of her doa2u run that fits beside the others is kept, the rest refused with the limit's own
// text; costumes of other sources keep their places. Every row holds two or more doa2u outfits of different variant counts
// and asserts the refused keys and the exact reason. Without the rule (today's list-order pass) each row but the last
// refuses the swimsuit S instead.
static void TestLimitDropsDoa2uFirst() {
  std::printf("group: limit_drops_doa2u_first\n");
  const std::string at255 = "too many costumes (at most 255); not added";
  {  // List length 255. Lei Fang (12): len 70, max 7, records 48. D1 (4) D2 (6), 175 fillers, S: the others take 176 of
     // 185, so 9 are left: D1 fits (4), D2 (6 more) does not. Only the list length binds (asserted).
    FakeGuest g;
    const uint8_t c = 12;
    CHECK(g.Get(kLenTable + c) == 70 && g.Get(kMaxTable + c) == 7 && RecordCount(g.guest, c) == 48);  // precondition
    std::vector<Extra> x = {OutfitExtra(c, "D1", "doa2u/D1", 4, 0x6000), OutfitExtra(c, "D2", "doa2u/D2", 6, 0x6100)};
    AddFillers(&x, c, 175, 0x2000);
    x.push_back(Swim(c, 0x3000));
    CHECK(7 + 2 + 176 <= 255 && 48 + 10 + 176 <= 255);  // precondition: neither the costume nor the record limit binds
    const ApplyResult r = ApplyExcept(g.guest, g.alloc, x, {}, kMaxCostumesLimit, false, {"doa2u/D1", "doa2u/D2"});
    CHECK(RefusedKeys(r) == "doa2u/D2:" + at255);
    CHECK(r.errors == std::vector<std::string>{"charId 12: D2: " + at255});
    CHECK(r.applied.size() == 177 && HasApplied(r, "doa2u/D1") && HasApplied(r, "doax2_suits/S"));
    CHECK(g.Get(kLenTable + c) == 250 && g.Get(kMaxTable + c) == 184);
  }
  {  // Two must drop (list length). 178 fillers and S leave 6: D1 (4) fits; D2 (3) and D3 (2) do not both fit beside it
     // (dropping only D3 still leaves 7 > 6), so D2 and D3 go. Dropping from the front would refuse D1 alone (3 + 2 <= 6).
    FakeGuest g;
    const uint8_t c = 12;
    std::vector<Extra> x = {OutfitExtra(c, "D1", "doa2u/D1", 4, 0x6000), OutfitExtra(c, "D2", "doa2u/D2", 3, 0x6100),
                            OutfitExtra(c, "D3", "doa2u/D3", 2, 0x6200)};
    AddFillers(&x, c, 178, 0x2000);
    x.push_back(Swim(c, 0x3000));
    CHECK(7 + 3 + 179 <= 255 && 48 + 9 + 179 <= 255);  // precondition: only the list length binds
    const ApplyResult r =
        ApplyExcept(g.guest, g.alloc, x, {}, kMaxCostumesLimit, false, {"doa2u/D1", "doa2u/D2", "doa2u/D3"});
    CHECK(RefusedKeys(r) == "doa2u/D2:" + at255 + "|doa2u/D3:" + at255);
    CHECK(r.errors == (std::vector<std::string>{"charId 12: D2: " + at255, "charId 12: D3: " + at255}));
    CHECK(r.applied.size() == 180 && HasApplied(r, "doa2u/D1") && HasApplied(r, "doax2_suits/S"));
    CHECK(g.Get(kLenTable + c) == 253);
  }
  {  // Costume limit 17 (Task 4 review N1). Spartan (18): max 7, len 7, 8 records. D1 (3) D2 (2), 8 fillers, S: the others
     // make 16 costumes, D1 the 17th, D2 one past. Counting list entries (max + listed + 1) would refuse filler 7 and S
     // too; counting variants (max + added + v) would refuse D1 too.
    FakeGuest g;
    const uint8_t c = 18;
    CHECK(g.Get(kMaxTable + c) == 7 && g.Get(kLenTable + c) == 7 && RecordCount(g.guest, c) == 8);  // precondition
    std::vector<Extra> x = {OutfitExtra(c, "D1", "doa2u/D1", 3, 0x6000), OutfitExtra(c, "D2", "doa2u/D2", 2, 0x6100)};
    AddFillers(&x, c, 8, 0x2000);
    x.push_back(Swim(c, 0x3000));
    const ApplyResult r = ApplyExcept(g.guest, g.alloc, x, {}, 17, false, {"doa2u/D1", "doa2u/D2"});
    const std::string at17 = "too many costumes (at most 17); not added";
    CHECK(RefusedKeys(r) == "doa2u/D2:" + at17);
    CHECK(r.errors == std::vector<std::string>{"charId 18: D2: " + at17});
    CHECK(r.applied.size() == 10 && HasApplied(r, "doa2u/D1") && HasApplied(r, "x/f7") && HasApplied(r, "doax2_suits/S"));
    CHECK(g.Get(kMaxTable + c) == 17 && g.Get(kLenTable + c) == 19);
  }
  {  // 255 records. Bayman (24) poked to 240 records, len 3, max 3. D1 (4) D2 (5), 6 fillers, S: the others take 7 of 15,
     // D1 4 more (251), D2 5 more would be 256.
    FakeGuest g;
    PokeBe32(g, kModelTable + 4, 0x82C5E720 + 8 * 240);
    CHECK(RecordCount(g.guest, 24) == 240 && g.Get(kMaxTable + 24) == 3 && g.Get(kLenTable + 24) == 3);  // precondition
    std::vector<Extra> x = {OutfitExtra(24, "D1", "doa2u/D1", 4, 0x6000), OutfitExtra(24, "D2", "doa2u/D2", 5, 0x6100)};
    AddFillers(&x, 24, 6, 0x2000);
    x.push_back(Swim(24, 0x3000));
    const ApplyResult r = ApplyExcept(g.guest, g.alloc, x, {}, kMaxCostumesLimit, false, {"doa2u/D1", "doa2u/D2"});
    CHECK(RefusedKeys(r) == "doa2u/D2:" + at255);
    CHECK(r.errors == std::vector<std::string>{"charId 24: D2: " + at255});
    CHECK(r.applied.size() == 8 && HasApplied(r, "doa2u/D1") && HasApplied(r, "doax2_suits/S"));
    CHECK(r.guard.records[24] == 251);
  }
  {  // A non-doa2u extra too large to fit even alone: Bayman at 250 records, D1 (2) D2 (3) and Z (zzz, 6). Z is refused by
     // today's rule (256 > 255 with nothing else in); the doa2u outfits fit beside the others (255) and stay.
    FakeGuest g;
    PokeBe32(g, kModelTable + 4, 0x82C5E720 + 8 * 250);
    CHECK(RecordCount(g.guest, 24) == 250);  // precondition
    const std::vector<Extra> x = {OutfitExtra(24, "D1", "doa2u/D1", 2, 0x6000), OutfitExtra(24, "D2", "doa2u/D2", 3, 0x6100),
                                  OutfitExtra(24, "Z", "zzz/Z", 6, 0x6200)};
    const ApplyResult r = ApplyExcept(g.guest, g.alloc, x, {}, kMaxCostumesLimit, false, {"doa2u/D1", "doa2u/D2"});
    CHECK(RefusedKeys(r) == "zzz/Z:" + at255);
    CHECK(r.errors == std::vector<std::string>{"charId 24: Z: " + at255});
    CHECK(r.applied.size() == 2 && HasApplied(r, "doa2u/D1") && HasApplied(r, "doa2u/D2") && r.guard.records[24] == 255);
  }
  {  // A replacing extra's record counts (Task 6a review M6). Bayman at 247 records, max 3, len 3: D1 (4) D2 (4) and the
     // colour slot C replacing her costume 0 (one record, no costume), listed after them. The others take C's record
     // (248), D1 4 more (252), D2 4 more would be 256: D2 goes, C stays. A trial that left the replacing extra out would
     // keep D2 (247 + 8 = 255), and the pass would then refuse C by the record limit instead.
    FakeGuest g;
    PokeBe32(g, kModelTable + 4, 0x82C5E720 + 8 * 247);
    CHECK(RecordCount(g.guest, 24) == 247 && g.Get(kMaxTable + 24) == 3 && g.Get(kLenTable + 24) == 3);  // precondition
    const std::vector<Extra> x = {OutfitExtra(24, "D1", "doa2u/D1", 4, 0x6000), OutfitExtra(24, "D2", "doa2u/D2", 4, 0x6100),
                                  MakeExtra(24, 0x6200, 0x6201, 0, "C")};
    const ApplyResult r = ApplyExcept(g.guest, g.alloc, x, {}, kMaxCostumesLimit, false, {"doa2u/D1", "doa2u/D2"});
    CHECK(RefusedKeys(r) == "doa2u/D2:" + at255);
    CHECK(r.errors == std::vector<std::string>{"charId 24: D2: " + at255});
    CHECK(r.applied.size() == 2 && HasApplied(r, "doa2u/D1") && HasApplied(r, "C") && r.guard.records[24] == 252);
  }
  {  // A split refusal (ApplyExcept's `refused`) keeps its reason and takes no room: D2 pre-refused, D1 and S fit.
    FakeGuest g;
    const uint8_t c = 12;
    std::vector<Extra> x = {OutfitExtra(c, "D1", "doa2u/D1", 4, 0x6000), OutfitExtra(c, "D2", "doa2u/D2", 6, 0x6100)};
    AddFillers(&x, c, 175, 0x2000);
    x.push_back(Swim(c, 0x3000));
    const ApplyResult r =
        ApplyExcept(g.guest, g.alloc, x, {{"doa2u/D2", "split"}}, kMaxCostumesLimit, false, {"doa2u/D1", "doa2u/D2"});
    CHECK(RefusedKeys(r) == "doa2u/D2:split" && r.errors.empty() && r.applied.size() == 177);
  }
}

// yielding_none_same_as_before: a `yielding` set naming none of her extras gives the result and the guest bytes of the call
// without it (the list-order pass), on the limit row above where the two rules differ. A guard, not a RED: the parameter's
// default is that call.
static void TestYieldingNoneSameAsBefore() {
  std::printf("group: yielding_none_same_as_before\n");
  const uint8_t c = 12;
  std::vector<Extra> x = {OutfitExtra(c, "D1", "doa2u/D1", 4, 0x6000), OutfitExtra(c, "D2", "doa2u/D2", 6, 0x6100)};
  AddFillers(&x, c, 175, 0x2000);
  x.push_back(Swim(c, 0x3000));
  FakeGuest a, b, d;
  const ApplyResult ra = ApplyExcept(a.guest, a.alloc, x, {}, kMaxCostumesLimit, true);
  const ApplyResult rb = ApplyExcept(b.guest, b.alloc, x, {}, kMaxCostumesLimit, true, {"doa2u/other", "doa2u/D1x"});
  CHECK(SameResult(ra, rb) && a.bytes == b.bytes && a.written == b.written);
  CHECK(RefusedKeys(ra) == "doax2_suits/S:too many costumes (at most 255); not added");  // the list-order pass
  // Yielding keys of another character's extras leave hers alone.
  std::vector<Extra> y = x;
  y.push_back(OutfitExtra(18, "E", "doa2u/E", 2, 0x6300));
  const ApplyResult rd = ApplyExcept(d.guest, d.alloc, y, {}, kMaxCostumesLimit, true, {"doa2u/E"});
  CHECK(RefusedKeys(rd) == RefusedKeys(ra) && HasApplied(rd, "doa2u/E"));
}

// apply_to_carrysuits_variants (Task 4's carrysuits_variant_counts, carried): a real ApplyExcept result for Kokoro with a
// doa2u outfit of 3 variants and a costume of 1, handed to CarrySuits the way the app does (AppendedModels and
// AppendedVariants); the box switched on and off keeps her variant bytes 3 and 1 at the end of her list.
static void TestApplyToCarrySuitsVariants() {
  std::printf("group: apply_to_carrysuits_variants\n");
  namespace tw = doa4::tweaks;
  FakeGuest g;
  tw::TweakPatcher patcher;
  patcher.CaptureOriginals(g.guest, g.alloc);
  Extra one = MakeExtra(10, 0x6600, 0x6601, -1, "one");
  one.key = "x/one";
  const ApplyResult r = ApplyExcept(g.guest, g.alloc, {OutfitExtra(10, "o", "doa2u/o", 3, 0x6500), one}, {},
                                    kMaxCostumesLimit, true, {"doa2u/o"});
  CHECK(r.refused.empty() && r.applied.size() == 2);
  // The app's lines (dead_or_alive_4_app.h, InstallLobbyCostumes): CarrySuits per character with the variant counts.
  auto carried = AppendedVariants(r.applied);
  for (const auto& [character, list] : AppendedModels(r.applied)) {
    CHECK(patcher.CarrySuits(g.guest, g.alloc, character, list, carried[character]).empty());
  }
  CHECK(carried[10] == (std::vector<uint8_t>{3, 1}));
  for (const bool on : {true, false, true}) {
    CHECK(patcher.Apply(g.guest, tw::kKokoroKimonos, on, AnyAddress).empty());
    const std::vector<uint8_t> var = VariantsOf(g, 10);
    CHECK(var.size() >= 2 && var[var.size() - 2] == 3 && var.back() == 1);
    CHECK(g.Get(kLenTable + 10) == g.Get(kMaxTable + 10) + 2);  // her own costumes have one entry each; the outfit 3
  }
}

// GroupSuitsAsExtras (Task 3): groups multi-colour suits per (character, design) in first-seen design order with
// colours sorted ascending c0, c1, ..., with each girl's animal suit, Chinese dress and sailor uniform last, leaves out the
// seven copies of another girl's suit an old import holds, and applies cleanly via costumes::Apply so var[c][cos] == R with R consecutive models in list[c] and
// records. Runs unconditionally on a synthetic GuestBytes without needing DOA4_TEST_IMAGE.
static void TestGroupSuitsAsExtras() {
  std::printf("group: group_suits_as_extras\n");
  const auto suit = [](uint8_t c, uint16_t bt, uint16_t bc, uint16_t pt, uint16_t pc, const char* design, int colour) {
    Suit s = MakeSuit(c, -1, bt, bc, pt, pc, design);
    s.colour = colour;
    return s;
  };
  // Out-of-order colours on Kasumi (5) plus the 7 designs an import before proto-4c holds on two girls.
  std::vector<Suit> input = {
      suit(5, 1644, 1645, 509, 510, "vks_ch_d", 2),
      suit(5, 269, 270, 509, 510, "vks_ch_d", 0),
      suit(5, 1642, 1643, 509, 510, "vks_ch_d", 1),
      suit(5, 271, 272, 509, 510, "vks_cs_a", 0),
      // 7 cross-girl shared designs (each on two characters):
      suit(5, 1700, 1701, 509, 510, "vks_wi_b", 1),
      suit(5, 1702, 1703, 509, 510, "vks_wi_b", 0),
      suit(21, 245, 246, 559, 560, "vks_wi_b", 0),
      suit(21, 1814, 1815, 559, 560, "vht_ch_a", 0),  // a swimsuit of Hitomi's own
      suit(5, 1644, 1645, 509, 510, "vle_hn_a", 0),
      suit(12, 1704, 1705, 517, 518, "vle_hn_a", 0),
      suit(10, 335, 336, 569, 570, "vhe_on_c", 0),
      suit(7, 1706, 1707, 591, 592, "vhe_on_c", 0),
      suit(10, 1652, 1653, 569, 570, "vhe_on_l", 0),
      suit(7, 1658, 1659, 591, 592, "vhe_on_l", 2),
      suit(15, 1664, 1665, 545, 546, "vay_wi_c", 1),
      suit(13, 1708, 1709, 543, 544, "vay_wi_c", 0),
      suit(20, 1674, 1675, 557, 558, "vtn_on_m", 1),
      suit(1, 1710, 1711, kNoPart, kNoPart, "vtn_on_m", 0),
      suit(1, 451, 452, kNoPart, kNoPart, "vls_on_b", 1),
      suit(15, 1712, 1713, 545, 546, "vls_on_b", 0),
  };
  CHECK(GroupSuitsAsExtras({}).empty());
  const std::vector<Extra> extras = GroupSuitsAsExtras(input);
  // 2 Kasumi-only + 1 Hitomi-only + the 7 shared designs on their own girl; the copies are left out.
  CHECK(extras.size() == 10);
  if (extras.size() != 10) return;
  // First group: Kasumi vks_ch_d sorted ascending c0 (269/270), c1 (1642/1643), c2 (1644/1645).
  CHECK(extras[0].character == 5 && extras[0].replaces == -1 && extras[0].label == "vks_ch_d" &&
        extras[0].key == "doax2_suits/c5/vks_ch_d");
  CHECK(extras[0].records.size() == 3);
  CHECK(extras[0].body_tpr == 269 && extras[0].body_cat == 270 && extras[0].part_tpr == 509 && extras[0].part_cat == 510);
  CHECK(extras[0].records[0].body_tpr == 269 && extras[0].records[1].body_tpr == 1642 && extras[0].records[2].body_tpr == 1644);
  // Then the other swimsuits in first-seen order, and Kasumi's animal suit vks_cs_a (single colour) after all of them,
  // though the import lists it second.
  std::vector<std::string> order;
  for (const Extra& e : extras) order.push_back(e.key.substr(e.key.find('/') + 1));
  CHECK((order == std::vector<std::string>{"c5/vks_ch_d", "c5/vks_wi_b", "c21/vht_ch_a", "c12/vle_hn_a", "c7/vhe_on_c",
                                           "c7/vhe_on_l", "c13/vay_wi_c", "c1/vtn_on_m", "c15/vls_on_b", "c5/vks_cs_a"}));
  CHECK(extras[9].character == 5 && extras[9].label == "vks_cs_a" && extras[9].key == "doax2_suits/c5/vks_cs_a" &&
        extras[9].records.size() == 1);
  // All 10 groups have distinct keys.
  std::set<std::string> keys;
  for (const Extra& e : extras) {
    CHECK(e.replaces == -1);
    CHECK(e.key == "doax2_suits/c" + std::to_string(e.character) + "/" + e.label);
    CHECK(!e.records.empty());
    CHECK(e.body_tpr == e.records[0].body_tpr && e.body_cat == e.records[0].body_cat &&
          e.part_tpr == e.records[0].part_tpr && e.part_cat == e.records[0].part_cat);
    keys.insert(e.key);
  }
  CHECK(keys.size() == extras.size());
  CHECK(keys.count("doax2_suits/c5/vks_wi_b") == 1 && keys.count("doax2_suits/c21/vks_wi_b") == 0);

  // Apply grouped extras on a synthetic guest (Kasumi char 5 and Hitomi char 21) and verify var[c][cos] == R and R
  // consecutive models in list[c] and records.
  std::map<uint32_t, uint8_t> mem;
  uint32_t next_alloc = 0x40000000u;
  auto put16 = [&](uint32_t a, uint16_t v) {
    mem[a] = uint8_t(v >> 8);
    mem[a + 1] = uint8_t(v);
  };
  auto put32 = [&](uint32_t a, uint32_t v) {
    for (int i = 0; i < 4; ++i) mem[a + uint32_t(i)] = uint8_t(v >> (24 - 8 * i));
  };
  auto get8 = [&](uint32_t a) -> uint8_t {
    auto it = mem.find(a);
    return it == mem.end() ? 0 : it->second;
  };
  auto get16 = [&](uint32_t a) -> uint16_t { return uint16_t((uint16_t(get8(a)) << 8) | get8(a + 1)); };
  auto get32 = [&](uint32_t a) -> uint32_t {
    return (uint32_t(get8(a)) << 24) | (uint32_t(get8(a + 1)) << 16) | (uint32_t(get8(a + 2)) << 8) | get8(a + 3);
  };
  const doa4::GuestBytes guest{get8, [&](uint32_t a, uint8_t v) { mem[a] = v; }};
  const AllocFn alloc = [&](uint32_t size) {
    const uint32_t p = next_alloc;
    next_alloc += (size + 31u) & ~31u;
    return p;
  };
  // Set up synthetic retail tables for char 5 (2 costumes, len 2, 4 records) and char 21 (3 costumes, len 3, 5 records).
  auto init_char = [&](uint32_t c, uint8_t max_c, uint32_t rec_count, uint32_t list_a, uint32_t var_a, uint32_t rec_a) {
    mem[kMaxTable + c] = max_c;
    mem[kLenTable + c] = max_c;
    put32(kListTable + 4 * c, list_a);
    put32(kVarTable + 4 * c, var_a);
    put32(kModelTable + 8 * c + 4, rec_a);
    for (uint8_t i = 0; i < max_c; ++i) {
      mem[list_a + i] = i;
      mem[var_a + i] = 1;
    }
    for (uint32_t m = 0; m < rec_count; ++m) {
      put16(rec_a + 8 * m + 0, uint16_t(100 + m));
      put16(rec_a + 8 * m + 2, uint16_t(200 + m));
      put16(rec_a + 8 * m + 4, 0xFFFF);
      put16(rec_a + 8 * m + 6, 0xFFFF);
    }
  };
  init_char(5, 2, 4, 0x82C40000u, 0x82C40100u, 0x82C50000u);
  put32(kModelTable + 8 * 6 + 4, 0x82C50000u + 8u * 4u);  // bounds char 5's record block at 4
  init_char(21, 3, 5, 0x82C40200u, 0x82C40300u, 0x82C50100u);
  put32(kModelTable + 8 * 22 + 4, 0x82C50100u + 8u * 5u);  // bounds char 21's record block at 5

  std::vector<Extra> subset;
  for (const Extra& e : extras) {
    if (e.character == 5 || e.character == 21) subset.push_back(e);
  }
  // Kasumi: vks_ch_d (3), vks_wi_b (2), vks_cs_a (1, her animal suit, last) => 3 costumes, 6 models; Hitomi: vht_ch_a (1).
  const ApplyResult r = Apply(guest, alloc, subset, {}, kMaxCostumesLimit);
  CHECK(r.errors.empty() && r.refused.empty() && r.applied.size() == 4);
  CHECK(get8(kMaxTable + 5) == 5 && get8(kLenTable + 5) == 8 && r.guard.records[5] == 10);
  CHECK(get8(kMaxTable + 21) == 4 && get8(kLenTable + 21) == 4 && r.guard.records[21] == 6);
  const uint32_t k_var = get32(kVarTable + 4 * 5);
  const uint32_t k_list = get32(kListTable + 4 * 5);
  const uint32_t k_rec = get32(kModelTable + 8 * 5 + 4);
  CHECK(get8(k_var + 2) == 3 && get8(k_var + 3) == 2 && get8(k_var + 4) == 1);
  // Consecutive models in list[5]: cos 2 (vks_ch_d) = 4, 5, 6; cos 3 (vks_wi_b) = 7, 8; cos 4 (vks_cs_a) = 9.
  for (uint32_t i = 0; i < 6; ++i) CHECK(get8(k_list + 2 + i) == uint8_t(4 + i));
  CHECK(get16(k_rec + 8 * 4) == 269 && get16(k_rec + 8 * 4 + 2) == 270 && get16(k_rec + 8 * 4 + 4) == 509);
  CHECK(get16(k_rec + 8 * 5) == 1642 && get16(k_rec + 8 * 5 + 2) == 1643);
  CHECK(get16(k_rec + 8 * 6) == 1644 && get16(k_rec + 8 * 6 + 2) == 1645);
  // vks_wi_b on Kasumi sorted c0 (1702/1703) then c1 (1700/1701):
  CHECK(get16(k_rec + 8 * 7) == 1702 && get16(k_rec + 8 * 8) == 1700);
  // vks_cs_a (271/272) is the last model she has:
  CHECK(get16(k_rec + 8 * 9) == 271 && get16(k_rec + 8 * 9 + 2) == 272);
  // Hitomi vht_ch_a: model 5, cos 3, 1 variant, 1814/1815 + 559/560 (never the vks_wi_b copy's 245/246).
  const uint32_t h_var = get32(kVarTable + 4 * 21);
  const uint32_t h_rec = get32(kModelTable + 8 * 21 + 4);
  CHECK(get8(h_var + 3) == 1 && get16(h_rec + 8 * 5) == 1814 && get16(h_rec + 8 * 5 + 4) == 559);
}

int main() {
  // The image first (before TestImageReader touches the variable and puts it back).
  std::string why;
  const std::optional<doa4_test::CostumeImage> image = doa4_test::LoadCostumeImage(&why);
  std::string why_max;
  const std::optional<std::vector<uint8_t>> max_costumes =
      image ? doa4_test::ReadImageRange(doa4_test::kMaxCostumesRange, &why_max) : std::nullopt;
  TestImageReader();
  // Checks that never touch the tables.
  TestGuardModel();
  TestGuardModelEdge();
  TestModelSet();
  TestGuardEmptySlot();
  TestVisibleCount();
  TestFileLocationSecondTable();
  TestForceFullReload();
  TestKasumiSplitGate();
  TestGroupSuitsAsExtras();
  if (image && max_costumes) {
    g_image = &*image;
    g_max_costumes = *max_costumes;
    TestFixturesAgree();
    TestRecordCounts();
    TestFileLocation();
    TestCheckSuit();
    TestApplyKasumi();
    TestApplyAyane();
    TestAllOrNothing();
    TestMaxLimit();
    TestFitting();
    TestPicksMakeTheSameTables();
    TestRecordCountsAll();
    TestRecordCountOutsideImage();
    TestFileEdges();
    TestCheckSuitEdges();
    TestCheckSuitExtra();
    TestHeadPartPair();
    TestAllocFailures();
    TestAllocBlocks();
    TestApplyInPlace();
    TestApplyManyAppends();
    TestApplyRefusals();
    TestDecideLoad();
    TestMixedSlotKey();
    TweaksThenSuitsStayWithinLimit();
    TestBoxToggledAfterSuits();
    TestCountSuits();
    TestRaiseCountRow();
    TestRaiseCountRowFollowsBox();
    TestFileLocationAvt();
    TestExtrasAlpha();
    TestExtrasSpartan();
    TestExtrasThenSuits();
    TestExtrasLimit();
    TestListLengthLimit();
    TestRecordLimit250();
    TestFormat1DuplicateLabels();
    TestV2RecordsFold();
    TestV2LenLimitCountsVariants();
    TestV2RecordsLimit();
    TestSameLabelTwoSourcesDistinct();
    TestRecordCountBounded();
    TestApplyBoundedRecords();
    TestExtraPartWords();
    TestMatchInputSameAt17And255();
    TestReplaceRefusals();
    TestReplaceAfterMultiVariant();
    TestExtrasInputOrder();
    TestOneApplyPass();
    TestExtrasAllocFailure();
    TestOldOverloadNoExtras();
    TestSplitTablePin();
    TestLeonSplitWrittenOnlyWithLeonPart();
    TestLeonSplitNotWrittenWithoutLibrary();
    TestRetailLeonUnaffected();
    TestWriteKasumiSplit();
    TestWriteSuitSplits();
    TestCheckSuitKasumiSplitOverride();
    TestApplyExcept();
    TestLimitDropsDoa2uFirst();
    TestYieldingNoneSameAsBefore();
    TestApplyToCarrySuitsVariants();
  } else if (doa4_test::ReportNoImage("costumes: the checks on the image's costume tables", image ? why_max : why)) {
    ++g_checks;
    ++g_failures;
  }
  {  // 8.3: LoaderSlotSafe guards sub_823FE150 against OOB slot/charId and NULL psVar20 in state 0
    std::unordered_map<uint32_t, uint8_t> mem;
    auto put8 = [&](uint32_t a, uint8_t v) { mem[a] = v; };
    auto put32 = [&](uint32_t a, uint32_t v) {
      for (int i = 0; i < 4; ++i) mem[a + uint32_t(i)] = uint8_t(v >> (24 - 8 * i));
    };
    const doa4::GuestBytes g{[&](uint32_t a) -> uint8_t { auto it = mem.find(a); return it == mem.end() ? 0 : it->second; }, {}};
    CHECK(!doa4::costumes::LoaderSlotSafe(g, 4));  // OOB slot
    const uint32_t row0 = kLoadSlots;
    put8(row0 + 0, 0xFF);  // idle slot -> always safe
    put8(row0 + 3, 99);
    CHECK(doa4::costumes::LoaderSlotSafe(g, 0));
    put8(row0 + 0, 0);     // state 0, charId 25 (OOB, != 0xFE) -> unsafe
    put8(row0 + 3, 25);
    CHECK(!doa4::costumes::LoaderSlotSafe(g, 0));
    put8(row0 + 3, 0xFE);  // state 0, charId 0xFE -> unsafe (psVar20 would be OOB deref)
    CHECK(!doa4::costumes::LoaderSlotSafe(g, 0));
    put8(row0 + 0, 2);     // non-0 state, charId 0xFE -> allowed (uses DAT_82c5dc6c)
    CHECK(doa4::costumes::LoaderSlotSafe(g, 0));
    put8(row0 + 0, 0);     // state 0, charId 5, but model table ptr is 0 (NULL psVar20) -> unsafe
    put8(row0 + 3, 5);
    CHECK(!doa4::costumes::LoaderSlotSafe(g, 0));
    put32(kModelTable + 8 * 5 + 4, 0x82C5E000u);  // valid non-null record table ptr -> safe
    CHECK(doa4::costumes::LoaderSlotSafe(g, 0));
  }
  std::printf("costumes: %d checks run\n", g_checks);
  if (g_failures) {
    std::printf("%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("costumes: all checks passed\n");
  return 0;
}

// Host test for src/doa4_library_layout.cpp: the ordered costume list (plan rule D1), its dense file numbers (D2), the
// second file table's bytes, the archive's appended entries and the costume table rows (rulings C51-C57).
//
// Synthetic fixtures only: costumes with SHA-1 strings chosen here, identities from library::Identity, small in-memory
// sources. No game data, no file, no port. Every expected number is written out as a literal (never computed with the
// formula under test); every refusal row asserts its exact text.
//
// Groups (all always run):
// - numbers: 3 characters x 2 costumes given out of order; the D1 order, numbers 1640..1663 and the appended entries.
// - two PCs: one list, every costume held vs none: equal second table and rows, appended entries differ only in data.
// - appended: held with no matching costume, the first match, and entries a costume does not own staying null.
// - second table: rows and both edges of the 16-bit entry bound.
// - refusals: a repeated identity (with and without a source), an all-zero identity, no file number left.
// - shuffles: two permutations across characters give equal layouts; a swap inside a character changes the list; a list
//   long enough that an unstable sort would reorder equal characters.
// Built and run by run_library_layout_test.bat. The last line is "PASSED: N checks, 0 failures" or "FAILED: N checks, M
// failures" (tools/run_host_tests.py's DEFAULT grammar).
#include "../../src/doa4_library_layout.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

static int g_failures = 0;
static int g_checks = 0;

#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      std::fflush(stdout);                                        \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

namespace lib = doa4::library;
namespace afs = doa4::afs;
using doa4::costumes::Extra;
using lib::Checked;
using lib::Costume;
using lib::Entry;
using lib::File;
using lib::HeadPair;
using lib::Layout;
using Heads = std::vector<HeadPair>;
using SourcePtr = std::shared_ptr<const afs::Source>;

// ---- fixture builders -------------------------------------------------------------------------------------------------

// 40 lower-case hex digits: 32 'c' then n as 8 hex digits.
static std::string Sha(uint32_t n) {
  char tail[9];
  std::snprintf(tail, sizeof tail, "%08x", n);
  return std::string(32, 'c') + tail;
}

static File F(const char* name, uint32_t n) { return File{name, 100, Sha(n)}; }

static bool Zero(const std::array<uint8_t, 20>& id) {
  for (uint8_t b : id)
    if (b) return false;
  return true;
}

// A library costume with its own head (four files).
static Costume Own(uint8_t ch, const char* label, const char* source, uint32_t seed) {
  Costume c;
  c.character = ch;
  c.head = lib::kOwnHead;
  c.label = label;
  c.source = source;
  c.body_tpr = F("b.tpr", seed);
  c.body_cat = F("b.cat", seed + 1);
  c.part_tpr = F("p.tpr", seed + 2);
  c.part_cat = F("p.cat", seed + 3);
  c.identity = lib::Identity(c);
  return c;
}

// A library costume wearing retail head `head` (two files).
static Costume HeadIdx(uint8_t ch, uint8_t head, const char* label, const char* source, uint32_t seed) {
  Costume c;
  c.character = ch;
  c.head = head;
  c.label = label;
  c.source = source;
  c.body_tpr = F("b.tpr", seed);
  c.body_cat = F("b.cat", seed + 1);
  c.identity = lib::Identity(c);
  return c;
}

// A colour slot (one file, no body cat; D5: its identity uses its one file). Source empty.
static Costume Colour(uint8_t ch, const char* label, uint32_t seed) {
  Costume c;
  c.character = ch;
  c.head = lib::kOwnHead;
  c.label = label;
  c.body_tpr = F("c.tpr", seed);
  c.identity = lib::Identity(c);
  return c;
}

static Entry Slot(const Costume& c, int replaces, uint16_t retail_cat, bool held = true) {
  Entry e;
  e.costume = c;
  e.held = held;
  e.replaces = replaces;
  e.retail_cat = retail_cat;
  return e;
}

static SourcePtr Src() { return std::make_shared<afs::MemorySource>(std::vector<uint8_t>(16, 0x41)); }

// A Checked the way Load makes one: a source for each present file, part sources null unless own head.
static Checked Hold(const Costume& c) {
  Checked k;
  k.costume = c;
  k.body_tpr = Src();
  if (c.body_cat) k.body_cat = Src();
  if (c.part_tpr) k.part_tpr = Src();
  if (c.part_cat) k.part_cat = Src();
  return k;
}

// ---- readers that never throw (a short vector compares unequal instead of indexing past its end) -----------------------

static std::vector<std::string> Labels(const Layout& l) {
  std::vector<std::string> out;
  for (const Entry& e : l.list) out.push_back(e.costume.label);
  return out;
}

static std::string Hex(const std::array<uint8_t, 20>& id) {
  static const char* kDigits = "0123456789abcdef";
  std::string out;
  for (uint8_t b : id) {
    out.push_back(kDigits[b >> 4]);
    out.push_back(kDigits[b & 15]);
  }
  return out;
}

static std::vector<std::string> Ids(const Layout& l) {
  std::vector<std::string> out;
  for (const Entry& e : l.list) out.push_back(Hex(e.costume.identity));
  return out;
}

// "character body_tpr body_cat part_tpr part_cat replaces label": every field of a row.
static std::string RowText(const Extra& e) {
  return std::to_string(e.character) + " " + std::to_string(e.body_tpr) + " " + std::to_string(e.body_cat) + " " +
         std::to_string(e.part_tpr) + " " + std::to_string(e.part_cat) + " " + std::to_string(e.replaces) + " " + e.label;
}

static std::vector<std::string> Rows(const std::vector<Extra>& rows) {
  std::vector<std::string> out;
  for (const Extra& e : rows) out.push_back(RowText(e));
  return out;
}

static std::vector<const afs::Source*> Ptrs(const std::vector<afs::Appended>& v) {
  std::vector<const afs::Source*> out;
  for (const afs::Appended& a : v) out.push_back(a.data.get());
  return out;
}

static void PrintList(const char* what, const std::vector<std::string>& v) {
  std::printf("  %s (%zu):", what, v.size());
  for (const std::string& s : v) std::printf(" [%s]", s.c_str());
  std::printf("\n");
}

// The heads every group binds: character 3 and 5 have two pairs, 16 one, every other character none.
static Heads TestHeads(uint32_t character) {
  switch (character) {
    case 1: return {{130, 131}};
    case 3: return {{100, 101}, {102, 103}};
    case 5: return {{110, 111}, {112, 113}};
    case 6: return {{140, 141}, {142, 143}};
    case 16: return {{120, 121}};
    default: return {};
  }
}

// ---- numbers ----------------------------------------------------------------------------------------------------------

static void TestNumbers() {
  std::printf("group: numbers\n");
  const Costume a2 = Own(2, "c2a", "s", 10), b2 = Own(2, "c2b", "s", 20);
  const Costume a9 = Own(9, "c9a", "s", 30), b9 = Own(9, "c9b", "s", 40);
  const Costume a20 = Own(20, "c20a", "s", 50), b20 = Own(20, "c20b", "s", 60);
  const std::vector<Checked> loaded = {Hold(a20), Hold(a2), Hold(a9), Hold(b20), Hold(b2), Hold(b9)};
  const Layout l = lib::Order({}, loaded);

  const std::vector<std::string> want_labels = {"c2a", "c2b", "c9a", "c9b", "c20a", "c20b"};
  CHECK(Labels(l) == want_labels);
  CHECK(l.refused.empty());
  for (const Entry& e : l.list) CHECK(e.held && e.replaces == -1 && e.retail_cat == 0xFFFF);

  // D2 spot values, written out.
  CHECK(l.FileNumber(0, 0) == 1640);
  CHECK(l.FileNumber(0, 3) == 1643);
  CHECK(l.FileNumber(3, 2) == 1654);
  CHECK(l.FileNumber(5, 3) == 1663);

  const std::vector<std::string> want_rows = {
      "2 1640 1641 1642 1643 -1 c2a",  "2 1644 1645 1646 1647 -1 c2b",  "9 1648 1649 1650 1651 -1 c9a",
      "9 1652 1653 1654 1655 -1 c9b",  "20 1656 1657 1658 1659 -1 c20a", "20 1660 1661 1662 1663 -1 c20b"};
  const std::vector<Extra> rows = l.TableRows(TestHeads);
  const std::vector<std::string> got_rows = Rows(rows);
  CHECK(got_rows == want_rows);
  if (got_rows != want_rows) PrintList("rows", got_rows);

  // Distinct across the whole list: 24 numbers, 1640..1663.
  std::set<uint32_t> numbers;
  for (const Extra& e : rows) numbers.insert({e.body_tpr, e.body_cat, e.part_tpr, e.part_cat});
  CHECK(numbers.size() == 24);
  CHECK(!numbers.empty() && *numbers.begin() == 1640 && *numbers.rbegin() == 1663);

  // Appended entries 4k + j carry costume k's file j (list order c2a c2b c9a c9b c20a c20b; loaded's index in brackets).
  const std::vector<const afs::Source*> want = {
      loaded[1].body_tpr.get(), loaded[1].body_cat.get(), loaded[1].part_tpr.get(), loaded[1].part_cat.get(),
      loaded[4].body_tpr.get(), loaded[4].body_cat.get(), loaded[4].part_tpr.get(), loaded[4].part_cat.get(),
      loaded[2].body_tpr.get(), loaded[2].body_cat.get(), loaded[2].part_tpr.get(), loaded[2].part_cat.get(),
      loaded[5].body_tpr.get(), loaded[5].body_cat.get(), loaded[5].part_tpr.get(), loaded[5].part_cat.get(),
      loaded[0].body_tpr.get(), loaded[0].body_cat.get(), loaded[0].part_tpr.get(), loaded[0].part_cat.get(),
      loaded[3].body_tpr.get(), loaded[3].body_cat.get(), loaded[3].part_tpr.get(), loaded[3].part_cat.get()};
  CHECK(Ptrs(l.AppendedEntries(loaded)) == want);
}

// ---- two PCs ----------------------------------------------------------------------------------------------------------

struct TwoPc {
  std::vector<Entry> builtin;
  std::vector<Checked> loaded;   // what Load gave (held)
  std::vector<Checked> colours;  // the colour slots' held files
};

// Characters 3 (own head, head index 1), 5 (head index 5 of 2: unreachable after Load), 7 (no heads, index 0), 16 (two
// colour slots, then an own-head costume).
static TwoPc MakeTwoPc() {
  TwoPc t;
  const Costume red = Colour(16, "colour alpha red", 900), blue = Colour(16, "colour alpha blue", 910);
  t.builtin = {Slot(red, 1, 902), Slot(blue, -1, 904)};
  t.colours = {Hold(red), Hold(blue)};
  t.loaded = {Hold(Own(16, "own16", "src2", 100)), Hold(Own(3, "own3", "src1", 110)),
              Hold(HeadIdx(5, 5, "bad5", "src2", 120)), Hold(HeadIdx(3, 1, "hd3", "src1", 130)),
              Hold(HeadIdx(7, 0, "tina7", "doax2_suits", 140))};
  return t;
}

static void TestTwoPcs() {
  std::printf("group: two PCs\n");
  const TwoPc t = MakeTwoPc();
  for (const Entry& e : t.builtin) CHECK(!Zero(e.costume.identity));
  for (const Checked& c : t.loaded) CHECK(!Zero(c.costume.identity));

  const Layout every = lib::Order(t.builtin, t.loaded);
  Layout none = every;
  for (Entry& e : none.list) e.held = false;

  const std::vector<std::string> want_labels = {"own3", "hd3", "bad5", "tina7", "colour alpha red", "colour alpha blue",
                                                "own16"};
  CHECK(Labels(every) == want_labels);
  CHECK(every.refused.empty());
  bool all_held = !every.list.empty();
  for (const Entry& e : every.list) all_held = all_held && e.held;
  CHECK(all_held);

  // Second table: equal on both PCs, 28 rows, spot rows written out (archive 2, entries 1000..1027).
  const std::vector<uint8_t> t_every = every.SecondTable(2, 1000), t_none = none.SecondTable(2, 1000);
  CHECK(t_every.size() == 112);
  CHECK(t_every == t_none);
  CHECK(t_every.size() == 112 && t_every[0] == 2 && t_every[1] == 0 && t_every[2] == 0x03 && t_every[3] == 0xE8);
  CHECK(t_every.size() == 112 && t_every[108] == 2 && t_every[109] == 0 && t_every[110] == 0x04 && t_every[111] == 0x03);

  // Rows: equal field by field, and the expected ones (C52).
  const std::vector<std::string> want_rows = {
      "3 1640 1641 1642 1643 -1 own3",                    // own head: +2, +3
      "3 1644 1645 102 103 -1 hd3",                       // head index 1: her second pair
      "5 1648 1649 65535 65535 -1 bad5",                  // index 5 of 2 pairs: no part
      "7 1652 1653 65535 65535 -1 tina7",                 // empty head list, index 0: no part
      "16 1656 902 65535 65535 1 colour alpha red",       // colour slot: {1640 + 4k, retail cat}, its replaces
      "16 1660 904 65535 65535 -1 colour alpha blue",     // colour slot appended
      "16 1664 1665 1666 1667 -1 own16"};
  const std::vector<std::string> r_every = Rows(every.TableRows(TestHeads)), r_none = Rows(none.TableRows(TestHeads));
  CHECK(r_every == want_rows);
  if (r_every != want_rows) PrintList("rows", r_every);
  CHECK(r_every == r_none);
  // No heads function bound: counted as an empty head list for every character, so a retail-head costume names no part
  // (C52's "any other index"); own-head and colour rows do not ask for heads and stay as they are. Never throws.
  const std::vector<std::string> want_unbound = {
      "3 1640 1641 1642 1643 -1 own3",           "3 1644 1645 65535 65535 -1 hd3",
      "5 1648 1649 65535 65535 -1 bad5",         "7 1652 1653 65535 65535 -1 tina7",
      "16 1656 902 65535 65535 1 colour alpha red", "16 1660 904 65535 65535 -1 colour alpha blue",
      "16 1664 1665 1666 1667 -1 own16"};
  std::vector<std::string> r_unbound;
  try {
    r_unbound = Rows(every.TableRows({}));
  } catch (...) {
    r_unbound = {"threw"};
  }
  CHECK(r_unbound == want_unbound);
  if (r_unbound != want_unbound) PrintList("rows, no heads function", r_unbound);

  // Appended entries: same size; null everywhere on the PC that holds nothing, data exactly where the held side has files.
  std::vector<Checked> held = t.loaded;
  held.insert(held.end(), t.colours.begin(), t.colours.end());
  const std::vector<const afs::Source*> p_every = Ptrs(every.AppendedEntries(held)), p_none = Ptrs(none.AppendedEntries(held));
  const Checked &own16 = t.loaded[0], &own3 = t.loaded[1], &bad5 = t.loaded[2], &hd3 = t.loaded[3], &tina7 = t.loaded[4];
  const std::vector<const afs::Source*> want = {
      own3.body_tpr.get(),  own3.body_cat.get(),  own3.part_tpr.get(),  own3.part_cat.get(),   // k0
      hd3.body_tpr.get(),   hd3.body_cat.get(),   nullptr,              nullptr,               // k1: retail head
      bad5.body_tpr.get(),  bad5.body_cat.get(),  nullptr,              nullptr,               // k2
      tina7.body_tpr.get(), tina7.body_cat.get(), nullptr,              nullptr,               // k3
      t.colours[0].body_tpr.get(), nullptr,       nullptr,              nullptr,               // k4: colour slot
      t.colours[1].body_tpr.get(), nullptr,       nullptr,              nullptr,               // k5
      own16.body_tpr.get(), own16.body_cat.get(), own16.part_tpr.get(), own16.part_cat.get()}; // k6
  CHECK(p_every == want);
  CHECK(p_none.size() == 28 && p_every.size() == 28);
  bool none_null = p_none.size() == 28;
  for (const afs::Source* p : p_none) none_null = none_null && p == nullptr;
  CHECK(none_null);
  size_t with_data = 0;
  for (const afs::Source* p : p_every) with_data += p != nullptr;
  CHECK(with_data == 16);  // 4 + 2 + 2 + 2 + 1 + 1 + 4
}

// ---- appended ---------------------------------------------------------------------------------------------------------

static void TestAppended() {
  std::printf("group: appended\n");
  const TwoPc t = MakeTwoPc();
  const Layout l = lib::Order(t.builtin, t.loaded);
  CHECK(l.list.size() == 7);

  // Held, but own16 has no Checked in `held`: its four entries null (C55), the others as before.
  {
    std::vector<Checked> held = {t.loaded[1], t.loaded[2], t.loaded[3], t.loaded[4], t.colours[0], t.colours[1]};
    const std::vector<const afs::Source*> p = Ptrs(l.AppendedEntries(held));
    CHECK(p.size() == 28);
    CHECK(p.size() == 28 && p[0] == t.loaded[1].body_tpr.get());  // own3's body tpr still there
    CHECK(p.size() == 28 && p[24] == nullptr && p[25] == nullptr && p[26] == nullptr && p[27] == nullptr);
    CHECK(p.size() == 28 && p[16] == t.colours[0].body_tpr.get());
  }
  // The first Checked of an equal identity is used.
  {
    const Checked second = Hold(t.loaded[1].costume);  // own3 again, other sources
    std::vector<Checked> held = {t.loaded[1], second};
    const std::vector<const afs::Source*> p = Ptrs(l.AppendedEntries(held));
    CHECK(p.size() == 28 && p[0] == t.loaded[1].body_tpr.get() && p[3] == t.loaded[1].part_cat.get());
    std::vector<Checked> held2 = {second, t.loaded[1]};
    const std::vector<const afs::Source*> p2 = Ptrs(l.AppendedEntries(held2));
    CHECK(p2.size() == 28 && p2[0] == second.body_tpr.get() && p2[3] == second.part_cat.get());
  }
  // Poked Checked (Load never makes these): a colour slot's Checked with a body cat source, a retail-head costume's with
  // part sources. The entries the costume does not own stay null.
  {
    Checked red = t.colours[0];
    red.body_cat = Src();
    red.part_tpr = Src();
    red.part_cat = Src();
    Checked hd3 = t.loaded[3];
    hd3.part_tpr = Src();
    hd3.part_cat = Src();
    const std::vector<const afs::Source*> p = Ptrs(l.AppendedEntries({red, hd3}));
    CHECK(p.size() == 28 && p[16] == red.body_tpr.get() && p[17] == nullptr && p[18] == nullptr && p[19] == nullptr);
    CHECK(p.size() == 28 && p[4] == hd3.body_tpr.get() && p[5] == hd3.body_cat.get() && p[6] == nullptr && p[7] == nullptr);
  }
  // An empty list: no entries.
  CHECK(Layout{}.AppendedEntries(t.loaded).empty());
}

// ---- second table -----------------------------------------------------------------------------------------------------

static void TestSecondTable() {
  std::printf("group: second table\n");
  const Layout l = lib::Order({}, {Hold(Own(4, "x", "s", 200)), Hold(Own(4, "y", "s", 210))});
  CHECK(l.list.size() == 2);

  const std::vector<uint8_t> t = l.SecondTable(1, 0x1234);
  const std::vector<uint8_t> want = {1, 0, 0x12, 0x34, 1, 0, 0x12, 0x35, 1, 0, 0x12, 0x36, 1, 0, 0x12, 0x37,
                                     1, 0, 0x12, 0x38, 1, 0, 0x12, 0x39, 1, 0, 0x12, 0x3A, 1, 0, 0x12, 0x3B};
  CHECK(t == want);

  // first_entry + 4N == 65536: rows, the last one entry 0xFFFF; 65537: none.
  const std::vector<uint8_t> edge = l.SecondTable(3, 65528);
  CHECK(edge.size() == 32);
  CHECK(edge.size() == 32 && edge[0] == 3 && edge[2] == 0xFF && edge[3] == 0xF8);
  CHECK(edge.size() == 32 && edge[28] == 3 && edge[29] == 0 && edge[30] == 0xFF && edge[31] == 0xFF);
  CHECK(l.SecondTable(3, 65529).empty());
  CHECK(l.SecondTable(3, 0xFFFFFFFFu).empty());  // no wrap of first_entry + 4N
  CHECK(Layout{}.SecondTable(1, 0).empty());
}

// ---- refusals ---------------------------------------------------------------------------------------------------------

static void TestRefusals() {
  std::printf("group: refusals\n");
  // A repeated identity: the first in D1 order stays; the refused one takes no k.
  {
    const Costume orig = Own(4, "orig", "src1", 300);
    Costume dup = orig;
    dup.label = "dup";
    dup.source = "src2";
    const Costume other = Own(4, "other", "src1", 310);
    const Layout l = lib::Order({}, {Hold(orig), Hold(dup), Hold(other)});
    CHECK(Labels(l) == (std::vector<std::string>{"orig", "other"}));
    CHECK(l.refused == (std::vector<std::string>{"src2/dup: the same costume as src1/orig"}));
    if (l.refused.size() != 1) PrintList("refused", l.refused);
    const std::vector<std::string> rows = Rows(l.TableRows(TestHeads));
    CHECK(rows == (std::vector<std::string>{"4 1640 1641 1642 1643 -1 orig", "4 1644 1645 1646 1647 -1 other"}));
  }
  // Empty sources on both sides: a colour slot, then a loaded costume of the same identity.
  {
    const Costume red = Colour(16, "colour alpha red", 900);
    Costume again = red;
    again.label = "red again";
    const Layout l = lib::Order({Slot(red, 1, 902)}, {Hold(again)});
    CHECK(Labels(l) == (std::vector<std::string>{"colour alpha red"}));
    CHECK(l.refused == (std::vector<std::string>{"red again: the same costume as colour alpha red"}));
  }
  // An all-zero identity (C43): refused by that reason, both times (never "the same costume as"); no k taken.
  {
    Costume z1 = Own(6, "z1", "src3", 400), z2 = Own(6, "z2", "src3", 410);
    z1.identity = {};
    z2.identity = {};
    const Costume ok = Own(6, "ok", "src3", 420);
    const Layout l = lib::Order({}, {Hold(z1), Hold(z2), Hold(ok)});
    CHECK(Labels(l) == (std::vector<std::string>{"ok"}));
    CHECK(l.refused == (std::vector<std::string>{"src3/z1: its identity could not be computed",
                                                 "src3/z2: its identity could not be computed"}));
    if (l.refused.size() != 2) PrintList("refused", l.refused);
    CHECK(Rows(l.TableRows(TestHeads)) == (std::vector<std::string>{"6 1640 1641 1642 1643 -1 ok"}));
  }
  // No file number left: k = 15972 is the last (numbers 65528..65531); k = 15973 would need 65535, which is "no file".
  {
    std::vector<Checked> loaded;
    loaded.reserve(15975);
    for (uint32_t i = 0; i < 15975; ++i) {
      Checked c;
      c.costume.character = 0;
      c.costume.label = "n" + std::to_string(i);
      c.costume.body_cat = File{};
      c.costume.part_tpr = File{};
      c.costume.part_cat = File{};
      c.costume.identity.fill(0x5A);
      c.costume.identity[0] = uint8_t(i >> 24);
      c.costume.identity[1] = uint8_t(i >> 16);
      c.costume.identity[2] = uint8_t(i >> 8);
      c.costume.identity[3] = uint8_t(i);
      loaded.push_back(std::move(c));
    }
    // Two refused entries before the limit (an all-zero identity first, a repeat of n0 after it): they take no k, so the
    // limit still falls between n15972 and n15973.
    Checked z = loaded[0];
    z.costume.label = "z";
    z.costume.identity = {};
    Checked d = loaded[0];
    d.costume.label = "d";
    loaded.insert(loaded.begin() + 1, d);
    loaded.insert(loaded.begin(), z);
    // Two more PAST the limit: C53's reason order (zero identity, then repeat, then no number) names them by their identity
    // reason, never "no file number left".
    Checked z2 = z, d2 = d;
    z2.costume.label = "z2";
    d2.costume.label = "d2";
    loaded.push_back(z2);
    loaded.push_back(d2);
    const Layout l = lib::Order({}, loaded);
    CHECK(l.list.size() == 15973);
    CHECK(l.refused == (std::vector<std::string>{"z: its identity could not be computed", "d: the same costume as n0",
                                                 "n15973: no file number left", "n15974: no file number left",
                                                 "z2: its identity could not be computed", "d2: the same costume as n0"}));
    if (l.refused.size() != 6) PrintList("refused", l.refused);
    const std::vector<Extra> rows = l.TableRows(TestHeads);
    CHECK(rows.size() == 15973 && RowText(rows.back()) == "0 65528 65529 65530 65531 -1 n15972");
    CHECK(rows.size() == 15973 && RowText(rows[15971]) == "0 65524 65525 65526 65527 -1 n15971");
  }
}

// ---- shuffles ---------------------------------------------------------------------------------------------------------

struct Shuffle {
  std::vector<Entry> builtin;
  std::vector<Checked> loaded;
};

static void TestShuffles() {
  std::printf("group: shuffles\n");
  // Characters 1, 6, 11. Character 6 holds a repeated identity, character 11 an all-zero one and two colour slots.
  const Costume a1 = Own(1, "a1", "s", 500), b1 = HeadIdx(1, 0, "b1", "s", 510);
  const Costume a6 = HeadIdx(6, 1, "a6", "s", 520), b6 = Own(6, "b6", "s", 530), c6 = HeadIdx(6, 0, "c6", "t", 540);
  Costume d6 = b6;
  d6.label = "d6";
  d6.source = "t";
  const Costume a11 = Own(11, "a11", "s", 560);
  Costume z11 = Own(11, "z11", "s", 570);
  z11.identity = {};
  const Costume b11 = HeadIdx(11, 0, "b11", "s", 580);
  const Entry r1 = Slot(Colour(1, "colour one", 590), 0, 700), r11 = Slot(Colour(11, "colour x", 600), 2, 702),
              s11 = Slot(Colour(11, "colour y", 610), -1, 704);

  // Each character's own order kept; the characters interleaved two different ways.
  const Shuffle p1 = {{r11, r1, s11}, {Hold(a6), Hold(a11), Hold(a1), Hold(b6), Hold(z11), Hold(c6), Hold(b1), Hold(d6), Hold(b11)}};
  const Shuffle p2 = {{r1, r11, s11}, {Hold(a11), Hold(z11), Hold(b11), Hold(a1), Hold(a6), Hold(b6), Hold(b1), Hold(c6), Hold(d6)}};
  const Layout l1 = lib::Order(p1.builtin, p1.loaded), l2 = lib::Order(p2.builtin, p2.loaded);

  const std::vector<std::string> want_labels = {"colour one", "a1", "b1", "a6", "b6", "c6", "colour x", "colour y", "a11", "b11"};
  CHECK(Labels(l1) == want_labels);
  if (Labels(l1) != want_labels) PrintList("labels", Labels(l1));
  CHECK(Labels(l2) == want_labels);
  CHECK(Ids(l1) == Ids(l2) && !Ids(l1).empty());
  const std::vector<std::string> want_refused = {"t/d6: the same costume as s/b6", "s/z11: its identity could not be computed"};
  CHECK(l1.refused == want_refused);
  CHECK(l2.refused == want_refused);
  const std::vector<std::string> rows1 = Rows(l1.TableRows(TestHeads)), rows2 = Rows(l2.TableRows(TestHeads));
  CHECK(rows1 == rows2 && rows1.size() == 10);
  CHECK(rows1.size() == 10 && rows1[0] == "1 1640 700 65535 65535 0 colour one");
  CHECK(rows1.size() == 10 && rows1[3] == "6 1652 1653 142 143 -1 a6");
  CHECK(rows1.size() == 10 && rows1[9] == "11 1676 1677 65535 65535 -1 b11");
  CHECK(l1.SecondTable(1, 50) == l2.SecondTable(1, 50) && l1.SecondTable(1, 50).size() == 160);

  // Swapping two costumes of the SAME character changes the list: the order is the input's, not a sort by identity.
  const Shuffle p3 = {p1.builtin, {Hold(b6), Hold(a11), Hold(a1), Hold(a6), Hold(z11), Hold(c6), Hold(b1), Hold(d6), Hold(b11)}};
  const Layout l3 = lib::Order(p3.builtin, p3.loaded);
  CHECK(Labels(l3) == (std::vector<std::string>{"colour one", "a1", "b1", "b6", "a6", "c6", "colour x", "colour y", "a11", "b11"}));
  CHECK(Labels(l3) != Labels(l1));
  // The same for two colour slots of one character.
  const Layout l4 = lib::Order({s11, r1, r11}, p1.loaded);
  CHECK(Labels(l4) == (std::vector<std::string>{"colour one", "a1", "b1", "a6", "b6", "c6", "colour y", "colour x", "a11", "b11"}));

  // A long list (4 characters x 15, given round-robin): every character's costumes stay in input order.
  {
    std::vector<Checked> loaded;
    const uint8_t chars[4] = {19, 0, 12, 7};
    for (uint32_t i = 0; i < 15; ++i)
      for (uint8_t ch : chars) {
        const std::string label = "c" + std::to_string(ch) + "-" + std::to_string(i);
        loaded.push_back(Hold(Own(ch, label.c_str(), "s", 1000 + 10 * (100 * ch + i))));
      }
    const Layout l = lib::Order({}, loaded);
    std::vector<std::string> want;
    for (uint8_t ch : {0, 7, 12, 19})
      for (uint32_t i = 0; i < 15; ++i) want.push_back("c" + std::to_string(ch) + "-" + std::to_string(i));
    CHECK(Labels(l) == want);
    if (Labels(l) != want) PrintList("labels", Labels(l));
  }
}

// ---- v1_numbers_unchanged (Task 4): a format 1 only library keeps BASE c157714's numbers, rows, appended entries and
// second table byte for byte. The expected strings were printed by this same function run on BASE (before any Task 4
// source change; np_runs/d2u2/t4/logs/pin_base.log) and pasted here: they are BASE's output, not values typed from reading.

static std::string HexBytes(const std::vector<uint8_t>& v) {
  static const char* kDigits = "0123456789abcdef";
  std::string out;
  for (uint8_t b : v) {
    out.push_back(kDigits[b >> 4]);
    out.push_back(kDigits[b & 15]);
  }
  return out;
}

static std::string Joined(const std::vector<std::string>& v) {
  std::string out;
  for (const std::string& s : v) out += "[" + s + "]";
  return out;
}

static void CheckPin(const char* what, const std::string& got, const std::string& want) {
  ++g_checks;
  if (got != want) {
    std::printf("FAIL v1_numbers_unchanged %s:\n  got  %s\n  want %s\n", what, got.c_str(), want.c_str());
    std::fflush(stdout);
    ++g_failures;
  }
}

static void TestV1NumbersUnchanged() {
  std::printf("group: v1_numbers_unchanged\n");
  const std::vector<Entry> builtin = {Slot(Colour(16, "colour red", 900), 1, 700),
                                      Slot(Colour(16, "colour blue", 901), -1, 701)};
  const std::vector<Checked> loaded = {Hold(Own(20, "o20", "t", 40)), Hold(Own(3, "o3", "s", 10)),
                                       Hold(HeadIdx(3, 1, "h3", "s", 20)), Hold(HeadIdx(5, 0, "h5", "t", 30)),
                                       Hold(HeadIdx(7, 0, "h7", "t", 50)), Hold(Own(3, "dup3", "s", 10))};
  const Layout l = lib::Order(builtin, loaded);
  std::vector<std::string> numbers;
  for (size_t k = 0; k < l.list.size(); ++k) {
    std::string n;
    for (uint32_t j = 0; j < 4; ++j) n += (j ? " " : "") + std::to_string(l.FileNumber(k, j));
    numbers.push_back(n);
  }
  std::vector<Checked> held = loaded;
  for (const Entry& e : builtin) held.push_back(Hold(e.costume));
  const std::vector<afs::Appended> app = l.AppendedEntries(held);
  std::string mask;
  for (const afs::Appended& a : app) mask += a.data ? '1' : '0';
  const std::string got_labels = Joined(Labels(l)), got_numbers = Joined(numbers);
  const std::string got_rows = Joined(Rows(l.TableRows(TestHeads))), got_refused = Joined(l.refused);
  const std::string got_second = HexBytes(l.SecondTable(3, 2000));
  std::printf("PIN labels=%s\nPIN numbers=%s\nPIN rows=%s\nPIN refused=%s\nPIN appended=%s\nPIN second=%s\n",
              got_labels.c_str(), got_numbers.c_str(), got_rows.c_str(), got_refused.c_str(), mask.c_str(),
              got_second.c_str());
  CheckPin("labels", got_labels, "[o3][h3][h5][h7][colour red][colour blue][o20]");
  CheckPin("numbers", got_numbers,
           "[1640 1641 1642 1643][1644 1645 1646 1647][1648 1649 1650 1651][1652 1653 1654 1655][1656 1657 1658 1659]"
           "[1660 1661 1662 1663][1664 1665 1666 1667]");
  CheckPin("rows", got_rows,
           "[3 1640 1641 1642 1643 -1 o3][3 1644 1645 102 103 -1 h3][5 1648 1649 110 111 -1 h5]"
           "[7 1652 1653 65535 65535 -1 h7][16 1656 700 65535 65535 1 colour red][16 1660 701 65535 65535 -1 colour blue]"
           "[20 1664 1665 1666 1667 -1 o20]");
  CheckPin("refused", got_refused, "[s/dup3: the same costume as s/o3]");
  CheckPin("appended", mask, "1111110011001100100010001111");
  CheckPin("second", got_second,
           "030007d0030007d1030007d2030007d3030007d4030007d5030007d6030007d7030007d8030007d9030007da030007db030007dc"
           "030007dd030007de030007df030007e0030007e1030007e2030007e3030007e4030007e5030007e6030007e7030007e8030007e9"
           "030007ea030007eb");
}

// ---- format 2 outfits (Task 4): numbering, rows and appended entries ----------------------------------------------------

static lib::FilePair Pair(const char* stem, uint32_t seed) {
  return lib::FilePair{F((std::string(stem) + ".tpr").c_str(), seed), F((std::string(stem) + ".cat").c_str(), seed + 1)};
}

static lib::PartRef PartRow(const char* id, uint32_t seed) {
  lib::PartRef r;
  r.kind = lib::PartRef::Kind::kPart;
  r.id = id;
  r.files = Pair(id, seed);
  r.row_name = "ROW";
  return r;
}

static lib::PartRef NoneRow() {
  lib::PartRef r;
  r.kind = lib::PartRef::Kind::kNone;
  r.row_name = "ORIGINAL";
  return r;
}

static lib::PartRef RetailRow(uint8_t n) {
  lib::PartRef r;
  r.kind = lib::PartRef::Kind::kRetail;
  r.retail = n;
  return r;
}

// A checked outfit the way Load makes one: bodies[i] (a `body default` is a copy of body 0's pair and shares its held
// sources), one held pair per kPart row (null for none and retail rows); identity from library::Identity.
static lib::CheckedOutfit HoldOutfit(int ch, const char* label, const char* source, const std::vector<lib::FilePair>& bodies,
                                     const std::vector<lib::PartRef>& parts, const std::vector<bool>& is_default = {}) {
  lib::CheckedOutfit k;
  k.outfit.character = ch;
  k.outfit.label = label;
  k.outfit.source = source;
  k.outfit.underwear = int(bodies.size());
  k.outfit.bodies = bodies;
  k.outfit.parts = parts;
  k.outfit.identity = lib::Identity(k.outfit);
  for (size_t u = 0; u < bodies.size(); ++u) {
    if (u < is_default.size() && is_default[u]) {
      k.bodies.push_back(k.bodies[0]);
    } else {
      k.bodies.push_back(lib::HeldPair{Src(), Src()});
    }
  }
  for (const lib::PartRef& p : parts) {
    k.parts.push_back(p.kind == lib::PartRef::Kind::kPart ? lib::HeldPair{Src(), Src()} : lib::HeldPair{});
  }
  return k;
}

static std::string Records(const Extra& e) {
  std::string out;
  for (const doa4::costumes::ExtraRecord& r : e.records) {
    out += "[" + std::to_string(r.body_tpr) + " " + std::to_string(r.body_cat) + " " + std::to_string(r.part_tpr) + " " +
           std::to_string(r.part_cat) + "]";
  }
  return out;
}

// v2_part_numbered_once: a part takes 2 numbers at its first use by a listed outfit and none after; an outfit takes 2 per
// distinct body (`body default` reuses body 0's); format 1 entries keep 4 each, densely around the outfits.
static void TestV2PartNumberedOnce() {
  std::printf("group: v2_part_numbered_once\n");
  const lib::PartRef pk1 = PartRow("pk1", 500), pk2 = PartRow("pk2", 510), pk3 = PartRow("pk3", 520);
  const lib::CheckedOutfit a = HoldOutfit(3, "A", "d", {Pair("a0", 600), Pair("a1", 610)}, {pk1, pk2});
  const lib::CheckedOutfit b = HoldOutfit(3, "B", "d", {Pair("b0", 620)}, {pk1, NoneRow(), pk3});
  // body default: bodies 0 and 1 are one pair; body 2 its own. Retail row 1 of character 5 (TestHeads: 112, 113).
  const lib::CheckedOutfit c =
      HoldOutfit(5, "C", "d", {Pair("c0", 630), Pair("c0", 630), Pair("c2", 640)}, {RetailRow(1)}, {false, true, false});
  const std::vector<Checked> loaded = {Hold(Own(5, "o5", "s", 60)), Hold(Own(3, "o3", "s", 10))};
  const Layout l = lib::Order({}, loaded, {c, a, b});
  CHECK(Joined(Labels(l)) == "[o3][A][B][o5][C]");
  CHECK(l.refused.empty());
  // First numbers: o3 4, A 2 bodies + pk1 + pk2 = 8, B 1 body + its no-part pair + pk3 = 6 (pk1 already numbered), o5 4,
  // C 2 distinct bodies.
  // Task 11c: B (rows {pk1, none, pk3}) is mixed, so rule 2 gives body b0 own 1652-1653, its no-part pair 1654-1655, pk3
  // 1656-1657; o5 and C move by 2 (1658, 1662); A (both rows part) and C (R = 1) are not mixed.
  CHECK(l.list.size() == 5 && l.FileNumber(0, 0) == 1640 && l.FileNumber(1, 0) == 1644 && l.FileNumber(2, 0) == 1652 &&
        l.FileNumber(3, 0) == 1658 && l.FileNumber(4, 0) == 1662);
  CHECK(l.SecondTable(3, 2000).size() == 4 * 26);  // 4 + 8 + 6 + 4 + 4 numbers
  const std::vector<Extra> rows = l.TableRows(TestHeads);
  CHECK(rows.size() == 5);
  if (rows.size() != 5) return;
  CHECK(RowText(rows[0]) == "3 1640 1641 1642 1643 -1 o3" && rows[0].records.empty());
  // v = r * U + u
  CHECK(Records(rows[1]) == "[1644 1645 1648 1649][1646 1647 1648 1649][1644 1645 1650 1651][1646 1647 1650 1651]");
  // Task 11c: B's none row (record 1) takes b0's no-part pair 1654-1655; its part rows keep b0's own pair 1652-1653.
  CHECK(Records(rows[2]) == "[1652 1653 1648 1649][1654 1655 65535 65535][1652 1653 1656 1657]");
  CHECK(RowText(rows[3]) == "5 1658 1659 1660 1661 -1 o5");
  CHECK(Records(rows[4]) == "[1662 1663 112 113][1662 1663 112 113][1664 1665 112 113]");
  // same_label_two_sources_distinct (layout half): a library row's key is "<source>/<label>", a colour slot's is empty.
  CHECK(rows[0].key == "s/o3" && rows[1].key == "d/A" && rows[4].key == "d/C");
  {
    const Layout s = lib::Order({Slot(Colour(16, "colour red", 900), 1, 700)}, {Hold(Own(16, "colour", "s", 70))});
    const std::vector<Extra> srows = s.TableRows(TestHeads);
    CHECK(srows.size() == 2 && srows[0].key.empty() && srows[1].key == "s/colour");
  }
  // Record 0 is also the row's own fields; one list entry, replaces -1.
  CHECK(RowText(rows[1]) == "3 1644 1645 1648 1649 -1 A" && RowText(rows[4]) == "5 1662 1663 112 113 -1 C");
  // Appended entries: each number's held source, the part from the outfit that numbered it.
  // Task 11c: 26 entries; B's no-part pair (entries 14-15) carries b0's own sources, pk3 moves to 16-17, C to 22-25.
  std::vector<Checked> held = loaded;
  const std::vector<afs::Appended> app = l.AppendedEntries(held, {a, b, c});
  CHECK(app.size() == 26);
  if (app.size() != 26) return;
  const std::vector<const afs::Source*> p = Ptrs(app);
  CHECK(p[4] == a.bodies[0].tpr.get() && p[5] == a.bodies[0].cat.get() && p[6] == a.bodies[1].tpr.get() &&
        p[7] == a.bodies[1].cat.get());
  CHECK(p[8] == a.parts[0].tpr.get() && p[9] == a.parts[0].cat.get() && p[10] == a.parts[1].tpr.get() &&
        p[11] == a.parts[1].cat.get());
  CHECK(p[12] == b.bodies[0].tpr.get() && p[13] == b.bodies[0].cat.get() && p[14] == b.bodies[0].tpr.get() &&
        p[15] == b.bodies[0].cat.get() && p[16] == b.parts[2].tpr.get() && p[17] == b.parts[2].cat.get());
  CHECK(p[22] == c.bodies[0].tpr.get() && p[23] == c.bodies[0].cat.get() && p[24] == c.bodies[2].tpr.get() &&
        p[25] == c.bodies[2].cat.get());
  // Not held: placeholders, same count.
  const std::vector<afs::Appended> none = l.AppendedEntries({}, {});
  bool all_null = none.size() == 26;
  for (const afs::Appended& x : none) all_null = all_null && !x.data;
  CHECK(all_null);
}

// An outfit refused by Order takes no numbers: the part it would have numbered first is numbered by the next listed outfit.
// Its refusal names it "<source>/<label>"; "no file number left" refuses an outfit whose numbers would pass 0xFFFE, and a
// later smaller entry that still fits takes the numbers.
static void TestV2RefusedTakesNoNumbers() {
  std::printf("group: v2 refused outfit takes no numbers\n");
  const lib::PartRef pk9 = PartRow("pk9", 700);
  lib::CheckedOutfit x = HoldOutfit(4, "X", "d", {Pair("x0", 710)}, {pk9});
  x.outfit.identity = {};
  const lib::CheckedOutfit y = HoldOutfit(4, "Y", "d", {Pair("y0", 720)}, {pk9});
  const lib::CheckedOutfit y2 = HoldOutfit(4, "Y2", "e", {Pair("y0", 720)}, {pk9});  // Y's identity
  const Layout l = lib::Order({}, {}, {x, y, y2});
  CHECK(Joined(Labels(l)) == "[Y]");
  CHECK(Joined(l.refused) == "[d/X: its identity could not be computed][e/Y2: the same costume as d/Y]");
  const std::vector<Extra> rows = l.TableRows(TestHeads);
  CHECK(rows.size() == 1 && Records(rows[0]) == "[1640 1641 1642 1643]");
  CHECK(l.SecondTable(3, 2000).size() == 16);

  // The number limit: 15973 format 1 entries end at 65531 (as TestRefusals); an outfit of 3 number pairs (2 bodies and a
  // part: 6 numbers) would need 65532..65537 and is refused by name; an outfit of 2 numbers after it (one body, a none
  // row) still fits: 65532..65533.
  std::vector<Checked> loaded;
  loaded.reserve(15973);
  for (uint32_t i = 0; i < 15973; ++i) {
    Checked k;
    k.costume.character = 0;
    k.costume.label = "n" + std::to_string(i);
    k.costume.body_cat = File{};
    k.costume.part_tpr = File{};
    k.costume.part_cat = File{};
    k.costume.identity.fill(0x5A);
    k.costume.identity[0] = uint8_t(i >> 24);
    k.costume.identity[1] = uint8_t(i >> 16);
    k.costume.identity[2] = uint8_t(i >> 8);
    k.costume.identity[3] = uint8_t(i);
    loaded.push_back(std::move(k));
  }
  const lib::CheckedOutfit big = HoldOutfit(0, "Big", "d", {Pair("g0", 730), Pair("g1", 740)}, {PartRow("pq", 750)});
  const lib::CheckedOutfit small = HoldOutfit(0, "Small", "d", {Pair("s0", 760)}, {NoneRow()});
  const Layout m = lib::Order({}, loaded, {big, small});
  CHECK(m.list.size() == 15974);
  CHECK(Joined(m.refused) == "[d/Big: no file number left]");
  const std::vector<Extra> mrows = m.TableRows(TestHeads);
  CHECK(mrows.size() == 15974 && Records(mrows.back()) == "[65532 65533 65535 65535]");
  CHECK(m.SecondTable(3, 0).size() == 4 * (4 * 15973 + 2));
}

// ---- head-part splits (DOA2U Task 5): Layout::SplitRecords into costumes::CheckSplits / WriteSplitsAndCheck --------------

namespace co = doa4::costumes;

// key: why, joined with " | " in key order (a std::map's order).
static std::string RefusedText(const std::map<std::string, std::string>& m) {
  std::string out;
  for (const auto& [k, why] : m) out += (out.empty() ? "" : " | ") + k + ": " + why;
  return out;
}

// Synthetic splits: every character {0, 0} except 3 = {0xA00000, 0x200000} (a split character) and 1 = {0, 0x200000} (a
// half-zero pair no real table holds: it is not "no room", its body limit is 0).
static co::Splits SynthSplits() {
  co::Splits s{};
  s[3] = {0xA00000, 0x200000};
  s[1] = {0, 0x200000};
  return s;
}

static co::SplitRecord Rec(const char* key, uint8_t ch, uint64_t btpr, uint64_t bcat) {
  co::SplitRecord r;
  r.key = key;
  r.character = ch;
  r.bodies.push_back({{"b.tpr", btpr}, {"b.cat", bcat}});
  return r;
}
static co::SplitRecord WithPart(co::SplitRecord r, uint64_t ptpr, uint64_t pcat) {
  r.parts.push_back({{"p.tpr", ptpr}, {"p.cat", pcat}});
  return r;
}

// Guest memory for WriteSplitsAndCheck: unset bytes read 0 (every split {0, 0} until set); records written addresses.
struct SplitGuest {
  std::map<uint32_t, uint8_t> bytes;
  std::set<uint32_t> written;
  doa4::GuestBytes guest{[this](uint32_t a) {
                           auto it = bytes.find(a);
                           return it == bytes.end() ? uint8_t(0) : it->second;
                         },
                         [this](uint32_t a, uint8_t v) {
                           bytes[a] = v;
                           written.insert(a);
                         }};
  void Set(uint32_t c, uint32_t tpr, uint32_t cat) {
    for (int i = 0; i < 4; ++i) {
      bytes[co::kSplitTable + 8 * c + uint32_t(i)] = uint8_t(tpr >> (24 - 8 * i));
      bytes[co::kSplitTable + 8 * c + 4 + uint32_t(i)] = uint8_t(cat >> (24 - 8 * i));
    }
  }
};

static Costume Sized(Costume c, uint64_t btpr, uint64_t bcat) {  // sizes are not part of the identity
  c.body_tpr.size = btpr;
  c.body_cat->size = bcat;
  return c;
}

// own_head_on_unsplit_character_refused: through Order, TableRows and SplitRecords. A format 1 own head and a format 2
// `part` row on a {0, 0} character are refused "no room"; a retail head on a split character, format 1 head 0 and
// retail:0 on an empty head list (records without a part) and a `none` row are not; the half-zero pair is refused by its
// body limit 0, not as "no room".
static void TestOwnHeadOnUnsplitCharacterRefused() {
  std::printf("group: own_head_on_unsplit_character_refused\n");
  const lib::CheckedOutfit part0 = HoldOutfit(0, "P0", "d", {Pair("q0", 900)}, {PartRow("pz", 910)});
  const lib::CheckedOutfit retail4 = HoldOutfit(4, "R4", "d", {Pair("q4", 920)}, {RetailRow(0)});
  const lib::CheckedOutfit none0 = HoldOutfit(0, "N0", "d", {Pair("q5", 930)}, {NoneRow()});
  const Layout l = lib::Order({}, {Hold(Own(0, "O0", "s", 800)), Hold(Own(1, "O1", "s", 810)),
                                   Hold(HeadIdx(3, 1, "H3", "s", 820)), Hold(HeadIdx(4, 0, "H4", "s", 830))},
                              {part0, retail4, none0});
  const std::vector<Extra> rows = l.TableRows(TestHeads);
  const std::vector<co::SplitRecord> recs = l.SplitRecords(rows);
  CHECK(recs.size() == 7);
  const std::string got = RefusedText(co::CheckSplits(SynthSplits(), recs));
  CHECK(got ==
        "d/P0: character 0 has no room for a head part | s/O0: character 0 has no room for a head part | "
        "s/O1: body tpr b.tpr is 0x64 bytes, over the split 0x0 (a head part takes the rest)");
  std::printf("  refused: %s\n", got.c_str());
}

// body_over_split_refused: a record with a part on {0xA00000, 0x200000}: body tpr 0xA00000 accepted, +1 refused; body cat
// 0x200000 accepted, +1 refused; a retail part checks its body the same way. Every other size is small.
static void TestBodyOverSplitRefused() {
  std::printf("group: body_over_split_refused\n");
  co::SplitRecord retail_over = Rec("r/T", 3, 0xA00001, 16);
  retail_over.retail_part = true;
  co::SplitRecord retail_at = Rec("r/U", 3, 0xA00000, 0x200000);
  retail_at.retail_part = true;
  const std::vector<co::SplitRecord> recs = {WithPart(Rec("a/tpr_at", 3, 0xA00000, 16), 16, 16),
                                             WithPart(Rec("a/tpr_over", 3, 0xA00001, 16), 16, 16),
                                             WithPart(Rec("a/cat_at", 3, 16, 0x200000), 16, 16),
                                             WithPart(Rec("a/cat_over", 3, 16, 0x200001), 16, 16), retail_over, retail_at};
  CHECK(RefusedText(co::CheckSplits(SynthSplits(), recs)) ==
        "a/cat_over: body cat b.cat is 0x200001 bytes, over the split 0x200000 (a head part takes the rest) | "
        "a/tpr_over: body tpr b.tpr is 0xA00001 bytes, over the split 0xA00000 (a head part takes the rest) | "
        "r/T: body tpr b.tpr is 0xA00001 bytes, over the split 0xA00000 (a head part takes the rest)");
}

// part_over_remainder_refused: own part tpr 0x1400000 - 0xA00000 = 0xA00000 accepted, +1 refused; part cat 0x400000 -
// 0x200000 = 0x200000 accepted, +1 refused. Against the whole budget instead, +1 would pass.
static void TestPartOverRemainderRefused() {
  std::printf("group: part_over_remainder_refused\n");
  const std::vector<co::SplitRecord> recs = {
      WithPart(Rec("p/tpr_at", 3, 16, 16), 0xA00000, 16), WithPart(Rec("p/tpr_over", 3, 16, 16), 0xA00001, 16),
      WithPart(Rec("p/cat_at", 3, 16, 16), 16, 0x200000), WithPart(Rec("p/cat_over", 3, 16, 16), 16, 0x200001)};
  CHECK(RefusedText(co::CheckSplits(SynthSplits(), recs)) ==
        "p/cat_over: head part cat p.cat is 0x200001 bytes, over the room left 0x200000 | "
        "p/tpr_over: head part tpr p.tpr is 0xA00001 bytes, over the room left 0xA00000");
}

// record_without_part_whole_budget: on a split character a record without a part gets the whole budget: body tpr
// 0x1400000 accepted, 0x1400001 refused; cat 0x400000 accepted, 0x400001 refused. The same on a {0, 0} character.
static void TestRecordWithoutPartWholeBudget() {
  std::printf("group: record_without_part_whole_budget\n");
  std::vector<co::SplitRecord> recs = {Rec("w/tpr_at", 3, 0x1400000, 16), Rec("w/tpr_over", 3, 0x1400001, 16),
                                       Rec("w/cat_at", 3, 16, 0x400000), Rec("w/cat_over", 3, 16, 0x400001),
                                       Rec("w/zero_at", 0, 0x1400000, 0x400000)};
  for (co::SplitRecord& r : recs) r.without_part = true;
  CHECK(RefusedText(co::CheckSplits(SynthSplits(), recs)) ==
        "w/cat_over: body cat b.cat is 0x400001 bytes, over the whole budget 0x400000 | "
        "w/tpr_over: body tpr b.tpr is 0x1400001 bytes, over the whole budget 0x1400000");
}

// Q5.3: a format 1 Leon own head does not ask for his split: alone it is refused "no room" and nothing is written; beside a
// format 2 Leon outfit with a part it is checked against {0x1000000, 0x200000} (body tpr 0x1000000 accepted, 0x1000001
// refused). Through Order, TableRows, SplitRecords and WriteSplitsAndCheck on a guest whose table is all {0, 0}.
static void TestLeonOwnHeadRows() {
  std::printf("group: leon_own_head_rows\n");
  const Costume own_at = Sized(Own(8, "LA", "s", 950), 0x1000000, 0x200000);
  const Costume own_over = Sized(Own(8, "LB", "s", 960), 0x1000001, 16);
  {
    SplitGuest g;
    const Layout l = lib::Order({}, {Hold(own_at)});
    const auto refused = co::WriteSplitsAndCheck(g.guest, l.SplitRecords(l.TableRows(TestHeads)));
    CHECK(RefusedText(refused) == "s/LA: character 8 has no room for a head part");
    CHECK(g.written.empty());
  }
  {
    SplitGuest g;
    const lib::CheckedOutfit glasses = HoldOutfit(8, "G", "d", {Pair("lg", 970)}, {NoneRow(), PartRow("gl", 980)});
    const Layout l = lib::Order({}, {Hold(own_at), Hold(own_over)}, {glasses});
    const auto refused = co::WriteSplitsAndCheck(g.guest, l.SplitRecords(l.TableRows(TestHeads)));
    CHECK(RefusedText(refused) == "s/LB: body tpr b.tpr is 0x1000001 bytes, over the split 0x1000000 (a head part takes the rest)");
    CHECK(g.written.size() == 8);
  }
}

// SplitRecords' fields, one entry each: an own head (parts with sizes), a retail head (retail_part), a colour slot (no
// record), an outfit with part, none and retail rows on a character with heads (all three flags, U bodies).
static void TestSplitRecordsFields() {
  std::printf("group: split_records_fields\n");
  const lib::CheckedOutfit mix = HoldOutfit(5, "M", "d", {Pair("m0", 990), Pair("m1", 1000)},
                                            {PartRow("mp", 1010), NoneRow(), RetailRow(1)});
  const Layout l = lib::Order({Slot(Colour(5, "slot", 1020), -1, 300)},
                              {Hold(Sized(Own(5, "O", "s", 1030), 7, 9)), Hold(HeadIdx(5, 1, "H", "s", 1040))}, {mix});
  const std::vector<co::SplitRecord> r = l.SplitRecords(l.TableRows(TestHeads));
  const bool shape = r.size() == 3;
  CHECK(shape);
  if (!shape) return;
  CHECK(r[0].key == "s/O" && r[0].character == 5 && r[0].bodies.size() == 1 && r[0].bodies[0].tpr.size == 7 &&
        r[0].bodies[0].cat.size == 9 && r[0].parts.size() == 1 && r[0].parts[0].tpr.name == "p.tpr" &&
        r[0].parts[0].tpr.size == 100 && !r[0].retail_part && !r[0].without_part && !r[0].outfit_part);
  CHECK(r[1].key == "s/H" && r[1].parts.empty() && r[1].retail_part && !r[1].without_part && !r[1].outfit_part);
  CHECK(r[2].key == "d/M" && r[2].bodies.size() == 2 && r[2].bodies[1].tpr.name == "m1.tpr" && r[2].parts.size() == 1 &&
        r[2].parts[0].cat.name == "mp.cat" && r[2].retail_part && r[2].without_part && r[2].outfit_part);
}

// Fix round 1 (review I1): an outfit of U = 2 bodies with rows {none, part}, body 1 one byte over the split. Its part row's
// records are v = 1 * U + u = 2 and 3 (not record 1, which is body 1 with the none row), and every body is checked against
// the split, not only body 0. On a split character (3, through CheckSplits) and on Leon (8, through WriteSplitsAndCheck:
// the write fires and body 1 is refused against his split).
static lib::CheckedOutfit TwoBodiesNoneThenPart(int ch, uint64_t body1_tpr) {
  lib::CheckedOutfit k = HoldOutfit(ch, "U2", "d", {Pair("u0", 1100), Pair("u1", 1110)}, {NoneRow(), PartRow("up", 1120)});
  k.outfit.bodies[1].tpr.size = body1_tpr;  // sizes are not part of the identity
  return k;
}

static void TestOutfitTwoBodiesSplit() {
  std::printf("group: outfit_two_bodies_split\n");
  {
    const Layout l = lib::Order({}, {}, {TwoBodiesNoneThenPart(3, 0xA00001)});
    const std::vector<co::SplitRecord> recs = l.SplitRecords(l.TableRows(TestHeads));
    CHECK(RefusedText(co::CheckSplits(SynthSplits(), recs)) ==
          "d/U2: body tpr u1.tpr is 0xA00001 bytes, over the split 0xA00000 (a head part takes the rest)");
  }
  {
    SplitGuest g;
    const Layout l = lib::Order({}, {}, {TwoBodiesNoneThenPart(8, 0x1000001)});
    const auto refused = co::WriteSplitsAndCheck(g.guest, l.SplitRecords(l.TableRows(TestHeads)));
    CHECK(g.written.size() == 8);
    CHECK(RefusedText(refused) == "d/U2: body tpr u1.tpr is 0x1000001 bytes, over the split 0x1000000 (a head part takes the rest)");
  }
}

// ---- DOA2U Task 6: the doa2u order, the yielding keys, the package list and the start-up lines ---------------------------

// An outfit's packages set the way the parser sets them (one per model: each body in body order, then each kPart row in
// row order; a model with no package line has empty roles), with its identity recomputed (packages are part of it).
static lib::CheckedOutfit WithPackages(lib::CheckedOutfit k, const std::vector<std::vector<std::pair<std::string, File>>>& roles) {
  k.outfit.packages.clear();
  size_t i = 0;
  const auto next = [&]() { return i < roles.size() ? roles[i++] : std::vector<std::pair<std::string, File>>{}; };
  for (const lib::FilePair& b : k.outfit.bodies) k.outfit.packages.push_back(lib::PackageRef{b.tpr, next()});
  for (const lib::PartRef& p : k.outfit.parts) {
    if (p.kind == lib::PartRef::Kind::kPart) k.outfit.packages.push_back(lib::PackageRef{p.files.tpr, next()});
  }
  k.outfit.identity = lib::Identity(k.outfit);
  return k;
}

// doa2u_source_before_suits (ruling Q6.1): per character the colour slots, then the outfits of source exactly "doa2u" in
// Load's order, then the format 1 costumes as before (doax2_suits first, then by source bytes: the format 1 costume of
// source doa2u keeps its byte-order place), then every other outfit in Load's order (DOA2U, doa2u_old, zzz: neither a case
// fold nor a prefix makes a source doa2u). The numbers (D2) follow that order; only "doa2u/OD" yields.
static void TestDoa2uSourceBeforeSuits() {
  std::printf("group: doa2u_source_before_suits\n");
  CHECK(lib::IsDoa2uSource("doa2u"));
  CHECK(!lib::IsDoa2uSource("doa2u_old") && !lib::IsDoa2uSource("DOA2U") && !lib::IsDoa2uSource("Doa2u") &&
        !lib::IsDoa2uSource("doa2") && !lib::IsDoa2uSource("") && !lib::IsDoa2uSource("xdoa2u"));
  const std::vector<Checked> loaded = {Hold(HeadIdx(3, 0, "suit", "doax2_suits", 800)), Hold(Own(3, "a1", "aaa", 810)),
                                       Hold(Own(3, "f1", "doa2u", 820))};
  // Load's outfit order: sources by bytes (DOA2U < doa2u < doa2u_old < zzz); O1 (character 1) is given last.
  const std::vector<lib::CheckedOutfit> outfits = {
      HoldOutfit(3, "OU", "DOA2U", {Pair("ou", 900)}, {NoneRow()}), HoldOutfit(3, "OD", "doa2u", {Pair("od", 910)}, {NoneRow()}),
      HoldOutfit(3, "OO", "doa2u_old", {Pair("oo", 920)}, {NoneRow()}), HoldOutfit(3, "OZ", "zzz", {Pair("oz", 930)}, {NoneRow()}),
      HoldOutfit(1, "O1", "doa2u", {Pair("o1", 940)}, {NoneRow()})};
  const Layout l = lib::Order({Slot(Colour(3, "colour x", 790), -1, 700)}, loaded, outfits);
  CHECK(Joined(Labels(l)) == "[O1][colour x][OD][suit][a1][f1][OU][OO][OZ]");
  CHECK(l.refused.empty());
  // An outfit of one body and a none row takes 2 numbers, a colour slot and a format 1 costume 4.
  CHECK(l.first == (std::vector<uint32_t>{1640, 1642, 1646, 1648, 1652, 1656, 1660, 1662, 1664}));
  CHECK(l.NumberCount() == 26);
  CHECK(l.YieldingKeys() == (std::set<std::string>{"doa2u/O1", "doa2u/OD"}));
  // A library with no doa2u outfit: the outfits stay after the format 1 costumes (as before Task 6).
  const Layout m = lib::Order({}, loaded, {outfits[0], outfits[2], outfits[3]});
  CHECK(Joined(Labels(m)) == "[suit][a1][f1][OU][OO][OZ]");
  CHECK(m.YieldingKeys().empty());
}

// Order and yielding with both doa2u and doa3 outfits (DOA3 Task 6, Review Focus #5):
// per character: colour slots -> doa2u -> doa3 -> loaded (DOAX2 swimsuits / Format 1) -> other Format 2 outfits;
// YieldingKeys() includes both doa2u/* and doa3/* outfits (and excludes other/* and Format 1 costumes).
static void TestOrderAndYieldingDoa2uBeforeDoa3BeforeSuits() {
  std::printf("group: order_and_yielding_doa2u_before_doa3_before_suits\n");
  CHECK(lib::IsDoa3Source("doa3"));
  CHECK(!lib::IsDoa3Source("doa2u") && !lib::IsDoa3Source("doa3_extra") && !lib::IsDoa3Source("DOA3") &&
        !lib::IsDoa3Source("Doa3") && !lib::IsDoa3Source("xdoa3") && !lib::IsDoa3Source(""));
  const std::vector<Checked> loaded = {Hold(HeadIdx(5, 0, "suit", "doax2_suits", 850)),
                                       Hold(Own(5, "a1", "aaa", 860)),
                                       Hold(Own(5, "f3", "doa3", 870))};
  const std::vector<lib::CheckedOutfit> outfits = {
      HoldOutfit(5, "OX", "other", {Pair("ox", 950)}, {NoneRow()}),
      HoldOutfit(5, "O3A", "doa3", {Pair("o3a", 960)}, {NoneRow()}),
      HoldOutfit(5, "O3E", "doa3_extra", {Pair("o3e", 970)}, {NoneRow()}),
      HoldOutfit(5, "O2", "doa2u", {Pair("o2", 980)}, {NoneRow()}),
      HoldOutfit(5, "O3B", "doa3", {Pair("o3b", 990)}, {NoneRow()}),
      HoldOutfit(1, "O1_3", "doa3", {Pair("o1_3", 995)}, {NoneRow()})};
  const Layout l = lib::Order({Slot(Colour(5, "colour c", 795), -1, 705)}, loaded, outfits);
  CHECK(Joined(Labels(l)) == "[O1_3][colour c][O2][O3A][O3B][suit][a1][f3][OX][O3E]");
  CHECK(l.refused.empty());
  CHECK(l.first == (std::vector<uint32_t>{1640, 1642, 1646, 1648, 1650, 1652, 1656, 1660, 1664, 1666}));
  CHECK(l.NumberCount() == 28);
  CHECK(l.YieldingKeys() == (std::set<std::string>{"doa2u/O2", "doa3/O1_3", "doa3/O3A", "doa3/O3B"}));
}

static File Fn(const char* name, uint32_t n) { return File{name, 64, Sha(n)}; }

// Three doa2u outfits of character 3: A (body 0 and a `body default`, so one model named twice; the shared part pp), B
// (its body has no package line; the shared part pp), C (all nine parser roles on one model).
static std::vector<lib::CheckedOutfit> PackageOutfits() {
  const lib::PartRef pp = PartRow("pp", 1010);
  const std::vector<std::pair<std::string, File>> a0 = {{"arm-roll", Fn("a0r.bin", 1)}, {"surface", Fn("a0s.bin", 2)}};
  const std::vector<std::pair<std::string, File>> part = {{"surface", Fn("pps.bin", 3)}};
  const std::vector<std::pair<std::string, File>> all = {
      {"accessories", Fn("c_acc.bin", 4)}, {"arm-roll", Fn("c_arm.bin", 5)},  {"chains", Fn("c_ch.bin", 6)},
      {"eyes", Fn("c_eye.bin", 7)},        {"grids", Fn("c_gr.bin", 8)},      {"head-chains", Fn("c_hc.bin", 9)},
      {"materials", Fn("c_mat.bin", 10)},  {"neck", Fn("c_neck.bin", 14)},   {"surface", Fn("c_sur.bin", 11)}};
  return {WithPackages(HoldOutfit(3, "A", "doa2u", {Pair("a0", 1000), Pair("a0", 1000)}, {pp}, {false, true}), {a0, a0, part}),
          WithPackages(HoldOutfit(3, "B", "doa2u", {Pair("b0", 1020)}, {pp}), {{}, part}),
          WithPackages(HoldOutfit(3, "C", "doa2u", {Pair("c0", 1030)}, {NoneRow()}), {all})};
}

static std::string Opt(const std::optional<std::filesystem::path>& p) { return p ? p->generic_string() : "-"; }

// package_list (rulings Q6.3, Q6.4): the gate, the entries, the names, the paths and the role map.
static void TestPackageList() {
  std::printf("group: package_list\n");
  const std::filesystem::path user("U:/ud");
  const std::vector<lib::CheckedOutfit> outfits = PackageOutfits();
  const Layout l = lib::Order({}, {Hold(Own(3, "f1", "s", 1100))}, outfits);
  CHECK(Joined(Labels(l)) == "[A][B][C][f1]");
  const std::vector<Extra> rows = l.TableRows(TestHeads);
  // Apply's gate: the library not installed, or its rows off: nothing, although outfits are listed.
  for (const auto& [installed, on] : {std::pair{false, true}, std::pair{true, false}, std::pair{false, false}}) {
    const Layout::PackageList none = l.Packages(user, rows, {}, installed, on);
    CHECK(none.files.empty() && none.keys.empty() && none.refused.empty());
  }
  const Layout::PackageList p = l.Packages(user, rows, {}, true, true);
  std::vector<std::string> names;
  for (const auto& f : p.files) names.push_back(f.name);
  // A: a0.tpr once (body default names it again), then pp.tpr; B: pp.tpr only (its body has no package); C: c0.tpr.
  CHECK(Joined(names) == "[doa2u/A a0.tpr][doa2u/A pp.tpr][doa2u/B pp.tpr][doa2u/C c0.tpr]");
  CHECK(Joined(p.keys) == "[doa2u/A][doa2u/A][doa2u/B][doa2u/C]");
  CHECK(p.refused.empty());
  if (p.files.size() != 4) return;
  const std::string dir = "U:/ud/costumes/doa2u/";
  CHECK(p.files[0].surface.generic_string() == dir + "a0s.bin" && Opt(p.files[0].arm_roll) == dir + "a0r.bin");
  CHECK(Opt(p.files[0].chains) == "-" && Opt(p.files[0].head_chains) == "-" && Opt(p.files[0].grids) == "-" &&
        Opt(p.files[0].accessories) == "-" && Opt(p.files[0].materials) == "-" && Opt(p.files[0].eyes) == "-" && Opt(p.files[0].neck) == "-");
  CHECK(p.files[1].surface.generic_string() == dir + "pps.bin" && p.files[2].surface.generic_string() == dir + "pps.bin");
  // Every parser role (doa4_library.cpp kRoles) to its field.
  const doa4::doa2u::PackageFiles& c = p.files[3];
  CHECK(c.surface.generic_string() == dir + "c_sur.bin" && Opt(c.arm_roll) == dir + "c_arm.bin" &&
        Opt(c.chains) == dir + "c_ch.bin" && Opt(c.head_chains) == dir + "c_hc.bin" && Opt(c.grids) == dir + "c_gr.bin" &&
        Opt(c.accessories) == dir + "c_acc.bin" && Opt(c.materials) == dir + "c_mat.bin" && Opt(c.eyes) == dir + "c_eye.bin" &&
        Opt(c.neck) == dir + "c_neck.bin");
  // A key the split check refused gives no entry; the others stay.
  const Layout::PackageList s = l.Packages(user, rows, {{"doa2u/A", "split"}}, true, true);
  CHECK(Joined(s.keys) == "[doa2u/B][doa2u/C]");
  // A role with no runtime field (outside the parser's list) refuses its outfit, with no entry.
  std::vector<lib::CheckedOutfit> odd = {WithPackages(HoldOutfit(3, "D", "doa2u", {Pair("d0", 1040)}, {NoneRow()}),
                                                      {{{"surface", Fn("d_s.bin", 12)}, {"wings", Fn("d_w.bin", 13)}}})};
  const Layout ld = lib::Order({}, {}, odd);
  const Layout::PackageList pd = ld.Packages(user, ld.TableRows(TestHeads), {}, true, true);
  CHECK(pd.files.empty() && pd.keys.empty());
  CHECK(RefusedText(pd.refused) == "doa2u/D: package role \"wings\" has no runtime field");
}

// package_refusals (ruling Q6.3): a refused entry refuses the outfit that holds it, by the entry's name; a part shared by
// two outfits has an entry in each, so both are refused; names the list does not hold change nothing; the first reason
// per outfit is kept; the list's own refusals come first.
static void TestPackageRefusals() {
  std::printf("group: package_refusals\n");
  const Layout l = lib::Order({}, {}, PackageOutfits());
  Layout::PackageList p = l.Packages("ud", l.TableRows(TestHeads), {}, true, true);
  doa4::doa2u::InstallResult r;
  r.loaded = 1;
  r.refused = {{"doa2u/A pp.tpr", "bad part"}, {"doa2u/B pp.tpr", "bad part"}, {"doa2u/A a0.tpr", "later"}, {"nobody", "x"}};
  CHECK(RefusedText(lib::PackageRefusals(p, r)) == "doa2u/A: bad part | doa2u/B: bad part");
  p.refused["doa2u/A"] = "built";
  CHECK(RefusedText(lib::PackageRefusals(p, r)) == "doa2u/A: built | doa2u/B: bad part");
  CHECK(lib::PackageRefusals(p, {}).size() == 1);
  CHECK(lib::PackageCountLine(r) == "1 packages installed, 4 refused");
  CHECK(lib::PackageCountLine({}) == "0 packages installed, 0 refused");
}

// start_up_lines (rulings Q6.5, Q6.6): the appended entries' labels, the outfit's k line, the format 2 line, the archive
// limit's count. A format 1 entry's label is the text the app built before Task 6: "<name> " + {body tpr, body cat,
// part tpr, part cat}[i % 4] of list entry i / 4.
static void TestStartUpLines() {
  std::printf("group: start_up_lines\n");
  const lib::PartRef pk1 = PartRow("pk1", 500), pk2 = PartRow("pk2", 510), pk3 = PartRow("pk3", 520);
  const lib::CheckedOutfit a = HoldOutfit(3, "A", "d", {Pair("a0", 600), Pair("a1", 610)}, {pk1, pk2});
  const lib::CheckedOutfit b = HoldOutfit(3, "B", "d", {Pair("b0", 620)}, {pk1, NoneRow(), pk3});
  const std::vector<Checked> loaded = {Hold(Own(5, "o5", "s", 60)), Hold(Own(3, "o3", "s", 10))};
  const Layout l = lib::Order({Slot(Colour(3, "colour x", 90), -1, 700)}, loaded, {a, b});
  CHECK(Joined(Labels(l)) == "[colour x][o3][A][B][o5]");
  // Task 11c: B (rows {pk1, none, pk3}) is mixed: rule 2 gives b0 own 1656-1657, its no-part pair 1658-1659, pk3
  // 1660-1661, o5 1662-1665: 2 more numbers than before (24 -> 26), the label loop's bound 25 -> 27.
  CHECK(l.NumberCount() == 26);
  std::vector<std::string> labels;
  for (size_t i = 0; i < 27; ++i) labels.push_back(l.UseLabel(i));
  CHECK(Joined(labels) ==
        "[colour x body tpr][colour x body cat][colour x part tpr][colour x part cat]"
        "[s/o3 body tpr][s/o3 body cat][s/o3 part tpr][s/o3 part cat]"
        "[d/A body 0 tpr][d/A body 0 cat][d/A body 1 tpr][d/A body 1 cat][d/A part pk1 tpr][d/A part pk1 cat]"
        "[d/A part pk2 tpr][d/A part pk2 cat][d/B body 0 tpr][d/B body 0 cat][d/B body 0 no-part tpr]"
        "[d/B body 0 no-part cat][d/B part pk3 tpr][d/B part pk3 cat]"
        "[s/o5 body tpr][s/o5 body cat][s/o5 part tpr][s/o5 part cat][]");
  // A hand-built layout (no uses): entry i / 4, file i % 4.
  Layout h;
  h.list = l.list;
  h.list.resize(2);
  CHECK(h.UseLabel(5) == "s/o3 body cat" && h.UseLabel(8).empty());
  CHECK(l.OutfitLine(0).empty() && l.OutfitLine(1).empty() && l.OutfitLine(9).empty());
  CHECK(l.OutfitLine(2) == "k 2: d/A charId 0x3 outfit U2 R2 files 1648-1655");
  CHECK(l.OutfitLine(3) == "k 3: d/B charId 0x3 outfit U1 R3 files 1656-1661");
  CHECK(l.GrowRefusal(65520) == "chrone.afs has 65520 entries; 26 more would pass 65536");  // 4 per entry would say 20
  CHECK(l.Format2Line(0).empty());
  CHECK(l.Format2Line(3) == "format 2: 3 outfits loaded, 2 listed");
  const Layout f1 = lib::Order({}, loaded, {});
  CHECK(f1.Format2Line(0).empty() && f1.GrowRefusal(7) == "chrone.afs has 7 entries; 8 more would pass 65536");
}

// retail_row_on_empty_head_list_no_part (DOA2U phase 2 Task 8, carried Task 4 N2): TableRows' kRetail branch with
// `retail:0` on a character with no heads (CheckOutfit accepts it, doa4_library.cpp ~:686): the record has no part
// (0xFFFF, 0xFFFF), for retail 0 and 1 alike; the same rows on character 3 (two heads) take heads 0 and 1.
static void TestRetailRowOnEmptyHeadListNoPart() {
  std::printf("group: retail_row_on_empty_head_list_no_part\n");
  const lib::CheckedOutfit r4 = HoldOutfit(4, "R4", "d", {Pair("q4", 920)}, {RetailRow(0), RetailRow(1)});
  const lib::CheckedOutfit r3 = HoldOutfit(3, "R3", "d", {Pair("q3", 940)}, {RetailRow(0), RetailRow(1)});
  const Layout l = lib::Order({}, {}, {r4, r3});
  const std::vector<Extra> rows = l.TableRows(TestHeads);
  const Extra* x4 = nullptr;
  const Extra* x3 = nullptr;
  for (const Extra& x : rows) {
    if (x.character == 4) x4 = &x;
    if (x.character == 3) x3 = &x;
  }
  CHECK(x4 != nullptr && x4->records.size() == 2);
  CHECK(x4 != nullptr && x4->records.size() == 2 && x4->records[0].part_tpr == 0xFFFF && x4->records[0].part_cat == 0xFFFF);
  CHECK(x4 != nullptr && x4->records.size() == 2 && x4->records[1].part_tpr == 0xFFFF && x4->records[1].part_cat == 0xFFFF);
  CHECK(x3 != nullptr && x3->records.size() == 2 && x3->records[0].part_tpr == 100 && x3->records[0].part_cat == 101);
  CHECK(x3 != nullptr && x3->records.size() == 2 && x3->records[1].part_tpr == 102 && x3->records[1].part_cat == 103);
}

// ---- DOA2U phase 2 Task 11c: a mixed outfit's no-part records take their own body numbers ---------------------------------

// One record as the loader reads it (record +0 body tpr, +2 body cat, +4 part tpr, +6 part cat), named "<key>#<record>".
struct LoaderRecord {
  std::string where;
  uint16_t body_tpr, body_cat, part_tpr, part_cat;
};

// LoaderInvariant is a MODEL of sub_823FE150 :51-88 (np_runs/d2u/t7b/sub_823FE150.asm): a test of the rule we believe
// the loader applies, not of the loader itself (the gate for the defect is the game run and the user's look). The loader
// loads and frees nothing when the new record has the previous record's body pair (+0 tpr AND +2 cat equal, :56-63) and
// no part (+4 == 0xFFFF AND +6 == 0xFFFF, :65-70, then :80-88): a part loaded for the previous record stays on. So over
// every pair of records of ONE CHARACTER across the whole TableRows output (a format 1 row or a colour slot is one record,
// its own fields), a record with a part and a record without one must never share a body pair. Returns the pairs that do,
// "<with part> / <without>".
static std::vector<std::string> LoaderInvariant(const std::vector<Extra>& rows) {
  std::map<uint32_t, std::vector<LoaderRecord>> by_character;
  for (const Extra& x : rows) {
    const std::string key = x.key.empty() ? x.label : x.key;
    std::vector<LoaderRecord>& mine = by_character[x.character];
    if (x.records.empty()) mine.push_back({key + "#0", x.body_tpr, x.body_cat, x.part_tpr, x.part_cat});
    for (size_t i = 0; i < x.records.size(); ++i) {
      const doa4::costumes::ExtraRecord& r = x.records[i];
      mine.push_back({key + "#" + std::to_string(i), r.body_tpr, r.body_cat, r.part_tpr, r.part_cat});
    }
  }
  const auto no_part = [](const LoaderRecord& r) { return r.part_tpr == 0xFFFF && r.part_cat == 0xFFFF; };
  std::vector<std::string> out;
  for (const auto& [character, recs] : by_character) {
    for (const LoaderRecord& a : recs) {
      for (const LoaderRecord& b : recs) {
        if (no_part(a) || !no_part(b)) continue;  // a with a part, b without
        if (a.body_tpr == b.body_tpr && a.body_cat == b.body_cat) out.push_back(a.where + " / " + b.where);
      }
    }
  }
  return out;
}

// n format 1 entries of character 0 (the shape TestV2RefusedTakesNoNumbers builds): 4 numbers each, 1640 .. 1640 + 4n - 1.
static std::vector<Checked> Filler(uint32_t n) {
  std::vector<Checked> loaded;
  loaded.reserve(n);
  for (uint32_t i = 0; i < n; ++i) {
    Checked k;
    k.costume.character = 0;
    k.costume.label = "n" + std::to_string(i);
    k.costume.body_cat = File{};
    k.costume.part_tpr = File{};
    k.costume.part_cat = File{};
    k.costume.identity.fill(0x5A);
    k.costume.identity[0] = uint8_t(i >> 24);
    k.costume.identity[1] = uint8_t(i >> 16);
    k.costume.identity[2] = uint8_t(i >> 8);
    k.costume.identity[3] = uint8_t(i);
    loaded.push_back(std::move(k));
  }
  return loaded;
}

static std::string AllLabels(const Layout& l) {
  std::vector<std::string> labels;
  for (size_t i = 0; i <= l.NumberCount(); ++i) labels.push_back(l.UseLabel(i));  // the last one past the end: empty
  return Joined(labels);
}

// no_part_rows_own_body_numbers (Task 11c, the loader's flags-0 path above): a mixed outfit (R >= 2, a row that can
// resolve to a part (part or retail) and a row that can resolve to none (none or retail)) gives each distinct body a
// second "no-part" pair right after its own pair; a record whose part resolves to (0xFFFF, 0xFFFF) takes it. Its two
// appended entries carry the own pair's held sources. Every other outfit is numbered as before.
static void TestNoPartRowsOwnBodyNumbers() {
  std::printf("group: no_part_rows_own_body_numbers\n");
  // (a) 1 body, rows {part np, none}. Rule 2: body 0 own 1640-1641, its no-part pair 1642-1643, part np 1644-1645.
  const lib::CheckedOutfit oa = HoldOutfit(2, "NA", "d", {Pair("na0", 1200)}, {PartRow("np", 1210), NoneRow()});
  {
    const Layout l = lib::Order({}, {}, {oa});
    CHECK(l.refused.empty());
    CHECK(l.first == (std::vector<uint32_t>{1640}));
    CHECK(l.NumberCount() == 6);
    const std::vector<Extra> rows = l.TableRows(TestHeads);
    CHECK(rows.size() == 1 && Records(rows[0]) == "[1640 1641 1644 1645][1642 1643 65535 65535]");
    CHECK(rows.size() == 1 && RowText(rows[0]) == "2 1640 1641 1644 1645 -1 NA");  // record 0 mirrored
    CHECK(AllLabels(l) ==
          "[d/NA body 0 tpr][d/NA body 0 cat][d/NA body 0 no-part tpr][d/NA body 0 no-part cat][d/NA part np tpr]"
          "[d/NA part np cat][]");
    CHECK(l.OutfitLine(0) == "k 0: d/NA charId 0x2 outfit U1 R2 files 1640-1645");
    const std::vector<afs::Appended> app = l.AppendedEntries({}, {oa});
    CHECK(app.size() == 6);
    if (app.size() == 6) {
      const std::vector<const afs::Source*> p = Ptrs(app);
      CHECK(p[0] == oa.bodies[0].tpr.get() && p[1] == oa.bodies[0].cat.get());
      // The no-part pair: the own pair's sources, two entries on one source (no byte copy).
      CHECK(p[2] == oa.bodies[0].tpr.get() && p[3] == oa.bodies[0].cat.get());
      CHECK(p[4] == oa.parts[0].tpr.get() && p[5] == oa.parts[0].cat.get());
    }
    const std::vector<afs::Appended> none = l.AppendedEntries({}, {});
    bool all_null = none.size() == 6;
    for (const afs::Appended& x : none) all_null = all_null && !x.data;
    CHECK(all_null);
  }
  // (b) 2 bodies of different bytes, rows {none, part nq}: 4 consecutive numbers per body (own, then no-part), then the
  // part. Body 0 1640-1641 + 1642-1643, body 1 1644-1645 + 1646-1647, part nq 1648-1649.
  const lib::CheckedOutfit ob =
      HoldOutfit(2, "NB", "d", {Pair("nb0", 1220), Pair("nb1", 1230)}, {NoneRow(), PartRow("nq", 1240)});
  {
    const Layout l = lib::Order({}, {}, {ob});
    CHECK(l.first == (std::vector<uint32_t>{1640}) && l.NumberCount() == 10);
    const std::vector<Extra> rows = l.TableRows(TestHeads);
    // v = r * U + u: row 0 (none) u 0, u 1; row 1 (nq) u 0, u 1.
    CHECK(rows.size() == 1 &&
          Records(rows[0]) == "[1642 1643 65535 65535][1646 1647 65535 65535][1640 1641 1648 1649][1644 1645 1648 1649]");
    CHECK(rows.size() == 1 && RowText(rows[0]) == "2 1642 1643 65535 65535 -1 NB");
    CHECK(AllLabels(l) ==
          "[d/NB body 0 tpr][d/NB body 0 cat][d/NB body 0 no-part tpr][d/NB body 0 no-part cat][d/NB body 1 tpr]"
          "[d/NB body 1 cat][d/NB body 1 no-part tpr][d/NB body 1 no-part cat][d/NB part nq tpr][d/NB part nq cat][]");
    const std::vector<afs::Appended> app = l.AppendedEntries({}, {ob});
    CHECK(app.size() == 10);
    if (app.size() == 10) {
      const std::vector<const afs::Source*> p = Ptrs(app);
      CHECK(p[0] == ob.bodies[0].tpr.get() && p[1] == ob.bodies[0].cat.get() && p[2] == ob.bodies[0].tpr.get() &&
            p[3] == ob.bodies[0].cat.get());
      CHECK(p[4] == ob.bodies[1].tpr.get() && p[5] == ob.bodies[1].cat.get() && p[6] == ob.bodies[1].tpr.get() &&
            p[7] == ob.bodies[1].cat.get());
      CHECK(p[8] == ob.parts[1].tpr.get() && p[9] == ob.parts[1].cat.get());
    }
  }
  // (c) 2 bodies of EQUAL bytes (body_from reuse), rows {none, part nr}: body 1 reuses body 0's own AND no-part pair.
  // Body 0 1640-1641 + 1642-1643, part nr 1644-1645; nothing for body 1.
  const lib::CheckedOutfit oc =
      HoldOutfit(2, "NC", "d", {Pair("nc0", 1250), Pair("nc0", 1250)}, {NoneRow(), PartRow("nr", 1260)});
  {
    const Layout l = lib::Order({}, {}, {oc});
    CHECK(l.first == (std::vector<uint32_t>{1640}) && l.NumberCount() == 6);
    const std::vector<Extra> rows = l.TableRows(TestHeads);
    CHECK(rows.size() == 1 &&
          Records(rows[0]) == "[1642 1643 65535 65535][1642 1643 65535 65535][1640 1641 1644 1645][1640 1641 1644 1645]");
    CHECK(AllLabels(l) ==
          "[d/NC body 0 tpr][d/NC body 0 cat][d/NC body 0 no-part tpr][d/NC body 0 no-part cat][d/NC part nr tpr]"
          "[d/NC part nr cat][]");
    const std::vector<afs::Appended> app = l.AppendedEntries({}, {oc});
    CHECK(app.size() == 6);
    if (app.size() == 6) {
      const std::vector<const afs::Source*> p = Ptrs(app);
      CHECK(p[0] == oc.bodies[0].tpr.get() && p[1] == oc.bodies[0].cat.get() && p[2] == oc.bodies[0].tpr.get() &&
            p[3] == oc.bodies[0].cat.get() && p[4] == oc.parts[1].tpr.get() && p[5] == oc.parts[1].cat.get());
    }
  }
  // (g) character 3 (TestHeads: 2 heads), 1 body, rows {retail:0, retail:9}: record 0 has head 0 (100, 101), record 1
  // resolves to none (9 is not below 2) and takes the no-part pair. Body 0 1640-1641 + 1642-1643; retail rows take none.
  const lib::CheckedOutfit og = HoldOutfit(3, "NG", "d", {Pair("ng0", 1270)}, {RetailRow(0), RetailRow(9)});
  {
    const Layout l = lib::Order({}, {}, {og});
    CHECK(l.first == (std::vector<uint32_t>{1640}) && l.NumberCount() == 4);
    const std::vector<Extra> rows = l.TableRows(TestHeads);
    CHECK(rows.size() == 1 && Records(rows[0]) == "[1640 1641 100 101][1642 1643 65535 65535]");
    CHECK(AllLabels(l) == "[d/NG body 0 tpr][d/NG body 0 cat][d/NG body 0 no-part tpr][d/NG body 0 no-part cat][]");
  }
  // (e) controls, numbered as before: R = 2 {none, none} (not mixed: no row can resolve to a part), R = 2 {part, part}
  // (not mixed: no row can resolve to none), R = 1 {none}, R = 1 {retail:0} with 2 bodies.
  {
    const Layout l = lib::Order({}, {}, {HoldOutfit(2, "E1", "d", {Pair("e1", 1300)}, {NoneRow(), NoneRow()})});
    const std::vector<Extra> rows = l.TableRows(TestHeads);
    CHECK(l.NumberCount() == 2 && rows.size() == 1 && Records(rows[0]) == "[1640 1641 65535 65535][1640 1641 65535 65535]");
  }
  {
    const Layout l =
        lib::Order({}, {}, {HoldOutfit(2, "E2", "d", {Pair("e2", 1310)}, {PartRow("ea", 1320), PartRow("eb", 1330)})});
    const std::vector<Extra> rows = l.TableRows(TestHeads);
    CHECK(l.NumberCount() == 6 && rows.size() == 1 && Records(rows[0]) == "[1640 1641 1642 1643][1640 1641 1644 1645]");
  }
  {
    const Layout l = lib::Order({}, {}, {HoldOutfit(2, "E3", "d", {Pair("e3", 1340)}, {NoneRow()})});
    const std::vector<Extra> rows = l.TableRows(TestHeads);
    CHECK(l.NumberCount() == 2 && rows.size() == 1 && Records(rows[0]) == "[1640 1641 65535 65535]");
  }
  {
    const Layout l = lib::Order({}, {}, {HoldOutfit(3, "E4", "d", {Pair("e4", 1350), Pair("e5", 1360)}, {RetailRow(0)})});
    const std::vector<Extra> rows = l.TableRows(TestHeads);
    CHECK(l.NumberCount() == 4 && rows.size() == 1 && Records(rows[0]) == "[1640 1641 100 101][1642 1643 100 101]");
  }
  // (f) the refusal: FX (1 body, rows {none, retail:0}: mixed) needs 4 numbers, 2 without its no-part pair. Numbers are
  // even in count from an even 1640, so its last number is odd and 65533 is the highest that fits under 0xFFFE.
  const lib::CheckedOutfit fx = HoldOutfit(0, "FX", "d", {Pair("fx", 1400)}, {NoneRow(), RetailRow(0)});
  {
    // 15973 format 1 entries end at 65531: FX would take 65532..65535 (65535 past 0xFFFE): refused, although without its
    // no-part pair it would fit (65532..65533).
    const Layout m = lib::Order({}, Filler(15973), {fx});
    CHECK(Joined(m.refused) == "[d/FX: no file number left]");
    CHECK(m.list.size() == 15973 && m.NumberCount() == 4 * 15973);
  }
  {
    // 15972 entries end at 65527, PAD (1 body, {none}: 2 numbers) takes 65528..65529: FX fits, own 65530-65531, no-part
    // 65532-65533 (both its records have no part).
    const lib::CheckedOutfit pad = HoldOutfit(0, "PAD", "d", {Pair("pad", 1410)}, {NoneRow()});
    const Layout m = lib::Order({}, Filler(15972), {pad, fx});
    CHECK(m.refused.empty() && m.list.size() == 15974);
    CHECK(m.NumberCount() == 4 * 15972 + 2 + 4 && !m.first.empty() && m.first.back() == 65530);
    const std::vector<Extra> rows = m.TableRows(TestHeads);
    CHECK(rows.size() == 15974 && Records(rows.back()) == "[65532 65533 65535 65535][65532 65533 65535 65535]");
  }
  // (d) the loader invariant over the file's fixtures, rebuilt here as their own tests build them (v2_part_numbered_once's
  // A, B, C; leon_own_head_rows' glasses; split_records_fields' mix; outfit_two_bodies_split's U2 on 3 and 8;
  // retail_row_on_empty_head_list_no_part's r4, r3), the new (a), (b), (c), (g), and all of these listed together.
  std::vector<std::pair<std::string, std::vector<Extra>>> sets;
  const lib::PartRef pk1 = PartRow("pk1", 500), pk2 = PartRow("pk2", 510), pk3 = PartRow("pk3", 520);
  const lib::CheckedOutfit a = HoldOutfit(3, "A", "d", {Pair("a0", 600), Pair("a1", 610)}, {pk1, pk2});
  const lib::CheckedOutfit b = HoldOutfit(3, "B", "d", {Pair("b0", 620)}, {pk1, NoneRow(), pk3});
  const lib::CheckedOutfit c =
      HoldOutfit(5, "C", "d", {Pair("c0", 630), Pair("c0", 630), Pair("c2", 640)}, {RetailRow(1)}, {false, true, false});
  const std::vector<Checked> v2_loaded = {Hold(Own(5, "o5", "s", 60)), Hold(Own(3, "o3", "s", 10))};
  sets.push_back({"v2", lib::Order({}, v2_loaded, {c, a, b}).TableRows(TestHeads)});
  const lib::CheckedOutfit glasses = HoldOutfit(8, "G", "d", {Pair("lg", 970)}, {NoneRow(), PartRow("gl", 980)});
  const std::vector<Checked> leon_loaded = {Hold(Own(8, "LA", "s", 950)), Hold(Own(8, "LB", "s", 960))};
  sets.push_back({"glasses", lib::Order({}, leon_loaded, {glasses}).TableRows(TestHeads)});
  const lib::CheckedOutfit mix = HoldOutfit(5, "M", "d", {Pair("m0", 990), Pair("m1", 1000)},
                                            {PartRow("mp", 1010), NoneRow(), RetailRow(1)});
  const std::vector<Entry> mix_slots = {Slot(Colour(5, "slot", 1020), -1, 300)};
  const std::vector<Checked> mix_loaded = {Hold(Own(5, "O", "s", 1030)), Hold(HeadIdx(5, 1, "H", "s", 1040))};
  sets.push_back({"mix", lib::Order(mix_slots, mix_loaded, {mix}).TableRows(TestHeads)});
  sets.push_back({"U2 on 3", lib::Order({}, {}, {TwoBodiesNoneThenPart(3, 0xA00001)}).TableRows(TestHeads)});
  sets.push_back({"U2 on 8", lib::Order({}, {}, {TwoBodiesNoneThenPart(8, 0x1000001)}).TableRows(TestHeads)});
  const lib::CheckedOutfit r4 = HoldOutfit(4, "R4", "d", {Pair("q4", 920)}, {RetailRow(0), RetailRow(1)});
  const lib::CheckedOutfit r3 = HoldOutfit(3, "R3", "d", {Pair("q3", 940)}, {RetailRow(0), RetailRow(1)});
  sets.push_back({"r4 r3", lib::Order({}, {}, {r4, r3}).TableRows(TestHeads)});
  for (const lib::CheckedOutfit& o : {oa, ob, oc, og}) {
    sets.push_back({"new " + o.outfit.label, lib::Order({}, {}, {o}).TableRows(TestHeads)});
  }
  std::vector<Checked> together_loaded = v2_loaded;
  together_loaded.insert(together_loaded.end(), leon_loaded.begin(), leon_loaded.end());
  together_loaded.insert(together_loaded.end(), mix_loaded.begin(), mix_loaded.end());
  const Layout together = lib::Order(mix_slots, together_loaded,
                                     {c, a, b, glasses, mix, TwoBodiesNoneThenPart(3, 0xA00001), r4, r3, oa, ob, oc, og});
  CHECK(together.refused.empty());
  sets.push_back({"together", together.TableRows(TestHeads)});
  for (const auto& [name, rows] : sets) {
    const std::vector<std::string> bad = LoaderInvariant(rows);
    if (!bad.empty()) PrintList(("loader invariant broken in " + name).c_str(), bad);
    CHECK(!rows.empty() && bad.empty());
  }
}

// ---- DOAX2 design-grouped colour_rows outfits --------------------------------------------------------------------------

static lib::CheckedOutfit HoldColourRowsOutfit(int ch, const char* design, const std::vector<lib::FilePair>& bodies,
                                               const lib::PartRef& shared_part) {
  lib::CheckedOutfit k;
  k.outfit.character = ch;
  k.outfit.label = design;
  k.outfit.source = "doax2_suits";
  k.outfit.underwear = 1;
  k.outfit.colour_rows = true;
  k.outfit.bodies = bodies;
  k.outfit.parts.assign(bodies.size(), shared_part);
  k.outfit.identity = lib::Identity(k.outfit);
  for (size_t i = 0; i < bodies.size(); ++i) {
    k.bodies.push_back(lib::HeldPair{Src(), Src()});
    k.parts.push_back(lib::HeldPair{});
  }
  return k;
}

static void TestCrossGirlSharedDesignDistinctKeys() {
  std::printf("group: cross_girl_shared_design_distinct_keys\n");
  const auto heads = [](uint32_t character) -> Heads {
    switch (character) {
      case 1: return {};                    // Tina: no separate head part
      case 5: return {{110, 111}, {112, 113}};  // Kasumi
      case 21: return {{150, 151}};         // Hitomi
      default: return {};
    }
  };
  const lib::CheckedOutfit hitomi_wib =
      HoldColourRowsOutfit(21, "vks_wi_b", {Pair("vks_wi_b_0", 2000)}, RetailRow(0));
  const lib::CheckedOutfit kasumi_wib =
      HoldColourRowsOutfit(5, "vks_wi_b", {Pair("vks_wi_b_0_vks", 2010), Pair("vks_wi_b_1", 2020)}, RetailRow(1));
  const lib::CheckedOutfit tina_cse =
      HoldColourRowsOutfit(1, "vtn_cs_e", {Pair("vtn_cs_e_0", 2030), Pair("vtn_cs_e_1", 2040)}, NoneRow());

  CHECK(hitomi_wib.outfit.identity != kasumi_wib.outfit.identity);
  CHECK(kasumi_wib.outfit.identity != tina_cse.outfit.identity);
  CHECK(!Zero(hitomi_wib.outfit.identity) && !Zero(kasumi_wib.outfit.identity) && !Zero(tina_cse.outfit.identity));

  const Layout l = lib::Order({}, {}, {hitomi_wib, kasumi_wib, tina_cse});
  CHECK(l.refused.empty());
  CHECK(Joined(Labels(l)) == "[vtn_cs_e][vks_wi_b][vks_wi_b]");
  // Mixed(o) == false for colour_rows, so each outfit takes 2 * R file numbers (not 4 * R):
  // Tina (R=2): 1640..1643, Kasumi (R=2): 1644..1647, Hitomi (R=1): 1648..1649 -> 10 total.
  CHECK(l.NumberCount() == 10);
  CHECK(l.first == (std::vector<uint32_t>{1640, 1644, 1648}));
  for (const Entry& e : l.list) CHECK(e.no_part_numbers.empty());

  const std::vector<Extra> rows = l.TableRows(heads);
  CHECK(rows.size() == 3);
  if (rows.size() == 3) {
    CHECK(rows[0].key == "doax2_suits/c1/vtn_cs_e" &&
          Records(rows[0]) == "[1640 1641 65535 65535][1642 1643 65535 65535]");
    CHECK(rows[1].key == "doax2_suits/c5/vks_wi_b" && Records(rows[1]) == "[1644 1645 112 113][1646 1647 112 113]");
    CHECK(rows[2].key == "doax2_suits/c21/vks_wi_b" && Records(rows[2]) == "[1648 1649 150 151]");
    CHECK(rows[1].key != rows[2].key);
  }
  CHECK(LoaderInvariant(rows).empty());

  // SplitRecords: u_count == 1 for colour_rows, so non-Tina girls have without_part == false across all R rows.
  const std::vector<co::SplitRecord> recs = l.SplitRecords(rows);
  CHECK(recs.size() == 3);
  if (recs.size() == 3) {
    CHECK(recs[0].key == "doax2_suits/c1/vtn_cs_e" && recs[0].bodies.size() == 2 && recs[0].without_part &&
          !recs[0].retail_part && !recs[0].outfit_part);
    CHECK(recs[1].key == "doax2_suits/c5/vks_wi_b" && recs[1].bodies.size() == 2 && !recs[1].without_part &&
          recs[1].retail_part && !recs[1].outfit_part);
    CHECK(recs[2].key == "doax2_suits/c21/vks_wi_b" && recs[2].bodies.size() == 1 && !recs[2].without_part &&
          recs[2].retail_part && !recs[2].outfit_part);
  }

  // OutfitLine prints U1 (e.outfit->underwear), not bodies.size().
  CHECK(l.OutfitLine(0) == "k 0: doax2_suits/vtn_cs_e charId 0x1 outfit U1 R2 files 1640-1643");
  CHECK(l.OutfitLine(1) == "k 1: doax2_suits/vks_wi_b charId 0x5 outfit U1 R2 files 1644-1647");
  CHECK(l.OutfitLine(2) == "k 2: doax2_suits/vks_wi_b charId 0x15 outfit U1 R1 files 1648-1649");

  // AppendedEntries carries every colour's held sources.
  const std::vector<afs::Appended> app = l.AppendedEntries({}, {hitomi_wib, kasumi_wib, tina_cse});
  CHECK(app.size() == 10);
  if (app.size() == 10) {
    const std::vector<const afs::Source*> p = Ptrs(app);
    CHECK(p[0] == tina_cse.bodies[0].tpr.get() && p[1] == tina_cse.bodies[0].cat.get() &&
          p[2] == tina_cse.bodies[1].tpr.get() && p[3] == tina_cse.bodies[1].cat.get() &&
          p[4] == kasumi_wib.bodies[0].tpr.get() && p[5] == kasumi_wib.bodies[0].cat.get() &&
          p[6] == kasumi_wib.bodies[1].tpr.get() && p[7] == kasumi_wib.bodies[1].cat.get() &&
          p[8] == hitomi_wib.bodies[0].tpr.get() && p[9] == hitomi_wib.bodies[0].cat.get());
  }

  // Order priority per character: builtin -> doa2u -> doax2_suits -> format-1 loaded -> other format-2 outfits.
  const lib::CheckedOutfit d2u5 = HoldOutfit(5, "d2u5", "doa2u", {Pair("d2u5", 2100)}, {NoneRow()});
  const lib::CheckedOutfit other5 = HoldOutfit(5, "other5", "custom2", {Pair("oth5", 2110)}, {NoneRow()});
  const Layout ord = lib::Order({Slot(Colour(5, "col5", 2120), -1, 700)}, {Hold(Own(5, "f1_5", "src1", 2130))},
                                {other5, kasumi_wib, d2u5});
  CHECK(Joined(Labels(ord)) == "[col5][d2u5][vks_wi_b][f1_5][other5]");
  CHECK(ord.YieldingKeys() == (std::set<std::string>{"doa2u/d2u5"}));
}

int main() {
  TestOrderAndYieldingDoa2uBeforeDoa3BeforeSuits();
  TestCrossGirlSharedDesignDistinctKeys();
  TestNoPartRowsOwnBodyNumbers();
  TestRetailRowOnEmptyHeadListNoPart();
  TestDoa2uSourceBeforeSuits();
  TestPackageList();
  TestPackageRefusals();
  TestStartUpLines();
  TestOutfitTwoBodiesSplit();
  TestOwnHeadOnUnsplitCharacterRefused();
  TestBodyOverSplitRefused();
  TestPartOverRemainderRefused();
  TestRecordWithoutPartWholeBudget();
  TestLeonOwnHeadRows();
  TestSplitRecordsFields();
  TestV2PartNumberedOnce();
  TestV2RefusedTakesNoNumbers();
  TestV1NumbersUnchanged();
  TestNumbers();
  TestTwoPcs();
  TestAppended();
  TestSecondTable();
  TestRefusals();
  TestShuffles();
  if (g_failures) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  return 0;
}

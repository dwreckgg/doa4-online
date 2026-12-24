// Host test for src/doa4_library.cpp: costume identities (plan rule D5) and a character's retail head parts.
//
// Groups:
// - identity: always runs. Three pinned D5 vectors, each both ways (the literal digest, computed outside src/ with Python
//   hashlib, np_runs/cl/t6/d5_vector.py; and this suite's own SHA-1 over the D5 bytes written out here), and the fields
//   the identity must and must not depend on.
// - synthetic heads: always runs. A planted model table with two characters' blocks.
// - real image: needs DOA4_TEST_IMAGE (doa4_test_image.h). RetailHeads with a predicate that calls nothing a placeholder.
// - real archives: needs DOA4_TEST_GAME_DIR (a game folder holding chrone.afs, chrtwo.afs and chrthree.afs, opened for
//   reading only) and the image. The placeholder predicate is this test's own: the image's file table row, then the
//   archive's table of contents read by the small reader below, then the entry's bytes.
// - parse, legacy: always run. The D4 grammar at each field's edges (every refusal row asserts its exact text), and the
//   doax2-suits 1 mapping (FromSuitsManifest).
// - manifest cases: always runs. Format 2 (DOA2U outfits): every case of tests/data/library_manifest_cases, its
//   manifest parsed and written out in the folder's verdict form, compared with its verdict file.
// - load: always runs, in a folder of its own under the temp directory (named with the process id; removed at the end).
//   Synthetic sources only: D3's order, every source and costume refusal by its exact "<source>[/<label>]: <why>" line,
//   C46's identity, and (Windows) that a held file cannot be opened for writing while the Loaded lives; a format 2
//   source's outfits (each refused whole by its first failing check, each file checked once and held once); many files
//   opened and checked at once give what one after another gives.
// An unset variable prints a SKIPPED line and counts nothing; a variable that is set but cannot be used FAILS.
// Built and run by run_library_test.bat.
#include "../../src/doa4_library.h"
#include "../../src/doa4_costumes.h"
#include "../../src/doa4_suit_pack.h"
#include "../../src/doa4_suits.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "doa4_test_image.h"

#if defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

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

using doa4::library::Costume;
using doa4::library::File;
using doa4::library::HeadPair;
using doa4::library::Identity;
using doa4::library::kOwnHead;
using doa4::library::RetailHeads;
using Heads = std::vector<HeadPair>;

static std::string Hex(const std::array<uint8_t, 20>& digest) {
  static const char* kDigits = "0123456789abcdef";
  std::string out;
  for (uint8_t b : digest) {
    out.push_back(kDigits[b >> 4]);
    out.push_back(kDigits[b & 15]);
  }
  return out;
}

static std::string HeadsText(const Heads& heads) {
  std::string out;
  for (const HeadPair& p : heads) out += "(" + std::to_string(p.first) + "," + std::to_string(p.second) + ") ";
  return out;
}

// A list check that prints both lists when they differ.
static void CheckHeads(const char* what, const Heads& got, const Heads& want) {
  ++g_checks;
  if (got != want) {
    std::printf("FAIL %s: got [%s] want [%s]\n", what, HeadsText(got).c_str(), HeadsText(want).c_str());
    std::fflush(stdout);
    ++g_failures;
  }
}

static File F(const std::string& name, uint64_t size, char digit) { return File{name, size, std::string(40, digit)}; }

// ---------------------------------------------------------------- identity
// The D5 prefix, written out byte by byte: "doa4-costume 1" and one LF.
static std::vector<uint8_t> Prefix() {
  return {0x64, 0x6f, 0x61, 0x34, 0x2d, 0x63, 0x6f, 0x73, 0x74, 0x75, 0x6d, 0x65, 0x20, 0x31, 0x0a};
}

static void Append(std::vector<uint8_t>* bytes, uint8_t value, int count) {
  for (int i = 0; i < count; ++i) bytes->push_back(value);
}

static std::string SuiteSha1(const std::vector<uint8_t>& bytes) { return doa4_test::Sha1Hex(bytes.data(), bytes.size()); }

static void TestIdentityPins() {
  // (1) {character 5, head 0, body tpr 20 x 0x11, body cat 20 x 0x22}: 57 bytes.
  {
    Costume c;
    c.character = 5;
    c.head = 0;
    c.body_tpr = F("a.tpr", 1, '1');
    c.body_cat = F("a.cat", 2, '2');
    std::vector<uint8_t> bytes = Prefix();
    bytes.push_back(5);
    bytes.push_back(0);
    Append(&bytes, 0x11, 20);
    Append(&bytes, 0x22, 20);
    const char* pin = "2145294020ff5d0249b40c27f41ed33eb30b23f9";
    CHECK(bytes.size() == 57);
    CHECK(SuiteSha1(bytes) == pin);
    CHECK(Hex(Identity(c)) == pin);
  }
  // (2) {character 5, own head, body tpr 0x11, body cat 0x22, part tpr 0x33, part cat 0x44}: 97 bytes.
  {
    Costume c;
    c.character = 5;
    c.head = kOwnHead;
    c.body_tpr = F("b.tpr", 1, '1');
    c.body_cat = F("b.cat", 2, '2');
    c.part_tpr = F("p.tpr", 3, '3');
    c.part_cat = F("p.cat", 4, '4');
    std::vector<uint8_t> bytes = Prefix();
    bytes.push_back(5);
    bytes.push_back(255);
    Append(&bytes, 0x11, 20);
    Append(&bytes, 0x22, 20);
    Append(&bytes, 0x33, 20);
    Append(&bytes, 0x44, 20);
    const char* pin = "dbdb4281676b7f40b651493793c2b173f063c395";
    CHECK(bytes.size() == 97);
    CHECK(SuiteSha1(bytes) == pin);
    CHECK(Hex(Identity(c)) == pin);
  }
  // (3) A colour slot {character 16, head 0, body tpr 20 x 0x55, no other file}: 37 bytes.
  {
    Costume c;
    c.character = 16;
    c.head = 0;
    c.body_tpr = F("c.tpr", 1, '5');
    std::vector<uint8_t> bytes = Prefix();
    bytes.push_back(16);
    bytes.push_back(0);
    Append(&bytes, 0x55, 20);
    const char* pin = "f0403bb044cd20b6185f4899973291fdee964bf9";
    CHECK(bytes.size() == 37);
    CHECK(SuiteSha1(bytes) == pin);
    CHECK(Hex(Identity(c)) == pin);
  }
}

// Own head, four files with four different hashes.
static Costume Base() {
  Costume c;
  c.character = 5;
  c.head = kOwnHead;
  c.label = "label";
  c.source = "source";
  c.body_tpr = F("body.tpr", 100, '1');
  c.body_cat = F("body.cat", 200, '2');
  c.part_tpr = F("part.tpr", 300, '3');
  c.part_cat = F("part.cat", 400, '4');
  return c;
}

static void TestIdentityDependsOn() {
  const std::string base = Hex(Identity(Base()));
  CHECK(base == "dbdb4281676b7f40b651493793c2b173f063c395");
  // What it depends on.
  {
    Costume c = Base();
    c.character = 6;
    CHECK(Hex(Identity(c)) != base);
  }
  {
    Costume c = Base();
    c.head = 0;  // the files stay: only the head byte differs
    CHECK(Hex(Identity(c)) != base);
  }
  {
    Costume c = Base();
    c.body_tpr.sha1.back() = '0';
    CHECK(Hex(Identity(c)) != base);
  }
  {
    Costume c = Base();
    c.body_cat->sha1.back() = '0';
    CHECK(Hex(Identity(c)) != base);
  }
  {
    Costume c = Base();
    c.part_tpr->sha1.back() = '0';
    CHECK(Hex(Identity(c)) != base);
  }
  {
    Costume c = Base();
    c.part_cat->sha1.back() = '0';
    CHECK(Hex(Identity(c)) != base);
  }
  {
    Costume c = Base();
    std::swap(c.body_tpr.sha1, c.body_cat->sha1);
    CHECK(Hex(Identity(c)) != base);
  }
  {
    Costume c = Base();
    std::swap(c.part_tpr->sha1, c.part_cat->sha1);
    CHECK(Hex(Identity(c)) != base);
  }
  // What it does not depend on.
  {
    Costume c = Base();
    c.body_tpr.name = "other.tpr";
    c.body_cat->name = "other.cat";
    c.part_tpr->name = "x.tpr";
    c.part_cat->name = "x.cat";
    CHECK(Hex(Identity(c)) == base);
  }
  {
    Costume c = Base();
    c.body_tpr.size = 1;
    c.body_cat->size = 2;
    c.part_tpr->size = 3;
    c.part_cat->size = 4;
    CHECK(Hex(Identity(c)) == base);
  }
  {
    Costume c = Base();
    c.label = "another label";
    CHECK(Hex(Identity(c)) == base);
  }
  {
    Costume c = Base();
    c.source = "another source";
    CHECK(Hex(Identity(c)) == base);
  }
  {
    Costume c = Base();
    c.identity.fill(0xAB);  // a stale stored identity is not an input
    CHECK(Hex(Identity(c)) == base);
  }
  // Own head with four files against an index with two (pins 2 and 1): different.
  {
    Costume two;
    two.character = 5;
    two.head = 0;
    two.body_tpr = F("a.tpr", 1, '1');
    two.body_cat = F("a.cat", 2, '2');
    CHECK(Hex(Identity(two)) != base);
  }
}

// Outside the contract (the parser refuses these first): all zero bytes.
static void TestIdentityMalformed() {
  const std::array<uint8_t, 20> zero{};
  {
    Costume c = Base();
    c.body_cat->sha1 = "not hex";
    CHECK(Identity(c) == zero);
  }
  {
    Costume c = Base();
    c.part_cat->sha1 = std::string(40, 'A');  // upper case
    CHECK(Identity(c) == zero);
  }
}

// ---------------------------------------------------------------- synthetic heads
// Guest memory from a map; unset bytes read 0.
struct MapGuest {
  std::map<uint32_t, uint8_t> bytes;
  doa4::GuestBytes guest{[this](uint32_t a) {
                           auto it = bytes.find(a);
                           return it == bytes.end() ? uint8_t(0) : it->second;
                         },
                         [this](uint32_t a, uint8_t v) { bytes[a] = v; }};
  void Be16(uint32_t a, uint16_t v) {
    bytes[a] = uint8_t(v >> 8);
    bytes[a + 1] = uint8_t(v);
  }
  void Be32(uint32_t a, uint32_t v) {
    Be16(a, uint16_t(v >> 16));
    Be16(a + 2, uint16_t(v));
  }
  void Record(uint32_t at, uint16_t body_tpr, uint16_t body_cat, uint16_t part_tpr, uint16_t part_cat) {
    Be16(at, body_tpr);
    Be16(at + 2, body_cat);
    Be16(at + 4, part_tpr);
    Be16(at + 6, part_cat);
  }
  void Load(uint32_t start, const std::vector<uint8_t>& data) {
    for (size_t i = 0; i < data.size(); ++i) bytes[start + uint32_t(i)] = data[i];
  }
};

static void TestSyntheticHeads() {
  using doa4::costumes::kModelTable;
  MapGuest g;
  const uint32_t block0 = 0x82C50000;
  const uint32_t block1 = block0 + 8 * 7;
  g.Be32(kModelTable + 8 * 0 + 4, block0);
  g.Be32(kModelTable + 8 * 1 + 4, block1);
  // Character 0, seven records. Body tpr 100 is the test's one placeholder.
  g.Record(block0 + 8 * 0, 100, 200, 30, 31);  // placeholder body, FIRST carrier of (30,31)
  g.Record(block0 + 8 * 1, 101, 201, 20, 21);
  g.Record(block0 + 8 * 2, 102, 202, 0xFFFF, 0xFFFF);  // no head part
  g.Record(block0 + 8 * 3, 103, 203, 10, 11);
  g.Record(block0 + 8 * 4, 104, 204, 20, 21);  // repeated
  g.Record(block0 + 8 * 5, 105, 205, 30, 31);  // the later, retail carrier of (30,31)
  g.Record(block0 + 8 * 6, 106, 206, 15, 16);
  // Character 1: the last block (RecordCount 0), holding one record that a read past character 0's block would list.
  g.Record(block1, 107, 207, 40, 41);
  const auto placeholder = [](uint32_t file) { return file == 100; };
  const auto never = [](uint32_t) { return false; };
  CHECK(doa4::costumes::RecordCount(g.guest, 0) == 7);  // the fixture's precondition
  CheckHeads("synthetic, placeholder rule", RetailHeads(g.guest, 0, placeholder), Heads{{20, 21}, {10, 11}, {30, 31}, {15, 16}});
  CheckHeads("synthetic, every record", RetailHeads(g.guest, 0, never), Heads{{30, 31}, {20, 21}, {10, 11}, {15, 16}});
  CheckHeads("synthetic, empty predicate counts every record", RetailHeads(g.guest, 0, {}),
             Heads{{30, 31}, {20, 21}, {10, 11}, {15, 16}});
  CheckHeads("synthetic, the last block", RetailHeads(g.guest, 1, never), Heads{});
  CheckHeads("synthetic, character 25", RetailHeads(g.guest, 25, never), Heads{});
  // The predicate is asked about body tprs, each record's own.
  std::vector<uint32_t> asked;
  RetailHeads(g.guest, 0, [&](uint32_t file) {
    asked.push_back(file);
    return false;
  });
  CHECK((asked == std::vector<uint32_t>{100, 101, 103, 104, 105, 106}));
}

// ---------------------------------------------------------------- the image
static const Heads kKasumi{{509, 510}, {511, 512}, {513, 514}, {515, 516}};
static const Heads kLeiFang{{517, 518}, {541, 542}, {537, 538}, {519, 520}, {535, 536}, {521, 522}, {539, 540},
                            {523, 524}, {525, 526}, {527, 528}, {529, 530}, {531, 532}, {533, 534}};
static const Heads kKokoroRetail{{569, 570}, {571, 572}, {573, 574}, {575, 576}, {577, 578}, {579, 580}, {581, 582}};
static const Heads kKokoroEvery{{569, 570}, {579, 580}, {571, 572}, {573, 574}, {575, 576}, {577, 578}, {581, 582}};

static void LoadImage(MapGuest* g, const doa4_test::CostumeImage& image) {
  g->Load(doa4_test::kCostumeTablesRange.address, image.tables);
  g->Load(doa4_test::kCostumeRecordsRange.address, image.records);
  g->Load(doa4_test::kCostumeFilesRange.address, image.files);
}

static void TestImageHeads(const doa4_test::CostumeImage& image) {
  const int before = g_checks;
  MapGuest g;
  LoadImage(&g, image);
  const auto never = [](uint32_t) { return false; };
  CheckHeads("image Tina (1)", RetailHeads(g.guest, 1, never), Heads{});
  CheckHeads("image Kasumi (5)", RetailHeads(g.guest, 5, never), kKasumi);
  CheckHeads("image Lei Fang (12)", RetailHeads(g.guest, 12, never), kLeiFang);
  CheckHeads("image Kokoro (10), every record", RetailHeads(g.guest, 10, never), kKokoroEvery);
  CheckHeads("image Bayman (24)", RetailHeads(g.guest, 24, never), Heads{});
  std::printf("library real image: RUN, %d checks\n", g_checks - before);
}

// ---------------------------------------------------------------- the archives
// A CRI AFS archive's table of contents, read only: "AFS\0", a little-endian u32 entry count at offset 4, then per entry
// a little-endian {u32 offset, u32 size} from offset 8 (src/doa4_afs_overlay.cpp ReadToc, lines 110-121; the census
// np_runs/cl/t1/img_records.py entry(), lines 39-53).
struct Afs {
  std::filesystem::path path;
  std::vector<std::pair<uint32_t, uint32_t>> entries;  // (offset, size)
};

static uint32_t Le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

static std::optional<Afs> ReadAfs(const std::filesystem::path& path, std::string* why) {
  std::ifstream in(path, std::ios::binary);
  uint8_t head[8] = {};
  if (!in || !in.read(reinterpret_cast<char*>(head), 8)) {
    *why = doa4_test::PathText(path) + ": cannot read";
    return std::nullopt;
  }
  if (std::memcmp(head, "AFS\0", 4) != 0) {
    *why = doa4_test::PathText(path) + ": not an AFS archive";
    return std::nullopt;
  }
  const uint32_t n = Le32(head + 4);
  if (n == 0 || n > 0x10000) {
    *why = doa4_test::PathText(path) + ": bad entry count";
    return std::nullopt;
  }
  std::vector<uint8_t> toc(8 * size_t(n));
  if (!in.read(reinterpret_cast<char*>(toc.data()), std::streamsize(toc.size()))) {
    *why = doa4_test::PathText(path) + ": the table of contents runs past the end";
    return std::nullopt;
  }
  Afs afs;
  afs.path = path;
  for (uint32_t i = 0; i < n; ++i) afs.entries.emplace_back(Le32(&toc[8 * size_t(i)]), Le32(&toc[8 * size_t(i) + 4]));
  return afs;
}

// Entry `entry` is 16 bytes of 0x77. A failed read sets *error.
static bool EmptySlot(const Afs& afs, uint32_t entry, std::string* error) {
  if (entry >= afs.entries.size()) return false;
  const auto [offset, size] = afs.entries[entry];
  if (size != 16) return false;
  std::ifstream in(afs.path, std::ios::binary);
  uint8_t bytes[16] = {};
  in.seekg(std::streamoff(offset));
  if (!in || !in.read(reinterpret_cast<char*>(bytes), 16)) {
    *error = doa4_test::PathText(afs.path) + ": entry " + std::to_string(entry) + " cannot be read";
    return false;
  }
  for (uint8_t b : bytes) {
    if (b != 0x77) return false;
  }
  return true;
}

static void TestArchiveHeads(const doa4_test::CostumeImage& image, const std::filesystem::path& dir) {
  const int before = g_checks;
  std::map<uint8_t, Afs> archives;
  std::string error;
  const std::map<uint8_t, const char*> names{{3, "chrone.afs"}, {4, "chrtwo.afs"}, {5, "chrthree.afs"}};
  for (const auto& [id, name] : names) {
    std::string why;
    std::optional<Afs> afs = ReadAfs(dir / name, &why);
    if (!afs) {
      ++g_checks;
      ++g_failures;
      std::printf("FAIL library real archives: DOA4_TEST_GAME_DIR is set but %s\n", why.c_str());
      return;
    }
    archives.emplace(id, std::move(*afs));
  }
  int placeholders = 0;
  // file -> the image's file table row {u8 archive, u8 0, be16 entry} -> the retail archive's entry.
  const auto is_placeholder = [&](uint32_t file) {
    if (file >= 1640) return false;
    const uint8_t archive = image.files[4 * size_t(file)];
    const uint32_t entry = uint32_t(image.files[4 * size_t(file) + 2]) << 8 | image.files[4 * size_t(file) + 3];
    auto it = archives.find(archive);
    if (it == archives.end()) return false;
    const bool empty = EmptySlot(it->second, entry, &error);
    if (empty) ++placeholders;
    return empty;
  };
  MapGuest g;
  LoadImage(&g, image);
  CheckHeads("archives Tina (1)", RetailHeads(g.guest, 1, is_placeholder), Heads{});
  CheckHeads("archives Kasumi (5)", RetailHeads(g.guest, 5, is_placeholder), kKasumi);
  CheckHeads("archives Lei Fang (12)", RetailHeads(g.guest, 12, is_placeholder), kLeiFang);
  const Heads kokoro = RetailHeads(g.guest, 10, is_placeholder);
  CheckHeads("archives Kokoro (10), placeholder rule", kokoro, kKokoroRetail);
  CHECK(kokoro.size() == 7 && kokoro[5] == HeadPair(579, 580));
  CHECK(placeholders > 0);  // the predicate found an empty slot (positive control)
  if (!error.empty()) {
    ++g_checks;
    ++g_failures;
    std::printf("FAIL library real archives: %s\n", error.c_str());
  }
  std::printf("library real archives: RUN, %d checks, %d placeholder answers\n", g_checks - before, placeholders);
}

// ---------------------------------------------------------------- Task 7: manifests, sources, checks
namespace fs = std::filesystem;
using doa4::library::Checked;
using doa4::library::FromSuitsManifest;
using doa4::library::Load;
using doa4::library::Loaded;
using doa4::library::ParseLibraryManifest;
using doa4::library::ParseResult;
using HeadsFn = std::function<Heads(uint32_t)>;

static void CheckText(const std::string& what, const std::string& got, const std::string& want) {
  ++g_checks;
  if (got != want) {
    std::printf("FAIL %s: got \"%s\" want \"%s\"\n", what.c_str(), got.c_str(), want.c_str());
    std::fflush(stdout);
    ++g_failures;
  }
}

static std::string Joined(const std::vector<std::string>& lines) {
  std::string out;
  for (const std::string& l : lines) out += "\n    [" + l + "]";
  return out;
}

static void CheckLines(const std::string& what, const std::vector<std::string>& got,
                       const std::vector<std::string>& want) {
  ++g_checks;
  if (got != want) {
    std::printf("FAIL %s:\n  got%s\n  want%s\n", what.c_str(), Joined(got).c_str(), Joined(want).c_str());
    std::fflush(stdout);
    ++g_failures;
  }
}

static std::string FileText(const File& f) { return f.name + ":" + std::to_string(f.size) + ":" + f.sha1; }

// Every field of a costume but its identity, as one line.
static std::string Describe(const Costume& c) {
  std::string out = c.source + "/" + c.label + " c" + std::to_string(c.character) + " h" + std::to_string(c.head);
  out += " " + FileText(c.body_tpr);
  out += " " + (c.body_cat ? FileText(*c.body_cat) : std::string("-"));
  out += " " + (c.part_tpr ? FileText(*c.part_tpr) : std::string("-"));
  out += " " + (c.part_cat ? FileText(*c.part_cat) : std::string("-"));
  return out;
}

static bool ZeroIdentity(const Costume& c) { return c.identity == std::array<uint8_t, 20>{}; }

static std::string Sha(char digit) { return std::string(40, digit); }

// ---- the D4 grammar (text only)
static const std::string kHeader = "doa4-costumes 1\n";

// A costume line naming files that need not exist: index heads without part fields, `parts` adds them.
static std::string TextLine(const std::string& ch, const std::string& head, const std::string& label, bool parts) {
  std::string s = "costume " + ch + " " + head + " " + label + " b.tpr 100 " + Sha('a') + " b.cat 200 " + Sha('b');
  if (parts) s += " p.tpr 300 " + Sha('c') + " p.cat 400 " + Sha('d');
  return s + "\n";
}

// The parser's error for `text`; exactly one check (an error comes with no costumes).
static std::string ParseError(const std::string& text) {
  const ParseResult r = ParseLibraryManifest(text);
  CHECK(r.error.empty() || r.costumes.empty());
  return r.error;
}

// Format 1 duplicate labels (Task 4 ruling Q4.2, pinned at BASE c157714 before any Task 4 source change): two costume
// lines of one source with the same label and different files both parse, in line order, with no error. Keying Apply's
// refusals by source/label must keep this (the format 2 duplicate-outfit skip does not apply to format 1).
static void TestFormat1DuplicateLabelPin() {
  const std::string other = "costume 5 0 Same b2.tpr 100 " + Sha('e') + " b2.cat 200 " + Sha('f') + "\n";
  const ParseResult r = ParseLibraryManifest(kHeader + TextLine("5", "0", "Same", false) + other);
  CheckText("format 1 duplicate label: error", r.error, "");
  CHECK(r.costumes.size() == 2);
  CHECK(r.costumes.size() == 2 && r.costumes[0].label == "Same" && r.costumes[1].label == "Same" &&
        r.costumes[0].body_tpr.name == "b.tpr" && r.costumes[1].body_tpr.name == "b2.tpr");
}

static void TestParseGood() {
  TestFormat1DuplicateLabelPin();
  const std::string text = kHeader + TextLine("5", "own", "Kasu_1", true) + TextLine("24", "254", "x.y-Z", false) +
                           TextLine("0", "0", std::string(32, 'L'), false);
  const ParseResult r = ParseLibraryManifest(text);
  CheckText("parse good: error", r.error, "");
  CHECK(r.costumes.size() == 3);
  if (r.costumes.size() != 3) return;
  CheckText("parse good: own head with parts", Describe(r.costumes[0]),
            "/Kasu_1 c5 h255 b.tpr:100:" + Sha('a') + " b.cat:200:" + Sha('b') + " p.tpr:300:" + Sha('c') +
                " p.cat:400:" + Sha('d'));
  CheckText("parse good: char 24 head 254", Describe(r.costumes[1]),
            "/x.y-Z c24 h254 b.tpr:100:" + Sha('a') + " b.cat:200:" + Sha('b') + " - -");
  CheckText("parse good: label of 32", r.costumes[2].label, std::string(32, 'L'));
  CHECK(r.costumes[2].character == 0 && r.costumes[2].head == 0);
  CHECK(ZeroIdentity(r.costumes[0]) && ZeroIdentity(r.costumes[1]) && ZeroIdentity(r.costumes[2]));
}

// A UTF-8 BOM, CRLF line ends, tabs, blank and '#' lines give the same costumes as the plain text.
static void TestParseForms() {
  const std::string plain = kHeader + TextLine("5", "own", "a", true) + TextLine("3", "1", "b", false);
  std::string crlf;
  for (char ch : plain) {
    if (ch == '\n') crlf += '\r';
    crlf += ch;
  }
  const std::string bom = std::string{char(0xEF), char(0xBB), char(0xBF)};
  const std::string decorated = bom + "# a comment\r\n\r\n" + crlf.substr(0, kHeader.size() + 1) + "   \r\n" +
                                "# costume 99 own nothing\r\n" + crlf.substr(kHeader.size() + 1);
  std::string tabs = plain;
  for (char& ch : tabs) {
    if (ch == ' ') ch = '\t';
  }
  const ParseResult p = ParseLibraryManifest(plain);
  CHECK(p.error.empty() && p.costumes.size() == 2);
  for (const auto& [what, text] : std::vector<std::pair<std::string, std::string>>{
           {"CRLF", crlf}, {"BOM + CRLF + blank + comments", decorated}, {"BOM, LF", bom + plain}, {"tabs", tabs}}) {
    const ParseResult r = ParseLibraryManifest(text);
    CheckText("parse " + what + ": error", r.error, "");
    CHECK(r.costumes.size() == p.costumes.size());
    for (size_t i = 0; i < r.costumes.size() && i < p.costumes.size(); ++i) {
      CheckText("parse " + what + ": costume " + std::to_string(i), Describe(r.costumes[i]), Describe(p.costumes[i]));
    }
  }
  // A line number counts every line, the skipped ones too.
  CheckText("parse line numbers count comments", ParseError("# hi\n\n" + kHeader + TextLine("25", "0", "a", false)),
            "line 4: bad character '25'");
}

static void TestParseRefusals() {
  const auto row = [](const std::string& what, const std::string& body, const std::string& want) {
    CheckText("parse refuses " + what, ParseError(kHeader + body), want);
  };
  CheckText("parse refuses an empty text", ParseError(""), "empty manifest");
  CheckText("parse refuses comments only", ParseError("# x\n\n"), "empty manifest");
  // (doa4-costumes 2 is format 2 since Task 3 of the DOA2U phase 2 plan: case v2_header_only.)
  CheckText("parse refuses another header", ParseError("doa4-costumes 3\n"), "line 1: not a doa4-costumes 1 manifest");
  CheckText("parse refuses a costume before the header", ParseError(TextLine("5", "0", "a", false)),
            "line 1: not a doa4-costumes 1 manifest");
  row("an unknown line", "suit 5 0\n", "line 2: unknown line 'suit'");
  row("a short costume line", "costume 5\n", "line 2: a costume line has 10 or 16 words, this one has 2");
  row("char 25", TextLine("25", "0", "a", false), "line 2: bad character '25'");
  row("char -1", TextLine("-1", "0", "a", false), "line 2: bad character '-1'");
  row("head 255", TextLine("5", "255", "a", false), "line 2: bad head '255'");
  row("head OWN", TextLine("5", "OWN", "a", true), "line 2: bad head 'OWN'");
  row("a label of 33", TextLine("5", "0", std::string(33, 'L'), false),
      "line 2: bad label '" + std::string(33, 'L') + "'");
  row("a label with a slash", TextLine("5", "0", "a/b", false), "line 2: bad label 'a/b'");
  row("part fields with an index head", TextLine("5", "3", "a", true),
      "line 2: a costume with head 3 has 10 words, this one has 16");
  row("no part fields with head own", TextLine("5", "own", "a", false),
      "line 2: a costume with head own has 16 words, this one has 10");
  const std::string tail = " b.cat 200 " + Sha('b') + "\n";
  row("an unsafe file name", "costume 5 0 a ../b.tpr 100 " + Sha('a') + tail, "line 2: bad file name '../b.tpr'");
  row("an unsafe part file name",
      "costume 5 own a b.tpr 100 " + Sha('a') + " b.cat 200 " + Sha('b') + " p.tpr 300 " + Sha('c') + " .p.cat 400 " +
          Sha('d') + "\n",
      "line 2: bad file name '.p.cat'");
  row("a 39-digit sha1", "costume 5 0 a b.tpr 100 " + std::string(39, 'a') + tail,
      "line 2: bad sha1 '" + std::string(39, 'a') + "'");
  row("a 41-digit sha1", "costume 5 0 a b.tpr 100 " + std::string(41, 'a') + tail,
      "line 2: bad sha1 '" + std::string(41, 'a') + "'");
  row("an upper-case sha1", "costume 5 0 a b.tpr 100 " + std::string(40, 'A') + tail,
      "line 2: bad sha1 '" + std::string(40, 'A') + "'");
  row("a size that is not a number", "costume 5 0 a b.tpr 1x " + Sha('a') + tail, "line 2: bad size '1x'");
  row("a size past 64 bits", "costume 5 0 a b.tpr 18446744073709551616 " + Sha('a') + tail,
      "line 2: bad size '18446744073709551616'");
  // A refusal on line 3 drops the good costume on line 2 too (nothing partial).
  row("a bad second costume", TextLine("5", "0", "a", false) + TextLine("5", "0", "b", false).replace(8, 1, "x"),
      "line 3: bad character 'x'");
  // Sizes are not bounded by the grammar: Load refuses them by name.
  const ParseResult big = ParseLibraryManifest(kHeader + "costume 5 0 a b.tpr 134215681 " + Sha('a') + " b.cat 0 " +
                                               Sha('b') + "\n");
  CheckText("parse keeps a size above the entry limit and 0", big.error, "");
  CHECK(big.costumes.size() == 1 && big.costumes[0].body_tpr.size == 134215681 && big.costumes[0].body_cat &&
        big.costumes[0].body_cat->size == 0);
}

// ---- format 2: the shared case folder tests/data/library_manifest_cases (its README.md defines the verdicts). The
// expected values there are hand-written; the identities were computed outside src/ with Python hashlib over the
// layout in docs/COSTUME_LIBRARY.md (np_runs/d2u2/t3/make_cases.py, which writes the folder).
using doa4::library::FilePair;
using doa4::library::LookOf;
using doa4::library::Outfit;
using doa4::library::PackageRef;
using doa4::library::Part;
using doa4::library::PartRef;
using doa4::library::RecordOf;

// The repository's case folder: works whether __FILE__ is absolute (Windows .bat) or repo-relative (POSIX runner, cwd tests/host).
static fs::path CaseFolder() {
  const fs::path file(__FILE__);
  if (file.is_absolute()) {
    return file.parent_path().parent_path() / "data" / "library_manifest_cases";
  }
  std::error_code ec;
  const fs::path from_host = fs::path("..") / "data" / "library_manifest_cases";
  if (fs::is_directory(from_host, ec)) return fs::weakly_canonical(from_host, ec);
  return fs::weakly_canonical(fs::path("tests") / "data" / "library_manifest_cases", ec);
}

static std::string ReadAll(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// A verdict file's key=value lines (blank and '#' lines dropped, a CR before the LF dropped).
static std::vector<std::string> VerdictLines(const std::string& text) {
  std::vector<std::string> out;
  size_t at = 0;
  while (at < text.size()) {
    size_t nl = text.find('\n', at);
    if (nl == std::string::npos) nl = text.size();
    std::string line = text.substr(at, nl - at);
    at = nl + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty() || line[0] == '#') continue;
    out.push_back(line);
  }
  return out;
}

static std::string RolesText(const PackageRef& p) {
  if (p.roles.empty()) return "-";
  std::string out;
  for (const auto& [role, file] : p.roles) out += (out.empty() ? "" : " ") + role + "=" + file.name;
  return out;
}

static std::string RowText(const PartRef& r) {
  switch (r.kind) {
    case PartRef::Kind::kPart:
      return "part " + r.id + " " + r.files.tpr.name + " " + r.files.cat.name + " " + r.row_name;
    case PartRef::Kind::kNone:
      return "none " + r.row_name;
    case PartRef::Kind::kRetail:
      return "retail " + std::to_string(r.retail) + (r.row_name.empty() ? "" : " " + r.row_name);
  }
  return "?";
}

// The parse result in the README's verdict form.
static std::vector<std::string> Render(const ParseResult& r) {
  if (!r.error.empty()) {
    const int line = r.error.rfind("line ", 0) == 0 ? std::atoi(r.error.c_str() + 5) : 0;
    return {"result=skipped", "skip_line=" + std::to_string(line), "error=" + r.error};
  }
  std::vector<std::string> out{"result=ok"};
  std::vector<std::tuple<std::string, uint64_t, std::string>> files;
  const auto add = [&](const File& f) {
    const auto key = std::make_tuple(f.name, f.size, f.sha1);
    if (std::find(files.begin(), files.end(), key) == files.end()) files.push_back(key);
  };
  const auto add_package = [&](const PackageRef& p) {
    add(p.model);
    for (const auto& role : p.roles) add(role.second);
  };
  for (const Part& p : r.parts) {
    add(p.files.tpr);
    add(p.files.cat);
    for (const auto& role : p.package.roles) add(role.second);
  }
  for (const Outfit& o : r.outfits) {
    for (const FilePair& b : o.bodies) add(b.tpr), add(b.cat);
    for (const PartRef& p : o.parts) {
      if (p.kind == PartRef::Kind::kPart) add(p.files.tpr), add(p.files.cat);
    }
    for (const PackageRef& p : o.packages) add_package(p);
  }
  std::sort(files.begin(), files.end());
  out.push_back("files=" + std::to_string(files.size()));
  for (size_t k = 0; k < files.size(); ++k) {
    out.push_back("file." + std::to_string(k) + "=" + std::get<0>(files[k]) + " " + std::to_string(std::get<1>(files[k])) +
                  " " + std::get<2>(files[k]));
  }
  out.push_back("parts=" + std::to_string(r.parts.size()));
  for (size_t i = 0; i < r.parts.size(); ++i) {
    const Part& p = r.parts[i];
    const std::string at = "part." + std::to_string(i);
    out.push_back(at + "=" + std::to_string(p.character) + " " + p.id + " " + p.files.tpr.name + " " + p.files.cat.name +
                  " " + p.row_name);
    out.push_back(at + ".package=" + RolesText(p.package));
  }
  out.push_back("outfits=" + std::to_string(r.outfits.size()));
  for (size_t i = 0; i < r.outfits.size(); ++i) {
    const Outfit& o = r.outfits[i];
    const std::string at = "outfit." + std::to_string(i);
    const int rows = int(o.parts.size());
    out.push_back(at + "=" + std::to_string(o.character) + " " + o.label + " " + std::to_string(o.underwear) + " " +
                  std::to_string(rows));
    for (size_t u = 0; u < o.bodies.size(); ++u) {
      out.push_back(at + ".body." + std::to_string(u) + "=" + o.bodies[u].tpr.name + " " + o.bodies[u].cat.name);
    }
    for (size_t k = 0; k < o.parts.size(); ++k) out.push_back(at + ".row." + std::to_string(k) + "=" + RowText(o.parts[k]));
    for (int v = 0; v < o.underwear * rows; ++v) {
      const doa4::library::RecordLook look = LookOf(o, v);
      out.push_back(at + ".record." + std::to_string(v) + "=body " + std::to_string(look.body) + " row " +
                    std::to_string(look.row));
    }
    for (size_t m = 0; m < o.packages.size(); ++m) {
      out.push_back(at + ".package." + std::to_string(m) + "=" + o.packages[m].model.name + " " +
                    RolesText(o.packages[m]));
    }
    out.push_back(at + ".identity=" + Hex(Identity(o)));
  }
  return out;
}

// One check: the two verdicts are equal; on a difference, the first differing line and both counts.
static void CheckVerdict(const std::string& name, const std::vector<std::string>& got,
                         const std::vector<std::string>& want) {
  ++g_checks;
  if (got == want) return;
  size_t k = 0;
  while (k < got.size() && k < want.size() && got[k] == want[k]) ++k;
  std::printf("FAIL case %s: line %zu of the verdict: got \"%s\" want \"%s\" (%zu lines, %zu wanted)\n", name.c_str(),
              k + 1, k < got.size() ? got[k].c_str() : "<end>", k < want.size() ? want[k].c_str() : "<end>", got.size(),
              want.size());
  std::fflush(stdout);
  ++g_failures;
}

// The plan's named cases (Task 3 Step 1) and the ones that pin a grammar edge; each must be in the folder.
static const char* const kRequiredCases[] = {
    "v2_minimal_outfit", "v2_shared_part", "v2_fold_order", "v2_undeclared_file_skips", "v2_declared_twice_skips",
    "v2_body_count_mismatch_skips_short", "v2_body_count_mismatch_skips_long", "v2_part_other_character_refused",
    "v2_package_unknown_model_refused", "v2_identity_differs_by_part_order", "v2_body_default_repeats_body0",
    "v2_none_row_names", "v2_package_twice_skips", "v2_forms", "v2_header_only", "v2_parts_16", "v2_parts_17",
    "v2_outfit_label_twice_skips", "v2_parts_entry_twice_skips", "v2_package_neck_twice"};

static void TestManifestCases() {
  const fs::path folder = CaseFolder();
  std::error_code ec;
  std::map<std::string, std::pair<bool, bool>> cases;  // name -> (manifest, verdict)
  for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string file = it->path().filename().string();
    const auto ends = [&](const std::string& tail) {
      return file.size() > tail.size() && file.compare(file.size() - tail.size(), tail.size(), tail) == 0;
    };
    if (ends(".manifest.txt")) {
      cases[file.substr(0, file.size() - 13)].first = true;
    } else if (ends(".verdict.txt")) {
      cases[file.substr(0, file.size() - 12)].second = true;
    } else if (file != "README.md" && file != ".gitattributes") {
      CheckText("cases: an unknown file in the case folder", file, "");
    }
  }
  CheckText("cases: the folder can be listed (" + folder.string() + ")", ec.message(), std::error_code().message());
  for (const char* name : kRequiredCases) {
    ++g_checks;
    if (!cases.count(name)) {
      std::printf("FAIL cases: %s is missing\n", name);
      ++g_failures;
    }
  }
  int run = 0;
  for (const auto& [name, have] : cases) {
    if (!have.first || !have.second) {
      CheckText("cases: " + name + " has both files", have.first ? "a verdict is missing" : "a manifest is missing", "");
      continue;
    }
    const ParseResult r = ParseLibraryManifest(ReadAll(folder / (name + ".manifest.txt")));
    CHECK(r.error.empty() || (r.costumes.empty() && r.parts.empty() && r.outfits.empty()));  // nothing partial
    CHECK(r.costumes.empty());                                                                 // format 2 only
    CheckVerdict(name, Render(r), VerdictLines(ReadAll(folder / (name + ".verdict.txt"))));
    for (const Outfit& o : r.outfits) {
      for (int v = 0; v < o.underwear * int(o.parts.size()); ++v) {
        const doa4::library::RecordLook look = LookOf(o, v);
        CHECK(RecordOf(o, look.body, look.row) == v);
      }
    }
    if (name == "v2_identity_differs_by_part_order") {
      CHECK(r.outfits.size() == 2 && Identity(r.outfits[0]) != Identity(r.outfits[1]));
    }
    ++run;
  }
  std::printf("library manifest cases: %d run from %s\n", run, folder.string().c_str());
}

// ---- the legacy mapping
static doa4::suits::Suit LegacySuit(uint8_t character, uint16_t part_tpr, uint16_t part_cat, const std::string& design,
                                    int colour) {
  doa4::suits::Suit s;
  s.character = character;
  s.own_model = 3;
  s.body_tpr = 600;
  s.body_cat = 601;
  s.part_tpr = part_tpr;
  s.part_cat = part_cat;
  s.design = design;
  s.colour = colour;
  s.tpr = doa4::suits::SuitFile{design + ".tpr", 100, Sha('1')};
  s.cat = doa4::suits::SuitFile{design + ".cat", 200, Sha('2')};
  return s;
}

static doa4::suits::Manifest OneSuit(const doa4::suits::Suit& s) { return doa4::suits::Manifest{"t7", {s}}; }

static void TestFromSuits() {
  std::vector<uint32_t> calls;
  const HeadsFn heads = [&](uint32_t c) -> Heads {
    calls.push_back(c);
    if (c == 5) return {{10, 11}, {20, 21}};
    return {};
  };
  const doa4::suits::Suit second = LegacySuit(5, 20, 21, "vks_ch_d", 2);
  ParseResult r = FromSuitsManifest(OneSuit(second), heads);
  CheckText("legacy: index 1 of two: error", r.error, "");
  CHECK(r.costumes.size() == 1);
  if (r.costumes.size() == 1) {
    CheckText("legacy: index 1 of two", Describe(r.costumes[0]),
              "doax2_suits/vks_ch_d c2 c5 h1 vks_ch_d.tpr:100:" + Sha('1') + " vks_ch_d.cat:200:" + Sha('2') + " - -");
    CHECK(ZeroIdentity(r.costumes[0]));
  }
  CHECK(calls == std::vector<uint32_t>{5});
  // File numbers and own:N are not part of the costume.
  doa4::suits::Suit moved = second;
  moved.own_model = -1;
  moved.body_tpr = 900;
  moved.body_cat = 901;
  const ParseResult m = FromSuitsManifest(OneSuit(moved), heads);
  CHECK(m.costumes.size() == 1 && r.costumes.size() == 1 && Describe(m.costumes[0]) == Describe(r.costumes[0]));
  const ParseResult first = FromSuitsManifest(OneSuit(LegacySuit(5, 10, 11, "vks_ch_d", 2)), heads);
  CHECK(first.error.empty() && first.costumes.size() == 1 && first.costumes[0].head == 0);
  // A pair not in her list: reversed, or with only its tpr or only its cat in the list.
  for (const HeadPair& pair : {HeadPair(21, 20), HeadPair(20, 11), HeadPair(10, 21)}) {
    const ParseResult bad = FromSuitsManifest(OneSuit(LegacySuit(5, pair.first, pair.second, "vks_ch_d", 2)), heads);
    CheckText("legacy: pair (" + std::to_string(pair.first) + "," + std::to_string(pair.second) + ")", bad.error,
              "vks_ch_d c2: not one of her head parts");
    CHECK(bad.costumes.empty());
  }
  // No part: head 0 when her list is empty, refused when it is not.
  const ParseResult tina = FromSuitsManifest(OneSuit(LegacySuit(1, doa4::suits::kNoPart, doa4::suits::kNoPart, "tina_x", 0)), heads);
  CheckText("legacy: no part, empty list: error", tina.error, "");
  CHECK(tina.costumes.size() == 1 && tina.costumes[0].head == 0 && tina.costumes[0].character == 1 &&
        !tina.costumes[0].part_tpr && !tina.costumes[0].part_cat);
  const ParseResult nohead = FromSuitsManifest(OneSuit(LegacySuit(5, doa4::suits::kNoPart, doa4::suits::kNoPart, "vks_x", 4)), heads);
  CheckText("legacy: no part, two heads", nohead.error, "vks_x c4: names no head part, but she has 2");
  CHECK(nohead.costumes.empty());
  // A head index is one byte and 255 means her own head: index 254 maps, index 255 of a 256-pair list is refused.
  const HeadsFn many = [](uint32_t) {
    Heads out;
    for (uint16_t i = 0; i < 256; ++i) out.push_back({uint16_t(1000 + i), uint16_t(2000 + i)});
    return out;
  };
  const ParseResult at254 = FromSuitsManifest(OneSuit(LegacySuit(5, 1254, 2254, "vks_z", 0)), many);
  CHECK(at254.error.empty() && at254.costumes.size() == 1 && at254.costumes[0].head == 254);
  const ParseResult at255 = FromSuitsManifest(OneSuit(LegacySuit(5, 1255, 2255, "vks_z", 0)), many);
  CheckText("legacy: index 255 of 256", at255.error, "vks_z c0: not one of her head parts");
  // Two suits, the second refused: the error names it and nothing comes back.
  doa4::suits::Manifest two{"t7", {second, LegacySuit(5, 30, 31, "vks_y", 1)}};
  two.suits[1].body_tpr = 602;
  two.suits[1].body_cat = 603;
  const ParseResult both = FromSuitsManifest(two, heads);
  CheckText("legacy: second of two refused", both.error, "vks_y c1: not one of her head parts");
  CHECK(both.costumes.empty());
}

// ---- Load over synthetic folders (this run's private folder under the temp directory)
static fs::path g_root;

static void WriteBytes(const fs::path& path, const std::vector<uint8_t>& bytes) {
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}

static void WriteText(const fs::path& path, const std::string& text) {
  WriteBytes(path, std::vector<uint8_t>(text.begin(), text.end()));
}

static std::vector<uint8_t> Content(const std::string& name, size_t n) {
  std::vector<uint8_t> out(n);
  for (size_t i = 0; i < n; ++i) out[i] = uint8_t(name[i % name.size()] + i);
  return out;
}

static std::string Hex2(uint8_t b) {
  static const char* kDigits = "0123456789abcdef";
  return std::string{kDigits[b >> 4], kDigits[b & 15], ' '};
}

static std::string ShaOf(const std::vector<uint8_t>& b) { return doa4_test::Sha1Hex(b.data(), b.size()); }

// Writes `bytes` as folder/name and returns its manifest fields "name size sha1".
static std::string Put(const fs::path& folder, const std::string& name, const std::vector<uint8_t>& bytes) {
  WriteBytes(folder / name, bytes);
  return name + " " + std::to_string(bytes.size()) + " " + ShaOf(bytes);
}

// Fields for a file that is not written.
static std::string Absent(const std::string& name, uint64_t size) { return name + " " + std::to_string(size) + " " + Sha('e'); }

// The four files of a good costume (40, 50, 60 and 70 bytes), written into `folder`.
static std::string GoodTpr(const fs::path& f, const std::string& l) { return Put(f, l + ".tpr", Content(l + ".tpr", 40)); }
static std::string GoodCat(const fs::path& f, const std::string& l) { return Put(f, l + ".cat", Content(l + ".cat", 50)); }
static std::string GoodPartTpr(const fs::path& f, const std::string& l) { return Put(f, l + "_h.tpr", Content(l + "_h.tpr", 60)); }
static std::string GoodPartCat(const fs::path& f, const std::string& l) { return Put(f, l + "_h.cat", Content(l + "_h.cat", 70)); }

static std::string Costume4(int ch, const std::string& head, const std::string& label, const std::string& tpr,
                            const std::string& cat, const std::string& parts = "") {
  return "costume " + std::to_string(ch) + " " + head + " " + label + " " + tpr + " " + cat + (parts.empty() ? "" : " " + parts) + "\n";
}

// A good costume with an index head (own = false) or its own head, its files written into `folder`.
static std::string GoodLine(const fs::path& folder, int ch, const std::string& head, const std::string& label) {
  const std::string parts = head == "own" ? GoodPartTpr(folder, label) + " " + GoodPartCat(folder, label) : "";
  return Costume4(ch, head, label, GoodTpr(folder, label), GoodCat(folder, label), parts);
}

// Her head pairs: Kasumi (5) two, Tina (1) and 24 none, everyone else one.
static Heads TestHeads(uint32_t c) {
  if (c == 5) return {{509, 510}, {511, 512}};
  if (c == 1 || c == 24) return {};
  return {{1, 2}};
}

static std::vector<std::string> Names(const Loaded& l) {
  std::vector<std::string> out;
  for (const Checked& c : l.costumes) out.push_back(c.costume.source + "/" + c.costume.label);
  return out;
}

static void TestLoadGood() {
  const fs::path user = g_root / "good";
  const fs::path folder = user / "costumes" / "alpha";
  WriteText(folder / "manifest.txt", kHeader + GoodLine(folder, 5, "own", "k_own") + GoodLine(folder, 5, "1", "k_head1"));
  const Loaded l = Load(user, TestHeads);
  CheckLines("load good: skipped", l.skipped, {});
  CheckLines("load good: costumes", Names(l), {"alpha/k_own", "alpha/k_head1"});
  if (l.costumes.size() != 2) return;
  const Checked& own = l.costumes[0];
  const Checked& head1 = l.costumes[1];
  CheckText("load good: own costume", Describe(own.costume),
            "alpha/k_own c5 h255 " + std::string("k_own.tpr:40:") + ShaOf(Content("k_own.tpr", 40)) + " k_own.cat:50:" +
                ShaOf(Content("k_own.cat", 50)) + " k_own_h.tpr:60:" + ShaOf(Content("k_own_h.tpr", 60)) +
                " k_own_h.cat:70:" + ShaOf(Content("k_own_h.cat", 70)));
  CHECK(head1.costume.head == 1 && !head1.costume.part_tpr && !head1.costume.part_cat);
  // Each source is its own file, held open.
  CHECK(own.body_tpr && own.body_cat && own.part_tpr && own.part_cat && own.body_tpr->size() == 40 &&
        own.body_cat->size() == 50 && own.part_tpr->size() == 60 && own.part_cat->size() == 70);
  CHECK(head1.body_tpr && head1.body_cat && !head1.part_tpr && !head1.part_cat);
  uint8_t first = 0;
  CHECK(own.part_cat && own.part_cat->Read(0, &first, 1) && first == Content("k_own_h.cat", 70)[0]);
  // C46: a kept costume carries the identity D5 gives.
  for (const Checked& c : l.costumes) {
    Costume plain = c.costume;
    plain.identity = {};
    CHECK(!ZeroIdentity(c.costume) && c.costume.identity == Identity(plain));
  }
}

// D3's order: doax2_suits first (grouped by (character, design) into outfits), then the sub-folders by the bytes of
// their names ("Zed" before "alpha").
static void TestLoadOrder() {
  const fs::path user = g_root / "order";
  const fs::path legacy = user / "doax2_suits";
  WriteText(legacy / "manifest.txt", "doax2-suits 1\nconverter t7\n" +
                                         ("suit 5 append 600 601 511 512 vks_ch_d 0 " + GoodTpr(legacy, "s0") + " " +
                                          GoodCat(legacy, "s0") + "\n") +
                                         ("suit 1 own:2 602 603 - - tina_x 1 " + GoodTpr(legacy, "s1") + " " +
                                          GoodCat(legacy, "s1") + "\n"));
  for (const std::string name : {"alpha", "beta", "Zed"}) {
    const fs::path folder = user / "costumes" / name;
    WriteText(folder / "manifest.txt", kHeader + GoodLine(folder, 3, "0", name + "1"));
  }
  const Loaded l = Load(user, TestHeads);
  CheckLines("load order: skipped", l.skipped, {});
  CheckLines("load order: costumes", Names(l), {"Zed/Zed1", "alpha/alpha1", "beta/beta1"});
  CHECK(l.outfits.size() == 2);
  if (l.outfits.size() != 2) return;
  CHECK(l.outfits[0].outfit.source == "doax2_suits" && l.outfits[0].outfit.label == "vks_ch_d" &&
        l.outfits[0].outfit.colour_rows && l.outfits[0].outfit.underwear == 1 && l.outfits[0].outfit.character == 5 &&
        l.outfits[0].outfit.parts.size() == 1 && l.outfits[0].outfit.parts[0].kind == PartRef::Kind::kRetail &&
        l.outfits[0].outfit.parts[0].retail == 1);
  CHECK(l.outfits[1].outfit.source == "doax2_suits" && l.outfits[1].outfit.label == "tina_x" &&
        l.outfits[1].outfit.colour_rows && l.outfits[1].outfit.underwear == 1 && l.outfits[1].outfit.character == 1 &&
        l.outfits[1].outfit.parts.size() == 1 && l.outfits[1].outfit.parts[0].kind == PartRef::Kind::kNone);
  CHECK(l.outfits[0].bodies.size() == 1 && l.outfits[0].bodies[0].tpr && l.outfits[0].bodies[0].tpr->size() == 40 &&
        l.outfits[0].bodies[0].cat && l.outfits[0].bodies[0].cat->size() == 50 && l.outfits[0].parts.size() == 1 &&
        !l.outfits[0].parts[0].tpr && !l.outfits[0].parts[0].cat);
}

// Review Focus 3: a source that cannot be read is skipped by name; the others load, in D3's order.
static void TestLoadSources() {
  const fs::path user = g_root / "sources";
  const fs::path costumes = user / "costumes";
  const auto good = [&](const std::string& name) {
    const fs::path folder = costumes / fs::path(std::u8string(name.begin(), name.end()));
    WriteText(folder / "manifest.txt", kHeader + GoodLine(folder, 3, "0", "g"));
  };
  good("a_good");
  WriteText(costumes / "b_plain", "doa4-costumes 1\n");
  fs::create_directories(costumes / "c_nomani");
  // d_big: a manifest one byte over 1 MiB; e_edge: exactly 1 MiB. Both parse.
  for (const auto& [name, size] : std::vector<std::pair<std::string, size_t>>{{"d_big", 1048577}, {"e_edge", 1048576}}) {
    const fs::path folder = costumes / name;
    const std::string body = kHeader + GoodLine(folder, 3, "0", "g");
    const std::string text = body + "#" + std::string(size - body.size() - 2, 'x') + "\n";
    CHECK(text.size() == size);
    WriteText(folder / "manifest.txt", text);
  }
  good("f space");
  std::string cafe = "g_caf";
  cafe += char(0xC3);
  cafe += char(0xA9);
  good(cafe);
  WriteText(costumes / "h_bad" / "manifest.txt", kHeader + TextLine("25", "0", "a", false));
  fs::create_directories(costumes / "i_dir" / "manifest.txt");
  good("j_good");
  const Loaded l = Load(user, TestHeads);
  CheckLines("load sources: skipped", l.skipped,
             {"b_plain: not a folder", "c_nomani: no manifest.txt", "d_big: manifest.txt is over 1 MiB",
              "f space: unsafe folder name", cafe + ": unsafe folder name", "h_bad: line 2: bad character '25'",
              "i_dir: manifest.txt is unreadable"});
  CheckLines("load sources: costumes", Names(l), {"a_good/g", "e_edge/g", "j_good/g"});
}

// Each costume is refused by its first failing check, by name; its neighbours load.
static void TestLoadCostumes() {
  const fs::path user = g_root / "costumes";
  const fs::path x = user / "costumes" / "x";
  std::string m = kHeader;
  m += GoodLine(x, 21, "0", "c21");
  m += GoodLine(x, 22, "0", "c22");
  m += GoodLine(x, 23, "0", "c23");
  m += GoodLine(x, 24, "0", "c24");
  m += GoodLine(x, 5, "1", "h1of2");
  m += GoodLine(x, 5, "2", "h2of2");
  m += GoodLine(x, 1, "1", "h1of0");
  m += GoodLine(x, 1, "0", "h0of0");
  // The size limit: 134215680 passes it (the file then fails on its size), 134215681 is refused before any open (no file).
  m += Costume4(5, "0", "lim0", "lim0.tpr 134215680 " + ShaOf(Content("lim0.tpr", 40)), GoodCat(x, "lim0"));
  WriteBytes(x / "lim0.tpr", Content("lim0.tpr", 40));
  m += Costume4(5, "0", "lim1", Absent("lim1.tpr", 134215681), GoodCat(x, "lim1"));
  m += Costume4(5, "0", "limcat", Absent("limcat.tpr", 40), Absent("limcat.cat", 134215681));
  m += Costume4(5, "own", "limpart", GoodTpr(x, "limpart"), GoodCat(x, "limpart"),
                GoodPartTpr(x, "limpart") + " " + Absent("limpart_h.cat", 134215681));
  m += Costume4(5, "0", "badsha", GoodTpr(x, "badsha"), "badsha.cat 50 " + ShaOf(Content("other", 50)));
  WriteBytes(x / "badsha.cat", Content("badsha.cat", 50));
  m += Costume4(5, "0", "badsize", "badsize.tpr 41 " + ShaOf(Content("badsize.tpr", 40)), GoodCat(x, "badsize"));
  WriteBytes(x / "badsize.tpr", Content("badsize.tpr", 40));
  m += Costume4(5, "0", "missing", GoodTpr(x, "missing"), Absent("missing.cat", 50));
  m += Costume4(5, "0", "slot", Put(x, "slot.tpr", std::vector<uint8_t>(16, 0x77)), GoodCat(x, "slot"));
  m += Costume4(5, "0", "short", GoodTpr(x, "short"), Put(x, "short.cat", std::vector<uint8_t>(15, 0x77)));
  m += Costume4(5, "0", "zero", Put(x, "zero.tpr", {}), GoodCat(x, "zero"));
  std::vector<uint8_t> almost(16, 0x77);  // not named "near": windows.h defines that
  almost[15] = 0x76;
  m += Costume4(5, "0", "near", Put(x, "near.tpr", almost), GoodCat(x, "near"));
  m += Costume4(5, "0", "slot17", Put(x, "slot17.tpr", std::vector<uint8_t>(17, 0x77)), GoodCat(x, "slot17"));
  m += Costume4(5, "own", "partslot", GoodTpr(x, "partslot"), GoodCat(x, "partslot"),
                GoodPartTpr(x, "partslot") + " " + Put(x, "partslot_h.cat", std::vector<uint8_t>(16, 0x77)));
  // The order of the checks.
  m += Costume4(22, "0", "ord_ch", Absent("ord_ch.tpr", 134215681), Absent("ord_ch.cat", 50));
  m += Costume4(5, "7", "ord_head", Absent("ord_head.tpr", 134215681), Absent("ord_head.cat", 50));
  m += Costume4(5, "0", "ord_open", Absent("ord_open.tpr", 40), "ord_open.cat 50 " + Sha('f'));
  WriteBytes(x / "ord_open.cat", Content("ord_open.cat", 50));
  m += Costume4(5, "0", "ord_short", Put(x, "ord_short.tpr", std::vector<uint8_t>(15, 1)), "ord_short.cat 50 " + Sha('f'));
  WriteBytes(x / "ord_short.cat", Content("ord_short.cat", 50));
  WriteText(x / "manifest.txt", m);
  const Loaded l = Load(user, TestHeads);
  CheckLines("load costumes: skipped", l.skipped,
             {"x/c22: character 22 takes no costumes", "x/c23: character 23 takes no costumes",
              "x/h2of2: head 2 is not one of her 2 head parts", "x/h1of0: head 1 is not one of her 0 head parts",
              "x/lim0: lim0.tpr is 40 bytes, the manifest says 134215680", "x/lim1: lim1.tpr is above 134215680 bytes",
              "x/limcat: limcat.cat is above 134215680 bytes", "x/limpart: limpart_h.cat is above 134215680 bytes",
              "x/badsha: badsha.cat does not match its checksum", "x/badsize: badsize.tpr is 40 bytes, the manifest says 41",
              "x/missing: missing.cat is missing or in use", "x/slot: slot.tpr is an empty slot's bytes",
              "x/short: short.cat is shorter than 16 bytes", "x/zero: zero.tpr is shorter than 16 bytes",
              "x/partslot: partslot_h.cat is an empty slot's bytes", "x/ord_ch: character 22 takes no costumes",
              "x/ord_head: head 7 is not one of her 2 head parts", "x/ord_open: ord_open.tpr is missing or in use",
              "x/ord_short: ord_short.tpr is shorter than 16 bytes"});
  CheckLines("load costumes: kept", Names(l), {"x/c21", "x/c24", "x/h1of2", "x/h0of0", "x/near", "x/slot17"});
}

// The legacy folder: its suits are mapped one by one, a refused suit leaves the others; its parse failure leaves the
// library sources.
static void TestLoadLegacy() {
  const fs::path user = g_root / "legacy";
  const fs::path legacy = user / "doax2_suits";
  std::string m = "doax2-suits 1\nconverter t7\n";
  const auto suit = [&](int ch, const std::string& part, const std::string& design, int colour, const std::string& files,
                        int number) {
    m += "suit " + std::to_string(ch) + " append " + std::to_string(number) + " " + std::to_string(number + 1) + " " +
         part + " " + design + " " + std::to_string(colour) + " " + files + "\n";
  };
  suit(5, "511 512", "vks_a", 0, GoodTpr(legacy, "a") + " " + GoodCat(legacy, "a"), 600);
  suit(5, "509 512", "vks_b", 0, GoodTpr(legacy, "b") + " " + GoodCat(legacy, "b"), 602);
  suit(5, "- -", "vks_c", 0, GoodTpr(legacy, "c") + " " + GoodCat(legacy, "c"), 604);
  suit(1, "- -", "tina_d", 3, GoodTpr(legacy, "d") + " " + GoodCat(legacy, "d"), 606);
  WriteBytes(legacy / "e.cat", Content("e.cat", 50));
  suit(5, "509 510", "vks_e", 0, GoodTpr(legacy, "e") + " e.cat 50 " + Sha('f'), 608);
  suit(22, "7 8", "vks_f", 0, Absent("f.tpr", 40) + " " + Absent("f.cat", 50), 610);
  WriteText(legacy / "manifest.txt", m);
  const Loaded l = Load(user, TestHeads);
  CheckLines("load legacy: skipped", l.skipped,
             {"doax2_suits/vks_b c0: not one of her head parts", "doax2_suits/vks_c c0: names no head part, but she has 2",
              "doax2_suits/vks_e c0: e.cat does not match its checksum",
              "doax2_suits/vks_f c0: character 22 takes no costumes"});
  CheckLines("load legacy: costumes empty", Names(l), {});
  CHECK(l.outfits.size() == 2);
  if (l.outfits.size() == 2) {
    CHECK(l.outfits[0].outfit.source == "doax2_suits" && l.outfits[0].outfit.label == "vks_a" &&
          l.outfits[0].outfit.colour_rows && l.outfits[0].outfit.parts.size() == 1 &&
          l.outfits[0].outfit.parts[0].kind == PartRef::Kind::kRetail && l.outfits[0].outfit.parts[0].retail == 1 &&
          l.outfits[0].outfit.identity != (std::array<uint8_t, 20>{}));
    CHECK(l.outfits[1].outfit.source == "doax2_suits" && l.outfits[1].outfit.label == "tina_d" &&
          l.outfits[1].outfit.colour_rows && l.outfits[1].outfit.parts.size() == 1 &&
          l.outfits[1].outfit.parts[0].kind == PartRef::Kind::kNone &&
          l.outfits[1].outfit.identity != (std::array<uint8_t, 20>{}));
  }

  // The same folder with its files in the import's pack: the same outfits (their identities cover the files' hashes), the same
  // refusals, the same bytes.
  const fs::path user_packed = g_root / "legacy_packed";
  const fs::path packed = user_packed / "doax2_suits";
  fs::create_directories(user_packed);
  fs::copy(legacy, packed, fs::copy_options::recursive);
  {
    doa4::suits::SuitPackWriter pack;
    std::string why;
    CHECK(pack.Create(packed, &why));
    for (const char* n : {"a", "b", "c", "d"}) {
      for (const char* e : {".tpr", ".cat"}) {
        const std::string name = std::string(n) + e;
        const std::vector<uint8_t> b = Content(name, e[1] == 't' ? 40 : 50);
        CHECK(pack.Add(name, b.data(), b.size(), &why) && fs::remove(packed / name));
      }
    }
    const std::vector<uint8_t> e = Content("e.tpr", 40);
    CHECK(pack.Add("e.tpr", e.data(), e.size(), &why) && fs::remove(packed / "e.tpr"));  // e.cat stays loose
    CHECK(pack.Close(&why));
    WriteBytes(packed / "suits.idx", pack.Index());
  }
  {
    const Loaded p = Load(user_packed, TestHeads);
    CheckLines("load legacy packed: skipped", p.skipped, l.skipped);
    CHECK(p.outfits.size() == 2 && l.outfits.size() == 2);
    for (size_t i = 0; i < 2 && i < p.outfits.size() && i < l.outfits.size(); ++i) {
      CHECK(p.outfits[i].outfit.label == l.outfits[i].outfit.label && p.outfits[i].outfit.identity == l.outfits[i].outfit.identity);
    }
    const std::vector<uint8_t> want = Content("a.tpr", 40);
    std::vector<uint8_t> got(40);
    CHECK(p.outfits.size() == 2 && p.outfits[0].bodies.size() == 1 && p.outfits[0].bodies[0].tpr &&
          p.outfits[0].bodies[0].tpr->Read(0, got.data(), got.size()) && got == want);
  }
  WriteBytes(packed / "suits.idx", Content("junk", 80));
  const Loaded bad = Load(user_packed, TestHeads);
  CheckLines("load legacy bad index: skipped", bad.skipped, {"doax2_suits: suits.idx is not of a version this game reads"});
  CHECK(bad.outfits.empty());

  const fs::path user2 = g_root / "legacy_bad";
  WriteText(user2 / "doax2_suits" / "manifest.txt", "doax2-suits 2\n");
  const fs::path lib = user2 / "costumes" / "lib";
  WriteText(lib / "manifest.txt", kHeader + GoodLine(lib, 3, "0", "g"));
  const Loaded l2 = Load(user2, TestHeads);
  CheckLines("load legacy parse failure: skipped", l2.skipped, {"doax2_suits: line 1: not a doax2-suits 1 manifest"});
  CheckLines("load legacy parse failure: library kept", Names(l2), {"lib/g"});

  const fs::path user3 = g_root / "legacy_nomani";
  fs::create_directories(user3 / "doax2_suits");
  const Loaded l3 = Load(user3, TestHeads);
  CheckLines("load legacy without manifest: skipped", l3.skipped, {"doax2_suits: no manifest.txt"});
  CHECK(l3.costumes.empty() && l3.outfits.empty());

  // Nothing there: no source, nothing skipped (C48).
  const fs::path user4 = g_root / "empty";
  fs::create_directories(user4);
  const Loaded l4 = Load(user4, TestHeads);
  CHECK(l4.costumes.empty() && l4.outfits.empty() && l4.skipped.empty());
}

// Fix round 2: SourceName directly, no folder created. Each byte below 0x20 and 0x7F becomes '?'; a space, '~' (0x7E)
// and a character above 0x7F (U+3042, bytes E3 81 82) stay. Compared as bytes.
static void TestSourceName() {
  std::string want = "a??? ?~";
  want += char(0xE3);
  want += char(0x81);
  want += char(0x82);
#if defined(_WIN32)
  const std::wstring name{L'a', wchar_t(0x01), wchar_t(0x09), wchar_t(0x1F), L' ', wchar_t(0x7F), wchar_t(0x7E), wchar_t(0x3042)};
  const std::string got = doa4::library::SourceName(fs::path(name));
#else
  std::string name = "a";
  for (int b : {0x01, 0x09, 0x1F, 0x20, 0x7F, 0x7E, 0xE3, 0x81, 0x82}) name += char(b);
  const std::string got = doa4::library::SourceName(fs::path(name));
#endif
  std::string got_hex, want_hex;
  for (char ch : got) got_hex += Hex2(uint8_t(ch));
  for (char ch : want) want_hex += Hex2(uint8_t(ch));
  CheckText("SourceName bytes", got_hex, want_hex);
}

// Fix round 1: a folder name that cannot be converted to UTF-8 (Windows: an unpaired surrogate) or holds a control byte
// (POSIX: a newline) is skipped as "unsafe folder name", echoed with '?' for each such unit, and Load does not throw.
static void TestLoadNames() {
  const fs::path user = g_root / "names";
  const fs::path costumes = user / "costumes";
  const fs::path ok = costumes / "ok";
  WriteText(ok / "manifest.txt", kHeader + GoodLine(ok, 3, "0", "g"));
#if defined(_WIN32)
  const fs::path odd = costumes / (std::wstring(1, wchar_t(0xD800)) + L"x");  // an unpaired high surrogate
  const std::string want = "?x: unsafe folder name";
  // Names that do convert, built at run time: U+3042 (three UTF-8 bytes) and U+1F600 (a surrogate pair, four bytes).
  // Both are unsafe names, echoed as their UTF-8 bytes; they sort after "ok" by those bytes.
  const std::wstring kana(1, wchar_t(0x3042));
  const std::wstring smile = std::wstring(1, wchar_t(0xD83D)) + wchar_t(0xDE00);
  for (const std::wstring& name : {kana, smile}) {
    fs::create_directories(costumes / name);
    WriteText(costumes / name / "manifest.txt", kHeader);
  }
  const std::string kana8{char(0xE3), char(0x81), char(0x82)};
  const std::string smile8{char(0xF0), char(0x9F), char(0x98), char(0x80)};
  // Fix round 2: a DEL (0x7F) in a Windows name, which NTFS allows: echoed as '?'.
  const std::wstring del = L"a" + std::wstring(1, wchar_t(0x7F)) + L"b";
  std::error_code del_ec;
  fs::create_directories(costumes / del, del_ec);
  CHECK(!del_ec && fs::is_directory(costumes / del, del_ec));  // fixture precondition: the DEL folder exists
  WriteText(costumes / del / "manifest.txt", kHeader);
  const std::vector<std::string> want_all = {want, "a?b: unsafe folder name", kana8 + ": unsafe folder name",
                                             smile8 + ": unsafe folder name"};
#else
  const fs::path odd = costumes / (std::string("a") + char(10) + "b");  // a newline in the name
  const std::string want = "a?b: unsafe folder name";
  const std::vector<std::string> want_all = {want};
#endif
  std::error_code ec;
  fs::create_directories(odd, ec);
  CHECK(!ec && fs::is_directory(odd, ec));  // fixture precondition: the folder exists
  WriteText(odd / "manifest.txt", kHeader + GoodLine(odd, 3, "0", "g"));
  std::printf("library load names: calling Load\n");
  std::fflush(stdout);
  const Loaded l = Load(user, TestHeads);
  CheckLines("load names: skipped", l.skipped, want_all);
  CheckLines("load names: costumes", Names(l), {"ok/g"});
  bool clean = true;
  for (const std::string& line : l.skipped) {
    for (char ch : line) clean = clean && uint8_t(ch) >= 0x20 && uint8_t(ch) != 0x7F;
  }
  CHECK(clean);
}

// While the Loaded lives, its files cannot be opened for writing (Windows: FileSource shares for reading only).
static void TestLoadHolds() {
#if defined(_WIN32)  // the share mode is Windows': POSIX has no mandatory open lock
  const fs::path user = g_root / "holds";
  const fs::path folder = user / "costumes" / "alpha";
  WriteText(folder / "manifest.txt", kHeader + GoodLine(folder, 5, "own", "k"));
  const auto can_open = [](const fs::path& path, DWORD access) {
    HANDLE h = CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
  };
  std::optional<Loaded> l = Load(user, TestHeads);
  CHECK(l->costumes.size() == 1);
  for (const char* name : {"k.tpr", "k.cat", "k_h.tpr", "k_h.cat"}) {
    CHECK(can_open(folder / name, GENERIC_READ));
    CHECK(!can_open(folder / name, GENERIC_WRITE));
  }
  l.reset();
  for (const char* name : {"k.tpr", "k.cat", "k_h.tpr", "k_h.cat"}) CHECK(can_open(folder / name, GENERIC_WRITE));
#else
  std::printf("library load holds: SKIPPED (POSIX has no share mode)\n");
#endif
}

// ---- Load over a format 2 source: each outfit checked whole (its first failing check names it), each file opened and
// checked once per source (a file two outfits name is one held source), the rest loading.
using doa4::library::CheckedOutfit;

static std::string FileLine(const fs::path& folder, const std::string& name, const std::vector<uint8_t>& bytes) {
  return "file " + Put(folder, name, bytes) + "\n";
}

static std::vector<std::string> OutfitNames(const Loaded& l) {
  std::vector<std::string> out;
  for (const CheckedOutfit& c : l.outfits) out.push_back(c.outfit.source + "/" + c.outfit.label);
  return out;
}

static void TestLoadOutfits() {
  const fs::path user = g_root / "outfits";
  const fs::path x = user / "costumes" / "d2u";
  std::string m = "doa4-costumes 2\n";
  m += FileLine(x, "a-body.tpr", Content("a-body.tpr", 40)) + FileLine(x, "a-body.cat", Content("a-body.cat", 50));
  m += FileLine(x, "u2-body.tpr", Content("u2-body.tpr", 41)) + FileLine(x, "u2-body.cat", Content("u2-body.cat", 51));
  m += FileLine(x, "hair-part.tpr", Content("hair-part.tpr", 60)) + FileLine(x, "hair-part.cat", Content("hair-part.cat", 70));
  m += FileLine(x, "a-surface.bin", Content("a-surface.bin", 30));
  m += FileLine(x, "hair-surface.bin", Content("hair-surface.bin", 31));
  m += "file bad-part.tpr 60 " + ShaOf(Content("other", 60)) + "\n";  // its bytes do not match
  WriteBytes(x / "bad-part.tpr", Content("bad-part.tpr", 60));
  m += FileLine(x, "bad-part.cat", Content("bad-part.cat", 70));
  m += FileLine(x, "slot-body.tpr", std::vector<uint8_t>(16, 0x77));
  m += FileLine(x, "r-body.tpr", Content("r-body.tpr", 42));
  m += "file missing-surface.bin 30 " + ShaOf(Content("missing-surface.bin", 30)) + "\n";  // never written
  m += "file absent.tpr 40 " + Sha('e') + "\n";                                            // never written
  m += "file big.tpr 134215681 " + Sha('e') + "\n";                                        // never written
  m += "part 5 hair hair-part.tpr hair-part.cat HAIR_DOWN\npart 5 bad bad-part.tpr bad-part.cat BAD\n";
  m += "outfit 5 good 2 hair,none,retail:1\nbody a-body.tpr a-body.cat\nbody default\n";
  m += "outfit 5 good2 1 hair\nbody u2-body.tpr u2-body.cat\n";
  m += "outfit 5 badpart1 1 bad,none\nbody a-body.tpr a-body.cat\n";
  m += "outfit 5 badpart2 1 none,bad\nbody u2-body.tpr u2-body.cat\n";
  m += "outfit 5 retail2 1 retail:2\nbody absent.tpr a-body.cat\n";  // the head before the files
  m += "outfit 22 c22 1 retail:9\nbody absent.tpr a-body.cat\n";     // the character before the head
  m += "outfit 1 tina 1 retail:0\nbody a-body.tpr a-body.cat\n";      // her list is empty: retail:0 is her own head
  m += "outfit 5 slot 1 none\nbody slot-body.tpr a-body.cat\n";
  m += "outfit 5 big 2 bad\nbody a-body.tpr a-body.cat\nbody big.tpr a-body.cat\n";  // the size limit before any open
  m += "outfit 5 badrole 1 none\nbody r-body.tpr a-body.cat\n";
  m += "package a-body.tpr surface=a-surface.bin\npackage hair-part.tpr surface=hair-surface.bin\n";
  m += "package r-body.tpr surface=missing-surface.bin\n";
  WriteText(x / "manifest.txt", m);
  WriteText(user / "costumes" / "e_bad" / "manifest.txt", "doa4-costumes 2\noutfit 3 k 1 none\n");
  const Loaded l = Load(user, TestHeads);
  CheckLines("load outfits: skipped", l.skipped,
             {"d2u/badpart1: bad-part.tpr does not match its checksum",
              "d2u/badpart2: bad-part.tpr does not match its checksum",
              "d2u/retail2: retail:2 is not one of her 2 head parts", "d2u/c22: character 22 takes no costumes",
              "d2u/slot: slot-body.tpr is an empty slot's bytes", "d2u/big: big.tpr is above 134215680 bytes",
              "d2u/badrole: missing-surface.bin is missing or in use",
              "e_bad: line 2: outfit 'k' needs 1 body lines, it has 0"});
  CheckLines("load outfits: kept", OutfitNames(l), {"d2u/good", "d2u/good2", "d2u/tina"});
  CHECK(l.costumes.empty());
  if (l.outfits.size() != 3) return;
  const CheckedOutfit& good = l.outfits[0];
  const CheckedOutfit& good2 = l.outfits[1];
  for (const CheckedOutfit& c : l.outfits) {
    Outfit plain = c.outfit;
    plain.identity = {};
    plain.source.clear();
    CHECK(c.outfit.identity != (std::array<uint8_t, 20>{}) && c.outfit.identity == Identity(plain));
  }
  // Every body and part file held; body default is body 0's held file; none and retail rows hold nothing.
  CHECK(good.bodies.size() == 2 && good.parts.size() == 3 && good.package_files.size() == 3);
  if (good.bodies.size() != 2 || good.parts.size() != 3 || good.package_files.size() != 3) return;
  CHECK(good.bodies[0].tpr && good.bodies[0].cat && good.bodies[0].tpr->size() == 40 && good.bodies[0].cat->size() == 50);
  CHECK(good.bodies[1].tpr == good.bodies[0].tpr && good.bodies[1].cat == good.bodies[0].cat);
  CHECK(good.parts[0].tpr && good.parts[0].cat && good.parts[0].tpr->size() == 60 && good.parts[0].cat->size() == 70);
  CHECK(!good.parts[1].tpr && !good.parts[1].cat && !good.parts[2].tpr && !good.parts[2].cat);
  // Packages in packages order: body 0's, body default's (the same file), the hair part's.
  CHECK(good.package_files[0] && good.package_files[0]->size() == 30 && good.package_files[1] == good.package_files[0] &&
        good.package_files[2] && good.package_files[2]->size() == 31);
  // Checked once: the part two outfits name is one held source.
  CHECK(good2.parts.size() == 1 && good2.parts[0].tpr && good2.parts[0].tpr == good.parts[0].tpr);
  CHECK(good2.bodies.size() == 1 && good2.bodies[0].tpr && good2.bodies[0].tpr->size() == 41);
  uint8_t first = 0;
  CHECK(good.parts[0].cat && good.parts[0].cat->Read(0, &first, 1) && first == Content("hair-part.cat", 70)[0]);
}

// Design-grouped doax2_suits: valid suits grouped by (character, design) into colour_rows CheckedOutfits,
// preserving first-seen design order and sorting colours ascending.
static void TestLoadGroupsDoax2SuitsByDesign() {
  CHECK(doa4::library::IsDoax2SuitsSource("doax2_suits"));
  CHECK(!doa4::library::IsDoax2SuitsSource("DOAX2_SUITS") && !doa4::library::IsDoax2SuitsSource("doax2_suits_2") &&
        !doa4::library::IsDoax2SuitsSource("doa2u") && !doa4::library::IsDoax2SuitsSource(""));
  CheckText("Doax2GroupKey kasumi", doa4::library::Doax2GroupKey(5, "vks_ch_d"), "doax2_suits/c5/vks_ch_d");
  CheckText("Doax2GroupKey hitomi", doa4::library::Doax2GroupKey(21, "vks_wi_b"), "doax2_suits/c21/vks_wi_b");

  const fs::path user = g_root / "doax2_grouped";
  const fs::path legacy = user / "doax2_suits";
  std::string m = "doax2-suits 1\nconverter proto-4a\n";
  // Give vks_ch_d c1 before c0 to verify ascending colour sort inside the group, while vks_ch_d stays first-seen.
  m += "suit 5 append 1640 1641 511 512 vks_ch_d 1 " + Put(legacy, "vks_ch_d_1.tpr", Content("ch_d_1.tpr", 41)) + " " +
       Put(legacy, "vks_ch_d_1.cat", Content("ch_d_1.cat", 51)) + "\n";
  m += "suit 5 append 1642 1643 509 510 vks_cs_a 0 " + Put(legacy, "vks_cs_a_0.tpr", Content("cs_a_0.tpr", 42)) + " " +
       Put(legacy, "vks_cs_a_0.cat", Content("cs_a_0.cat", 52)) + "\n";
  m += "suit 1 append 1644 1645 - - vtn_cs_e 2 " + Put(legacy, "vtn_cs_e_2.tpr", Content("tn_e_2.tpr", 43)) + " " +
       Put(legacy, "vtn_cs_e_2.cat", Content("tn_e_2.cat", 53)) + "\n";
  m += "suit 5 append 1646 1647 511 512 vks_ch_d 0 " + Put(legacy, "vks_ch_d_0.tpr", Content("ch_d_0.tpr", 40)) + " " +
       Put(legacy, "vks_ch_d_0.cat", Content("ch_d_0.cat", 50)) + "\n";
  m += "suit 1 append 1648 1649 - - vtn_cs_e 0 " + Put(legacy, "vtn_cs_e_0.tpr", Content("tn_e_0.tpr", 44)) + " " +
       Put(legacy, "vtn_cs_e_0.cat", Content("tn_e_0.cat", 54)) + "\n";
  WriteText(legacy / "manifest.txt", m);

  const Loaded l = Load(user, TestHeads);
  CheckLines("doax2 grouped: skipped", l.skipped, {});
  CHECK(l.costumes.empty());
  CheckLines("doax2 grouped: outfits", OutfitNames(l),
             {"doax2_suits/vks_ch_d", "doax2_suits/vks_cs_a", "doax2_suits/vtn_cs_e"});
  if (l.outfits.size() != 3) return;

  // vks_ch_d: sorted [c0, c1], 2 bodies, 2 kRetail(1) parts
  const CheckedOutfit& chd = l.outfits[0];
  CHECK(chd.outfit.character == 5 && chd.outfit.colour_rows && chd.outfit.underwear == 1 && chd.outfit.packages.empty());
  CHECK(chd.outfit.bodies.size() == 2 && chd.bodies.size() == 2 && chd.outfit.parts.size() == 2 && chd.parts.size() == 2);
  if (chd.outfit.bodies.size() == 2 && chd.bodies.size() == 2 && chd.outfit.parts.size() == 2 && chd.parts.size() == 2) {
    CHECK(chd.outfit.bodies[0].tpr.name == "vks_ch_d_0.tpr" && chd.outfit.bodies[1].tpr.name == "vks_ch_d_1.tpr");
    CHECK(chd.bodies[0].tpr && chd.bodies[0].tpr->size() == 40 && chd.bodies[0].cat && chd.bodies[0].cat->size() == 50);
    CHECK(chd.bodies[1].tpr && chd.bodies[1].tpr->size() == 41 && chd.bodies[1].cat && chd.bodies[1].cat->size() == 51);
    CHECK(chd.outfit.parts[0].kind == PartRef::Kind::kRetail && chd.outfit.parts[0].retail == 1);
    CHECK(chd.outfit.parts[1].kind == PartRef::Kind::kRetail && chd.outfit.parts[1].retail == 1);
    CHECK(!chd.parts[0].tpr && !chd.parts[0].cat && !chd.parts[1].tpr && !chd.parts[1].cat);
  }

  // vks_cs_a: 1 colour, kRetail(0)
  const CheckedOutfit& csa = l.outfits[1];
  CHECK(csa.outfit.character == 5 && csa.outfit.colour_rows && csa.outfit.underwear == 1);
  CHECK(csa.outfit.bodies.size() == 1 && csa.bodies.size() == 1 && csa.outfit.parts.size() == 1 && csa.parts.size() == 1);
  if (csa.outfit.parts.size() == 1) {
    CHECK(csa.outfit.parts[0].kind == PartRef::Kind::kRetail && csa.outfit.parts[0].retail == 0);
  }

  // vtn_cs_e: Tina (1), sorted [c0, c2], 2 bodies, 2 kNone parts
  const CheckedOutfit& tne = l.outfits[2];
  CHECK(tne.outfit.character == 1 && tne.outfit.colour_rows && tne.outfit.underwear == 1);
  CHECK(tne.outfit.bodies.size() == 2 && tne.bodies.size() == 2 && tne.outfit.parts.size() == 2 && tne.parts.size() == 2);
  if (tne.outfit.bodies.size() == 2 && tne.bodies.size() == 2 && tne.outfit.parts.size() == 2) {
    CHECK(tne.outfit.bodies[0].tpr.name == "vtn_cs_e_0.tpr" && tne.outfit.bodies[1].tpr.name == "vtn_cs_e_2.tpr");
    CHECK(tne.bodies[0].tpr && tne.bodies[0].tpr->size() == 44 && tne.bodies[1].tpr && tne.bodies[1].tpr->size() == 43);
    CHECK(tne.outfit.parts[0].kind == PartRef::Kind::kNone && tne.outfit.parts[1].kind == PartRef::Kind::kNone);
  }

  // Distinct non-zero identities, and colour_rows domain never collides with a regular format-2 Outfit.
  const std::array<uint8_t, 20> zero{};
  CHECK(chd.outfit.identity != zero && csa.outfit.identity != zero && tne.outfit.identity != zero);
  CHECK(chd.outfit.identity != csa.outfit.identity && chd.outfit.identity != tne.outfit.identity &&
        csa.outfit.identity != tne.outfit.identity);
  for (const CheckedOutfit& c : l.outfits) {
    Outfit plain = c.outfit;
    plain.identity = {};
    plain.source.clear();
    CHECK(c.outfit.identity == Identity(plain));
  }
  Outfit non_colour = csa.outfit;
  non_colour.colour_rows = false;
  CHECK(Identity(non_colour) != csa.outfit.identity);
}

// The order and the seven retired copies, on an old import's manifest (converter proto-4b, written in the rows' order):
// each girl's animal suit, Chinese dress and sailor uniform come last, in that order, the other designs keep their order,
// and a copy of another girl's suit is left out while the owner's own stays.
static void TestLoadDoax2OrderAndRetired() {
  const fs::path user = g_root / "doax2_order";
  const fs::path legacy = user / "doax2_suits";
  std::string m = "doax2-suits 1\nconverter proto-4b\n";
  int num = 1640;
  auto suit = [&](int character, const char* head, const std::string& design, int colour, const std::string& tag = "") {
    const std::string stem = design + "_" + std::to_string(colour) + tag;
    m += "suit " + std::to_string(character) + " append " + std::to_string(num) + " " + std::to_string(num + 1) + " " + head +
         " " + design + " " + std::to_string(colour) + " " + Put(legacy, stem + ".tpr", Content(stem + ".tpr", 40)) + " " +
         Put(legacy, stem + ".cat", Content(stem + ".cat", 50)) + "\n";
    num += 2;
  };
  suit(5, "511 512", "vks_sk_f", 0);
  suit(5, "511 512", "vks_cs_a", 0);
  suit(1, "- -", "vtn_cs_e", 0);
  suit(5, "511 512", "vks_wi_b", 1);
  suit(1, "- -", "vls_on_b", 1, "_vtn");  // Tina in Lisa's
  suit(5, "511 512", "vks_on_p", 0);
  suit(5, "511 512", "vle_hn_a", 0, "_vks");  // Kasumi in Lei Fang's
  suit(5, "511 512", "vks_ch_d", 0);
  suit(1, "- -", "vtn_on_m", 0);
  WriteText(legacy / "manifest.txt", m);

  const Loaded l = Load(user, TestHeads);
  CheckLines("doax2 order: outfits", OutfitNames(l),
             {"doax2_suits/vks_wi_b", "doax2_suits/vks_ch_d", "doax2_suits/vtn_on_m", "doax2_suits/vks_cs_a",
              "doax2_suits/vtn_cs_e", "doax2_suits/vks_on_p", "doax2_suits/vks_sk_f"});
  CheckLines("doax2 order: skipped", l.skipped,
             {"doax2_suits/vls_on_b c1 (vtn): another girl's suit, no longer offered",
              "doax2_suits/vle_hn_a c0 (vks): another girl's suit, no longer offered"});
}

// Hand-edited doax2_suits/manifest.txt edge guards:
// 1) 17 colours of one (character, design) is refused cleanly into loaded.skipped (never creates an Outfit with rows > 16).
// 2) Valid 10-colour design (c0..c9, max colour digit accepted by ParseManifest) loads cleanly, while a mixed-head group
//    and a broken tagged cross-girl suit (reporting s.Key()) are skipped cleanly into loaded.skipped.
static void TestColourRowsMaxCap() {
  {
    const fs::path user = g_root / "doax2_maxcap";
    const fs::path legacy = user / "doax2_suits";
    std::string m = "doax2-suits 1\nconverter proto-4a\n";
    int num = 1640;
    for (int c = 0; c < 17; ++c) {
      const std::string stem = "vks_over16_" + std::to_string(c);
      m += "suit 5 append " + std::to_string(num) + " " + std::to_string(num + 1) + " 509 510 vks_over16 " +
           std::to_string(c) + " " + Put(legacy, stem + ".tpr", Content(stem + ".tpr", 40)) + " " +
           Put(legacy, stem + ".cat", Content(stem + ".cat", 50)) + "\n";
      num += 2;
    }
    WriteText(legacy / "manifest.txt", m);

    const Loaded l = Load(user, TestHeads);
    CHECK(l.costumes.empty());
    CHECK(l.outfits.empty());
    CHECK(!l.skipped.empty());
  }

  {
    const fs::path user = g_root / "doax2_edge";
    const fs::path legacy = user / "doax2_suits";
    std::string m = "doax2-suits 1\nconverter proto-4a\n";
    int num = 1640;
    // 10 colours (c0..c9) of (5, vks_c10): max colour range in doax2-suits 1, must succeed.
    for (int c = 0; c < 10; ++c) {
      const std::string stem = "vks_c10_" + std::to_string(c);
      m += "suit 5 append " + std::to_string(num) + " " + std::to_string(num + 1) + " 511 512 vks_c10 " +
           std::to_string(c) + " " + Put(legacy, stem + ".tpr", Content(stem + ".tpr", 40)) + " " +
           Put(legacy, stem + ".cat", Content(stem + ".cat", 50)) + "\n";
      num += 2;
    }
    // 2 colours of (5, vks_mixhead) with differing retail heads: must refuse cleanly into loaded.skipped.
    m += "suit 5 append " + std::to_string(num) + " " + std::to_string(num + 1) + " 509 510 vks_mixhead 0 " +
         Put(legacy, "vks_mixhead_0.tpr", Content("mh0.tpr", 40)) + " " +
         Put(legacy, "vks_mixhead_0.cat", Content("mh0.cat", 50)) + "\n";
    num += 2;
    m += "suit 5 append " + std::to_string(num) + " " + std::to_string(num + 1) + " 511 512 vks_mixhead 1 " +
         Put(legacy, "vks_mixhead_1.tpr", Content("mh1.tpr", 40)) + " " +
         Put(legacy, "vks_mixhead_1.cat", Content("mh1.cat", 50)) + "\n";
    num += 2;
    // Broken tagged cross-girl suit: must skip using s.Key() ("vks_wi_b c0 (vks)").
    m += "suit 5 append " + std::to_string(num) + " " + std::to_string(num + 1) + " 509 510 vks_wi_b 0 " +
         Absent("vks_wi_b_0_vks.tpr", 40) + " " + Absent("vks_wi_b_0_vks.cat", 50) + "\n";
    WriteText(legacy / "manifest.txt", m);

    const Loaded l = Load(user, TestHeads);
    CHECK(l.costumes.empty());
    CheckLines("edge: only vks_c10 loads", OutfitNames(l), {"doax2_suits/vks_c10"});
    if (l.outfits.size() == 1) {
      CHECK(l.outfits[0].outfit.colour_rows && l.outfits[0].outfit.underwear == 1 &&
            l.outfits[0].outfit.bodies.size() == 10 && l.outfits[0].outfit.parts.size() == 10);
    }
    CheckLines("edge: skipped", l.skipped,
               {"doax2_suits/vks_wi_b c0 (vks): vks_wi_b_0_vks.tpr is missing or in use",
                "doax2_suits/c5/vks_mixhead: colours do not share one head part"});
  }
}

// ---- Many files at once (suits::RunAll, suits::OpenCheckedAll): the answers of one after another, in the files' order.
static void TestRunAll() {
  using doa4::suits::RunAll;
  int calls = 0;
  RunAll(0, [&](size_t) { ++calls; }, 4);
  CHECK(calls == 0);
  for (int workers : {0, 1, 4, 64}) {
    std::vector<std::atomic<int>> seen(500);
    RunAll(seen.size(), [&](size_t i) { ++seen[i]; }, workers);
    CHECK(std::all_of(seen.begin(), seen.end(), [](const std::atomic<int>& n) { return n == 1; }));
  }
  // One worker is the caller's own thread, in order.
  std::vector<size_t> order;
  bool own = true;
  const std::thread::id me = std::this_thread::get_id();
  RunAll(5, [&](size_t i) { order.push_back(i); own = own && std::this_thread::get_id() == me; }, 1);
  CHECK(own && order == (std::vector<size_t>{0, 1, 2, 3, 4}));
  // At least two run at the same time: each waits for the other (10 s at most, so a one-thread version ends as a failure).
  std::mutex mu;
  std::condition_variable cv;
  int inside = 0;
  std::atomic<int> met{0};
  RunAll(2, [&](size_t) {
    std::unique_lock<std::mutex> lock(mu);
    ++inside;
    cv.notify_all();
    if (cv.wait_for(lock, std::chrono::seconds(10), [&] { return inside == 2; })) ++met;
  }, 2);
  CHECK(met == 2);
  // An exception comes out of RunAll on the caller's thread, after every running fn has ended.
  std::atomic<int> running{0}, started{0};
  std::string caught;
  try {
    RunAll(1000, [&](size_t i) {
      ++started;
      ++running;
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
      --running;
      if (i == 3) throw std::runtime_error("three");
    }, 4);
  } catch (const std::runtime_error& e) {
    caught = e.what();
  }
  CHECK(caught == "three" && running == 0);
  CHECK(started < 1000);  // the rest is left out
}

static void TestOpenCheckedAll() {
  namespace ds = doa4::suits;
  const fs::path folder = g_root / "openall";
  fs::create_directories(folder);
  ds::SuitPackWriter writer;
  std::string why;
  CHECK(writer.Create(folder, &why));
  std::vector<ds::SuitFile> files;
  for (int i = 0; i < 60; ++i) {
    const std::string name = "f" + std::to_string(i) + ".bin";
    const std::vector<uint8_t> bytes = Content(name, 100 + 9001 * size_t(i % 7) + size_t(i));
    ds::SuitFile f{name, bytes.size(), ShaOf(bytes)};
    const int kind = i % 10;                          // odd ones go into the pack, even ones lie loose
    if (kind == 3 || kind == 4) f.sha1 = Sha('e');  // its bytes do not match
    if (kind == 5 || kind == 6) f.size += 1;        // another size
    if (kind == 7 || kind == 8) {                   // written nowhere
    } else if (i % 2) {
      CHECK(writer.Add(name, bytes.data(), bytes.size(), &why));
    } else {
      WriteBytes(folder / name, bytes);
    }
    files.push_back(f);
  }
  CHECK(writer.Close(&why));
  WriteBytes(folder / ds::kPackIndexName, writer.Index());
  {
    const std::shared_ptr<const ds::SuitPack> pack = ds::SuitPack::Open(folder, &why);
    CHECK(pack && why.empty());
    CHECK(ds::OpenCheckedAll(folder, {}, pack.get()).empty());
    for (const ds::SuitPack* p : {pack.get(), static_cast<const ds::SuitPack*>(nullptr)}) {
      const std::vector<ds::CheckedFile> all = ds::OpenCheckedAll(folder, files, p);
      CHECK(all.size() == files.size());
      size_t good = 0, same = 0;
      for (size_t i = 0; i < files.size() && i < all.size(); ++i) {
        std::string one_why;
        const std::shared_ptr<const doa4::afs::Source> one = ds::OpenChecked(folder, files[i], &one_why, p);
        bool equal = bool(one) == bool(all[i].source) && one_why == all[i].why;
        if (one && all[i].source) {
          std::vector<uint8_t> a(size_t(one->size())), b(size_t(all[i].source->size()));
          equal = equal && a.size() == b.size() && one->Read(0, a.data(), a.size()) && all[i].source->Read(0, b.data(), b.size()) &&
                  a == b && a == Content(files[i].name, a.size());
          ++good;
        }
        same += equal ? 1 : 0;
      }
      CHECK(same == files.size());
      CHECK(good == (p ? 24u : 12u));  // four good ones of each ten; without the pack the odd ones are missing
    }
  }
}

// Two sources hold a file of one name with other bytes: each outfit gets its own source's file.
static void TestLoadOutfitsSameNameTwoSources() {
  const fs::path user = g_root / "twosources";
  for (const char* source : {"s1", "s2"}) {
    const fs::path x = user / "costumes" / source;
    std::string m = "doa4-costumes 2\n";
    m += FileLine(x, "a.tpr", Content(std::string("a") + source, 40)) + FileLine(x, "a.cat", Content("a.cat", 50));
    m += "outfit 22 refused 1 none\nbody a.tpr a.cat\noutfit 5 good 1 none\nbody a.tpr a.cat\n";
    WriteText(x / "manifest.txt", m);
  }
  const Loaded l = Load(user, TestHeads);
  CheckLines("load outfits, one name in two sources: kept", OutfitNames(l), {"s1/good", "s2/good"});
  if (l.outfits.size() != 2) return;
  uint8_t one = 0, two = 0;
  CHECK(l.outfits[0].bodies[0].tpr->Read(1, &one, 1) && l.outfits[1].bodies[0].tpr->Read(1, &two, 1));
  CHECK(one == Content("as1", 40)[1] && two == Content("as2", 40)[1]);
}

static void TestLoad() {
#if defined(_WIN32)
  const std::string pid = std::to_string(GetCurrentProcessId());
#else
  const std::string pid = std::to_string(getpid());
#endif
  g_root = fs::temp_directory_path() / ("doa4_library_t7_" + pid);
  std::error_code ec;
  if (fs::exists(g_root, ec)) {  // never delete what this run did not make
    ++g_checks;
    ++g_failures;
    std::printf("FAIL library load: %s already exists\n", g_root.string().c_str());
    return;
  }
  fs::create_directories(g_root, ec);
  TestLoadGood();
  TestLoadOrder();
  TestLoadSources();
  TestLoadCostumes();
  TestLoadLegacy();
  TestLoadGroupsDoax2SuitsByDesign();
  TestLoadDoax2OrderAndRetired();
  TestColourRowsMaxCap();
  TestSourceName();
  TestLoadNames();
  TestLoadHolds();
  TestLoadOutfits();
  TestLoadOutfitsSameNameTwoSources();
  TestRunAll();
  TestOpenCheckedAll();
  fs::remove_all(g_root, ec);
  CHECK(!ec);  // every Loaded is gone, so nothing is held
}

// The folder named by DOA4_TEST_GAME_DIR, if set and non-empty (read as UTF-16 on Windows, as ImagePath does).
static std::optional<std::filesystem::path> GameDir() {
#ifdef _WIN32
#ifdef __clang__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
  const wchar_t* v = _wgetenv(L"DOA4_TEST_GAME_DIR");
#ifdef __clang__
#pragma clang diagnostic pop
#endif
#else
  const char* v = std::getenv("DOA4_TEST_GAME_DIR");
#endif
  if (!v || !*v) return std::nullopt;
  return std::filesystem::path(v);
}

int main() {
  TestIdentityPins();
  TestIdentityDependsOn();
  TestIdentityMalformed();
  TestSyntheticHeads();
  TestParseGood();
  TestParseForms();
  TestParseRefusals();
  TestManifestCases();
  TestFromSuits();
  TestLoad();
  std::string why;
  const std::optional<doa4_test::CostumeImage> image = doa4_test::LoadCostumeImage(&why);
  if (image) {
    TestImageHeads(*image);
  } else if (doa4_test::ReportNoImage("library real image", why)) {
    ++g_checks;
    ++g_failures;
  }
  const std::optional<std::filesystem::path> dir = GameDir();
  if (!dir) {
    std::printf("library real archives: SKIPPED (DOA4_TEST_GAME_DIR unset)\n");
  } else if (image) {
    TestArchiveHeads(*image, *dir);
  } else {
    ++g_checks;
    ++g_failures;
    std::printf("FAIL library real archives: DOA4_TEST_GAME_DIR is set but the image is not readable (%s)\n", why.c_str());
  }
  std::printf("library: %d checks run\n", g_checks);
  if (g_failures) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  return 0;
}

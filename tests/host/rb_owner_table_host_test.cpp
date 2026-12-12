// Host test of rung 2's owner table (src/rollback/rb_owner_table.h; plan T19 Step 6b, ledger A12, R430 (1)). Built by
// run_rb_owner_table_test.bat with clang-cl, no CMake, no SDK.
//
// The hash pins were computed independently of this code (the S5 checker's np_runs/rbk/scratch/T19/s6check/fnv.py;
// FNV-1a 64 of "a" = AF63DC4C8601EC8C) and are the same constants tests/tools/test_rb_rung2_compare.py pins for the
// tool's Python twin:
//   "830C5A30 4\n831A7AC4 4\n" -> 6193DD65D74EDD48; first length 8 -> B4C5D146B8B3EEAC; empty -> CBF29CE484222325.
// The words header literal for two entries (kTwoEntryHeader) is also in the Python test, decoded by the tool's reader.

#include "../../src/rollback/rb_owner_table.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>

static int g_checks = 0;
static int g_failures = 0;

static void Check(const char* name, bool ok) {
  ++g_checks;
  if (!ok) ++g_failures;
  std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
  std::fflush(stdout);
}

namespace {

using doa4::rb::owner::OwnerTable;
using doa4::rb::owner::OwnerWordsHeader;
using doa4::rb::owner::ParseOwnerTable;
using doa4::rb::owner::TableHash;

constexpr uint32_t kLo = 0x82B70000;  // np_session.cpp kDataLo
constexpr uint32_t kHi = 0x835B0000;  // np_session.cpp kDataHi
constexpr uint64_t kPinTwo = 0x6193DD65D74EDD48ull;
constexpr uint64_t kPinTwoLen8 = 0xB4C5D146B8B3EEACull;
constexpr uint64_t kPinEmpty = 0xCBF29CE484222325ull;
// "D4RBOWN1", count 2, (830C5A30, 4), (831A7AC4, 8), little-endian.
constexpr unsigned char kTwoEntryHeader[] = {'D',  '4',  'R',  'B',  'O',  'W',  'N',  '1',  0x02, 0x00, 0x00, 0x00, 0x30, 0x5A, 0x0C, 0x83, 0x04, 0x00, 0x00, 0x00,
                                             0xC4, 0x7A, 0x1A, 0x83, 0x08, 0x00, 0x00, 0x00};

OwnerTable P(std::string_view text) { return ParseOwnerTable(text, kLo, kHi); }

bool Refused(std::string_view text, const std::string& why) {
  const OwnerTable t = P(text);
  if (t.ok || t.why != why || !t.entries.empty()) {
    std::printf("  got ok=%d why=\"%s\" entries=%zu, want \"%s\"\n", int(t.ok), t.why.c_str(), t.entries.size(),
                why.c_str());
    return false;
  }
  return true;
}

bool Accepted(std::string_view text, size_t n) {
  const OwnerTable t = P(text);
  if (!t.ok || t.entries.size() != n || !t.why.empty()) {
    std::printf("  got ok=%d why=\"%s\" entries=%zu, want ok with %zu\n", int(t.ok), t.why.c_str(), t.entries.size(),
                n);
    return false;
  }
  return true;
}

std::string Line(uint32_t address, uint32_t length, const char* owner = "fence") {
  char buf[96];
  std::snprintf(buf, sizeof buf, "%08X %X %s | sub_8275D658 | census t19-6\n", unsigned(address), unsigned(length),
                owner);
  return buf;
}

// n entries of 4 bytes, 8 bytes apart, from kLo.
std::string Many(int n) {
  std::string s;
  for (int i = 0; i < n; ++i) s += Line(kLo + 8 * uint32_t(i), 4);
  return s;
}

void TestForms() {
  const OwnerTable t = P("# owner table\r\n\r\n   # an indented comment\r\n830C5A30 4 fence | sub_8275D658 | census\r\n"
                         "\t \r\n831A7AC4 4 present |  | \r\n");
  Check("comments, blank lines and CRLF: ok, two entries", t.ok && t.entries.size() == 2 && t.why.empty());
  Check("entry 1: 830C5A30 len 4 owner fence", t.entries.size() == 2 && t.entries[0].address == 0x830C5A30 &&
                                                   t.entries[0].length == 4 && t.entries[0].owner == "fence");
  Check("entry 2: 831A7AC4 len 4 owner present (empty writer and evidence)",
        t.entries.size() == 2 && t.entries[1].address == 0x831A7AC4 && t.entries[1].length == 4 &&
            t.entries[1].owner == "present");
  Check("hash pin 6193DD65D74EDD48 (CRLF file)", t.hash == kPinTwo);
  const OwnerTable lf = P("830c5a30 4 x | other writer | other evidence\n831a7ac4 4 y | w | e");
  Check("LF, lower-case hex, no final LF, other owners and texts: the same hash", lf.ok && lf.hash == kPinTwo);
  const OwnerTable l8 = P("830C5A30 8 fence | w | e\n831A7AC4 4 present | w | e\n");
  Check("hash pin B4C5D146B8B3EEAC (first length 8)", l8.ok && l8.hash == kPinTwoLen8);
  Check("TableHash agrees with the parse", TableHash(l8.entries) == kPinTwoLen8);
  const OwnerTable none = P("");
  Check("empty text: ok, zero entries, hash pin CBF29CE484222325",
        none.ok && none.entries.empty() && none.hash == kPinEmpty);
  const OwnerTable comments = P("# only a comment\n\n");
  Check("comments only: ok, zero entries, the empty hash", comments.ok && comments.entries.empty() &&
                                                              comments.hash == kPinEmpty);
  Check("a '|' in the evidence is allowed", Accepted("830C5A30 4 o | w | e|x | y\n", 1));
  Check("an upper and lower case hex length (1 digit .. 8 digits)", Accepted("830C5A30 0000004 o | w | e\n", 1));
}

void TestMalformed() {
  Check("malformed: line 3 after a comment and a blank line", Refused("# c\n\nzz\n", "line 3: malformed"));
  Check("malformed: a 7-digit address", Refused("830C5A3 4 o | w | e\n", "line 1: malformed"));
  Check("malformed: a 9-digit address", Refused("830C5A300 4 o | w | e\n", "line 1: malformed"));
  Check("malformed: a 9-digit length", Refused("830C5A30 000000004 o | w | e\n", "line 1: malformed"));
  Check("malformed: no owner", Refused("830C5A30 4  | w | e\n", "line 1: malformed"));
  Check("malformed: one ' | ' only", Refused("830C5A30 4 o | w\n", "line 1: malformed"));
  Check("malformed: a tab for the first space", Refused("830C5A30\t4 o | w | e\n", "line 1: malformed"));
  Check("malformed: a non-hex length", Refused("830C5A30 4g o | w | e\n", "line 1: malformed"));
  Check("malformed: a leading space", Refused(" 830C5A30 4 o | w | e\n", "line 1: malformed"));
}

void TestRefusals() {
  Check("address not 4-aligned, line 2",
        Refused(Line(0x830C5A30, 4) + "830C5A32 4 o | w | e\n", "line 2: address not 4-aligned"));
  Check("length not a multiple of 4", Refused("830C5A30 6 o | w | e\n", "line 1: length not a multiple of 4"));
  Check("length 4 accepted", Accepted(Line(0x830C5A30, 4), 1));
  Check("length 0 refused (out of range)", Refused(Line(0x830C5A30, 0), "line 1: length out of range"));
  Check("length 0x1000 accepted", Accepted(Line(0x830C5000, 0x1000), 1));
  Check("length 0x1004 refused", Refused(Line(0x830C5000, 0x1004), "line 1: length out of range"));
  Check("address = data_lo accepted", Accepted(Line(kLo, 4), 1));
  Check("address = data_lo - 4 refused", Refused(Line(kLo - 4, 4), "line 1: outside the swept range"));
  Check("end = data_hi accepted", Accepted(Line(kHi - 4, 4), 1));
  Check("end = data_hi + 4 refused", Refused(Line(kHi, 4), "line 1: outside the swept range"));
  Check("end = data_hi + 4 refused (a long entry)", Refused(Line(kHi - 0xFFC, 0x1000), "line 1: outside the swept range"));
  Check("an address near 0xFFFFF000 refused (the end in 64 bits)",
        Refused(Line(0xFFFFF000, 0x1000), "line 1: outside the swept range"));
  Check("two adjacent entries accepted", Accepted(Line(0x830C5A30, 8) + Line(0x830C5A38, 4), 2));
  Check("adjacent, the later one first in the file, accepted", Accepted(Line(0x830C5A38, 4) + Line(0x830C5A30, 8), 2));
  Check("a 4-byte overlap refused", Refused(Line(0x830C5A30, 8) + Line(0x830C5A34, 8), "line 2: overlaps line 1"));
  Check("a 4-byte overlap from below refused",
        Refused(Line(0x830C5A34, 8) + Line(0x830C5A30, 8), "line 2: overlaps line 1"));
  Check("the lowest earlier line it overlaps",
        Refused(Line(0x830C5A38, 8) + Line(0x830C5A30, 8) + "# c\n" + Line(0x830C5A34, 8), "line 4: overlaps line 1"));
  Check("64 entries accepted", Accepted(Many(64), 64));
  Check("65 entries refused", Refused(Many(65), "more than 64 entries"));
  Check("65 entries then a malformed line: the 65th entry first",
        Refused(Many(65) + "zz\n", "more than 64 entries"));
  Check("a malformed line before the 65th entry wins", Refused(Many(3) + "zz\n" + Many(70), "line 4: malformed"));
  Check("the first refusal in file order wins",
        Refused(Line(0x830C5A30, 4) + "830C5A32 4 o | w | e\nzz\n", "line 2: address not 4-aligned"));
  const OwnerTable r = P("zz\n");
  Check("a refusal: not ok, entries empty, the empty hash", !r.ok && r.entries.empty() && r.hash == kPinEmpty);
}

void TestHeader() {
  const OwnerTable t = P("830C5A30 4 fence | w | e\n831A7AC4 8 present | w | e\n");
  const std::string h = OwnerWordsHeader(t.entries);
  const std::string want(reinterpret_cast<const char*>(kTwoEntryHeader), sizeof kTwoEntryHeader);
  Check("the words header for two entries: D4RBOWN1, count, address and length little-endian", t.ok && h == want);
  Check("the words header for zero entries: magic and count 0",
        OwnerWordsHeader({}) == std::string("D4RBOWN1\0\0\0\0", 12));
}

void TestAuditedRollbackTable() {
  const auto& entries = doa4::rb::owner::AuditedRollbackEntries();
  Check("audited rollback table has 32 entries", entries.size() == 32);
  Check("audited rollback table hash is 0xF9D9F7E5D5AA61C8", TableHash(entries) == 0xF9D9F7E5D5AA61C8ull);
  const auto ranges = doa4::rb::owner::AuditedRollbackRanges();
  Check("audited rollback ranges count matches entries", ranges.size() == entries.size());

  std::filesystem::path table_path =
      std::filesystem::path(__FILE__).parent_path().parent_path().parent_path() / "tools" / "rb_rung2_owner_table.txt";
  if (!std::filesystem::exists(table_path)) {
    table_path = std::filesystem::path("..") / ".." / "tools" / "rb_rung2_owner_table.txt";
  }
  std::ifstream in(table_path, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  const OwnerTable parsed = P(ss.str());
  Check("tools/rb_rung2_owner_table.txt parses ok", in.good() && parsed.ok);
  bool eq = parsed.ok && parsed.entries.size() == entries.size();
  for (size_t i = 0; eq && i < entries.size(); ++i) {
    eq = entries[i].address == parsed.entries[i].address && entries[i].length == parsed.entries[i].length &&
         ranges[i].first == entries[i].address && ranges[i].second == entries[i].length;
  }
  Check("audited rollback entries match tools/rb_rung2_owner_table.txt entry-by-entry", eq);
}

void TestZeroStaticD3dResourceFences() {
  auto put_be32 = [](std::vector<uint8_t>& b, size_t off, uint32_t v) {
    b[off] = uint8_t(v >> 24);
    b[off + 1] = uint8_t(v >> 16);
    b[off + 2] = uint8_t(v >> 8);
    b[off + 3] = uint8_t(v);
  };
  auto get_be32 = [](const std::vector<uint8_t>& b, size_t off) -> uint32_t {
    return (uint32_t(b[off]) << 24) | (uint32_t(b[off + 1]) << 16) | (uint32_t(b[off + 2]) << 8) | uint32_t(b[off + 3]);
  };

  std::vector<uint8_t> scratch;
  std::vector<uint8_t> short_buf(12, 0xAA);
  Check("ZeroStaticD3dResourceFences: null/short leaves in_scratch false",
        !doa4::rb::owner::ZeroStaticD3dResourceFences(nullptr, 64, &scratch, false) &&
        !doa4::rb::owner::ZeroStaticD3dResourceFences(short_buf.data(), short_buf.size(), &scratch, false) &&
        scratch.empty());

  std::vector<uint8_t> raw(128, 0x11);
  Check("ZeroStaticD3dResourceFences: no headers does not copy into scratch",
        !doa4::rb::owner::ZeroStaticD3dResourceFences(raw.data(), raw.size(), &scratch, false) && scratch.empty());

  // Already-zero fence should not trigger a copy.
  put_be32(raw, 0, 0x00030001u);
  put_be32(raw, 4, 0x00000000u);
  put_be32(raw, 8, 0xFFFF0000u);
  put_be32(raw, 12, 0xFFFF0000u);
  Check("ZeroStaticD3dResourceFences: zero fence does not copy",
        !doa4::rb::owner::ZeroStaticD3dResourceFences(raw.data(), raw.size(), &scratch, false) && scratch.empty());

  // Four valid static D3DResource headers (VB=1, IB=2, Texture=3, Surface=4) + non-matching neighbors.
  put_be32(raw, 0, 0x00010001u);  put_be32(raw, 4, 0x00008489u);  put_be32(raw, 8, 0xFFFF0000u);  put_be32(raw, 12, 0xFFFF0000u);
  put_be32(raw, 16, 0x00020001u); put_be32(raw, 20, 0x00009DE5u); put_be32(raw, 24, 0xFFFF0000u); put_be32(raw, 28, 0xFFFF0000u);
  put_be32(raw, 32, 0x00030001u); put_be32(raw, 36, 0x00001234u); put_be32(raw, 40, 0xFFFF0000u); put_be32(raw, 44, 0xFFFF0000u);
  put_be32(raw, 48, 0x00040001u); put_be32(raw, 52, 0x00005678u); put_be32(raw, 56, 0xFFFF0000u); put_be32(raw, 60, 0xFFFF0000u);
  // Non-matching: type 5, type 0, low16 != 1, wrong sentinel.
  put_be32(raw, 64, 0x00050001u); put_be32(raw, 68, 0x0000AAAAu); put_be32(raw, 72, 0xFFFF0000u); put_be32(raw, 76, 0xFFFF0000u);
  put_be32(raw, 80, 0x00000001u); put_be32(raw, 84, 0x0000BBBBu); put_be32(raw, 88, 0xFFFF0000u); put_be32(raw, 92, 0xFFFF0000u);
  put_be32(raw, 96, 0x00030002u); put_be32(raw, 100, 0x0000CCCCu); put_be32(raw, 104, 0xFFFF0000u); put_be32(raw, 108, 0xFFFF0000u);
  put_be32(raw, 112, 0x00030001u); put_be32(raw, 116, 0x0000DDDDu); put_be32(raw, 120, 0xFFFF0001u); put_be32(raw, 124, 0xFFFF0000u);

  const bool copied = doa4::rb::owner::ZeroStaticD3dResourceFences(raw.data(), raw.size(), &scratch, false);
  Check("ZeroStaticD3dResourceFences: copies and zeroes all 4 valid resource fences",
        copied && scratch.size() == raw.size() &&
        get_be32(scratch, 4) == 0u && get_be32(scratch, 20) == 0u &&
        get_be32(scratch, 36) == 0u && get_be32(scratch, 52) == 0u);
  Check("ZeroStaticD3dResourceFences: preserves Common/sentinels and non-matching headers",
        get_be32(scratch, 0) == 0x00010001u && get_be32(scratch, 8) == 0xFFFF0000u &&
        get_be32(scratch, 68) == 0x0000AAAAu && get_be32(scratch, 84) == 0x0000BBBBu &&
        get_be32(scratch, 100) == 0x0000CCCCu && get_be32(scratch, 116) == 0x0000DDDDu);

  // in_scratch = true edits scratch in-place without clobbering prior scratch edits.
  scratch = raw;
  put_be32(scratch, 68, 0x12345678u);  // prior edit in scratch
  const bool in_place = doa4::rb::owner::ZeroStaticD3dResourceFences(raw.data(), raw.size(), &scratch, true);
  Check("ZeroStaticD3dResourceFences: in_scratch=true preserves prior scratch edits and zeroes fences",
        in_place && get_be32(scratch, 36) == 0u && get_be32(scratch, 68) == 0x12345678u);

  // Xbox 360 static D3DVertexBuffer (type 1, 20 bytes) stores GPUVERTEX_FETCH_CONSTANT dword[0] at +0x0C
  // (e.g. 0x83457870: 00010001 000108DD FFFF0000 F7341003 00004B02). Must zero +0x04 while rejecting non-VB
  // headers (type 3 with non-FFFF0000 +0x0C, or VB with invalid fetch constant type/address).
  std::vector<uint8_t> vb_buf(96, 0x00);
  put_be32(vb_buf, 0, 0x00010001u);  put_be32(vb_buf, 4, 0x000108DDu);  put_be32(vb_buf, 8, 0xFFFF0000u);  put_be32(vb_buf, 12, 0xF7341003u); put_be32(vb_buf, 16, 0x00004B02u);
  put_be32(vb_buf, 20, 0x00010001u); put_be32(vb_buf, 24, 0x000108E3u); put_be32(vb_buf, 28, 0xFFFF0000u); put_be32(vb_buf, 32, 0xF7346003u); put_be32(vb_buf, 36, 0x00004B02u);
  // Non-matching: type 3 with +0x0C != FFFF0000 (like 0x82C5945C), type 1 with (word_c & 3) != 3, type 1 with upper16 == 0.
  put_be32(vb_buf, 40, 0x00030001u); put_be32(vb_buf, 44, 0x01AB0003u); put_be32(vb_buf, 48, 0xFFFF0000u); put_be32(vb_buf, 52, 0x0000000Cu);
  put_be32(vb_buf, 56, 0x00010001u); put_be32(vb_buf, 60, 0x00001111u); put_be32(vb_buf, 64, 0xFFFF0000u); put_be32(vb_buf, 68, 0xF7341002u);
  put_be32(vb_buf, 72, 0x00010001u); put_be32(vb_buf, 76, 0x00002222u); put_be32(vb_buf, 80, 0xFFFF0000u); put_be32(vb_buf, 84, 0x00000003u);
  scratch.clear();
  const bool vb_ok = doa4::rb::owner::ZeroStaticD3dResourceFences(vb_buf.data(), vb_buf.size(), &scratch, false);
  Check("ZeroStaticD3dResourceFences: zeroes Xbox 360 D3DVertexBuffer fences (0x83457870 layout) without false positives",
        vb_ok && get_be32(scratch, 4) == 0u && get_be32(scratch, 24) == 0u &&
        get_be32(scratch, 12) == 0xF7341003u && get_be32(scratch, 32) == 0xF7346003u &&
        get_be32(scratch, 44) == 0x01AB0003u && get_be32(scratch, 60) == 0x00001111u && get_be32(scratch, 76) == 0x00002222u);
}

void TestCanonicalizeTrackedD3dSlots() {
  auto put_be32 = [](std::vector<uint8_t>& b, size_t off, uint32_t v) {
    b[off] = uint8_t(v >> 24);
    b[off + 1] = uint8_t(v >> 16);
    b[off + 2] = uint8_t(v >> 8);
    b[off + 3] = uint8_t(v);
  };
  auto get_be32 = [](const std::vector<uint8_t>& b, size_t off) -> uint32_t {
    return (uint32_t(b[off]) << 24) | (uint32_t(b[off + 1]) << 16) | (uint32_t(b[off + 2]) << 8) | uint32_t(b[off + 3]);
  };

  // Static list must be strictly ascending, 4-byte aligned, and cover Stage 0x0C slots 0x8342DA48/C and 0x83439878/C.
  const auto& statics = doa4::rb::owner::StaticRbD3dSurfaceSlots();
  bool sorted_aligned = !statics.empty();
  for (size_t i = 0; i < statics.size(); ++i) {
    if ((statics[i] & 3u) != 0) sorted_aligned = false;
    if (i > 0 && statics[i] <= statics[i - 1]) sorted_aligned = false;
  }
  Check("StaticRbD3dSurfaceSlots: strictly sorted and 4-byte aligned", sorted_aligned);

  // Stage 0x0C block 0x83430000: Host has 0x4075BA00/0x4075B9B0, Joiner has 0x4074C610/0x40740BE0 at 0x83439878/7C,
  // plus a nearby simulation float with identical bit pattern 0x4075BA00 at 0x83439874 that MUST NOT be rewritten.
  std::vector<uint8_t> host_blk(0x10000, 0x00);
  std::vector<uint8_t> join_blk(0x10000, 0x00);
  put_be32(host_blk, 0x9874, 0x4075BA00u);  // float outside the audited slot
  put_be32(join_blk, 0x9874, 0x4075BA00u);
  put_be32(host_blk, 0x9878, 0x4075BA00u);
  put_be32(host_blk, 0x987C, 0x4075B9B0u);
  put_be32(join_blk, 0x9878, 0x4074C610u);
  put_be32(join_blk, 0x987C, 0x40740BE0u);

  const std::vector<std::pair<uint32_t, uint32_t>> host_map = {
      {0x4075B9B0u, 0xC1000004u}, {0x4075BA00u, 0xC2000008u}};
  const std::vector<std::pair<uint32_t, uint32_t>> join_map = {
      {0x40740BE0u, 0xC1000004u}, {0x4074C610u, 0xC2000008u}};
  std::vector<uint8_t> h_scratch, j_scratch;
  const bool h_mod = doa4::rb::owner::CanonicalizeTrackedD3dSlots(0x83430000u, host_blk.data(), host_blk.size(),
                                                                  host_map, {}, &h_scratch, false);
  const bool j_mod = doa4::rb::owner::CanonicalizeTrackedD3dSlots(0x83430000u, join_blk.data(), join_blk.size(),
                                                                  join_map, {}, &j_scratch, false);
  Check("CanonicalizeTrackedD3dSlots: Stage 0x0C 0x83439878/7C canonicalize identically while leaving nearby float intact",
        h_mod && j_mod && h_scratch == j_scratch &&
        get_be32(h_scratch, 0x9878) == 0xC2000008u && get_be32(h_scratch, 0x987C) == 0xC1000004u &&
        get_be32(h_scratch, 0x9874) == 0x4075BA00u);

  // Dynamic extra slot (e.g. from sub_823B8A70 in Stage 0x18 0x83516460): rewritten when tracked, untouched when zero/untracked.
  std::vector<uint8_t> dyn_blk(0x10000, 0x00);
  put_be32(dyn_blk, 0x6460, 0x4075BA00u);
  put_be32(dyn_blk, 0x6464, 0x12345678u);  // untracked value in second dynamic slot
  std::vector<uint8_t> dyn_scratch;
  const std::vector<uint32_t> extra = {0x83516460u, 0x83516464u, 0x83516468u};
  const bool d_mod = doa4::rb::owner::CanonicalizeTrackedD3dSlots(0x83510000u, dyn_blk.data(), dyn_blk.size(),
                                                                  host_map, extra, &dyn_scratch, false);
  Check("CanonicalizeTrackedD3dSlots: dynamic slot rewritten only when matching tracked ptr",
        d_mod && get_be32(dyn_scratch, 0x6460) == 0xC2000008u &&
        get_be32(dyn_scratch, 0x6464) == 0x12345678u && get_be32(dyn_scratch, 0x6468) == 0u);

  // No matching pointers -> lazy copy skipped (scratch stays empty).
  std::vector<uint8_t> zero_blk(0x10000, 0x00);
  std::vector<uint8_t> empty_scratch;
  const bool z_mod = doa4::rb::owner::CanonicalizeTrackedD3dSlots(0x83430000u, zero_blk.data(), zero_blk.size(),
                                                                  host_map, {}, &empty_scratch, false);
  Check("CanonicalizeTrackedD3dSlots: zero slots do not copy into scratch", !z_mod && empty_scratch.empty());
}

}  // namespace

int main() {
  TestForms();
  TestMalformed();
  TestRefusals();
  TestHeader();
  TestAuditedRollbackTable();
  TestZeroStaticD3dResourceFences();
  TestCanonicalizeTrackedD3dSlots();
  if (g_failures != 0) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  return 0;
}

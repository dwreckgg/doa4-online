// Host test for the retail proof's fight hash (src/retail/rp_hash.h, rp_hash.cpp). Built and run by run_rp_hash_test.bat,
// which passes the path of tools/rp_compare.py as the first argument (the round trip through the real reader).
//
// The rules (task-8-build-brief.md part A, rules 1 to 10; the file's shape: rp-fight-hash-format.md section 1):
//  1 the file is created at its first line, `regions side0 side1 gen` first, LF only, each line whole in one write;
//  2 three regions hashed on their own (XXH3_64bits of the plain bytes, a side record's wall contact word as 0 or 1;
//    16 lowercase hex), <total> over the three hashes as 8 big-endian bytes each;
//  3 an h line from OnReseed only for generator 0x833F7600 and return address 0x82403F4C with the retail switch on and
//    the equality control off, hashed before the original function; keys nm0, g1, g2, and on a match's first h line
//    mode and seed;
//  4 the match number goes up when a match-end line is written; 5 end lines (fight state 3 after 2, only if an h line
//    since the last end or match-end); 6 match-end lines (netmatch +0 at 0 after non-zero, only if an h line since the
//    last match-end); 7 raw lines under diag only; 8 the equality control; 9 the poke; 10 the delay line.
// Each check's comment names the likeliest wrong implementation it excludes.

#include "../../src/retail/rp_hash.h"

#define XXH_INLINE_ALL
#include <xxhash.h>

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <process.h>

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      std::fflush(stdout);                                        \
      ++g_failures;                                               \
    }                                                             \
  } while (0)
#define CHECK_EQ_STR(a, b)                                                                                     \
  do {                                                                                                         \
    ++g_checks;                                                                                                \
    const std::string a_ = (a), b_ = (b);                                                                      \
    if (a_ != b_) {                                                                                            \
      std::printf("FAIL %s:%d: %s == %s\n  got  [%s]\n  want [%s]\n", __FILE__, __LINE__, #a, #b, a_.c_str(), \
                  b_.c_str());                                                                                 \
      std::fflush(stdout);                                                                                     \
      ++g_failures;                                                                                            \
    }                                                                                                          \
  } while (0)

namespace h = doa4::rp::hash;
using doa4::rp::Switch;
using Lines = std::vector<std::string>;

// Literals from the generated code, never from the constants under test (recomp lines in the report).
constexpr uint32_t kGen = 0x833F7600;        // recomp.9.cpp:66436 (lis r10,-31937; addi r3,r10,30208)
constexpr uint32_t kFight = 0x82403F4C;      // recomp.9.cpp:66444 (ctx.lr = 0x82403F4C)
constexpr uint32_t kSetup = 0x82521608;      // task-8-read-a.md table: match setup
constexpr uint32_t kStartup = 0x82A38764;    // task-8-read-a.md table: start-up
constexpr uint32_t kOtherLr = 0x82A18350;    // a seeding of another generator (0x8321B198)
constexpr uint32_t kS0 = 0x83033B40, kS1 = 0x83033BDC, kNm = 0x830C1CB0;

struct FakeMemory final : h::Memory {
  std::unordered_map<uint32_t, uint8_t> bytes;
  int reads = 0;
  int writes = 0;
  std::vector<std::pair<uint32_t, std::vector<uint8_t>>> written;
  uint8_t Get(uint32_t a) const {
    auto it = bytes.find(a);
    return it == bytes.end() ? 0 : it->second;
  }
  // Task 11 fix round, A2: the netmatch word (u32 at kNm) as successive reads of it see it; while the script is not
  // empty each read of that word takes the next value (stored, so later reads keep it). nm_reads counts those reads.
  std::vector<uint32_t> nm_script;
  int nm_reads = 0;
  void Read(uint32_t address, uint8_t* out, uint32_t length) override {
    ++reads;
    if (address == kNm && length == 4) {
      ++nm_reads;
      if (!nm_script.empty()) {
        U32(kNm, nm_script.front());
        nm_script.erase(nm_script.begin());
      }
    }
    for (uint32_t i = 0; i < length; ++i) out[i] = Get(address + i);
  }
  void Write(uint32_t address, const uint8_t* in, uint32_t length) override {
    ++writes;
    written.push_back({address, std::vector<uint8_t>(in, in + length)});
    for (uint32_t i = 0; i < length; ++i) bytes[address + i] = in[i];
  }
  void U8(uint32_t a, uint8_t v) { bytes[a] = v; }
  void U16(uint32_t a, uint16_t v) { bytes[a] = uint8_t(v >> 8), bytes[a + 1] = uint8_t(v); }
  void U32(uint32_t a, uint32_t v) {
    for (int i = 0; i < 4; ++i) bytes[a + i] = uint8_t(v >> (24 - 8 * i));
  }
  void Fill(uint32_t a, uint32_t n, uint32_t salt) {
    for (uint32_t i = 0; i < n; ++i) bytes[a + i] = uint8_t((i * 131u + salt * 29u + (i >> 3) + salt * i) & 0xFF);
  }
  std::vector<uint8_t> Range(uint32_t a, uint32_t n) const {
    std::vector<uint8_t> v(n);
    for (uint32_t i = 0; i < n; ++i) v[i] = Get(a + i);
    return v;
  }
};

struct FakeSink final : h::Sink {
  Lines file;  // each FileLine call as given (with its LF)
  Lines logs;
  Lines between;               // each BetweenLine call as given (with its LF)
  std::vector<size_t> flushes;  // between.size() at each BetweenFlush call
  void FileLine(std::string_view line) override { file.emplace_back(line); }
  void GameLog(std::string_view text) override { logs.emplace_back(text); }
  void BetweenLine(std::string_view line) override { between.emplace_back(line); }
  void BetweenFlush() override { flushes.push_back(between.size()); }
};

std::string Hex16(uint64_t v) {
  char b[17];
  std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(v));
  return b;
}
std::string HashOf(const std::vector<uint8_t>& v) { return Hex16(XXH3_64bits(v.data(), v.size())); }
std::string HexOf(const std::vector<uint8_t>& v) {
  std::string s;
  char b[3];
  for (uint8_t x : v) std::snprintf(b, sizeof b, "%02x", x), s += b;
  return s;
}
// The test's own <total>: XXH3 over the three hashes as 8 big-endian bytes each.
std::string TotalOf(const std::vector<uint8_t>& s0, const std::vector<uint8_t>& s1, const std::vector<uint8_t>& g) {
  uint8_t buf[24];
  const uint64_t hs[3] = {XXH3_64bits(s0.data(), s0.size()), XXH3_64bits(s1.data(), s1.size()),
                          XXH3_64bits(g.data(), g.size())};
  for (int k = 0; k < 3; ++k)
    for (int i = 0; i < 8; ++i) buf[k * 8 + i] = uint8_t(hs[k] >> (56 - 8 * i));
  return Hex16(XXH3_64bits(buf, 24));
}
// The h line the test expects for the memory as it is now (no keys).
// A side record's bytes as they are hashed: the word at +0x74 is 1 for any address, 0 for none.
std::vector<uint8_t> SideBytes(const FakeMemory& m, uint32_t side) {
  std::vector<uint8_t> v = m.Range(side, 0x78);
  const bool wall = v[0x74] != 0 || v[0x75] != 0 || v[0x76] != 0 || v[0x77] != 0;
  v[0x74] = v[0x75] = v[0x76] = 0, v[0x77] = wall;
  return v;
}
std::string HHead(const FakeMemory& m, uint32_t match, uint32_t frame) {
  const auto s0 = SideBytes(m, kS0), s1 = SideBytes(m, kS1), g = m.Range(kGen, 2504);
  return "h " + std::to_string(match) + " " + std::to_string(frame) + " " + TotalOf(s0, s1, g) + " " + HashOf(s0) + " " +
         HashOf(s1) + " " + HashOf(g);
}
Lines Tokens(std::string line) {
  if (!line.empty() && line.back() == '\n') line.pop_back();
  Lines t;
  size_t p = 0;
  while (true) {
    size_t q = line.find(' ', p);
    t.push_back(line.substr(p, q - p));
    if (q == std::string::npos) break;
    p = q + 1;
  }
  return t;
}
// Token i of a line, or "" when it has fewer (no check may raise: T1.7).
std::string Tok(const std::string& line, size_t i) {
  const Lines t = Tokens(line);
  return i < t.size() ? t[i] : std::string();
}
extern std::filesystem::path g_tmp;  // the run's own folder (main)
std::string ReadAll(const std::filesystem::path& p);
// The lines of `kind` ("h", "end", ...) in order.
Lines Kind(const FakeSink& s, const std::string& kind) {
  Lines out;
  for (const std::string& l : s.file)
    if (l.rfind(kind + " ", 0) == 0) out.push_back(l);
  return out;
}

// A fight in progress: three regions with distinct bytes, netmatch running at `frame`, state 2.
void SetFight(FakeMemory& m, uint32_t frame) {
  m.Fill(kS0, 0x78, 1);
  m.Fill(kS1, 0x78, 2);
  m.Fill(kGen, 2504, 3);
  m.U16(kS0 + 0x24, 501);
  m.U16(kS1 + 0x24, 291);
  m.U32(kNm, 1);
  m.U32(kNm + 64, frame);
  m.U32(kNm + 14612, 6);
  m.U32(0x830C1B70, 0);
  m.U32(0x831A5F9C, 0);
  m.U8(0x83035CC0, 7);
  m.U8(0x830ACF85, 2);
}
// One frame of a retail match: the frame hook's step, then the fight scene's re-seed at `frame`.
void Frame(h::Writer& w, FakeMemory& m, uint32_t frame, uint32_t seed = 0x0BADF00D) {
  w.OnFrame(m);
  m.U32(kNm + 64, frame);
  w.OnReseed(kGen, seed, kFight, m);
}
void EndRound(h::Writer& w, FakeMemory& m) {
  m.U8(0x830ACF85, 3);
  w.OnFrame(m);
  m.U8(0x830ACF85, 1);
  w.OnFrame(m);
  m.U8(0x830ACF85, 2);
}
void EndMatch(h::Writer& w, FakeMemory& m) {
  m.U32(kNm, 0);
  w.OnFrame(m);
}
h::Config Retail() {
  h::Config c;
  c.retail = true;
  return c;
}

// ---- rule 3: the three keys of OnReseed ----
void TestSites() {
  struct Call {
    uint32_t state, lr;
  };
  // Each of these must write nothing and read nothing: a check of the generator alone (the setup and start-up sites seed
  // it too), of the return address alone (other generators from that site cannot occur, but a wrong generator must
  // still be refused), or a neighbouring return address (the bl itself, 0x82403F48).
  const Call none[] = {{kGen, kSetup}, {kGen, kStartup}, {0x8321B198, kFight}, {0x83420020, kFight},
                       {kGen, kOtherLr}, {kGen, 0x82403F48}, {kGen, 0x82403F50}};
  for (const Call& c : none) {
    FakeMemory m;
    SetFight(m, 20);
    FakeSink s;
    h::Writer w(Retail(), &s);
    w.OnReseed(c.state, 1, c.lr, m);
    CHECK(s.file.empty() && s.logs.empty() && m.reads == 0);
  }
  FakeMemory m;
  SetFight(m, 20);
  FakeSink s;
  h::Writer w(Retail(), &s);
  w.OnReseed(kGen, 1, kFight, m);
  CHECK(s.file.size() == 2 && s.file[0] == "regions side0 side1 gen\n" && s.file[1].rfind("h 1 20 ", 0) == 0);
  // the retail switch off: nothing (a writer that ignored config.retail would write)
  FakeSink s2;
  h::Writer off(h::Config{}, &s2);
  off.OnReseed(kGen, 1, kFight, m);
  CHECK(s2.file.empty() && !off.Enabled());
}

// ---- rule 3: hashed before the original function ----
void TestHashBefore() {
  FakeMemory m;
  SetFight(m, 10);
  FakeSink s;
  h::Writer w(Retail(), &s);
  const auto before = m.Range(kGen, 2504);
  w.OnReseed(kGen, 5, kFight, m);
  m.Fill(kGen, 2504, 4);  // what the original function does to the generator after the hook
  const auto after = m.Range(kGen, 2504);
  CHECK(HashOf(before) != HashOf(after));  // fixture precondition
  w.OnFrame(m);           // the next frame hook: a writer that hashes late would see `after`
  const Lines hl = Kind(s, "h");
  CHECK(hl.size() == 1 && Tokens(hl[0]).size() >= 7 && Tok(hl[0], 6) == HashOf(before));
}

// ---- rules 2, 3, 5, 6, 10: every key against bytes the test sets ----
void TestKeys() {
  FakeMemory m;
  SetFight(m, 333);
  m.U32(kNm, 3);
  m.U32(kNm + 4, 8);           // a neighbour of nm0
  m.U32(kNm + 60, 999);        // neighbours of the frame
  m.U32(kNm + 68, 777);
  m.U32(0x830C1B70, 0x01000000);  // bit 0 of the BYTE at 0x830C1B70 set, bit 0 of the WORD clear: g1=0
  m.U32(0x831A5F98, 0x11111111);
  m.U32(0x831A5F9C, 0x1234ABCD);
  m.U32(0x831A5FA0, 0x22222222);
  m.U8(0x83035CBF, 5);
  m.U8(0x83035CC1, 9);
  m.U32(kNm + 14608, 4);
  m.U32(kNm + 14616, 8);
  FakeSink s;
  h::Writer w(Retail(), &s);
  // fixture: the two sides hash differently (a swapped side turns the line checks below red)
  CHECK(HashOf(m.Range(kS0, 0x78)) != HashOf(m.Range(kS1, 0x78)));
  w.OnFrame(m);
  w.OnReseed(kGen, 0x0BADF00D, kFight, m);
  const std::string first = HHead(m, 1, 333) + " nm0=3 g1=0 g2=1234abcd mode=7 seed=0badf00d\n";
  m.U32(kNm + 64, 334);
  m.U32(0x830C1B70, 0x00000001);  // the word's bit 0: g1=1
  w.OnFrame(m);
  w.OnReseed(kGen, 0x0BADF00D, kFight, m);
  const std::string second = HHead(m, 1, 334) + " nm0=3 g1=1 g2=1234abcd\n";
  // the round end: winner 1 between the candidate (+52 = 4) and the round count (+54 = 3); lives as big-endian u16
  m.U8(0x830ACFB8, 4);
  m.U8(0x830ACFB9, 1);
  m.U8(0x830ACFBA, 3);
  m.U16(kS0 + 0x22, 0x7777);
  m.U16(kS0 + 0x24, 500);
  m.U16(kS0 + 0x26, 0x6666);
  m.U16(kS1 + 0x22, 0x5555);
  m.U16(kS1 + 0x24, 291);
  m.U16(kS1 + 0x26, 0x4444);
  // the round timer: lis r10,-31989 (0x830B0000) and lhz r11,-12252(r10) at recomp.8.cpp:56824-56826, so 0x830AD024
  // (np_runs/rp/t8/build/addr_sum.py); its neighbours hold other values
  m.U16(0x830AD022, 0x1111);
  m.U16(0x830AD024, 2700);
  m.U16(0x830AD026, 0x2222);
  m.U16(0x830ACE24, 0x3333);  // the address the first build brief gave: a writer reading it says 13107
  m.U8(0x830ACF85, 3);
  w.OnFrame(m);
  // the match end: won bytes at +3 with distinct neighbours, rounds to win 2 between 7 and 9, frames = netmatch +64
  m.U8(kS0 + 2, 0x55), m.U8(kS0 + 3, 2), m.U8(kS0 + 4, 0x66);
  m.U8(kS1 + 2, 0x44), m.U8(kS1 + 3, 1), m.U8(kS1 + 4, 0x33);
  m.U8(0x82FCC8E2, 7), m.U8(0x82FCC8E3, 2), m.U8(0x82FCC8E4, 9);
  m.U32(kNm + 64, 340);
  m.U32(kNm, 0);
  w.OnFrame(m);
  CHECK(s.file.size() == 5);
  if (s.file.size() == 5) {
    CHECK_EQ_STR(s.file[0], "regions side0 side1 gen\n");
    CHECK_EQ_STR(s.file[1], first);
    CHECK_EQ_STR(s.file[2], second);
    CHECK_EQ_STR(s.file[3], "end 1 1 winner=1 life=500,291 timer=2700 rounds=3\n");
    CHECK_EQ_STR(s.file[4], "match-end 1 winner=0 frames=340 won=2,1 towin=2 cand=4 dropped=0\n");
  }
  // rule 10: the delay, once, on the match's first h line (the word at netmatch +14612, between 4 and 8)
  CHECK(s.logs.size() == 1 && s.logs[0] == "[doa4][RP] delay 6");
}

// ---- rule 2: <total>, and the hash function pinned ----
void TestTotal() {
  // XXH3_64bits of no bytes, seed 0 (xxHash's own sanity value): the function is XXH3, not XXH64 or a seeded XXH3
  CHECK(h::RegionHash(nullptr, 0) == 0x2D06800538D394C2ull);
  const uint8_t abc[3] = {'a', 'b', 'c'};
  CHECK(h::RegionHash(abc, 3) == XXH3_64bits(abc, 3));
  const uint64_t hs[3] = {0x0102030405060708ull, 0x1112131415161718ull, 0x2122232425262728ull};
  uint8_t be[24];
  for (int k = 0; k < 3; ++k)
    for (int i = 0; i < 8; ++i) be[k * 8 + i] = uint8_t(hs[k] >> (56 - 8 * i));
  uint8_t le[24];
  std::memcpy(le, hs, 24);
  CHECK(XXH3_64bits(be, 24) != XXH3_64bits(le, 24));  // fixture: the byte order matters
  CHECK(h::TotalHash(hs) == XXH3_64bits(be, 24));      // NOT the little-endian bytes, NOT another order
  const uint64_t swapped[3] = {hs[1], hs[0], hs[2]};
  CHECK(h::TotalHash(swapped) != h::TotalHash(hs));
  // and on a written line (HHead computes it the test's own way)
  FakeMemory m;
  SetFight(m, 12);
  FakeSink s;
  h::Writer w(Retail(), &s);
  w.OnReseed(kGen, 1, kFight, m);
  CHECK(s.file.size() == 2 && s.file[1].rfind(HHead(m, 1, 12) + " ", 0) == 0);
}

// ---- rules 1, 5, 6: no file from end or match-end conditions alone ----
void TestNoFileWithoutH() {
  for (int mode = 0; mode < 2; ++mode) {
    FakeMemory m;
    SetFight(m, 50);
    FakeSink s;
    h::Config c;
    (mode ? c.session : c.retail) = true;
    h::Writer w(c, &s);
    w.OnFrame(m);  // sees state 2, netmatch +0 at 1
    m.U8(0x830ACF85, 3);
    w.OnFrame(m);  // 3 after 2: no h line, no end line
    m.U32(kNm, 0);
    w.OnFrame(m);  // 0 after non-zero: no h line, no match-end line
    CHECK(s.file.empty() && s.logs.empty());
  }
}

// ---- rules 4, 6: the select screens' 0-after-non-zero with no h line ----
void TestSelectCycle() {
  FakeMemory m;
  SetFight(m, 10);
  FakeSink s;
  h::Writer w(Retail(), &s);
  Frame(w, m, 10);
  Frame(w, m, 11);
  EndRound(w, m);
  EndMatch(w, m);
  // the select screens: the netmatch runs (+0 non-zero) and stops again; a round state may pass 2 -> 3 too
  m.U32(kNm, 3);
  w.OnFrame(m);
  m.U8(0x830ACF85, 2);
  w.OnFrame(m);
  m.U8(0x830ACF85, 3);
  w.OnFrame(m);
  m.U32(kNm, 0);
  w.OnFrame(m);
  CHECK(Kind(s, "match-end").size() == 1 && Kind(s, "end").size() == 1);
  // the next match: number 2, not 3 (a writer counting every 0-after-non-zero says 3)
  m.U32(kNm, 1);
  m.U8(0x830ACF85, 2);
  Frame(w, m, 10);
  const Lines hl = Kind(s, "h");
  CHECK(hl.size() == 3 && hl[2].rfind("h 2 10 ", 0) == 0);
}

// ---- rules 4, 5, 6: two matches in one file ----
void TestTwoMatches() {
  FakeMemory m;
  SetFight(m, 10);
  FakeSink s;
  h::Writer w(Retail(), &s);
  for (uint32_t f = 10; f <= 14; ++f) Frame(w, m, f, 0x100 + f);
  EndRound(w, m);
  for (uint32_t f = 15; f <= 17; ++f) Frame(w, m, f);
  EndRound(w, m);
  EndMatch(w, m);
  m.U32(kNm, 3);
  for (uint32_t f = 10; f <= 12; ++f) Frame(w, m, f, 0x200 + f);
  EndRound(w, m);
  EndMatch(w, m);
  Lines heads;
  for (const std::string& l : s.file) {
    const Lines t = Tokens(l);
    heads.push_back(t[0] + (t.size() > 1 ? " " + t[1] : "") + (t[0] == "end" && t.size() > 2 ? " " + t[2] : "") +
                    (t[0] == "h" && t.size() > 2 ? " " + t[2] : ""));
  }
  const Lines want = {"regions side0", "h 1 10", "h 1 11", "h 1 12", "h 1 13", "h 1 14", "end 1 1", "h 1 15", "h 1 16",
                      "h 1 17",        "end 1 2", "match-end 1", "h 2 10", "h 2 11", "h 2 12", "end 2 1", "match-end 2"};
  CHECK(heads == want);  // NOT "end 2 3" (rounds not restarted), NOT "h 1 10" twice (match not counted)
  // each match's first h line carries mode and seed, the others do not; the delay is logged once per match
  const Lines hl = Kind(s, "h");
  CHECK(hl.size() == 11);
  if (hl.size() == 11) {
    CHECK(Tokens(hl[0]).size() == 12 && Tok(hl[0], 11) == "seed=0000010a");
    CHECK(Tokens(hl[1]).size() == 10 && Tokens(hl[7]).size() == 10 && Tokens(hl[9]).size() == 10);
    CHECK(Tokens(hl[8]).size() == 12 && Tok(hl[8], 11) == "seed=0000020a");
  }
  CHECK(s.logs == Lines({"[doa4][RP] delay 6", "[doa4][RP] delay 6"}));
}

// ---- rule 6: the winner of a match ----
void TestWinner() {
  struct Row {
    uint8_t a, b, towin;
    int want;
  };
  // >= the rounds to win, alone; NOT a comparison of the two counts (2:2 and 1:1), NOT '>' (2:1 with two to win)
  const Row rows[] = {{2, 1, 2, 0}, {1, 2, 2, 1}, {2, 2, 2, 2}, {1, 1, 2, 2}, {3, 2, 3, 0}, {2, 3, 3, 1}, {2, 1, 3, 2},
                      {0, 0, 2, 2}};
  for (const Row& r : rows) {
    FakeMemory m;
    SetFight(m, 10);
    FakeSink s;
    h::Writer w(Retail(), &s);
    Frame(w, m, 10);
    m.U8(kS0 + 3, r.a);
    m.U8(kS1 + 3, r.b);
    m.U8(0x82FCC8E3, r.towin);
    EndMatch(w, m);
    const Lines me = Kind(s, "match-end");
    CHECK(me.size() == 1 && Tokens(me[0]).size() > 2 && Tok(me[0], 2) == "winner=" + std::to_string(r.want));
  }
}

// ---- rule 7: raw lines under diag only ----
void TestRaw() {
  for (int diag = 0; diag < 2; ++diag) {
    FakeMemory m;
    SetFight(m, 10);
    FakeSink s;
    h::Config c = Retail();
    c.diag = diag != 0;
    h::Writer w(c, &s);
    Frame(w, m, 10);
    Frame(w, m, 11);
    const Lines raw = Kind(s, "raw");
    if (!diag) {
      CHECK(raw.empty() && s.file.size() == 3);
    } else {
      const std::string want = "raw 1 11 " + HexOf(m.Range(kS0, 0x78)) + " " + HexOf(m.Range(kS1, 0x78)) + "\n";
      CHECK(s.file.size() == 5 && s.file[3].rfind("h 1 11 ", 0) == 0 && s.file[4] == want);
      CHECK(raw.size() == 2 && Tokens(raw[0]).size() == 5 && Tok(raw[0], 3).size() == 240);
    }
  }
}

// ---- rule 9: the poke ----
void TestPoke() {
  FakeMemory m;
  SetFight(m, 10);  // side0 life 501 (odd: XOR gives 500, an add gives 502)
  FakeSink s;
  h::Config c = Retail();
  c.poke_frame = 12;
  h::Writer w(c, &s);
  const auto unpoked = SideBytes(m, kS0);
  for (uint32_t f = 10; f <= 14; ++f) Frame(w, m, f);
  const Lines hl = Kind(s, "h");
  CHECK(hl.size() == 5);
  if (hl.size() == 5) {
    CHECK(Tok(hl[1], 4) == HashOf(unpoked) && Tok(hl[2], 4) == HashOf(unpoked));  // frame 12: the unpoked bytes
    CHECK(Tok(hl[3], 4) != HashOf(unpoked));                                         // frame 13 differs
    CHECK(Tok(hl[3], 4) == HashOf(SideBytes(m, kS0)));
    CHECK(Tok(hl[3], 5) == Tok(hl[2], 5));  // side1 untouched
  }
  CHECK(m.writes == 1 && m.written.size() == 1 && m.written[0].first == kS0 + 0x24 &&
        m.written[0].second == std::vector<uint8_t>({0x01, 0xF4}));
  CHECK(s.logs == Lines({"[doa4][RP] delay 6", "[doa4][RP] poke: match 1 frame 12 side0 life 501 -> 500",
                         "[doa4][RP] poke: next hashed frame 13 reads 500"}));
  // once: frame 12 of match 2 is not poked, and a hashed poke frame logs no "was not hashed"
  EndMatch(w, m);
  m.U32(kNm, 1);
  for (uint32_t f = 10; f <= 13; ++f) Frame(w, m, f);
  EndMatch(w, m);
  CHECK(m.writes == 1 && s.logs.size() == 4 && s.logs[3] == "[doa4][RP] delay 6");
}

void TestPokeNotHashed() {
  FakeMemory m;
  SetFight(m, 10);
  FakeSink s;
  h::Config c = Retail();
  c.poke_frame = 7;  // frames 0 to 9 are never hashed
  h::Writer w(c, &s);
  Frame(w, m, 10);
  Frame(w, m, 11);
  EndMatch(w, m);
  m.U32(kNm, 1);
  Frame(w, m, 10);
  EndMatch(w, m);  // match 2's end: no second line
  CHECK(m.writes == 0);
  CHECK(s.logs == Lines({"[doa4][RP] delay 6", "[doa4][RP] poke: frame 7 was not hashed", "[doa4][RP] delay 6"}));
  // match 1 ends before the poke frame and match 2 reaches it: still nothing poked (match 1 only)
  FakeMemory m2;
  SetFight(m2, 10);
  FakeSink s2;
  c.poke_frame = 11;
  h::Writer w2(c, &s2);
  Frame(w2, m2, 10);
  EndMatch(w2, m2);
  m2.U32(kNm, 1);
  for (uint32_t f = 10; f <= 12; ++f) Frame(w2, m2, f);
  CHECK(m2.writes == 0 && Kind(s2, "h").size() == 4);
  CHECK(s2.logs == Lines({"[doa4][RP] delay 6", "[doa4][RP] poke: frame 11 was not hashed", "[doa4][RP] delay 6"}));
}

// ---- rule 5: the end needs the state seen at 2 first; rule 6: the match-end needs netmatch +0 seen non-zero ----
void TestTransitions() {
  // h lines written while the frame hook sees state 1, then 3 with no 2 between: no end line
  FakeMemory m;
  SetFight(m, 10);
  m.U8(0x830ACF85, 1);
  FakeSink s;
  h::Writer w(Retail(), &s);
  Frame(w, m, 10);
  Frame(w, m, 11);
  m.U8(0x830ACF85, 3);
  w.OnFrame(m);
  CHECK(Kind(s, "h").size() == 2 && Kind(s, "end").empty());
  // and the state staying at 3 for several frames after a 2 gives one end line, not one per frame
  m.U8(0x830ACF85, 2);
  Frame(w, m, 12);
  m.U8(0x830ACF85, 3);
  w.OnFrame(m);
  Frame(w, m, 13);
  w.OnFrame(m);
  CHECK(Kind(s, "end").size() == 1);
  // the equality control with netmatch +0 at 0 throughout (our own session runs no netmatch): no match-end line
  FakeMemory q;
  SetFight(q, 10);
  q.U32(kNm, 0);
  FakeSink t;
  h::Config c;
  c.session = true;
  h::Writer v(c, &t);
  for (uint32_t f = 1; f <= 5; ++f) {
    v.OnFrame(q);
    v.OnSessionFrame(f, q);
  }
  v.OnFrame(q);
  CHECK(Kind(t, "h").size() == 5 && Kind(t, "match-end").empty());
}

// ---- rule 8: the equality control ----
void TestSession() {
  for (int with_retail = 0; with_retail < 2; ++with_retail) {
    FakeMemory m;
    SetFight(m, 10);
    m.U8(0x830ACF85, 1);
    FakeSink s;
    h::Config c;
    c.session = true;
    c.retail = with_retail != 0;  // DOA4_RP=on as well: OnReseed still writes nothing
    c.poke_frame = 101;           // ignored in this mode
    h::Writer w(c, &s);
    w.OnReseed(kGen, 1, kFight, m);
    CHECK(s.file.empty() && m.reads == 0);
    w.OnFrame(m);
    w.OnSessionFrame(100, m);  // state 1: nothing
    CHECK(s.file.empty());
    m.U8(0x830ACF85, 2);
    w.OnFrame(m);
    w.OnSessionFrame(101, m);
    m.U32(kNm + 64, 55);  // the netmatch frame is not the session frame
    w.OnFrame(m);
    w.OnSessionFrame(102, m);
    w.OnReseed(kGen, 1, kFight, m);
    m.U8(0x830ACF85, 3);
    w.OnFrame(m);
    w.OnSessionFrame(103, m);  // state 3: no h line
    CHECK(s.file.size() == 4);
    if (s.file.size() == 4) {
      CHECK(s.file[1].rfind("h 1 101 ", 0) == 0 && s.file[2].rfind(HHead(m, 1, 102) + " ", 0) == 0);
      const Lines t = Tokens(s.file[1]);
      CHECK(t.size() == 12 && t[10] == "mode=7" && t[11] == "src=session");  // NOT seed=
      CHECK(Tokens(s.file[2]).size() == 10);
      CHECK(s.file[3].rfind("end 1 1 winner=", 0) == 0);
    }
    CHECK(s.logs.empty() && m.writes == 0);  // no delay line, no poke
  }
}

// ---- the format's ascending rule: a frame not after the last is not written, and logged ----
void TestNotAscending() {
  FakeMemory m;
  SetFight(m, 20);
  FakeSink s;
  h::Writer w(Retail(), &s);
  Frame(w, m, 20);
  Frame(w, m, 20);
  Frame(w, m, 19);
  Frame(w, m, 21);
  const Lines hl = Kind(s, "h");
  CHECK(hl.size() == 2 && hl[0].rfind("h 1 20 ", 0) == 0 && hl[1].rfind("h 1 21 ", 0) == 0);
  CHECK(s.logs == Lines({"[doa4][RP] delay 6", "[doa4][RP] hash: match 1 frame 20 not after frame 20: not written",
                         "[doa4][RP] hash: match 1 frame 19 not after frame 20: not written"}));
  for (int i = 0; i < 30; ++i) Frame(w, m, 5);
  CHECK(s.logs.size() == 1 + 20);  // at most 20 such lines
  // F2: the match-end line counts every dropped re-seed, past the twentieth log line: 2 + 30
  EndMatch(w, m);
  Lines me = Kind(s, "match-end");
  CHECK(me.size() == 1 && Tok(me[0], 7) == "dropped=32" && Tokens(me[0]).size() == 8);
  // the count restarts after the line: one repeat in match 2 gives 1, NOT 33
  m.U32(kNm, 1);
  Frame(w, m, 10);
  Frame(w, m, 10);
  EndMatch(w, m);
  me = Kind(s, "match-end");
  CHECK(me.size() == 2 && Tok(me[1], 7) == "dropped=1");
}

// ---- F3: an end line needs an h line since the last end OR match-end (the results frames are hashed) ----
void TestEndAfterMatchEnd() {
  FakeMemory m;
  SetFight(m, 10);
  FakeSink s;
  h::Writer w(Retail(), &s);
  Frame(w, m, 10);
  EndRound(w, m);    // the match's last end line
  Frame(w, m, 11);   // further h lines after it (the results frames)
  Frame(w, m, 12);
  EndMatch(w, m);    // then the match-end line
  m.U8(0x830ACF85, 2);
  w.OnFrame(m);
  m.U8(0x830ACF85, 3);
  w.OnFrame(m);      // a 2-to-3 with no new h line: no end line (a writer that keeps the count across the match-end
                     // writes "end 2 1" here)
  CHECK(Kind(s, "end").size() == 1 && Kind(s, "match-end").size() == 1 && Kind(s, "h").size() == 3);
}

// ---- F4: a file already present where the sink opens is replaced, not appended to ----
void TestFileReplaced() {
  const std::filesystem::path np = g_tmp / "f4_out";
  std::filesystem::create_directories(np);
  {
    std::ofstream old(np / "rp_fight_hash.txt", std::ios::binary);
    old << "regions side0 side1 gen\nh 7 70 0 0 0 0\nold tail\n";
  }
  FakeMemory m;
  SetFight(m, 10);
  {
    h::FileSink sink(np.string(), [](std::string_view) {});
    h::Writer w(Retail(), &sink);
    Frame(w, m, 10);
  }
  const std::string text = ReadAll(np / "rp_fight_hash.txt");
  size_t regions = 0;
  for (size_t p = text.find("regions "); p != std::string::npos; p = text.find("regions ", p + 1)) ++regions;
  CHECK(regions == 1 && text.rfind("regions side0 side1 gen\nh 1 10 ", 0) == 0 && text.find("old tail") == std::string::npos);
}

// ---- part B's gate: with both switches unset nothing is made, armed or read ----
Switch Parsed(std::map<std::string, std::string> env) {
  return doa4::rp::Parse([&env](const char* name) -> std::string {
    auto it = env.find(name);
    return it == env.end() ? std::string() : it->second;
  });
}

std::filesystem::path g_tmp;

uint8_t* GuestSpace();  // below: the game's side on a real guest address space

void TestGate() {
  using Env = std::map<std::string, std::string>;
  const std::string dir = (g_tmp / "rpdir").string();
  std::filesystem::create_directories(dir);
  const Env on = {{"DOA4_RP", "on"}, {"DOA4_RP_INDEX", "1"}, {"DOA4_RP_NAME", "A"}, {"DOA4_RP_DIR", dir}};
  // retail_allowed true (rp_log.cpp AtStart: the call log opened) in the rows of before the look-around fix round
  h::Config c = h::ConfigFrom(Parsed({}), true);
  CHECK(!c.retail && !c.session && !c.diag && !c.poke_frame && !h::Writer(c, nullptr).Enabled());
  c = h::ConfigFrom(Parsed({{"DOA4_RP", "log"}, {"DOA4_RP_DIAG", "1"}}), true);
  CHECK(!c.retail && !c.session && !h::Writer(c, nullptr).Enabled());  // `log` is not `on`
  Env refused = on;
  refused.erase("DOA4_RP_INDEX");
  c = h::ConfigFrom(Parsed(refused), true);
  CHECK(!c.retail && !c.session);
  Env poke = on;
  poke["DOA4_RP_POKE"] = "600";
  poke["DOA4_RP_DIAG"] = "1";
  c = h::ConfigFrom(Parsed(poke), true);
  CHECK(c.retail && !c.session && c.diag && c.poke_frame && *c.poke_frame == 600);
  poke["DOA4_RP_HASH_SESSION"] = "1";
  c = h::ConfigFrom(Parsed(poke), true);
  CHECK(c.retail && c.session && !c.poke_frame);
  c = h::ConfigFrom(Parsed({{"DOA4_RP_HASH_SESSION", "1"}}), true);
  CHECK(!c.retail && c.session);
  // The look-around fix round (A1): retail only with the call log opened. `on` with retail_allowed false: not retail
  // (the copy runs as the base build); true: retail. The session control does not depend on it.
  c = h::ConfigFrom(Parsed(on), false);
  CHECK(!c.retail && !c.session && !h::Writer(c, nullptr).Enabled());
  c = h::ConfigFrom(Parsed(on), true);
  CHECK(c.retail && !c.session && h::Writer(c, nullptr).Enabled());
  c = h::ConfigFrom(Parsed({{"DOA4_RP_HASH_SESSION", "1"}}), false);
  CHECK(!c.retail && c.session);
  Env on_session = on;
  on_session["DOA4_RP_HASH_SESSION"] = "1";
  c = h::ConfigFrom(Parsed(on_session), false);
  CHECK(!c.retail && c.session);

  // The game's side with both unset: base = null, so any read of guest memory would crash this test.
  const std::string np = (g_tmp / "gate_out").string();
  std::filesystem::create_directories(np);
  Lines logs;
  h::Start(Parsed({}), np, [&logs](std::string_view t) { logs.emplace_back(t); }, {}, false);
  h::OnReseed(kGen, 1, kFight, nullptr);
  h::OnFrame(nullptr);
  h::OnSessionFrame(5, nullptr);
  // the look-around fix round (A1): Start's one game-log line, in every mode
  CHECK(logs == Lines({"[doa4][RP] fight hash: retail off session off"}) && std::filesystem::is_empty(np));
  h::StopForTest();
  // DOA4_RP_HASH_SESSION=1 alone (DOA4_RP unset): a writer exists but OnReseed is not armed, so the fight site's call
  // reads nothing (null base again) and creates no file
  logs.clear();
  h::Start(Parsed({{"DOA4_RP_HASH_SESSION", "1"}}), np, [&logs](std::string_view t) { logs.emplace_back(t); }, {}, false);
  h::OnReseed(kGen, 1, kFight, nullptr);
  CHECK(logs == Lines({"[doa4][RP] fight hash: retail off session on"}) && std::filesystem::is_empty(np));
  h::StopForTest();
  // The look-around fix round (A1, recon-R5 row 1): `on` with a poke frame, but the call log was not opened
  // (retail_allowed false): Start's line says retail off; nothing is armed, so the fight site on a real guest space
  // writes no hash file (an armed one would write its first h line there) and no game-log line (no "not opened")
  logs.clear();
  Env on_poke = on;
  on_poke["DOA4_RP_POKE"] = "42";
  h::Start(Parsed(on_poke), np, [&logs](std::string_view t) { logs.emplace_back(t); }, {}, false);
  CHECK(logs == Lines({"[doa4][RP] fight hash: retail off session off"}));
  if (uint8_t* base = GuestSpace()) {
    h::OnReseed(kGen, 1, kFight, base);
    h::OnFrame(base);
    h::FlushBetween();
  }
  CHECK(logs == Lines({"[doa4][RP] fight hash: retail off session off"}) && std::filesystem::is_empty(np));
  h::StopForTest();
  // the same with the call log opened (retail_allowed true): armed, the fight site writes the hash file
  logs.clear();
  Env on_plain = on;
  h::Start(Parsed(on_plain), np, [&logs](std::string_view t) { logs.emplace_back(t); }, {}, true);
  CHECK(logs == Lines({"[doa4][RP] fight hash: retail on session off"}));
  if (uint8_t* base = GuestSpace()) h::OnReseed(kGen, 1, kFight, base);
  CHECK(std::filesystem::exists(std::filesystem::path(np) / "rp_fight_hash.txt"));
  h::StopForTest();
  std::filesystem::remove(std::filesystem::path(np) / "rp_fight_hash.txt");
}

// ---- the game's side on a real guest address space: BaseMemory, FileSink, Start, the arming ----
uint8_t* GuestSpace() {
  static uint8_t* base = nullptr;
  if (base) return base;
  base = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x100000000ull, MEM_RESERVE, PAGE_NOACCESS));
  if (!base) return nullptr;
  const uint32_t pages[] = {0x82FCC000, 0x83033000, 0x83035000, 0x830AC000, 0x830C1000, 0x830C5000, 0x831A5000,
                            0x833F7000};
  for (uint32_t p : pages)
    if (!VirtualAlloc(base + p, 0x1000, MEM_COMMIT, PAGE_READWRITE)) return base = nullptr;
  return base;
}
void PutBe32(uint8_t* base, uint32_t a, uint32_t v) {
  for (int i = 0; i < 4; ++i) base[a + i] = uint8_t(v >> (24 - 8 * i));
}
std::string ReadAll(const std::filesystem::path& p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

void TestGameSide() {
  uint8_t* base = GuestSpace();
  CHECK(base != nullptr);
  if (!base) return;
  for (uint32_t i = 0; i < 2504; ++i) base[kGen + i] = uint8_t(i * 7);
  for (uint32_t i = 0; i < 0x78; ++i) base[kS0 + i] = uint8_t(i), base[kS1 + i] = uint8_t(255 - i);
  PutBe32(base, kNm, 1);
  PutBe32(base, kNm + 64, 42);
  PutBe32(base, kNm + 14612, 10);
  base[0x830ACF85] = 2;
  const std::string dir = (g_tmp / "rpdir").string();
  const std::filesystem::path np = g_tmp / "game_out";
  std::filesystem::create_directories(np);
  const std::filesystem::path file = np / "rp_fight_hash.txt";
  Lines logs;
  auto log = [&logs](std::string_view t) { logs.emplace_back(t); };
  // the hashed bytes, taken before the hook runs (the poke below changes side0 after the hash)
  FakeMemory copy;
  for (uint32_t i = 0; i < 0x78; ++i) copy.U8(kS0 + i, base[kS0 + i]), copy.U8(kS1 + i, base[kS1 + i]);
  for (uint32_t i = 0; i < 2504; ++i) copy.U8(kGen + i, base[kGen + i]);
  CHECK(base[kS0 + 0x24] == 0x24 && base[kS0 + 0x25] == 0x25);  // fixture: side0 life 0x2425 = 9253
  h::Start(Parsed({{"DOA4_RP", "on"}, {"DOA4_RP_INDEX", "2"}, {"DOA4_RP_NAME", "B"}, {"DOA4_RP_DIR", dir},
                   {"DOA4_RP_POKE", "42"}}),
           np.string(), log, {}, true);
  h::OnFrame(base);
  h::OnReseed(kGen, 3, kSetup, base);
  h::OnSessionFrame(7, base);  // not the session mode
  CHECK(!std::filesystem::exists(file));  // created at the first line, never before
  h::OnReseed(kGen, 3, kFight, base);
  const std::string text = ReadAll(file);
  CHECK_EQ_STR(text, "regions side0 side1 gen\n" + HHead(copy, 1, 42) + " nm0=1 g1=0 g2=00000000 mode=0 seed=00000003\n");
  // the poke reached guest memory through BaseMemory (bit 0 of the big-endian word only)
  CHECK(base[kS0 + 0x24] == 0x24 && base[kS0 + 0x25] == 0x24 && base[kS0 + 0x23] == 0x23 && base[kS0 + 0x26] == 0x26);
  CHECK(logs == Lines({"[doa4][RP] fight hash: retail on session off", "[doa4][RP] delay 10",
                       "[doa4][RP] poke: match 1 frame 42 side0 life 9253 -> 9252"}));
  h::StopForTest();
  // the equality control on the game's side: the session path writes, OnReseed does not
  std::filesystem::remove(file);
  logs.clear();
  h::Start(Parsed({{"DOA4_RP_HASH_SESSION", "1"}}), np.string(), log, {}, true);
  h::OnReseed(kGen, 3, kFight, base);
  CHECK(!std::filesystem::exists(file));
  h::OnSessionFrame(9, base);
  CHECK(ReadAll(file).find("\nh 1 9 ") != std::string::npos);
  h::StopForTest();
  // no DOA4_NP_DIR: one line in the game's log, then nothing
  logs.clear();
  h::Start(Parsed({{"DOA4_RP_HASH_SESSION", "1"}}), "", log, {}, true);
  h::OnSessionFrame(10, base);
  h::OnSessionFrame(11, base);
  CHECK(logs == Lines({"[doa4][RP] fight hash: retail off session on",
                       "[doa4][RP] rp_fight_hash.txt not opened: DOA4_NP_DIR not set"}));
  h::StopForTest();
}

// ---- the round trip through the real reader (tools/rp_compare.py) ----
// A scripted run of two matches through Writer and FileSink (the game's file writer), diag on: match 1 frames 10 to 39
// with round ends after 20 and 39, match 2 frames 10 to 29 with one round end; a match-end after each. side1 and the
// generator change every frame, side0 keeps its bytes (so a poke stays).
void ScriptedRun(const std::filesystem::path& np, std::optional<uint32_t> poke) {
  FakeMemory m;
  SetFight(m, 10);
  h::Config c = Retail();
  c.diag = true;
  c.poke_frame = poke;
  h::FileSink sink(np.string(), [](std::string_view) {});
  h::Writer w(c, &sink);
  const uint32_t last[2] = {39, 29};
  for (int match = 0; match < 2; ++match) {
    m.U32(kNm, match ? 3 : 1);
    m.U8(0x830ACF85, 2);
    for (uint32_t f = 10; f <= last[match]; ++f) {
      m.Fill(kGen, 2504, f + 100 * match);
      m.U8(kS1 + 0x10, uint8_t(f));
      Frame(w, m, f);
      if (f == 20 && match == 0) EndRound(w, m);
    }
    m.U8(0x830ACFB9, uint8_t(match));
    m.U16(0x830AD024, uint16_t(1000 + match));
    EndRound(w, m);
    EndMatch(w, m);
  }
}

std::pair<int, std::string> Compare(const std::string& tool, const std::filesystem::path& a,
                                    const std::filesystem::path& b) {
  const std::string cmd = "py -3 -I \"" + tool + "\" \"" + a.string() + "\" \"" + b.string() + "\" 2>&1";
  FILE* p = _popen(cmd.c_str(), "rb");
  if (!p) return {-1, "popen failed"};
  std::string out;
  char buf[4096];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, p)) > 0) out.append(buf, n);
  return {_pclose(p), out};
}

void TestRoundTrip(const char* tool) {
  CHECK(tool != nullptr && std::filesystem::is_regular_file(tool));
  if (!tool || !std::filesystem::is_regular_file(tool)) return;
  const std::filesystem::path a = g_tmp / "rt_a", b = g_tmp / "rt_b";
  std::filesystem::create_directories(a);
  std::filesystem::create_directories(b);
  ScriptedRun(a, std::nullopt);
  ScriptedRun(b, 15u);
  const std::string text = ReadAll(a / "rp_fight_hash.txt");
  CHECK(text.find('\r') == std::string::npos && !text.empty() && text.back() == '\n');
  CHECK(text.find("\nraw 1 10 ") != std::string::npos && text.find("\nmatch-end 2 ") != std::string::npos);
  auto r = Compare(tool, a / "rp_fight_hash.txt", a / "rp_fight_hash.txt");
  CHECK(r.first == 0 && r.second.rfind("in sync: 50 frames in 2 matches, end checks 5 of 5 equal\n", 0) == 0);
  if (r.first != 0) std::printf("rp_compare A A: exit %d\n%s\n", r.first, r.second.c_str());
  // the poke at match 1 frame 15: the reader names side0 at frame 16, the next hashed frame
  r = Compare(tool, a / "rp_fight_hash.txt", b / "rp_fight_hash.txt");
  CHECK(r.first == 1 && r.second.rfind("first difference: match 1 frame 16 region side0\n", 0) == 0);
  if (r.first != 1) std::printf("rp_compare A B: exit %d\n%s\n", r.first, r.second.c_str());
  CHECK(r.second.find("region side0 differs on 24 of the 24 common frames of match 1 from frame 16 on") !=
        std::string::npos);
}

// ---- the between record must not change the hash file: a reference room taken from the code before rp11a ----
// A room of two matches through every path the between record adds: seedings of the gameplay generator from the setup,
// start-up and an unknown site, a seeding of another generator from the setup site, select passes (netmatch +0 non-zero
// then 0 with no h line, a 2 -> 3 among them), the fight's frames 0 to 9 (state 0, then 2, no h line), two fight-site
// seedings in one frame step, rounds, results frames at state 3 and the last frames. The poke at match 1 frame 14.
struct RefOut {
  Lines file, logs, between;
  std::vector<size_t> flushes;
  int reads = 0;
};
constexpr uint32_t kFs = 0x830ACF85;  // the fight state byte (u8), from the format file and rp_hash.h's read
RefOut RefScript(bool diag) {
  FakeMemory m;
  SetFight(m, 0);
  m.U32(kS0 + 0x74, 0), m.U32(kS1 + 0x74, 0);  // no wall contact
  m.U32(kNm, 0);
  m.U8(kFs, 1);
  FakeSink s;
  h::Config c = Retail();
  c.diag = diag;
  c.poke_frame = 14;
  h::Writer w(c, &s);
  w.OnFrame(m);
  w.OnReseed(kGen, 0x11111111, kStartup, m);
  m.U32(kNm, 5);  // a select pass: no h line
  w.OnFrame(m);
  w.OnReseed(kGen, 0x22222222, kSetup, m);
  m.U8(kFs, 2);
  w.OnFrame(m);
  m.U8(kFs, 3);
  w.OnFrame(m);
  m.U32(kNm, 0);
  w.OnFrame(m);
  for (uint32_t match = 0; match < 2; ++match) {
    m.U32(kNm, 1 + match);
    m.U8(kFs, 0);
    w.OnReseed(kGen, 0x33330000 + match, kSetup, m);
    for (uint32_t f = 0; f < 10; ++f) {
      m.U32(kNm + 64, f);
      m.U8(kFs, f < 5 ? 0 : 2);
      w.OnFrame(m);
    }
    w.OnReseed(kGen, 0x44440000, kOtherLr, m);
    w.OnReseed(0x8321B198, 0x55550000, kSetup, m);
    for (uint32_t f = 10; f <= 25; ++f) {
      m.Fill(kGen, 2504, f + 50 * match);
      m.U8(kS1 + 0x10, uint8_t(f));
      Frame(w, m, f, 0x100 + f);
      if (f == 17) EndRound(w, m);
    }
    m.U32(kNm + 64, 26);
    w.OnReseed(kGen, 0x126, kFight, m);  // a second fight-site seeding in the same frame step
    m.U16(0x830AD024, uint16_t(900 + match));
    EndRound(w, m);
    m.U8(kFs, 3);
    for (int k = 0; k < 3; ++k) w.OnFrame(m);
    m.U8(kS0 + 3, 2);
    m.U8(0x82FCC8E3, 2);
    EndMatch(w, m);
    w.OnFrame(m);
  }
  RefOut out;
  out.file = s.file;
  out.logs = s.logs;
  out.between = s.between;
  out.flushes = s.flushes;
  out.reads = m.reads;
  return out;
}
std::string Joined(const Lines& v) {
  std::string t;
  for (const std::string& l : v) t += l + "\x1f";
  return t;
}
std::string Digest(const Lines& v) {
  const std::string t = Joined(v);
  return Hex16(XXH3_64bits(t.data(), t.size()));
}
void TestReference() {
  // Taken from the code before the wall contact rule (72b9a903): line count, XXH3 of the file's lines and of the log lines as
  // given (each followed by 0x1f), and the reads with diag off. No wall contact here, so both rules hash the same bytes.
  struct Want {
    size_t lines;
    const char* file;
    const char* logs;
    int reads;
  };
  const Want want[2] = {{41, "80ff4e83b0c07b6c", "ea10ccd384a71611", 423}, {75, "0a8f3c9288a2258d", "ea10ccd384a71611", 0}};
  for (int diag = 0; diag < 2; ++diag) {
    const RefOut r = RefScript(diag != 0);
    CHECK(r.file.size() == want[diag].lines && Digest(r.file) == want[diag].file && Digest(r.logs) == want[diag].logs);
    if (!diag) {
      // diag off: no extra read of guest memory, no between line and no flush on any path (seed, frame step)
      CHECK(r.reads == want[diag].reads);
      CHECK(r.between.empty() && r.flushes.empty());
    } else {
      // positive control: the same script reaches both between paths with diag on (6 seed lines: start-up, the select
      // pass's setup, each match's setup and the unknown site twice; none for the fight site or the other generator)
      size_t seeds = 0, frs = 0;
      for (const std::string& l : r.between) seeds += l.rfind("seed ", 0) == 0, frs += l.rfind("fr ", 0) == 0;
      CHECK(seeds == 6 && frs > 20);
    }
  }
}

// ---- the between record (rp11a, R138 (3), R142 (4)): rp_between.txt ----
const std::string kBetweenHeader = "rp_between version=1 regions=side0,side1 side0=83033b40 side1=83033bdc bytes=120\n";
h::Config Between() {
  h::Config c = Retail();
  c.diag = true;
  return c;
}
std::string Ds(uint64_t v) { return std::to_string(v); }

// seed lines: every seeding of the gameplay generator from a site that is not the fight's, taken at the call
void TestBetweenSeed() {
  FakeMemory m;
  SetFight(m, 0);
  m.U32(kNm, 0x203);  // nm0 515, neighbours with other values
  m.U32(kNm - 4, 0x99);
  m.U32(kNm + 4, 0x98);
  m.U32(kNm + 60, 66);
  m.U32(kNm + 64, 77);
  m.U32(kNm + 68, 88);
  FakeSink s;
  h::Writer w(Between(), &s);
  w.OnReseed(kGen, 0xA1B2C3D4, kSetup, m, 1001, 0x1F2E);
  // the line is there when the call returns (before the original function changes anything), the header first
  CHECK(s.between.size() == 2);
  if (s.between.size() == 2) {
    CHECK_EQ_STR(s.between[0], kBetweenHeader);
    CHECK_EQ_STR(s.between[1], "seed 1 f=1001 ra=82521608 nm0=515 nmf=77 seed=a1b2c3d4 tid=0x1f2e\n");
  }
  m.Fill(kGen, 2504, 9);  // what the original function does after the hook
  m.U32(kNm + 64, 78);
  CHECK(s.between.size() == 2 && s.between.back().find(" nmf=77 ") != std::string::npos);
  // the start-up site and an unknown site each write one line; the fight site and another generator write none
  m.U32(kNm, 0);
  m.U32(kNm + 64, 0);
  w.OnReseed(kGen, 0x00C0FFEE, kStartup, m, 1002, 0x2F);
  w.OnReseed(kGen, 0x12345678, kFight, m, 1003, 0x3F);
  w.OnReseed(0x8321B198, 0x0F0F0F0F, kSetup, m, 1004, 0x4F);
  w.OnReseed(kGen, 0xDEADBEEF, 0x82403F48, m, 1005, 0x5F);  // the bl itself: not the fight site, an unknown one
  w.OnReseed(kGen, 0x13579BDF, kOtherLr, m, 1006, 0x6F);
  const Lines want = {kBetweenHeader, "seed 1 f=1001 ra=82521608 nm0=515 nmf=77 seed=a1b2c3d4 tid=0x1f2e\n",
                      "seed 1 f=1002 ra=82a38764 nm0=0 nmf=0 seed=00c0ffee tid=0x2f\n",
                      "seed 1 f=1005 ra=82403f48 nm0=0 nmf=0 seed=deadbeef tid=0x5f\n",
                      "seed 1 f=1006 ra=82a18350 nm0=0 nmf=0 seed=13579bdf tid=0x6f\n"};
  CHECK(s.between == want);
  if (s.between != want)
    for (const std::string& l : s.between) std::printf("  got %s", l.c_str());
  // the fight site's h line (and its raw line, diag) is still written, and only it in the hash file
  CHECK(Kind(s, "h").size() == 1 && Kind(s, "raw").size() == 1 && s.file.size() == 3);
  if (s.file.size() != 3)
    for (const std::string& l : s.file) std::printf("  file %.60s\n", l.c_str());
  // a seeding after a match-end carries the next match's number; tid 0 prints as 0x0 (as the diag thread lines' {:#x})
  m.U32(kNm, 1);
  w.OnFrame(m, 1007);
  m.U32(kNm, 0);
  w.OnFrame(m, 1008);
  w.OnReseed(kGen, 1, kSetup, m, 1009, 0);
  CHECK(!s.between.empty() && s.between.back() == "seed 2 f=1009 ra=82521608 nm0=0 nmf=0 seed=00000001 tid=0x0\n");
}

// fr lines over a scripted room of two matches whose memory changes frame by frame
void TestBetweenFrames() {
  FakeMemory m;
  SetFight(m, 0);
  FakeSink s;
  h::Writer w(Between(), &s);
  size_t seen = 0;  // between lines checked so far
  uint32_t sf = 100;
  // One frame step at session frame sf; `want` is the fr line expected (built from memory as it is), or empty for none.
  auto step = [&](const char* what, bool line, uint32_t match, uint32_t steps, const std::string& hfr, bool last) {
    m.U8(kS0 + 5, uint8_t(sf));        // side0 changes every frame (a writer that reads it once, or late, differs)
    m.U8(kS1 + 9, uint8_t(sf * 3));
    std::string want;
    if (line) {
      uint8_t st = m.Get(kFs);
      uint32_t nm0 = (uint32_t(m.Get(kNm)) << 24) | (uint32_t(m.Get(kNm + 1)) << 16) | (uint32_t(m.Get(kNm + 2)) << 8) |
                     m.Get(kNm + 3);
      uint32_t nmf = (uint32_t(m.Get(kNm + 64)) << 24) | (uint32_t(m.Get(kNm + 65)) << 16) |
                     (uint32_t(m.Get(kNm + 66)) << 8) | m.Get(kNm + 67);
      want = "fr " + Ds(match) + " f=" + Ds(sf) + " nm0=" + Ds(nm0) + " nmf=" + Ds(nmf) + " fs=" + Ds(st) +
             " steps=" + Ds(steps) + " h=" + hfr + " last=" + (last ? "1" : "0") + " side0=" + HexOf(m.Range(kS0, 0x78)) +
             " side1=" + HexOf(m.Range(kS1, 0x78)) + "\n";
    }
    w.OnFrame(m, sf);
    const size_t header = seen == 0 && line ? 1 : 0;
    const size_t now = s.between.size();
    if (line) {
      const bool ok = now == seen + 1 + header && s.between.back() == want;
      if (!ok) std::printf("FAIL frame %s (sf %u): got %zu lines, last [%s]\n  want [%s]\n", what, sf, now - seen,
                           now ? s.between.back().c_str() : "", want.c_str());
      CHECK(ok);
    } else {
      if (now != seen) std::printf("FAIL frame %s (sf %u): a line where none is due: [%s]\n", what, sf,
                                   s.between.back().c_str());
      CHECK(now == seen);
    }
    seen = s.between.size();
    ++sf;
  };
  auto seedf = [&](uint32_t frame) {  // a fight-site seeding at netmatch frame `frame`
    m.U32(kNm + 64, frame);
    w.OnReseed(kGen, 0x700 + frame, kFight, m, sf, 0x77);
  };
  // the netmatch word at 0: nothing
  m.U32(kNm, 0);
  m.U8(kFs, 1);
  step("nm 0", false, 1, 0, "-", false);
  // a select pass: netmatch non-zero, a frame at state 2 with no h line, then 0 again with no h line
  m.U32(kNm, 0x45);
  m.U32(kNm + 64, 7);
  step("select", true, 1, 0, "-", false);
  m.U8(kFs, 2);
  step("select at 2", true, 1, 0, "-", false);
  m.U32(kNm, 0);
  step("select ends", true, 1, 0, "-", true);  // the last line, although no match-end line comes
  step("after the select", false, 1, 0, "-", false);
  CHECK(s.file.empty());  // no match-end line (no h line), and the match number stays 1 (the lines above)
  // match 1: frames 0 to 9 of the fight are never hashed
  m.U32(kNm, 0x41);
  m.U8(kFs, 0);
  m.U32(kNm + 64, 0);
  step("m1 frame 0", true, 1, 0, "-", false);
  m.U8(kFs, 2);
  m.U32(kNm + 64, 5);
  step("m1 frame 5 at state 2, no h line", true, 1, 0, "-", false);
  m.U32(kNm + 64, 9);
  step("m1 frame 9", true, 1, 0, "-", false);
  seedf(10);  // the first h line
  CHECK(Kind(s, "h").size() == 1);
  step("m1 fought frame after the first h line", false, 1, 1, "10", false);
  seedf(11);
  w.OnReseed(kGen, 0x99, kSetup, m, sf, 0x78);  // another site's seeding: a seed line, not a fight step
  CHECK(s.between.size() == seen + 1 && s.between.back().rfind("seed 1 ", 0) == 0);
  seen = s.between.size();
  m.U8(kFs, 3);
  step("m1 state 3, one seeding", true, 1, 1, "11", false);
  seedf(12);
  seedf(12);  // not after the last frame: no h line, still a fight step (steps counts it, h stays 12)
  CHECK(Kind(s, "h").size() == 3);
  step("m1 state 3, two seedings, one not written", true, 1, 2, "12", false);
  step("m1 state 3, none", true, 1, 0, "12", false);
  m.U8(kFs, 2);
  // Task 11 fix round, A1 (R147 (1)): the only frame left out is a frame of a round being fought that the hash covers:
  // fight state byte 2, this match already has an h line, and the fight was stepped exactly once since the previous frame
  // step (steps=1); stepped 0 times (here) or twice (next) it has its line
  step("m1 round 2 fought", true, 1, 0, "12", false);
  seedf(13);
  seedf(13);  // the second step in one frame: not after frame 13, so no h line (dropped=), but a second fight step
  CHECK(Kind(s, "h").size() == 4);
  step("m1 round 2, two fight steps in one frame", true, 1, 2, "13", false);
  seedf(14);
  m.U8(kFs, 3);
  m.U32(kNm, 0);
  const size_t ends = Kind(s, "match-end").size();
  step("m1 last", true, 1, 1, "14", true);
  CHECK(ends == 0 && Kind(s, "match-end").size() == 1);  // on the frame the match-end line appears
  step("m1 after the last", false, 2, 0, "-", false);
  // match 2
  m.U32(kNm, 0x43);
  m.U8(kFs, 1);
  m.U32(kNm + 64, 3);
  step("m2 select", true, 2, 0, "-", false);
  m.U8(kFs, 2);
  m.U32(kNm + 64, 9);
  step("m2 frame 9", true, 2, 0, "-", false);
  seedf(10);
  step("m2 fought", false, 2, 1, "10", false);
  m.U32(kNm, 0);
  step("m2 last", true, 2, 0, "10", true);
  CHECK(Kind(s, "match-end").size() == 2 && Kind(s, "h").size() == 6);  // 6: the fix round's h line at frame 13
  // exactly one header, first
  size_t headers = 0;
  for (const std::string& l : s.between) headers += l.rfind("rp_between ", 0) == 0;
  CHECK(headers == 1 && !s.between.empty() && s.between[0] == kBetweenHeader);
  // fixture: the two sides' bytes differ (a swapped side turns the line checks red)
  CHECK(HexOf(m.Range(kS0, 0x78)) != HexOf(m.Range(kS1, 0x78)));
}

// the flush rule: every 60 lines (the header counts), after every last line and after every seed line; header once
void TestBetweenFlush() {
  FakeMemory m;
  SetFight(m, 0);
  m.U8(kFs, 1);
  m.U32(kNm, 0x45);
  FakeSink s;
  h::Writer w(Between(), &s);
  for (uint32_t f = 0; f < 125; ++f) w.OnFrame(m, f);  // header + 125 fr lines
  CHECK(s.between.size() == 126);
  CHECK(s.flushes == std::vector<size_t>({60, 120}));
  m.U32(kNm, 0);
  w.OnFrame(m, 125);  // the last line: flushed at once
  w.OnReseed(kGen, 5, kSetup, m, 126, 1);  // a seed line: flushed at once
  CHECK(s.between.size() == 128 && s.flushes == std::vector<size_t>({60, 120, 127, 128}));
  m.U32(kNm, 0x45);
  for (uint32_t f = 0; f < 60; ++f) w.OnFrame(m, 200 + f);  // the count restarts after a flush: 60 more lines
  CHECK(s.flushes.size() == 5 && s.flushes.back() == 188);
  size_t headers = 0;
  for (const std::string& l : s.between) headers += l.rfind("rp_between ", 0) == 0;
  CHECK(headers == 1 && s.between[0] == kBetweenHeader);
}

// the equality control's mode with diagnostics on: nothing in the second file
void TestBetweenSession() {
  for (int with_retail = 0; with_retail < 2; ++with_retail) {
    FakeMemory m;
    SetFight(m, 0);
    m.U32(kNm, 0x45);
    FakeSink s;
    h::Config c;
    c.session = true;
    c.retail = with_retail != 0;
    c.diag = true;
    h::Writer w(c, &s);
    w.OnReseed(kGen, 1, kSetup, m, 5, 1);
    w.OnReseed(kGen, 1, kFight, m, 5, 1);
    w.OnFrame(m, 6);
    w.OnSessionFrame(6, m);
    m.U32(kNm, 0);
    w.OnFrame(m, 7);
    CHECK(s.between.empty() && s.flushes.empty() && Kind(s, "h").size() == 1);
  }
  // DOA4_RP=log (retail off) with diag: nothing either
  FakeMemory m;
  SetFight(m, 0);
  FakeSink s;
  h::Config c;
  c.diag = true;
  h::Writer w(c, &s);
  w.OnReseed(kGen, 1, kSetup, m, 5, 1);
  CHECK(m.reads == 0);
  w.OnFrame(m, 6);
  CHECK(s.between.empty() && s.file.empty());
}

// the game's side: the file beside the hash file, the session frame from Start's clock, the calling thread's id
void TestBetweenGameSide() {
  uint8_t* base = GuestSpace();
  CHECK(base != nullptr);
  if (!base) return;
  for (uint32_t i = 0; i < 0x78; ++i) base[kS0 + i] = uint8_t(i + 1), base[kS1 + i] = uint8_t(200 - i);
  PutBe32(base, kNm, 0);
  PutBe32(base, kNm + 64, 0);
  base[kFs] = 1;
  const std::string dir = (g_tmp / "rpdir").string();
  const std::filesystem::path np = g_tmp / "between_out";
  std::filesystem::create_directories(np);
  const std::filesystem::path file = np / "rp_between.txt";
  {
    std::ofstream old(file, std::ios::binary);
    old << "stale\n";
  }
  Lines logs;
  auto log = [&logs](std::string_view t) { logs.emplace_back(t); };
  uint32_t clock = 4242;
  int clock_reads = 0;
  // retail without diag: an unknown or setup site reads nothing (null base) and does not even ask for the session frame
  // (the wrapper's one comparison: a wrapper that hands every site to the Writer asks), the stale file is left alone
  h::Start(Parsed({{"DOA4_RP", "on"}, {"DOA4_RP_INDEX", "1"}, {"DOA4_RP_NAME", "A"}, {"DOA4_RP_DIR", dir}}), np.string(),
           log, [&clock, &clock_reads] { return ++clock_reads, clock; }, true);
  h::OnReseed(kGen, 3, kSetup, nullptr);
  h::OnReseed(kGen, 3, kOtherLr, nullptr);
  CHECK(clock_reads == 0);
  h::OnFrame(base);
  // the look-around fix round (A1): Start's own line is the only one
  CHECK(ReadAll(file) == "stale\n" && logs == Lines({"[doa4][RP] fight hash: retail on session off"}));
  h::StopForTest();
  logs.clear();
  // with diag: the setup site's line at once, with the clock's frame and this thread's id
  h::Start(Parsed({{"DOA4_RP", "on"}, {"DOA4_RP_INDEX", "1"}, {"DOA4_RP_NAME", "A"}, {"DOA4_RP_DIR", dir},
                   {"DOA4_RP_DIAG", "1"}}),
           np.string(), log, [&clock] { return clock; }, true);
  PutBe32(base, kNm, 6);
  PutBe32(base, kNm + 64, 9);
  h::OnReseed(kGen, 0xABCD, kSetup, base);
  char tid[16];
  std::snprintf(tid, sizeof tid, "0x%lx", GetCurrentThreadId());
  const std::string seed = "seed 1 f=4242 ra=82521608 nm0=6 nmf=9 seed=0000abcd tid=" + std::string(tid) + "\n";
  CHECK_EQ_STR(ReadAll(file), kBetweenHeader + seed);
  // a frame step: its fr line waits for the next flush (60 lines, a last line, a seed line or the sink's end)
  clock = 4243;
  h::OnFrame(base);
  std::string fr = "fr 1 f=4243 nm0=6 nmf=9 fs=1 steps=0 h=- last=0 side0=" + HexOf([&] {
    std::vector<uint8_t> v(base + kS0, base + kS0 + 0x78);
    return v;
  }()) + " side1=" + HexOf([&] {
    std::vector<uint8_t> v(base + kS1, base + kS1 + 0x78);
    return v;
  }()) + "\n";
  CHECK_EQ_STR(ReadAll(file), kBetweenHeader + seed);
  h::StopForTest();  // the sink's end writes what is pending
  CHECK_EQ_STR(ReadAll(file), kBetweenHeader + seed + fr);
  CHECK(logs == Lines({"[doa4][RP] fight hash: retail on session off"}));
  CHECK(!std::filesystem::exists(np / "rp_fight_hash.txt"));  // no h line: no hash file
  // no DOA4_NP_DIR: one line in the game's log (after Start's own), then nothing
  logs.clear();
  h::Start(Parsed({{"DOA4_RP", "on"}, {"DOA4_RP_INDEX", "1"}, {"DOA4_RP_NAME", "A"}, {"DOA4_RP_DIR", dir},
                   {"DOA4_RP_DIAG", "1"}}),
           "", log, [&clock] { return clock; }, true);
  h::OnReseed(kGen, 1, kSetup, base);
  h::OnReseed(kGen, 2, kSetup, base);
  CHECK(logs == Lines({"[doa4][RP] fight hash: retail on session off",
                       "[doa4][RP] rp_between.txt not opened: DOA4_NP_DIR not set"}));
  h::StopForTest();
}

// Task 11 fix round, A2 (R147 (2), review-diag M1): the netmatch word is read once per frame step, and that one value
// serves the fr line's nm0= and last= and rule 6 (the match-end line). The fake's word changes between a first and a
// second read in one step, both ways: a last=1 line comes with the match-end line on the same step, never one alone.
void TestBetweenNetmatchOnce() {
  for (int dir = 0; dir < 2; ++dir) {
    FakeMemory m;
    SetFight(m, 10);
    FakeSink s;
    h::Writer w(Between(), &s);
    w.OnFrame(m, 1);                        // netmatch non-zero: seen
    w.OnReseed(kGen, 1, kFight, m, 0, 0);  // match 1's h line, so a match-end line is due when the word reads 0
    m.U8(kFs, 3);
    w.OnFrame(m, 2);
    const size_t lines0 = s.between.size(), ends0 = Kind(s, "match-end").size();
    m.nm_script = dir == 0 ? std::vector<uint32_t>{0x41, 0} : std::vector<uint32_t>{0, 0x41};
    m.nm_reads = 0;
    w.OnFrame(m, 3);
    const int reads = m.nm_reads;
    m.nm_script.clear();
    const bool last_line = s.between.size() == lines0 + 1 && s.between.back().find(" last=1 ") != std::string::npos;
    const bool match_end = Kind(s, "match-end").size() == ends0 + 1;
    if (last_line != match_end || reads != 1)
      std::printf("FAIL netmatch once (%s): last=1 line %d, match-end line %d, reads of the word %d\n",
                  dir == 0 ? "non-zero then 0" : "0 then non-zero", last_line, match_end, reads);
    CHECK(last_line == match_end);
    CHECK(dir == 0 ? (!last_line && !match_end) : (last_line && match_end));  // the one read sees the first value
    CHECK(reads == 1);
  }
  // the record off: still exactly one read of the word per frame step (as before the fix round)
  FakeMemory m;
  SetFight(m, 10);
  FakeSink s;
  h::Writer w(Retail(), &s);
  w.OnFrame(m);
  w.OnFrame(m);
  CHECK(m.nm_reads == 2);
}

// Task 11 fix round, A3 (R147 (2), review-diag M2): the session's quit writes the between record's held lines
// (hash::FlushBetween, called beside rp::FlushLog in np_session.cpp's Quit; that call itself no host runner compiles)
void TestBetweenQuit() {
  {
    FakeMemory m;
    SetFight(m, 0);
    m.U8(kFs, 1);
    m.U32(kNm, 0x45);
    FakeSink s;
    h::Writer w(Between(), &s);
    w.FlushBetween();  // nothing held: no flush
    CHECK(s.between.empty() && s.flushes.empty());
    w.OnFrame(m, 1);
    w.OnFrame(m, 2);  // the header and two fr lines, held
    CHECK(s.between.size() == 3 && s.flushes.empty());
    w.FlushBetween();
    CHECK(s.flushes == std::vector<size_t>({3}));
    w.FlushBetween();  // a second call writes nothing
    CHECK(s.flushes == std::vector<size_t>({3}));
    for (uint32_t f = 0; f < 59; ++f) w.OnFrame(m, 10 + f);  // the 60-line count restarts at the quit's flush
    CHECK(s.flushes == std::vector<size_t>({3}));
    w.OnFrame(m, 69);
    CHECK(s.flushes == std::vector<size_t>({3, 63}));
  }
  {
    FakeMemory m;  // the record off: nothing
    SetFight(m, 0);
    m.U32(kNm, 0x45);
    FakeSink s;
    h::Writer w(Retail(), &s);
    w.OnFrame(m, 1);
    w.FlushBetween();
    CHECK(s.between.empty() && s.flushes.empty());
  }
  h::FlushBetween();  // no Writer: nothing (and no crash)
  uint8_t* base = GuestSpace();
  CHECK(base != nullptr);
  if (!base) return;
  PutBe32(base, kNm, 6);
  PutBe32(base, kNm + 64, 9);
  base[kFs] = 1;
  const std::string dir = (g_tmp / "rpdir").string();
  Lines logs;
  auto log = [&logs](std::string_view t) { logs.emplace_back(t); };
  const Switch diag = Parsed({{"DOA4_RP", "on"}, {"DOA4_RP_INDEX", "1"}, {"DOA4_RP_NAME", "A"}, {"DOA4_RP_DIR", dir},
                              {"DOA4_RP_DIAG", "1"}});
  // the record on, nothing written yet: no file
  const std::filesystem::path none = g_tmp / "quit_none";
  std::filesystem::create_directories(none);
  h::Start(diag, none.string(), log, [] { return 76u; }, true);
  h::FlushBetween();
  CHECK(std::filesystem::is_empty(none));
  h::StopForTest();
  logs.clear();  // Start's own line (the look-around fix round, A1)
  // the record on: a frame step's line is held until the quit's flush, which writes it; a second call adds nothing
  const std::filesystem::path np = g_tmp / "quit_out";
  std::filesystem::create_directories(np);
  const std::filesystem::path file = np / "rp_between.txt";
  h::Start(diag, np.string(), log, [] { return 77u; }, true);
  h::OnFrame(base);
  CHECK(ReadAll(file).empty());  // held (the precondition of the next check)
  h::FlushBetween();
  const std::string after = ReadAll(file);
  CHECK(after.rfind(kBetweenHeader + "fr 1 f=77 nm0=6 nmf=9 fs=1 steps=0 h=- last=0 side0=", 0) == 0 &&
        std::count(after.begin(), after.end(), '\n') == 2);
  h::FlushBetween();
  CHECK(ReadAll(file) == after);
  h::StopForTest();
  CHECK(ReadAll(file) == after && logs == Lines({"[doa4][RP] fight hash: retail on session off"}));
  // the record off (retail, no diag): no file
  const std::filesystem::path off = g_tmp / "quit_off";
  std::filesystem::create_directories(off);
  h::Start(Parsed({{"DOA4_RP", "on"}, {"DOA4_RP_INDEX", "1"}, {"DOA4_RP_NAME", "A"}, {"DOA4_RP_DIR", dir}}), off.string(),
           log, [] { return 78u; }, true);
  h::OnFrame(base);
  h::FlushBetween();
  CHECK(std::filesystem::is_empty(off));
  h::StopForTest();
}

// Task 11 fix round, A4 (R147 (2), review-diag M3): with the record off the frame step makes no call of the frames
// callback (nor does a fight-site seeding); with it on, one call per frame step
void TestBetweenClock() {
  uint8_t* base = GuestSpace();
  CHECK(base != nullptr);
  if (!base) return;
  PutBe32(base, kNm, 6);
  PutBe32(base, kNm + 64, 9);
  base[kFs] = 2;
  const std::string dir = (g_tmp / "rpdir").string();
  Lines logs;
  auto log = [&logs](std::string_view t) { logs.emplace_back(t); };
  int calls = 0;
  const std::filesystem::path off = g_tmp / "clock_off";
  std::filesystem::create_directories(off);
  h::Start(Parsed({{"DOA4_RP", "on"}, {"DOA4_RP_INDEX", "1"}, {"DOA4_RP_NAME", "A"}, {"DOA4_RP_DIR", dir}}), off.string(),
           log, [&calls] { return ++calls, 5u; }, true);
  h::OnFrame(base);
  h::OnFrame(base);
  h::OnReseed(kGen, 1, kFight, base);  // armed: an h line in the hash file
  h::OnFrame(base);
  const bool hashed = std::filesystem::exists(off / "rp_fight_hash.txt");
  if (calls != 0) std::printf("FAIL clock: the record off, the frames callback was called %d times\n", calls);
  CHECK(calls == 0 && hashed);
  h::StopForTest();
  calls = 0;
  const std::filesystem::path on = g_tmp / "clock_on";
  std::filesystem::create_directories(on);
  h::Start(Parsed({{"DOA4_RP", "on"}, {"DOA4_RP_INDEX", "1"}, {"DOA4_RP_NAME", "A"}, {"DOA4_RP_DIR", dir},
                   {"DOA4_RP_DIAG", "1"}}),
           on.string(), log, [&calls] { return ++calls, 5u; }, true);
  h::OnFrame(base);
  h::OnFrame(base);
  h::OnReseed(kGen, 1, kFight, base);  // the fight site prints no session frame: no call
  if (calls != 2) std::printf("FAIL clock: the record on, %d calls over two frame steps and a fight seeding\n", calls);
  CHECK(calls == 2);
  h::StopForTest();
}

// ---- Task 12: DOA4_RP=online (rp_hash.h FileFor, ConfigFrom, Start's truncation at program start) ----
void TestOnline() {
  namespace fs = std::filesystem;
  using Env = std::map<std::string, std::string>;
  const std::string dir = (g_tmp / "rpdir").string();
  fs::create_directories(dir);
  const Switch s_on = Parsed({{"DOA4_RP", "on"}, {"DOA4_RP_INDEX", "1"}, {"DOA4_RP_NAME", "A"}, {"DOA4_RP_DIR", dir}});
  const Switch s_online = Parsed({{"DOA4_RP", "online"}});
  const Switch s_log = Parsed({{"DOA4_RP", "log"}});
  const Switch s_off = Parsed(Env{});
  CHECK(s_on.mode == doa4::rp::Mode::kOn && s_online.mode == doa4::rp::Mode::kOnline &&
        s_log.mode == doa4::rp::Mode::kLog && s_off.mode == doa4::rp::Mode::kOff);  // the fixture itself
  const fs::path ud = g_tmp / "online_ud";
  const fs::path np = g_tmp / "online_np";
  // FileFor: <np_dir>/rp_fight_hash.txt whenever np_dir is set (as today); else, under kOnline only,
  // <user_data>/online/rp_fight_hash.txt; else no file
  CHECK(h::FileFor(s_on, np.string(), ud) == np / "rp_fight_hash.txt");
  CHECK(h::FileFor(s_online, np.string(), ud) == np / "rp_fight_hash.txt");
  CHECK(h::FileFor(s_log, np.string(), ud) == np / "rp_fight_hash.txt");
  CHECK(h::FileFor(s_online, "", ud) == ud / "online" / "rp_fight_hash.txt");
  CHECK(h::FileFor(s_on, "", ud).empty());
  CHECK(h::FileFor(s_log, "", ud).empty());
  CHECK(h::FileFor(s_off, "", ud).empty());
  CHECK(h::FileFor(s_online, "", fs::path()).empty());  // no user folder known: no file
  // ConfigFrom: kOnline as kOn (h lines on), only with the log opened (rp_log.cpp AtStart: rpo.log)
  h::Config c = h::ConfigFrom(s_online, true);
  CHECK(c.retail && !c.session && !c.diag && !c.poke_frame && h::Writer(c, nullptr).Enabled());
  c = h::ConfigFrom(s_online, false);
  CHECK(!c.retail && !c.session && !h::Writer(c, nullptr).Enabled());
  c = h::ConfigFrom(Parsed({{"DOA4_RP", "online"}, {"DOA4_RP_HASH_SESSION", "1"}}), true);
  CHECK(c.retail && c.session);

  Lines logs;
  auto log = [&logs](std::string_view t) { logs.emplace_back(t); };
  const fs::path file = ud / "online" / "rp_fight_hash.txt";
  fs::create_directories(ud / "online");
  // kOnline without DOA4_NP_DIR: the file under <user_data>/online, truncated at Start (one start, one file) before
  // any line, then written by the armed fight site
  {
    std::ofstream(file, std::ios::binary) << "stale\nh 1 1 0 0 0 0\n";
  }
  h::Start(s_online, "", log, {}, true, ud);
  CHECK(logs == Lines({"[doa4][RP] fight hash: retail on session off"}));
  CHECK(fs::exists(file) && ReadAll(file).empty());
  const fs::path prev_file = ud / "online" / "rp_fight_hash.prev.txt";
  CHECK(fs::exists(prev_file) && ReadAll(prev_file) == "stale\nh 1 1 0 0 0 0\n");
  // Relaunching while rp_fight_hash.txt is still empty (0 bytes) must NOT clobber rp_fight_hash.prev.txt.
  h::StopForTest();
  logs.clear();
  h::Start(s_online, "", log, {}, true, ud);
  CHECK(fs::exists(file) && ReadAll(file).empty());
  CHECK(fs::exists(prev_file) && ReadAll(prev_file) == "stale\nh 1 1 0 0 0 0\n");
  if (uint8_t* base = GuestSpace()) h::OnReseed(kGen, 1, kFight, base);
  const std::string written = ReadAll(file);
  CHECK(written.rfind("regions ", 0) == 0 && written.find("\nh 1 ") != std::string::npos);
  CHECK(written.find("stale") == std::string::npos);
  h::StopForTest();
  // kOnline with DOA4_NP_DIR (a harness run): the np_dir file, truncated at Start too
  fs::create_directories(np);
  {
    std::ofstream(np / "rp_fight_hash.txt", std::ios::binary) << "stale\n";
  }
  logs.clear();
  h::Start(s_online, np.string(), log, {}, true, ud);
  CHECK(fs::exists(np / "rp_fight_hash.txt") && ReadAll(np / "rp_fight_hash.txt").empty());
  h::StopForTest();
  // kOnline whose rpo.log was not opened (retail_allowed false): no writer, nothing truncated
  {
    std::ofstream(file, std::ios::binary) << "stale\n";
  }
  logs.clear();
  h::Start(s_online, "", log, {}, false, ud);
  CHECK(logs == Lines({"[doa4][RP] fight hash: retail off session off"}) && ReadAll(file) == "stale\n");
  h::StopForTest();
  // kOn without DOA4_NP_DIR: as before (the file is not made under the user folder)
  logs.clear();
  fs::remove(file);
  h::Start(s_on, "", log, {}, true, ud);
  if (uint8_t* base = GuestSpace()) h::OnReseed(kGen, 1, kFight, base);
  CHECK(!fs::exists(file));
  // (the writer also logs the guest's own lines, e.g. "[doa4][RP] delay 10", so the row looks for its line)
  const bool not_opened =
      std::find(logs.begin(), logs.end(), "[doa4][RP] rp_fight_hash.txt not opened: DOA4_NP_DIR not set") != logs.end();
  if (!not_opened) {
    for (const std::string& l : logs) std::printf("  kOn without DOA4_NP_DIR, log: %s\n", l.c_str());
  }
  CHECK(not_opened);
  h::StopForTest();
}

// DOA ONLINE custom costumes (Task 7): when mask_model is true (mixed custom-costume match where peers legitimately
// hold different local model indices at side0[2]/side1[2]), byte +2 is masked to 0 before hashing while all other 119
// gameplay bytes remain hashed and raw diag dumps keep the unmasked bytes. When mask_model is false (retail-only),
// byte +2 IS hashed as before.
void TestMaskModel() {
  h::Config cfg;
  cfg.retail = true;
  cfg.diag = true;
  FakeMemory m1, m2;
  for (uint32_t i = 0; i < h::kSideLength; ++i) {
    m1.bytes[kS0 + i] = uint8_t(i + 10);
    m2.bytes[kS0 + i] = uint8_t(i + 10);
    m1.bytes[kS1 + i] = uint8_t(i + 80);
    m2.bytes[kS1 + i] = uint8_t(i + 80);
  }
  m1.U32(kNm + 64, 10);
  m2.U32(kNm + 64, 10);
  // Peers differ ONLY at byte +2 (local model index) on side1:
  m1.bytes[kS1 + h::kModelOffset] = 19;
  m2.bytes[kS1 + h::kModelOffset] = 0;

  // Unmasked (retail-only): hashes MUST differ on side1 and total.
  {
    FakeSink s1, s2;
    h::Writer w1(cfg, &s1), w2(cfg, &s2);
    w1.OnReseed(kGen, 0x1111, kFight, m1, 0, 0, false);
    w2.OnReseed(kGen, 0x1111, kFight, m2, 0, 0, false);
    CHECK(s1.file.size() >= 3 && s2.file.size() >= 3);
    CHECK(s1.file[1] != s2.file[1]);
  }
  // Masked (custom_sync): h-lines MUST match identically, while raw diag lines still preserve unmasked bytes.
  {
    FakeSink s1, s2;
    h::Writer w1(cfg, &s1), w2(cfg, &s2);
    w1.OnReseed(kGen, 0x1111, kFight, m1, 0, 0, true);
    w2.OnReseed(kGen, 0x1111, kFight, m2, 0, 0, true);
    CHECK(s1.file.size() >= 3 && s2.file.size() >= 3);
    CHECK_EQ_STR(s1.file[1], s2.file[1]);
    CHECK(s1.file[2] != s2.file[2]);  // raw line still records unmasked local bytes
  }
  // Masked, but a gameplay byte (+0x24 life) differs: h-lines MUST still detect the divergence!
  {
    m2.bytes[kS1 + h::kLifeOffset] ^= 1u;
    FakeSink s1, s2;
    h::Writer w1(cfg, &s1), w2(cfg, &s2);
    w1.OnReseed(kGen, 0x1111, kFight, m1, 0, 0, true);
    w2.OnReseed(kGen, 0x1111, kFight, m2, 0, 0, true);
    CHECK(s1.file[1] != s2.file[1]);
  }
}

// The wall contact word (+0x74) is an address inside the loaded stage file, and two copies of one fight can hold that file at
// different addresses (Windows against Linux on 2026-12-25: 0x124946FC and 0x11D946FC, everything else equal). The hashes say
// only whether there is a contact; the raw line keeps the address.
void TestWallContact() {
  h::Config cfg;
  cfg.retail = true;
  cfg.diag = true;
  struct Out {
    std::string h, raw;
    std::vector<h::Row> rows;
  };
  const auto run = [&cfg](uint32_t side, uint32_t wall, int flip, bool mask_model) {
    FakeMemory m;
    for (uint32_t i = 0; i < h::kSideLength; ++i) {
      m.bytes[kS0 + i] = uint8_t(i + 10);
      m.bytes[kS1 + i] = uint8_t(i + 80);
    }
    m.U32(kS0 + h::kWallContactOffset, 0);
    m.U32(kS1 + h::kWallContactOffset, 0);
    m.U32(side + h::kWallContactOffset, wall);
    if (flip >= 0) m.bytes[side + uint32_t(flip)] ^= 1u;
    m.U32(kNm + 64, 10);
    FakeSink s;
    Out o;
    h::Writer w(cfg, &s);
    w.SetRowSink([&o](const h::Row& r) { o.rows.push_back(r); });
    w.OnReseed(kGen, 0x1111, kFight, m, 0, 0, mask_model);
    CHECK(s.file.size() >= 3 && o.rows.size() == 1);
    if (s.file.size() >= 3) o.h = s.file[1], o.raw = s.file[2];
    if (o.rows.empty()) o.rows.emplace_back();
    return o;
  };
  const auto same_row = [](const Out& a, const Out& b) {
    return a.rows[0].side0 == b.rows[0].side0 && a.rows[0].side1 == b.rows[0].side1;
  };
  for (const uint32_t side : {kS0, kS1}) {
    for (const bool mask_model : {false, true}) {
      const Out a = run(side, 0x124946FC, -1, mask_model), b = run(side, 0x11D946FC, -1, mask_model);
      CHECK_EQ_STR(a.h, b.h);
      CHECK(same_row(a, b));
      CHECK(a.raw != b.raw);  // the address stays readable in the diagnostics
      // a contact against none is a difference, also when the address ends in a zero byte
      for (const uint32_t wall : {0x124946FCu, 0x11D94600u, 0x12000000u}) {
        const Out set = run(side, wall, -1, mask_model), none = run(side, 0, -1, mask_model);
        CHECK(set.h != none.h);
        CHECK(!same_row(set, none));
      }
      // the wall's kind (+0x6C) and angle (+0x70) are compared as they are, up to the byte before the address
      for (const int byte : {0x6F, 0x70, 0x73}) {
        const Out other = run(side, 0x11D946FC, byte, mask_model);
        CHECK(a.h != other.h);
        CHECK(!same_row(a, other));
      }
    }
  }
}

void TestRollbackBuffering() {
  FakeMemory m;
  SetFight(m, 10);
  FakeSink s;
  h::Writer w(Retail(), &s);
  w.SetRollbackBuffering(true);

  // Speculative ticks 10, 11, 12 + speculative KO at tick 12 (state -> 3).
  m.U16(kS0 + h::kLifeOffset, 240);
  Frame(w, m, 10);
  m.U16(kS0 + h::kLifeOffset, 200);
  Frame(w, m, 11);
  m.U16(kS0 + h::kLifeOffset, 0);
  Frame(w, m, 12);
  m.U8(0x830ACF85, 3);
  w.OnFrame(m);

  // Nothing flushed yet (no speculative h or phantom end written).
  CHECK(Kind(s, "h").empty());
  CHECK(Kind(s, "end").empty());

  // Rollback to cut tick 10: discards 11, 12 and cancels phantom KO end!
  w.DiscardAfter(10);
  m.U8(0x830ACF85, 2);
  m.U16(kS0 + h::kLifeOffset, 220);
  Frame(w, m, 11);  // corrected life = 220
  m.U16(kS0 + h::kLifeOffset, 180);
  Frame(w, m, 12);  // no KO on corrected timeline!

  // Flush confirmed up to 11: emits 10 (with mode/seed + delay log once) and 11 (corrected!).
  w.FlushConfirmed(11);
  Lines hl = Kind(s, "h");
  CHECK(hl.size() == 2);
  if (hl.size() == 2) {
    CHECK(hl[0].rfind("h 1 10 ", 0) == 0 && hl[0].find(" mode=") != std::string::npos);
    CHECK(hl[1].rfind("h 1 11 ", 0) == 0 && hl[1].find(" mode=") == std::string::npos);
  }
  CHECK(Kind(s, "end").empty());
  CHECK(s.logs == Lines({"[doa4][RP] delay 6"}));

  // Real KO at tick 13, then match end -> flushes tick 12, 13, end, then match-end with dropped=0.
  m.U16(kS0 + h::kLifeOffset, 0);
  Frame(w, m, 13);
  m.U8(0x830ACF85, 3);
  w.OnFrame(m);
  CHECK(Kind(s, "end").empty());  // still unconfirmed (13 > 11)
  w.FlushConfirmed(13);
  CHECK(Kind(s, "h").size() == 4);
  CHECK(Kind(s, "end").size() == 1);

  // One more buffered frame (14) before match-end without explicit FlushConfirmed: match-end flushes it first!
  m.U8(0x830ACF85, 2);
  Frame(w, m, 14);
  EndMatch(w, m);
  CHECK(Kind(s, "h").size() == 5);
  Lines me = Kind(s, "match-end");
  CHECK(me.size() == 1 && Tok(me[0], 7) == "dropped=0");
  // Verify match-end came AFTER frame 14's h line.
  CHECK(!s.file.empty() && s.file.back().rfind("match-end ", 0) == 0);
}

// ---- the rows of the desync check (SetRowSink) ----
void SetMatchId(FakeMemory& m, uint32_t hi, uint32_t lo) { m.U32(kNm + 8, hi), m.U32(kNm + 12, lo); }
// The row this memory gives, from the test's own ranges and hash: the sides without byte 2.
bool IsRowOf(const h::Row& r, const FakeMemory& m, uint64_t id, uint32_t frame) {
  auto s0 = SideBytes(m, kS0), s1 = SideBytes(m, kS1);
  const auto g = m.Range(kGen, 2504);
  s0[2] = s1[2] = 0;
  return r.match_id == id && r.frame == frame && r.side0 == XXH3_64bits(s0.data(), s0.size()) &&
         r.side1 == XXH3_64bits(s1.data(), s1.size()) && r.gen == XXH3_64bits(g.data(), g.size());
}

void TestRowsWithoutRollback() {
  FakeMemory m;
  SetFight(m, 10);
  SetMatchId(m, 0x01020304, 0xA0B0C0D0);
  FakeSink s;
  h::Writer w(Retail(), &s);
  std::vector<h::Row> rows;
  bool line_first = true;
  w.SetRowSink([&](const h::Row& r) {
    line_first = line_first && Kind(s, "h").size() == rows.size() + 1;
    w.FlushConfirmed(0);  // the lock is let go: a sink may call the Writer
    rows.push_back(r);
  });
  Frame(w, m, 10);
  CHECK(rows.size() == 1 && IsRowOf(rows[0], m, 0x01020304A0B0C0D0ull, 10));
  m.U16(kS1 + h::kLifeOffset, 77);
  Frame(w, m, 11);
  CHECK(rows.size() == 2 && IsRowOf(rows[1], m, 0x01020304A0B0C0D0ull, 11));
  Frame(w, m, 11);  // no h line: no row
  CHECK(rows.size() == 2 && line_first);
  // the model index alone: the h line (unmasked here) sees it, the row does not; any other byte is seen
  if (rows.size() == 2) {
    m.U8(kS0 + h::kModelOffset, 99);
    m.U8(kS1 + h::kModelOffset, 98);
    Frame(w, m, 12);
    CHECK(rows.size() == 3 && rows[2].side0 == rows[1].side0 && rows[2].side1 == rows[1].side1);
    const Lines hl = Kind(s, "h");
    CHECK(hl.size() == 3 && Tok(hl[2], 4) != Tok(hl[1], 4) && Tok(hl[2], 5) != Tok(hl[1], 5));
    m.U8(kS0 + 1, 99);
    Frame(w, m, 13);
    CHECK(rows.size() == 4 && rows[3].side0 != rows[2].side0 && rows[3].side1 == rows[2].side1);
  }
}

// Under rollback a row comes only once its frame is confirmed, with the corrected state; what the buffer still holds when
// it is emptied (the match's end, buffering off) gets its h line but is no row.
void TestRowsUnderRollback() {
  FakeMemory m;
  SetFight(m, 10);
  SetMatchId(m, 0, 7);
  FakeSink s;
  h::Writer w(Retail(), &s);
  std::vector<h::Row> rows;
  w.SetRowSink([&](const h::Row& r) { rows.push_back(r); });
  w.SetRollbackBuffering(true);
  Frame(w, m, 10);
  Frame(w, m, 11);
  Frame(w, m, 12);
  CHECK(rows.empty());
  w.DiscardAfter(10);
  m.U16(kS0 + h::kLifeOffset, 220);
  Frame(w, m, 11);
  const FakeMemory at11 = m;
  m.U16(kS0 + h::kLifeOffset, 180);
  Frame(w, m, 12);
  SetMatchId(m, 0, 8);  // the id belongs to the frame, not to the moment it is written
  w.FlushConfirmed(11);
  CHECK(rows.size() == 2 && rows[0].frame == 10 && rows[0].match_id == 7 && IsRowOf(rows[1], at11, 7, 11));
  w.FlushConfirmed(11);
  CHECK(rows.size() == 2);
  SetMatchId(m, 0, 7);
  EndMatch(w, m);  // frame 12 was never confirmed
  CHECK(Kind(s, "h").size() == 3 && rows.size() == 2);

  m.U32(kNm, 1);
  Frame(w, m, 5);
  w.SetRollbackBuffering(false);
  CHECK(Kind(s, "h").size() == 4 && rows.size() == 2);
  Frame(w, m, 6);  // and without rollback every frame is confirmed again
  CHECK(rows.size() == 3 && rows[2].frame == 6);
}

// DOA4_RPO_SIM_DESYNC: after the hash of that frame, each time it is played (a rollback plays it again), in every match.
void TestSimDesync() {
  Switch sw;
  sw.mode = doa4::rp::Mode::kOnline;
  CHECK(h::ConfigFrom(sw, true).desync_frame == 0);
  sw.rpo_sim_desync = 11;
  CHECK(h::ConfigFrom(sw, true).desync_frame == 11 && h::ConfigFrom(sw, false).desync_frame == 0);
  for (const bool rollback : {false, true}) {
    FakeMemory m;
    SetFight(m, 10);
    FakeSink s;
    h::Writer w(h::ConfigFrom(sw, true), &s);
    std::vector<h::Row> rows;
    w.SetRowSink([&](const h::Row& r) { rows.push_back(r); });
    w.SetRollbackBuffering(rollback);
    const FakeMemory before = m;
    Frame(w, m, 10);
    CHECK(m.writes == 0);
    Frame(w, m, 11);
    CHECK(m.writes == 1 && m.Range(kS0 + h::kLifeOffset, 2) == std::vector<uint8_t>({501 >> 8, (501 & 0xFF) ^ 1}));
    CHECK(m.Range(kS0, h::kLifeOffset) == before.Range(kS0, h::kLifeOffset) && m.Range(kS1, 0x78) == before.Range(kS1, 0x78));
    Frame(w, m, 12);
    CHECK(m.writes == 1);
    if (rollback) {  // back to the state before frame 11: played again, changed again
      w.DiscardAfter(10);
      m.U16(kS0 + h::kLifeOffset, 501);
      Frame(w, m, 11);
      CHECK(m.writes == 2);
      Frame(w, m, 12);
      w.FlushConfirmed(12);
    }
    CHECK(rows.size() == 3 && rows[1].side0 == rows[0].side0 && rows[2].side0 != rows[1].side0);
    CHECK(rows.size() == 3 && rows[2].side1 == rows[1].side1 && rows[2].gen == rows[1].gen);
    const std::string changed = "[doa4][RP] test: side 0's life changed at frame 11";
    CHECK(std::count(s.logs.begin(), s.logs.end(), changed) == (rollback ? 2 : 1));
    EndMatch(w, m);
    m.U32(kNm, 1);
    const int writes = m.writes;
    Frame(w, m, 11);
    CHECK(m.writes == writes + 1);
  }
}

int main(int argc, char** argv) {
  g_tmp = std::filesystem::temp_directory_path() / ("doa4_rp_hash_test_" + std::to_string(_getpid()));
  std::filesystem::remove_all(g_tmp);
  std::filesystem::create_directories(g_tmp);
  TestSites();
  TestHashBefore();
  TestKeys();
  TestTotal();
  TestNoFileWithoutH();
  TestSelectCycle();
  TestTwoMatches();
  TestWinner();
  TestRaw();
  TestPoke();
  TestPokeNotHashed();
  TestTransitions();
  TestSession();
  TestNotAscending();
  TestEndAfterMatchEnd();
  TestFileReplaced();
  TestGate();
  TestGameSide();
  TestRoundTrip(argc > 1 ? argv[1] : nullptr);
  TestReference();
  TestBetweenSeed();
  TestBetweenFrames();
  TestBetweenFlush();
  TestBetweenSession();
  TestBetweenGameSide();
  TestBetweenNetmatchOnce();
  TestBetweenQuit();
  TestBetweenClock();
  TestOnline();
  TestMaskModel();
  TestWallContact();
  TestRollbackBuffering();
  TestRowsWithoutRollback();
  TestRowsUnderRollback();
  TestSimDesync();
  std::error_code ec;
  std::filesystem::remove_all(g_tmp, ec);
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}

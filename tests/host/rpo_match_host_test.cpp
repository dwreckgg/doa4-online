// Host test for the repeated-input bundle codec (src/retail/rpo_match.h; match-wait plan Task 2: each input datagram
// of a DOA ONLINE room match also carries copies of the last few). Built and run by run_rpo_match_test.bat. Pure: no
// file, no socket, no thread.
//
// Fixtures. MakeInput is a STAND-IN for the game's input builder (sub_8242F368), written from the layout in
// rpo_match.h. No captured datagram exists to check it against, so every check here that builds its input with
// MakeInput is a consistency check between the stand-in and the codec; the plan's Task 8 pair run M1 ran on the layout
// (2026-12-02): it was the first check against the real game. ParseInputReadsFields pins MakeInput's bytes at their
// offsets.
// MakeInput fills the input bytes with byte = frame * 31 + offset, so pieces differ per frame and per offset and a
// swapped length or a wrong span shows. The look-alike refusals are told apart by construction: RefusesBadPrimary has
// the primary bad and every repeat good; RefusesNonInputPiece a good primary and the MIDDLE repeat bad;
// RefusesNestedBundle a good primary and one repeat that is a PackBundle output (it documents the case; the repeat
// ParseInput branch is also killed by RefusesNonInputPiece, so no single mutant is killed by it alone). RefusesCount6
// carries six valid count-1 pieces that the lengths consume exactly (4 + 6 x 55 = 334 bytes), so only the n rule
// refuses it.
//
// Task 3 (arrival table, wait policy, give-up counter, meter line) is tested below the codec's tests: pure values in,
// pure values out, no stand-in involved.

#include "../../src/retail/rpo_match.h"

#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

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

namespace mt = doa4::rpo::match;
using mt::Bytes;

static void PutBE(Bytes& b, size_t at, uint64_t v, int width) {
  for (int i = 0; i < width; ++i) b[at + i] = static_cast<uint8_t>(v >> (8 * (width - 1 - i)));
}

// Stand-in for the game's builder (see the file comment): +0 u16 = 28*count + 23; +2 u8 = 9; +3 u64 match id;
// +11 u16 voice length = 0; +13 u64 sender; +21 u32 frame; +25 count*28 input bytes. Size = 28*count + 25.
static Bytes MakeInput(uint64_t match_id, uint64_t sender, uint32_t frame, int count) {
  Bytes b(static_cast<size_t>(28 * count + 25), 0);
  PutBE(b, 0, static_cast<uint64_t>(28 * count + 23), 2);
  b[2] = 9;
  PutBE(b, 3, match_id, 8);
  PutBE(b, 11, 0, 2);
  PutBE(b, 13, sender, 8);
  PutBE(b, 21, frame, 4);
  for (size_t off = 0; off < static_cast<size_t>(28 * count); ++off)
    b[25 + off] = static_cast<uint8_t>(frame * 31u + off);
  return b;
}

static constexpr uint64_t kMatch = 0x0102030405060708ull;
static constexpr uint64_t kSender = 0x1112131415161718ull;

static Bytes In(uint32_t frame, int count = 1) { return MakeInput(kMatch, kSender, frame, count); }

// A bundle built by hand (no PackBundle), so the refusal fixtures can carry any version, n and pieces.
static Bytes RawBundle(uint8_t version, uint8_t n, const std::vector<Bytes>& pieces) {
  Bytes b = {0xFF, 0xB1, version, n};
  for (const Bytes& p : pieces) {
    b.push_back(static_cast<uint8_t>(p.size() >> 8));
    b.push_back(static_cast<uint8_t>(p.size()));
    b.insert(b.end(), p.begin(), p.end());
  }
  return b;
}

// A good five-piece bundle: primary frame 6, repeats frames 2..5 (oldest first), counts 1, 2, 3, 4 and 1 for the
// primary. Packed by hand so that the refusal tests do not depend on PackBundle.
static std::vector<Bytes> FivePieces() { return {In(6, 1), In(2, 1), In(3, 2), In(4, 3), In(5, 4)}; }

static bool Refused(const Bytes& d) { return !mt::UnpackBundle(d).has_value(); }

// ---- ParseInput ----
static void AcceptsCounts1To4() {
  const size_t sizes[] = {53, 81, 109, 137};
  for (int c = 1; c <= 4; ++c) {
    Bytes b = In(7, c);
    CHECK(b.size() == sizes[c - 1]);
    auto info = mt::ParseInput(b);
    CHECK(info.has_value() && info->frame == 7 && info->sender == kSender && info->match_id == kMatch);
  }
}

static void RefusesCount5() {
  Bytes b = In(7, 5);  // MakeInput writes 28*5 + 23 = 163 and 165 bytes: size == BE16(+0) + 2 still holds
  CHECK(b.size() == 165 && b[0] == 0 && b[1] == 163);
  CHECK(!mt::ParseInput(b).has_value());
}

// +0 not of the form 28*count + 23 (52, 24 bytes past 28 short), with size == +0 + 2 kept, so only the form refuses it.
static void ParseInputRefusesLengthNotOfCountForm() {
  Bytes b = In(7, 1);
  b.push_back(0x5A);  // 54 bytes
  PutBE(b, 0, 52, 2);
  CHECK(b.size() == 54);
  CHECK(!mt::ParseInput(b).has_value());
  Bytes c = In(7, 2);  // 81 bytes; +0 = 79 is the right one
  c.push_back(0x5A);
  PutBE(c, 0, 80, 2);
  CHECK(c.size() == 82);
  CHECK(!mt::ParseInput(c).has_value());
}

static void RefusesInputWithVoice() {
  Bytes b = In(7);
  b[12] = 1;  // BE16(+11) == 1: a reader of the single byte +11 sees 0
  CHECK(!mt::ParseInput(b).has_value());
  Bytes c = In(7);
  c[11] = 1;  // BE16(+11) == 256: a reader of the single byte +12 sees 0
  CHECK(!mt::ParseInput(c).has_value());
}

static void ParseInputReadsFields() {
  Bytes b = MakeInput(0x0102030405060708ull, 0x1112131415161718ull, 0x00ABCDEFu, 1);
  // The stand-in's bytes at the layout's offsets (big-endian).
  CHECK(b[0] == 0x00 && b[1] == 0x33 && b[2] == 9);
  CHECK(b[3] == 0x01 && b[10] == 0x08 && b[11] == 0 && b[12] == 0);
  CHECK(b[13] == 0x11 && b[20] == 0x18);
  CHECK(b[21] == 0x00 && b[22] == 0xAB && b[23] == 0xCD && b[24] == 0xEF);
  auto info = mt::ParseInput(b);
  CHECK(info.has_value() && info->match_id == 0x0102030405060708ull);
  CHECK(info.has_value() && info->sender == 0x1112131415161718ull);
  CHECK(info.has_value() && info->frame == 0x00ABCDEFu);
}

static void ParseInputRefusesControl() {
  const uint32_t frames[] = {0x80000005u, 0xFFFFFFFFu, 0xFFFFFFFEu, 0xFFFFFFFCu};  // the top bit; codes -1, -2, -4
  for (uint32_t f : frames) CHECK(!mt::ParseInput(In(f)).has_value());
}

static void AcceptsFrame7FFFFFFF() {
  auto info = mt::ParseInput(In(0x7FFFFFFFu));
  CHECK(info.has_value() && info->frame == 0x7FFFFFFFu);
}

static void ParseInputRefusesWrongLength() {
  Bytes b52 = In(7);
  b52.pop_back();  // 52 bytes, +0 = 51
  CHECK(b52.size() == 52 && b52[1] == 51);
  CHECK(!mt::ParseInput(b52).has_value());
  Bytes b54 = In(7);
  b54.push_back(0x5A);  // 54 bytes, +0 = 51: past the size floor, so only size == BE16(+0) + 2 refuses it
  CHECK(b54.size() == 54 && b54[1] == 51);
  CHECK(!mt::ParseInput(b54).has_value());
}

// Count 0 (+0 = 23, 25 bytes, size == +0 + 2 kept). Documents a REDUNDANT rule: the size floor (53) refuses it before
// the count check is reached, so removing `count < 1` changes no result (review fix round 1, M3).
static void ParseInputRefusesCount0() {
  Bytes b = In(7, 0);
  CHECK(b.size() == 25 && b[0] == 0 && b[1] == 23 && b[2] == 9);
  CHECK(!mt::ParseInput(b).has_value());
}

// Every truncation is refused without an out-of-range read (rule A4: safe on any size). The hardened runner traps on
// a read past the end, so a weakened floor (for example `d.size() < 3`, which lets a 3-12-byte prefix reach the reads
// of +11/+12) turns this test red. The full input and the full bundle are accepted, so the sweep cannot pass by
// refusing everything (review fix round 1, finding 1).
static void PrefixSweepRefusesEveryTruncation() {
  Bytes in = In(7, 1);
  CHECK(in.size() == 53 && mt::ParseInput(in).has_value());
  for (size_t n = 0; n < in.size(); ++n) {
    std::span<const uint8_t> p(in.data(), n);
    CHECK(!mt::ParseInput(p).has_value());
    CHECK(!mt::IsBundle(p));
  }
  Bytes b = RawBundle(1, 5, FivePieces());
  CHECK(b.size() == 447 && mt::UnpackBundle(b).has_value());
  for (size_t n = 0; n < b.size(); ++n) CHECK(!mt::UnpackBundle(std::span<const uint8_t>(b.data(), n)).has_value());
}

static void ParseInputRefusesOtherType() {
  Bytes b = In(7);
  b[2] = 16;
  CHECK(!mt::ParseInput(b).has_value());
}

static void ParseInputAndIsBundleSafeOnTinyInputs() {
  Bytes full = In(7);
  Bytes prefix24(full.begin(), full.begin() + 24);  // a real input's first 24 bytes: +0 = 51, +2 = 9, the frame cut
  const Bytes tiny[] = {Bytes{}, Bytes{0xFF}, Bytes{0, 0}, prefix24};
  for (const Bytes& t : tiny) {
    CHECK(!mt::ParseInput(t).has_value());
    CHECK(!mt::IsBundle(t));
  }
}

// ---- IsBundle / PackBundle ----
static void PlainInputIsNotBundle() {
  for (int c = 1; c <= 4; ++c) CHECK(!mt::IsBundle(In(7, c)));
}

static void BundleStartsWithMagicAndIsBundle() {
  Bytes p = In(9);
  std::vector<Bytes> reps = {In(8)};
  Bytes b = mt::PackBundle(p, reps);
  CHECK(b.size() == 4 + 2 * (2 + 53));
  CHECK(b.size() >= 4 && b[0] == 0xFF && b[1] == 0xB1 && b[2] == 1 && b[3] == 2);
  CHECK(mt::IsBundle(b));
}

static void IsBundleNearMiss() {
  Bytes b = mt::PackBundle(In(9), std::vector<Bytes>{In(8)});
  Bytes b0 = b;
  if (b0.size() >= 2) b0[1] = 0xB0;
  Bytes b1 = b;
  if (b1.size() >= 2) b1[0] = 0xFE;
  CHECK(mt::IsBundle(b));
  CHECK(!mt::IsBundle(b0));
  CHECK(!mt::IsBundle(b1));
}

static void PrimaryOnlyIsUnchanged() {
  Bytes p = In(9, 3);
  CHECK(mt::PackBundle(p, std::span<const Bytes>{}) == p);
}

static void RoundTripFivePieces() {
  std::vector<Bytes> f = FivePieces();  // primary frame 6; repeats frames 2, 3, 4, 5
  std::vector<Bytes> reps(f.begin() + 1, f.end());
  Bytes b = mt::PackBundle(f[0], reps);
  CHECK(b.size() == 4 + 55 + 55 + 83 + 111 + 139);
  CHECK(b == RawBundle(1, 5, f));  // the wire form: header, then the primary, then the repeats oldest first
  auto u = mt::UnpackBundle(b);
  CHECK(u.has_value() && u->primary == f[0]);
  CHECK(u.has_value() && u->repeats.size() == 4);
  for (size_t i = 0; i < 4; ++i) {
    CHECK(u.has_value() && u->repeats.size() == 4 && u->repeats[i] == f[i + 1]);
    auto info = u.has_value() && u->repeats.size() == 4 ? mt::ParseInput(u->repeats[i]) : std::nullopt;
    CHECK(info.has_value() && info->frame == 2 + i);
  }
}

// ---- UnpackBundle: accepts ----
static void AcceptsBundleOfOne() {
  Bytes p = In(9, 2);
  auto u = mt::UnpackBundle(RawBundle(1, 1, {p}));
  CHECK(u.has_value() && u->primary == p && u->repeats.empty());
}

// ---- UnpackBundle: one refusal per rule ----
static void RefusesTruncatedHeader() {
  CHECK(Refused(Bytes{}));
  CHECK(Refused(Bytes{0xFF}));
  CHECK(Refused(Bytes{0xFF, 0xB1, 0x01}));
}

static void RefusesWrongMagic() {
  CHECK(Refused(In(9)));  // a plain input
  Bytes b = RawBundle(1, 5, FivePieces());
  CHECK(!Refused(b));  // the same bundle with the right magic is accepted
  b[1] = 0xB0;
  CHECK(Refused(b));
}

static void RefusesVersion2() {
  Bytes b = RawBundle(2, 5, FivePieces());
  CHECK(Refused(b));
}

static void RefusesVersion0And255() {
  CHECK(Refused(RawBundle(0, 5, FivePieces())));
  CHECK(Refused(RawBundle(255, 5, FivePieces())));
}

static void RefusesCount0() {
  CHECK(Refused(RawBundle(1, 0, {})));  // exactly 4 bytes: nothing left over, no piece
}

static void RefusesCount6() {
  std::vector<Bytes> six = {In(7), In(2), In(3), In(4), In(5), In(6)};
  Bytes b = RawBundle(1, 6, six);
  CHECK(b.size() == 334);
  CHECK(Refused(b));
}

static void RefusesTrailingByte() {
  Bytes b = RawBundle(1, 5, FivePieces());
  b.push_back(0);
  CHECK(Refused(b));
}

static void RefusesShortPiece() {
  Bytes b = RawBundle(1, 5, FivePieces());
  b.pop_back();  // the last piece's length (53) now runs one byte past the end
  CHECK(Refused(b));
}

static void RefusesTruncatedLengthField() {
  CHECK(Refused(Bytes{0xFF, 0xB1, 0x01, 0x01, 0x00}));  // a valid header and one byte of the first length field
}

static void RefusesRepeatOfOtherSender() {
  std::vector<Bytes> f = FivePieces();
  f[4] = MakeInput(kMatch, kSender + 1, 5, 4);  // the newest repeat: a check of only the first repeat misses it
  CHECK(Refused(RawBundle(1, 5, f)));
}

static void RefusesRepeatOfOtherMatch() {
  std::vector<Bytes> f = FivePieces();
  f[4] = MakeInput(kMatch + 1, kSender, 5, 4);
  CHECK(Refused(RawBundle(1, 5, f)));
}

static void RefusesNestedBundle() {
  std::vector<Bytes> f = FivePieces();
  f[2] = mt::PackBundle(In(3), std::vector<Bytes>{In(1)});
  CHECK(mt::IsBundle(f[2]));
  CHECK(Refused(RawBundle(1, 5, f)));
}

static void RefusesNonInputPiece() {
  std::vector<Bytes> f = FivePieces();
  f[2][2] = 16;  // the MIDDLE repeat (frame 3)
  CHECK(Refused(RawBundle(1, 5, f)));
}

static void RefusesBadPrimary() {
  std::vector<Bytes> f = FivePieces();
  f[0][2] = 16;  // the primary; every repeat good
  CHECK(Refused(RawBundle(1, 5, f)));
}

// ==== Task 3: arrival table, wait policy, give-up counter, meter line ====
// Window edges are written as literals (63, 64), never through a constant of the code under test, so a wrong constant
// cannot move the fixture with it.

static constexpr uint64_t kMatchB = 0x2122232425262728ull;
static constexpr uint64_t kMatchC = 0x3132333435363738ull;
static constexpr uint64_t kSenderB = 0x4142434445464748ull;

static mt::InputInfo Info(uint64_t match_id, uint64_t sender, uint32_t frame) {
  mt::InputInfo i;
  i.match_id = match_id;
  i.sender = sender;
  i.frame = frame;
  return i;
}

// ---- ArrivalTable ----
static void NoteFirstTimeTrueThenFalse() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 10)));
  CHECK(!t.Note(1, Info(kMatch, kSender, 10)));  // a duplicate
  CHECK(t.Has(kMatch, kSender, 10));
  CHECK(t.Note(1, Info(kMatch, kSender, 11)));
  CHECK(!t.Note(1, Info(kMatch, kSender, 10)));  // still a duplicate after the window moved
}

static void HasNeedsMatchAndSender() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 10)));
  CHECK(t.Has(kMatch, kSender, 10));
  CHECK(!t.Has(kMatchB, kSender, 10));  // another match id
  CHECK(!t.Has(kMatch, kSenderB, 10));  // another sender
  CHECK(!t.Has(kMatch, kSender, 11));   // a frame never noted, above the highest
  CHECK(!t.Has(kMatch, kSender, 9));    // a frame never noted, inside the window
}

// A new match id clears the row, and the cleared row has no highest frame (C2): match A frame 100, then match B frame
// 5 is accepted although 5 lies below A's window.
static void NewMatchIdForgetsOldFrames() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 5)));
  CHECK(t.Note(1, Info(kMatchB, kSender, 6)));
  CHECK(!t.Has(kMatchB, kSender, 5));  // frame 5 of match A does not answer for frame 5 of match B
  CHECK(!t.Has(kMatch, kSender, 5));   // nor for match A any more: A is no longer current
  CHECK(t.Has(kMatchB, kSender, 6));
  CHECK(t.Note(1, Info(kMatchB, kSender, 5)));  // B's frame 5 is new
  mt::ArrivalTable u;
  CHECK(u.Note(1, Info(kMatch, kSender, 100)));
  CHECK(u.Note(1, Info(kMatchB, kSender, 5)));
  CHECK(u.Has(kMatchB, kSender, 5));
  CHECK(!u.Has(kMatch, kSender, 100));
  CHECK(!u.Has(kMatchB, kSender, 100));
}

static void LateInputOfReplacedMatchIsIgnored() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 7)));
  CHECK(t.Note(1, Info(kMatchB, kSender, 3)));
  const uint32_t seq = t.LastNoteSeq(kSender);
  CHECK(!t.Note(1, Info(kMatch, kSender, 8)));  // a late input of A
  CHECK(t.Has(kMatchB, kSender, 3));             // B's row intact
  CHECK(!t.Has(kMatch, kSender, 8));
  CHECK(t.LastNoteSeq(kSender) == seq);
  CHECK(!t.Note(1, Info(kMatchB, kSender, 3)));  // B is still current: 3 is a duplicate
}

static void MemberCannotClearAnotherRow() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 10)));
  CHECK(t.Note(2, Info(kMatch, kSenderB, 10)));
  CHECK(t.Note(2, Info(kMatchB, kSenderB, 11)));  // member 2 moves on to match B
  CHECK(t.Has(kMatch, kSender, 10));               // member 1's row still answers
  CHECK(!t.Note(1, Info(kMatch, kSender, 10)));   // and still holds its frame (a duplicate)
  CHECK(t.Note(1, Info(kMatchB, kSender, 11)));   // B is not a replaced id for member 1
}

// Frame 100 then 30 (difference 70): 30 is below the window. Edges: 37 (difference 63) is inside, 36 (64) below.
static void WindowSlides() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 100)));
  CHECK(!t.Note(1, Info(kMatch, kSender, 30)));
  CHECK(!t.Has(kMatch, kSender, 30));
  CHECK(t.Has(kMatch, kSender, 100));
  CHECK(t.Note(1, Info(kMatch, kSender, 37)));
  CHECK(t.Has(kMatch, kSender, 37));
  CHECK(!t.Note(1, Info(kMatch, kSender, 36)));
  CHECK(!t.Has(kMatch, kSender, 36));
}

// Members 101..108 (each its own sender, same number) fill the table, noted in that order.
static int FillEight(mt::ArrivalTable& t) {
  int accepted = 0;
  for (uint32_t m = 101; m <= 108; ++m) accepted += t.Note(m, Info(kMatch, m, 1)) ? 1 : 0;
  return accepted;
}

static int SeenOf(const mt::ArrivalTable& t, uint32_t first, uint32_t last, uint32_t frame) {
  int seen = 0;
  for (uint32_t m = first; m <= last; ++m) seen += t.Has(kMatch, m, frame) ? 1 : 0;
  return seen;
}

// Review fix R-B: a full table evicts the row whose last accepted note is oldest.
static void NinthMemberEvictsStalestRow() {
  mt::ArrivalTable t;
  CHECK(FillEight(t) == 8);
  CHECK(SeenOf(t, 101, 108, 1) == 8);  // precondition: the table is full and every row answers
  CHECK(t.Note(109, Info(kMatch, 109, 1)));
  CHECK(t.Has(kMatch, 109, 1));
  CHECK(!t.Has(kMatch, 101, 1));  // the stalest row (101, noted first) is gone
  CHECK(t.LastNoteSeq(101) == 0);
  CHECK(SeenOf(t, 102, 108, 1) == 7);
  CHECK(t.Note(108, Info(kMatch, 108, 2)));  // an existing row still takes notes
}

// The stalest row is not the first row: 101 notes again, so 102 is evicted.
static void EvictionPicksStalestNotFirst() {
  mt::ArrivalTable t;
  CHECK(FillEight(t) == 8);
  CHECK(t.Note(101, Info(kMatch, 101, 2)));
  CHECK(t.Note(109, Info(kMatch, 109, 1)));
  CHECK(t.Has(kMatch, 101, 1) && t.Has(kMatch, 101, 2));
  CHECK(!t.Has(kMatch, 102, 1));
  CHECK(SeenOf(t, 103, 109, 1) == 7);
}

static void SenderChangeClearsRow() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 100)));
  CHECK(t.Note(1, Info(kMatch, kSenderB, 5)));  // same member, same match, a new sender: a fresh start (C2)
  CHECK(t.Has(kMatch, kSenderB, 5));
  CHECK(!t.Has(kMatch, kSender, 100));
  CHECK(!t.Has(kMatch, kSenderB, 100));  // never merged
  CHECK(t.LastNoteSeq(kSender) == 0);    // the row now belongs to the new sender
}

// 1 then 64 (difference 63): 1 still seen. A fresh table, 1 then 65 (difference 64): the window clears.
static void JumpOf64ClearsWindow() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 1)));
  CHECK(t.Note(1, Info(kMatch, kSender, 64)));
  CHECK(t.Has(kMatch, kSender, 1));
  mt::ArrivalTable u;
  CHECK(u.Note(1, Info(kMatch, kSender, 1)));
  CHECK(u.Note(1, Info(kMatch, kSender, 65)));
  CHECK(!u.Has(kMatch, kSender, 1));
  CHECK(u.Has(kMatch, kSender, 65));
  // Review fix T1: bits above bit 0 must go too. 2, 1, then 66 (a jump of exactly 64): 65 is not seen, then new.
  mt::ArrivalTable v;
  CHECK(v.Note(1, Info(kMatch, kSender, 2)));
  CHECK(v.Note(1, Info(kMatch, kSender, 1)));
  CHECK(v.Note(1, Info(kMatch, kSender, 66)));
  CHECK(!v.Has(kMatch, kSender, 65));
  CHECK(v.Note(1, Info(kMatch, kSender, 65)));
}

// Review fix T5: a frame exactly 64 behind the highest is refused and changes nothing; 63 behind and 1 behind are
// still answered after it. Every shift in rpo_match.cpp is guarded to 0..63 at the shift; a `behind > 64` mutant is
// undefined behaviour, which this test may not see on x64 without a sanitizer.
static void Frame64BehindIsRefused() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 100)));
  CHECK(t.Note(1, Info(kMatch, kSender, 37)));  // 63 behind
  CHECK(t.Note(1, Info(kMatch, kSender, 99)));  // 1 behind
  const uint32_t seq = t.LastNoteSeq(kSender);
  CHECK(!t.Note(1, Info(kMatch, kSender, 36)));  // 64 behind
  CHECK(!t.Has(kMatch, kSender, 36));
  CHECK(t.LastNoteSeq(kSender) == seq);
  CHECK(t.Has(kMatch, kSender, 37) && t.Has(kMatch, kSender, 99) && t.Has(kMatch, kSender, 100));
  CHECK(!t.Has(kMatch, kSender, 38) && !t.Has(kMatch, kSender, 98));
  CHECK(!t.Note(1, Info(kMatch, kSender, 37)));
  CHECK(t.Note(1, Info(kMatch, kSender, 98)));
}

// Review fix T4: Has looks past a row of another match and a row of another sender.
static void HasSkipsRowsOfOtherMatchOrSender() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatchB, kSender, 7)));  // first row: same sender, other match
  CHECK(t.Note(2, Info(kMatch, kSenderB, 7)));  // second row: same match, other sender
  CHECK(t.Note(3, Info(kMatch, kSender, 7)));   // third row: the wanted one
  CHECK(t.Has(kMatch, kSender, 7));
}

static void FrameBelowWindowIsFalseAndHarmless() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 100)));
  CHECK(t.Note(1, Info(kMatch, kSender, 99)));
  const uint32_t seq = t.LastNoteSeq(kSender);
  CHECK(!t.Note(1, Info(kMatch, kSender, 20)));
  CHECK(t.Has(kMatch, kSender, 100) && t.Has(kMatch, kSender, 99));
  CHECK(!t.Has(kMatch, kSender, 20));
  CHECK(t.LastNoteSeq(kSender) == seq);
  CHECK(t.Note(1, Info(kMatch, kSender, 101)));
  CHECK(!t.Note(1, Info(kMatch, kSender, 99)));  // the window was not moved by the refused frame
}

static void ClearKeepsSeqRising() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 1)));
  CHECK(t.Note(1, Info(kMatch, kSender, 2)));
  const uint32_t before = t.LastNoteSeq(kSender);
  CHECK(before > 0);
  t.Clear();
  CHECK(t.LastNoteSeq(kSender) == 0);  // no row
  CHECK(!t.Has(kMatch, kSender, 2));
  CHECK(t.Note(1, Info(kMatch, kSender, 2)));  // the row is gone, so 2 is new again
  CHECK(t.LastNoteSeq(kSender) > before);      // a value handed out before never repeats
}

static void LastNoteSeqRisesOnlyOnNewFrames() {
  mt::ArrivalTable t;
  CHECK(t.LastNoteSeq(kSender) == 0);
  CHECK(t.Note(1, Info(kMatch, kSender, 10)));
  const uint32_t s1 = t.LastNoteSeq(kSender);
  CHECK(s1 > 0);
  CHECK(!t.Note(1, Info(kMatch, kSender, 10)));
  CHECK(t.LastNoteSeq(kSender) == s1);  // a duplicate does not raise it
  CHECK(t.Note(1, Info(kMatch, kSender, 9)));
  const uint32_t s2 = t.LastNoteSeq(kSender);
  CHECK(s2 > s1);  // a late frame that was news raises it
  CHECK(t.Note(2, Info(kMatch, kSenderB, 10)));
  CHECK(t.LastNoteSeq(kSender) == s2);  // another sender's note does not
  CHECK(t.LastNoteSeq(kSenderB) > s2);
}

// 0xFFFFFFFF then 0xFFFFFFF0; 0xFFFFFFC0 (difference 63) inside; 0xFFFFFFBF (difference 64) below, nothing changes.
static void WindowHandlesFramesNearUint32Max() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 0xFFFFFFFFu)));
  CHECK(t.Note(1, Info(kMatch, kSender, 0xFFFFFFF0u)));
  CHECK(t.Note(1, Info(kMatch, kSender, 0xFFFFFFC0u)));
  const uint32_t seq = t.LastNoteSeq(kSender);
  CHECK(!t.Note(1, Info(kMatch, kSender, 0xFFFFFFBFu)));
  CHECK(t.Has(kMatch, kSender, 0xFFFFFFFFu));
  CHECK(t.Has(kMatch, kSender, 0xFFFFFFF0u));
  CHECK(t.Has(kMatch, kSender, 0xFFFFFFC0u));
  CHECK(!t.Has(kMatch, kSender, 0xFFFFFFBFu));
  CHECK(!t.Has(kMatch, kSender, 0u));
  CHECK(t.LastNoteSeq(kSender) == seq);
}

static void LowFrames() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 5)));
  CHECK(t.Note(1, Info(kMatch, kSender, 3)));
  CHECK(!t.Note(1, Info(kMatch, kSender, 3)));
  CHECK(t.Has(kMatch, kSender, 3) && t.Has(kMatch, kSender, 5));
  CHECK(!t.Has(kMatch, kSender, 4));
  CHECK(t.Note(1, Info(kMatch, kSender, 0)));
  mt::ArrivalTable u;
  CHECK(u.Note(1, Info(kMatch, kSender, 0)));  // frame 0 as a first note
  CHECK(u.Has(kMatch, kSender, 0));
}

// C3: id 0 and sender 0 are ordinary values, and "no replaced id yet" is a flag, not the value 0.
static void ZeroIdsAreOrdinary() {
  mt::ArrivalTable t;
  CHECK(t.Note(0, Info(0, 0, 0)));
  CHECK(t.Has(0, 0, 0));
  CHECK(!t.Note(0, Info(0, 0, 0)));
  mt::ArrivalTable u;  // a row that never replaced an id: match id 0 is a new match, not "the replaced one"
  CHECK(u.Note(1, Info(3, kSender, 1)));
  CHECK(u.Note(1, Info(0, kSender, 1)));
  CHECK(u.Has(0, kSender, 1));
  CHECK(!u.Note(1, Info(3, kSender, 2)));  // 3 is now the replaced id
  mt::ArrivalTable v;  // the replaced id is 0: a late 0 is ignored
  CHECK(v.Note(1, Info(0, kSender, 1)));
  CHECK(v.Note(1, Info(7, kSender, 1)));
  CHECK(!v.Note(1, Info(0, kSender, 2)));
  CHECK(v.Has(7, kSender, 1));
}

// C5: two rows claim one sender.
static void LastNoteSeqTwoRowsSameSender() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 1)));
  const uint32_t a = t.LastNoteSeq(kSender);
  CHECK(t.Note(2, Info(kMatch, kSender, 2)));
  const uint32_t b = t.LastNoteSeq(kSender);
  CHECK(b > a);
  CHECK(!t.Note(1, Info(kMatch, kSender, 1)));
  CHECK(t.LastNoteSeq(kSender) == b);  // the largest among the rows, not the last row touched
  CHECK(t.LastNoteSeq(kSenderB) == 0);
  CHECK(t.Note(1, Info(kMatch, kSender, 3)));
  CHECK(t.LastNoteSeq(kSender) > b);
}

// The frame is set only in the SECOND row with that match id and sender.
static void HasAnyRow() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 1)));
  CHECK(t.Note(2, Info(kMatch, kSender, 2)));
  CHECK(t.Has(kMatch, kSender, 2));
  CHECK(t.Has(kMatch, kSender, 1));
}

// C8: a row remembers ONE replaced id. A, B, C, then a late A: taken as a new match (it clears C's window).
static void OnlyOneReplacedIdIsRemembered() {
  mt::ArrivalTable t;
  CHECK(t.Note(1, Info(kMatch, kSender, 1)));
  CHECK(t.Note(1, Info(kMatchB, kSender, 1)));
  CHECK(t.Note(1, Info(kMatchC, kSender, 1)));
  CHECK(!t.Note(1, Info(kMatchB, kSender, 2)));  // B is the replaced id
  CHECK(t.Note(1, Info(kMatch, kSender, 2)));    // A is not remembered: a new match
  CHECK(t.Has(kMatch, kSender, 2));
  CHECK(!t.Has(kMatchC, kSender, 1));
  CHECK(!t.Note(1, Info(kMatchC, kSender, 3)));  // C is now the replaced id
}

// ---- ShouldWait ----
static mt::WaitInputs AllTrue() {
  mt::WaitInputs w;
  w.online_room = true;
  w.in_scope = true;
  w.state = 3;
  w.members = 2;
  w.end_armed = 0;
  w.local_is_member = true;
  w.others_ready = false;
  w.cap_ms = 16;
  return w;
}

static void AllTrueWaits() {
  CHECK(mt::ShouldWait(AllTrue()));
  mt::WaitInputs w = AllTrue();
  w.cap_ms = 1;  // the accept edge of cap_ms > 0
  CHECK(mt::ShouldWait(w));
}

// Review fix S1: every field defaults to false or 0.
static void DefaultWaitInputsDoNotWait() {
  const mt::WaitInputs w;
  CHECK(!w.online_room && !w.in_scope && !w.local_is_member && !w.others_ready);
  CHECK(w.state == 0 && w.members == 0 && w.end_armed == 0 && w.cap_ms == 0);
  CHECK(!mt::ShouldWait(w));
  const mt::MeterSecond m;
  CHECK(mt::MeterLine(m, 0, mt::Scope::kFight) ==
        "match-meter scope=fight delay=0 ticks=0 frames=0 stalls=0 waits=0 wait_us=0 wait_max_us=0 capped=0 late=0 "
        "rep_used=0 bundles_bad=0 gave_up=0 taken=0 t0=0 t1=0 t2=0 s0=0 s1=0 s2=0");
}

static void OnlineRoomOffDoesNotWait() {
  mt::WaitInputs w = AllTrue();
  w.online_room = false;
  CHECK(!mt::ShouldWait(w));
}

static void OutOfScopeDoesNotWait() {
  mt::WaitInputs w = AllTrue();
  w.in_scope = false;
  CHECK(!mt::ShouldWait(w));
}

static void StateOneDoesNotWait() {
  mt::WaitInputs w = AllTrue();
  w.state = 1;
  CHECK(!mt::ShouldWait(w));
}

static void StateNotThreeDoesNotWait() {  // 4 and 0xFFFFFFFF kill `state >= 3` (C1)
  const uint32_t states[] = {0, 2, 4, 0xFFFFFFFFu};
  for (uint32_t s : states) {
    mt::WaitInputs w = AllTrue();
    w.state = s;
    CHECK(!mt::ShouldWait(w));
  }
}

static void ThreeMembersDoNotWait() {
  // 3- and 4-player tag matches now wait and take arrived inputs (2..4 members).
  for (uint32_t m : {3u, 4u}) {
    mt::WaitInputs w = AllTrue();
    w.members = m;
    CHECK(mt::ShouldWait(w));
  }
}

static void MembersNotTwoDoNotWait() {  // <2 or >4 do not wait
  const uint32_t counts[] = {0, 1, 5, 200};
  for (uint32_t m : counts) {
    mt::WaitInputs w = AllTrue();
    w.members = m;
    CHECK(!mt::ShouldWait(w));
  }
}

static void EndArmedDoesNotWait() {
  const uint32_t values[] = {1, 0x100u, 0xFFFFFFFFu};  // 0x100: a reader of the low byte alone sees 0
  for (uint32_t e : values) {
    mt::WaitInputs w = AllTrue();
    w.end_armed = e;
    CHECK(!mt::ShouldWait(w));
  }
}

static void NotMemberDoesNotWait() {
  mt::WaitInputs w = AllTrue();
  w.local_is_member = false;
  CHECK(!mt::ShouldWait(w));
}

static void OthersReadyDoesNotWait() {
  mt::WaitInputs w = AllTrue();
  w.others_ready = true;
  CHECK(!mt::ShouldWait(w));
}

static void CapZeroIsOff() {
  mt::WaitInputs w = AllTrue();
  w.cap_ms = 0;
  CHECK(!mt::ShouldWait(w));
}

static void NegativeCapIsOff() {  // kills `cap_ms != 0`
  mt::WaitInputs w = AllTrue();
  w.cap_ms = -1;
  CHECK(!mt::ShouldWait(w));
}

// ---- GiveUp ----
// Every give-up below happens at a NON-ZERO note sequence (5 or 6), so "remembered 0" cannot pass (C6).
static void CappedWaits(mt::GiveUp& g, int n, uint32_t seq) {
  for (int i = 0; i < n; ++i) g.OnWaitEnd(true, seq);
}

static void GiveUpAfterEightCapped() {
  mt::GiveUp g;
  int armed = 0, just = 0;
  for (int i = 0; i < 7; ++i) {
    armed += g.Armed(5) ? 1 : 0;
    g.OnWaitEnd(true, 5);
    just += g.JustGaveUp() ? 1 : 0;  // false after each of the first 7
  }
  CHECK(armed == 7);
  CHECK(just == 0);
  CHECK(g.Armed(5));
  g.OnWaitEnd(true, 5);  // the 8th
  CHECK(!g.Armed(5));
  CHECK(g.JustGaveUp());
  CHECK(!g.JustGaveUp());  // once
  CHECK(g.Armed(6));       // a Note since: armed again
  CHECK(g.Armed(6));
  CHECK(!g.JustGaveUp());
}

static void UncappedWaitResetsCount() {
  mt::GiveUp g;
  CappedWaits(g, 7, 5);
  g.OnWaitEnd(false, 5);
  CappedWaits(g, 7, 5);
  CHECK(g.Armed(5));
  CHECK(!g.JustGaveUp());
  g.OnWaitEnd(true, 5);  // 8 in a row since the reset
  CHECK(!g.Armed(5));
}

// Review fix R-A: only a frame whose input was there in time (others_ready) resets the count.
static void InTimeFrameResetsCount() {
  mt::GiveUp g;
  CappedWaits(g, 7, 5);
  g.OnFrameWithoutWait(true);
  CappedWaits(g, 7, 5);
  CHECK(g.Armed(5));
  CHECK(!g.JustGaveUp());
  g.OnWaitEnd(true, 5);
  CHECK(!g.Armed(5));
}

static void OutOfScopeFrameDoesNotResetCount() {
  mt::GiveUp g;
  CappedWaits(g, 7, 5);
  g.OnFrameWithoutWait(false);
  CHECK(g.Armed(5));
  g.OnWaitEnd(true, 5);  // the 8th capped wait with no in-time arrival between
  CHECK(!g.Armed(5));
  CHECK(g.JustGaveUp());
}

// A silent peer that makes ShouldWait flicker: wait frames alternate with frames that do not wait for another reason,
// for 1000 frames at one seq. Exactly 8 capped waits happen in total.
static void SilentPeerWithFlickerCostsEightWaits() {
  mt::GiveUp g;
  int waits = 0;
  for (int frame = 0; frame < 1000; ++frame) {
    if (frame % 2 == 0 && g.Armed(5)) {
      g.OnWaitEnd(true, 5);
      ++waits;
    } else {
      g.OnFrameWithoutWait(false);
    }
  }
  CHECK(waits == 8);
}

static void ResetOnNewMatch() {
  mt::GiveUp g;
  CappedWaits(g, 8, 5);
  CHECK(!g.Armed(5));
  g.Reset();
  CHECK(g.Armed(5));
  CHECK(g.Armed(0));
}

static void GiveUpAgainAfterRearm() {
  mt::GiveUp g;
  CappedWaits(g, 8, 5);
  CHECK(g.JustGaveUp());
  CHECK(g.Armed(6));
  CappedWaits(g, 7, 6);
  CHECK(g.Armed(6));
  CHECK(!g.JustGaveUp());
  g.OnWaitEnd(true, 6);
  CHECK(!g.Armed(6));
  CHECK(g.JustGaveUp());
  CHECK(!g.JustGaveUp());
  CHECK(g.Armed(7));
}

static void ArmedWithSameSeqStaysFalse() {
  mt::GiveUp g;
  CappedWaits(g, 8, 5);
  CHECK(!g.Armed(5));
  g.OnFrameWithoutWait(false);  // none of these clears given_up
  CHECK(!g.Armed(5));
  g.OnFrameWithoutWait(true);
  CHECK(!g.Armed(5));
  g.OnWaitEnd(false, 5);
  CHECK(!g.Armed(5));
}

// Review fix T2: once re-armed it stays armed even if the number falls.
static void RearmedStaysArmedWhenSeqFalls() {
  mt::GiveUp g;
  CappedWaits(g, 8, 5);
  CHECK(!g.Armed(5));
  CHECK(g.Armed(6));
  CHECK(g.Armed(5));
}

// Review fix T3: frames without a wait do not consume a pending JustGaveUp.
static void PendingSurvivesFramesWithoutWait() {
  mt::GiveUp g;
  CappedWaits(g, 8, 5);
  g.OnFrameWithoutWait(false);
  g.OnFrameWithoutWait(true);
  CHECK(g.JustGaveUp());
  CHECK(!g.JustGaveUp());
}

static void RearmNeedsGreaterSeq() {
  mt::GiveUp g;
  CappedWaits(g, 8, 5);
  CHECK(!g.Armed(5));
  CHECK(!g.Armed(4));
  CHECK(g.Armed(6));
  CappedWaits(g, 7, 6);
  CHECK(g.Armed(6));  // the count was zeroed at the give-up
  g.OnWaitEnd(true, 6);
  CHECK(!g.Armed(6));
}

static void ArmedDoesNotTouchPending() {
  mt::GiveUp g;
  CappedWaits(g, 8, 5);
  CHECK(!g.Armed(5));
  CHECK(g.Armed(6));
  CHECK(g.JustGaveUp());
  CHECK(!g.JustGaveUp());
}

static void ResetClearsCountAndPending() {
  mt::GiveUp g;
  CappedWaits(g, 5, 5);
  g.Reset();
  CappedWaits(g, 7, 5);
  CHECK(g.Armed(5));  // 7 since the Reset, not 12
  g.OnWaitEnd(true, 5);
  CHECK(!g.Armed(5));
  g.Reset();
  CHECK(!g.JustGaveUp());
  CHECK(g.Armed(0));
}

// ---- MeterLine ----
static mt::MeterSecond Meter(uint32_t ticks, uint32_t frames, uint32_t stalls, uint32_t waits, uint32_t wait_us_total,
                             uint32_t wait_us_max, uint32_t capped, uint32_t late, uint32_t rep_used,
                             uint32_t bundles_bad, uint32_t gave_up) {
  mt::MeterSecond m;
  m.ticks = ticks;
  m.frames = frames;
  m.stalls = stalls;
  m.waits = waits;
  m.wait_us_total = wait_us_total;
  m.wait_us_max = wait_us_max;
  m.capped = capped;
  m.late = late;
  m.rep_used = rep_used;
  m.bundles_bad = bundles_bad;
  m.gave_up = gave_up;
  return m;
}
// Task 8a's fields, on the eleven above: seven more values, all different from each other and from those.
static mt::MeterSecond MeterWithTake() {
  mt::MeterSecond m = Meter(61, 62, 3, 7, 4294967295u, 15999, 5, 9, 11, 13, 2);
  m.taken = 21;
  m.t[0] = 31;
  m.t[1] = 32;
  m.t[2] = 33;
  m.s[0] = 41;
  m.s[1] = 42;
  m.s[2] = 43;
  return m;
}

// Eighteen values all different from each other and from the delay (C9), so two swapped fields show.
static void MeterLineFieldsInOrder() {
  CHECK(mt::MeterLine(MeterWithTake(), 4, mt::Scope::kFight) ==
        "match-meter scope=fight delay=4 ticks=61 frames=62 stalls=3 waits=7 wait_us=4294967295 wait_max_us=15999 "
        "capped=5 late=9 rep_used=11 bundles_bad=13 gave_up=2 taken=21 t0=31 t1=32 t2=33 s0=41 s1=42 s2=43");
  CHECK(mt::MeterLine(Meter(60, 60, 0, 2, 3100, 2000, 0, 0, 1, 0, 0), 4, mt::Scope::kFight) ==
        "match-meter scope=fight delay=4 ticks=60 frames=60 stalls=0 waits=2 wait_us=3100 wait_max_us=2000 capped=0 "
        "late=0 rep_used=1 bundles_bad=0 gave_up=0 taken=0 t0=0 t1=0 t2=0 s0=0 s1=0 s2=0");  // the brief's example (B5)
}

static void MeterLineSelectScope() {
  CHECK(mt::MeterLine(MeterWithTake(), -1, mt::Scope::kSelect) ==
        "match-meter scope=select delay=-1 ticks=61 frames=62 stalls=3 waits=7 wait_us=4294967295 "
        "wait_max_us=15999 capped=5 late=9 rep_used=11 bundles_bad=13 gave_up=2 taken=21 t0=31 t1=32 t2=33 s0=41 s1=42 "
        "s2=43");
}

// ======== Task 5: the frame-top wait's pure parts ========
//
// The netmatch offsets below are literals from the game's step sub_8242F6E0 (generated/default/
// dead_or_alive_4_recomp.11.cpp:18640-19145: `stw r11,14524(r31)`, `lwz r11,14528(r31)`, `lwz r10,14612(r31)`,
// `addi r8,r31,14548`; +0, +4, +8, +24, +64 as the dispatch's D2 gives them), never rpo_match.h's constants, so a wrong
// constant there is a FAIL here.

static constexpr uint64_t kLocal = 0x0A0B0C0D0E0F1011ull;
static constexpr uint64_t kOther = 0x5152535455565758ull;
static constexpr uint64_t kThird = 0x6162636465666768ull;

// A STRICT stand-in for Carrier::InputArrived (the table's Has for the view's match id): true only for a (sender, frame)
// pair the test lists; every call is recorded. Seam: the has_input function ReadWaitInputs takes (the real one reads the
// carrier's arrival table; that wiring is rpo_match_hooks.cpp's, compiled only by the game build).
struct FakeArrivals {
  std::vector<std::pair<uint64_t, uint32_t>> have, calls;
  std::function<bool(uint64_t, uint32_t)> Fn() {
    return [this](uint64_t sender, uint32_t frame) {
      calls.emplace_back(sender, frame);
      for (const auto& p : have) {
        if (p.first == sender && p.second == frame) return true;
      }
      return false;
    };
  }
  bool Asked(uint64_t sender) const {
    for (const auto& c : calls) {
      if (c.first == sender) return true;
    }
    return false;
  }
  bool OnlyFrame(uint32_t frame) const {  // every call asked this frame (true with no call)
    for (const auto& c : calls) {
      if (c.second != frame) return false;
    }
    return true;
  }
};

// Two members, `first` at index 0 and `second` at index 1; state 3, tick 100, so T = 101 and the bits byte is
// bits[101 & 31] = bits[5]; nothing arrived, no bit set.
static mt::NetmatchView TwoMembers(uint64_t first = kLocal, uint64_t second = kOther) {
  mt::NetmatchView v;
  v.state = 3;
  v.members = 2;
  v.match_id = kMatch;
  v.ids[0] = first;
  v.ids[1] = second;
  v.tick = 100;
  return v;
}

static mt::WaitInputs Rwi(const mt::NetmatchView& v, uint64_t local, FakeArrivals& a) {
  return mt::ReadWaitInputs(v, local, true, true, 16, a.Fn());
}

static void OtherMembersBitMeansReady() {
  mt::NetmatchView v = TwoMembers();
  v.bits[5] = 2;  // member 1's bit for T = 101
  FakeArrivals a;
  const mt::WaitInputs w = Rwi(v, kLocal, a);
  CHECK(w.local_is_member && w.others_ready);
  CHECK(a.calls.empty());  // a member whose bit is set is not asked
}

static void TableEntryMeansReady() {
  mt::NetmatchView v = TwoMembers();
  FakeArrivals a;
  a.have = {{kOther, 101}};
  const mt::WaitInputs w = Rwi(v, kLocal, a);
  CHECK(w.local_is_member && w.others_ready);
  CHECK(a.calls.size() == 1 && a.calls[0].first == kOther && a.calls[0].second == 101);
  FakeArrivals near;  // the frames on either side of T are not T's input
  near.have = {{kOther, 100}, {kOther, 102}, {kLocal, 101}};
  CHECK(!Rwi(v, kLocal, near).others_ready);
}

static void NeitherMeansNotReady() {
  mt::NetmatchView v = TwoMembers();
  v.bits[5] = 1;                // the LOCAL member's own bit: says nothing about the other
  v.bits[4] = v.bits[6] = 2;    // the other's bit in the neighbouring ticks' bytes
  FakeArrivals a;
  a.have = {{kOther, 100}, {kOther, 102}};
  const mt::WaitInputs w = Rwi(v, kLocal, a);
  CHECK(w.local_is_member && !w.others_ready);
  CHECK(!a.Asked(kLocal) && a.Asked(kOther) && a.OnlyFrame(101));
}

static void LocalNotInTableIsWatcher() {
  mt::NetmatchView v = TwoMembers(kOther, kThird);
  v.ids[2] = kLocal;  // past the member count: not a member
  v.bits[5] = 3;
  FakeArrivals a;
  a.have = {{kOther, 101}, {kThird, 101}};
  const mt::WaitInputs w = Rwi(v, kLocal, a);
  CHECK(!w.local_is_member && !w.others_ready);
  CHECK(a.calls.empty());
  CHECK(!mt::FindLocal(v, kLocal).is_member);
}

static void TickIsCounterPlusOne() {
  mt::NetmatchView v = TwoMembers();
  v.tick = 31;  // T = 32: bits[0]
  v.bits[0] = 2;
  FakeArrivals a;
  CHECK(Rwi(v, kLocal, a).others_ready && a.calls.empty());
  mt::NetmatchView t = TwoMembers();
  t.tick = 31;
  t.bits[31] = 2;  // the byte of tick 31 itself: not T's
  FakeArrivals b;
  b.have = {{kOther, 31}};
  CHECK(!Rwi(t, kLocal, b).others_ready);
  CHECK(b.calls.size() == 1 && b.OnlyFrame(32));
  FakeArrivals c;
  c.have = {{kOther, 32}};
  CHECK(Rwi(t, kLocal, c).others_ready);
}

static void ThreeMembersReported() {
  mt::NetmatchView v = TwoMembers();
  v.members = 3;
  v.ids[2] = kThird;
  v.bits[5] = 2 | 4;
  FakeArrivals a;
  const mt::WaitInputs w = Rwi(v, kLocal, a);
  CHECK(w.members == 3 && w.local_is_member && w.others_ready && !mt::ShouldWait(w));
  v.bits[5] = 2;  // member 2 missing
  CHECK(!Rwi(v, kLocal, a).others_ready);
  v.members = 200;  // raw, not clamped
  CHECK(Rwi(v, kLocal, a).members == 200);
}

static void BitOfMemberIndexNotOfPosition() {
  mt::NetmatchView v = TwoMembers();  // local is member 0, the other member 1
  v.bits[5] = 1;                      // bit 0 set, bit 1 clear
  FakeArrivals a;
  CHECK(!Rwi(v, kLocal, a).others_ready);
  v.bits[5] = 2;
  CHECK(Rwi(v, kLocal, a).others_ready);
  mt::NetmatchView r = TwoMembers(kOther, kLocal);  // local is member 1, the other member 0
  r.bits[5] = 2;
  CHECK(!Rwi(r, kLocal, a).others_ready);
  r.bits[5] = 1;
  CHECK(Rwi(r, kLocal, a).others_ready);
}

static void TickWrapsToZero() {
  mt::NetmatchView v = TwoMembers();
  v.tick = 0xFFFFFFFFu;  // T = 0: bits[0]
  v.bits[31] = 2;
  FakeArrivals a;
  a.have = {{kOther, 0xFFFFFFFFu}};
  CHECK(!Rwi(v, kLocal, a).others_ready);
  CHECK(a.calls.size() == 1 && a.OnlyFrame(0));
  FakeArrivals b;
  b.have = {{kOther, 0}};
  CHECK(Rwi(v, kLocal, b).others_ready);
  v.bits[0] = 2;
  FakeArrivals c;
  CHECK(Rwi(v, kLocal, c).others_ready && c.calls.empty());
}

static void AllOthersNeededNotAny() {
  mt::NetmatchView v = TwoMembers(kOther, kLocal);  // local index 1
  v.members = 3;
  v.ids[2] = kThird;
  v.bits[5] = 1;  // member 0's bit set, member 2's clear
  FakeArrivals a;
  const mt::WaitInputs w = Rwi(v, kLocal, a);
  CHECK(w.local_is_member && !w.others_ready);
  CHECK(a.Asked(kThird) && !a.Asked(kOther) && !a.Asked(kLocal) && a.OnlyFrame(101));
  FakeArrivals b;
  b.have = {{kThird, 101}};
  CHECK(Rwi(v, kLocal, b).others_ready);
}

static void ZeroLocalIdIsNeverMember() {
  mt::NetmatchView v = TwoMembers(kOther, 0);  // ids[1] == 0 inside the member range
  v.bits[5] = 3;
  FakeArrivals a;
  const mt::WaitInputs w = Rwi(v, 0, a);
  CHECK(!w.local_is_member && !w.others_ready);
  CHECK(!mt::FindLocal(v, 0).is_member);
}

static void OneMemberIsReady() {  // no other member: ready (members <= 1)
  mt::NetmatchView v = TwoMembers();
  v.members = 1;
  FakeArrivals a;
  const mt::WaitInputs w = Rwi(v, kLocal, a);
  CHECK(w.local_is_member && w.others_ready && a.calls.empty());
}

static void ReadWaitInputsCopiesFields() {
  mt::NetmatchView v = TwoMembers();
  v.state = 9;
  v.end_armed = 0x55;
  FakeArrivals a;
  const mt::WaitInputs w = mt::ReadWaitInputs(v, kLocal, false, true, 7, a.Fn());
  CHECK(!w.online_room && w.in_scope && w.cap_ms == 7 && w.state == 9 && w.members == 2 && w.end_armed == 0x55);
  const mt::WaitInputs x = mt::ReadWaitInputs(v, kLocal, true, false, 3, a.Fn());
  CHECK(x.online_room && !x.in_scope && x.cap_ms == 3);
}

static void FindLocalReadsAtMostFourIds() {
  mt::NetmatchView v = TwoMembers(kOther, kThird);
  v.members = 200;
  v.ids[2] = kThird + 1;
  v.ids[3] = kLocal;  // the last id read
  const mt::LocalMember m = mt::FindLocal(v, kLocal);
  CHECK(m.is_member && m.index == 3);
  v.ids[3] = kThird + 2;
  CHECK(!mt::FindLocal(v, kLocal).is_member);
  v.members = 3;  // ids[3] is past the member count
  v.ids[3] = kLocal;
  CHECK(!mt::FindLocal(v, kLocal).is_member);
  v.ids[1] = kLocal;  // the first match wins
  v.ids[2] = kLocal;
  const mt::LocalMember f = mt::FindLocal(v, kLocal);
  CHECK(f.is_member && f.index == 1);
}

// D4: the member loop runs over min(members, 4): with a raw count of 200 and the three other members' bits set, ready
// without asking the table (a loop past 4 would read past ids[3] and ask for a fifth "member"). Killer of the round-1
// survivor `readwait_unclamped` (t5/mut5).
static void ReadWaitInputsReadsAtMostFourIds() {
  mt::NetmatchView v = TwoMembers();
  v.members = 200;
  v.ids[2] = kThird;
  v.ids[3] = kThird + 1;
  v.bits[5] = 2 | 4 | 8;
  FakeArrivals a;
  const mt::WaitInputs w = Rwi(v, kLocal, a);
  CHECK(w.local_is_member && w.others_ready && a.calls.empty() && w.members == 200);
}

// ---- ReadNetmatch ----

static void PutBE32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
  for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (24 - 8 * i));
}
static void PutBE64(std::vector<uint8_t>& b, size_t at, uint64_t v) {
  for (int i = 0; i < 8; ++i) b[at + i] = uint8_t(v >> (56 - 8 * i));
}
// 14616 bytes (the highest byte read is +14615), every byte a pattern value, so a field read from a wrong offset reads
// the pattern, not the value written.
static std::vector<uint8_t> NetmatchBuffer() {
  std::vector<uint8_t> b(14616);
  for (size_t i = 0; i < b.size(); ++i) b[i] = uint8_t(i * 131 + 7);
  return b;
}
static uint64_t IdValue(int i) { return (uint64_t(0xA1A2A3A0u + i) << 32) | (0xB1B2B3B0u + i); }

static void ReadNetmatchDecodesBigEndian() {
  std::vector<uint8_t> b = NetmatchBuffer();
  PutBE32(b, 0, 0x01020304u);
  PutBE32(b, 4, 4);
  PutBE64(b, 8, 0x8899AABB11223344ull);
  for (int i = 0; i < 4; ++i) PutBE64(b, 24 + 8 * i, IdValue(i));
  PutBE32(b, 64, 0xC1C2C3C4u);
  PutBE32(b, 14524, 0xD1D2D3D4u);
  PutBE32(b, 14528, 0xE1E2E3E4u);
  for (int k = 0; k < 32; ++k) b[14548 + k] = uint8_t(0x40 + 3 * k);
  PutBE32(b, 14612, 0xF1F2F3F4u);
  const mt::NetmatchView v = mt::ReadNetmatch(b.data());
  CHECK(v.state == 0x01020304u);
  CHECK(v.members == 4);
  CHECK(v.match_id == 0x8899AABB11223344ull);
  for (int i = 0; i < 4; ++i) CHECK(v.ids[i] == IdValue(i));
  CHECK(v.tick == 0xC1C2C3C4u);
  CHECK(v.stall == 0xD1D2D3D4u);
  CHECK(v.end_armed == 0xE1E2E3E4u);
  bool bits_ok = true;
  for (int k = 0; k < 32; ++k) bits_ok = bits_ok && v.bits[k] == uint8_t(0x40 + 3 * k);
  CHECK(bits_ok);
  CHECK(v.delay == 0xF1F2F3F4u);
}

static void ReadNetmatchReadsAtMostFourIds() {
  std::vector<uint8_t> b = NetmatchBuffer();
  PutBE32(b, 4, 200);
  for (int i = 0; i < 4; ++i) PutBE64(b, 24 + 8 * i, IdValue(i));
  constexpr uint64_t kSentinel = 0x5E5E5E5E5E5E5E5Eull;
  PutBE64(b, 56, kSentinel);  // where a 5th id would be
  const mt::NetmatchView v = mt::ReadNetmatch(b.data());
  CHECK(v.members == 200);
  bool ids_ok = true, no_sentinel = true;
  for (int i = 0; i < 4; ++i) {
    ids_ok = ids_ok && v.ids[i] == IdValue(i);
    no_sentinel = no_sentinel && v.ids[i] != kSentinel;
  }
  CHECK(ids_ok);
  CHECK(no_sentinel);
  CHECK(v.tick == ((uint32_t(b[64]) << 24) | (uint32_t(b[65]) << 16) | (uint32_t(b[66]) << 8) | b[67]));
  PutBE32(b, 4, 2);  // two members: ids[2], ids[3] are not read and stay 0
  const mt::NetmatchView two = mt::ReadNetmatch(b.data());
  CHECK(two.members == 2 && two.ids[0] == IdValue(0) && two.ids[1] == IdValue(1) && two.ids[2] == 0 && two.ids[3] == 0);
}

static void LocalIdAtBounds() {  // the 8 bytes at p + 4336 must end at or below 2^32 (F12)
  CHECK(!mt::LocalIdAt(0).has_value());
  CHECK(mt::LocalIdAt(1) == std::optional<uint32_t>(4337u));
  CHECK(mt::LocalIdAt(0x80000000u) == std::optional<uint32_t>(0x800010F0u));
  CHECK(mt::LocalIdAt(0xFFFFFFFFu - 4343) == std::optional<uint32_t>(0xFFFFFFF8u));  // the last accepted p
  CHECK(!mt::LocalIdAt(0xFFFFFFFFu - 4342).has_value());                           // the first refused
  CHECK(!mt::LocalIdAt(0xFFFFFFFFu).has_value());
}

// ---- WaitForOthers: a fake clock; the fake wait advances it by `step` ----

struct FakeClock {
  int64_t t = 5000;  // entry time (not 0: waited is "now - entry", not "now")
  int64_t step = 0;
  bool wait_returns = true;
  int waits = 0;
  bool runaway = false;  // the wait was called more than 1000 times: a FAIL, and the loop is stopped
  std::function<bool()> ready = [] { return false; };
  std::vector<int64_t> remaining;
};
static mt::WaitResult RunWait(FakeClock& c, int cap_ms) {
  return mt::WaitForOthers(
      cap_ms, [&c] { return c.t; }, [&c] { return c.runaway || c.ready(); },
      [&c](int64_t rem) {
        c.remaining.push_back(rem);
        if (++c.waits > 1000) {
          c.runaway = true;
          return false;
        }
        c.t += c.step;
        return c.wait_returns;
      });
}

static void WaitEndsWhenReady() {
  FakeClock c;
  c.step = 3000;
  c.ready = [&c] { return c.waits >= 2; };
  const mt::WaitResult r = RunWait(c, 16);
  CHECK(!c.runaway);
  CHECK(!r.hit_cap && r.waited_us == 6000 && c.waits == 2);
  CHECK(c.remaining.size() == 2 && c.remaining[0] == 16000 && c.remaining[1] == 13000);
}

static void WaitStopsAtCap() {
  FakeClock c;
  c.step = 3000;
  const mt::WaitResult r = RunWait(c, 16);
  CHECK(!c.runaway);
  CHECK(r.hit_cap && r.waited_us >= 16000);
  CHECK(c.waits == 6 && r.waited_us == 18000);  // 16000 / 3000 rounded up: the 6th wait passes the deadline
}

static void WaitDeadlineFixedAtStart() {
  FakeClock c;
  c.step = 100;
  c.wait_returns = false;  // returns early each time, "nothing came" (a hint only)
  const mt::WaitResult r = RunWait(c, 16);
  CHECK(!c.runaway);
  CHECK(r.hit_cap && r.waited_us == 16000 && c.waits == 160);
}

static void WaitReadyAtEntryNoWait() {
  FakeClock c;
  c.step = 3000;
  c.ready = [] { return true; };
  const mt::WaitResult r = RunWait(c, 16);
  CHECK(!r.hit_cap && r.waited_us == 0 && c.waits == 0);
}

static void WaitCapZeroOrNegativeNoWait() {
  for (int cap : {0, -1}) {
    FakeClock c;
    c.step = 3000;
    const mt::WaitResult r = RunWait(c, cap);
    CHECK(!r.hit_cap && r.waited_us == 0 && c.waits == 0);
  }
}

static void WaitRemainingZeroIsCapped() {
  FakeClock c;
  c.step = 4000;  // the 4th wait lands exactly on the deadline
  const mt::WaitResult r = RunWait(c, 16);
  CHECK(!c.runaway);
  CHECK(r.hit_cap && r.waited_us == 16000 && c.waits == 4);
}

static void WaitReadyAtDeadlineNotCapped() {
  FakeClock c;
  c.step = 4000;
  c.ready = [&c] { return c.t >= 5000 + 16000; };  // ready on the check made exactly at the deadline
  const mt::WaitResult r = RunWait(c, 16);
  CHECK(!c.runaway);
  CHECK(!r.hit_cap && r.waited_us == 16000 && c.waits == 4);
}

static void WaitedNeverNegative() {
  FakeClock c;
  c.step = -1000;  // a clock that went back
  c.ready = [&c] { return c.waits >= 1; };
  const mt::WaitResult r = RunWait(c, 16);
  CHECK(!r.hit_cap && r.waited_us == 0 && c.waits == 1);
}

// ---- ScopeLatch ----

static void StepNotCalledLastFrameIsOutOfScope() {
  for (int scope : {0, 1}) {
    mt::ScopeLatch l;
    l.OnStep(true);
    CHECK(l.TakeForFrame(scope));
    CHECK(!l.TakeForFrame(scope));  // no step since: out of scope at either scope (scope 1 needs "ran" too)
  }
  mt::ScopeLatch never;
  CHECK(!never.TakeForFrame(1) && !never.TakeForFrame(0));
}

static void SelectCallerOutOfScopeAtZero() {
  mt::ScopeLatch l;
  l.OnStep(false);
  CHECK(!l.TakeForFrame(0));
  CHECK(!l.LastTakeWasFight());
}

static void SelectCallerInScopeAtOne() {
  mt::ScopeLatch l;
  l.OnStep(false);
  CHECK(l.TakeForFrame(1));
  CHECK(!l.LastTakeWasFight());
  l.OnStep(true);
  CHECK(l.TakeForFrame(1));
  CHECK(l.LastTakeWasFight());
}

static void TakeClears() {
  for (int scope : {0, 1}) {
    mt::ScopeLatch l;
    l.OnStep(true);
    CHECK(l.TakeForFrame(scope) && l.LastTakeWasFight());
    CHECK(!l.TakeForFrame(scope) && !l.LastTakeWasFight());  // ran and fight seen both cleared
  }
  mt::ScopeLatch s;  // a fight frame, then a select-only frame at scope 0: the fight mark is gone
  s.OnStep(true);
  CHECK(s.TakeForFrame(0));
  s.OnStep(false);
  CHECK(!s.TakeForFrame(0));
}

static void TwoStepsInOneFrameEitherFight() {
  mt::ScopeLatch l;
  l.OnStep(false);
  l.OnStep(true);
  CHECK(l.TakeForFrame(0) && l.LastTakeWasFight());
  l.OnStep(true);
  l.OnStep(false);  // a later select step does not undo the fight
  CHECK(l.TakeForFrame(0) && l.LastTakeWasFight());
}

// ---- log texts, tick delta, cvar clamps, the watches ----

static void RoleLineMemberAndWatcher() {
  CHECK(mt::RoleLine(mt::LocalMember{true, 1}, 2, true) == "match-wait role member=1 of 2 xuid_match=1");
  CHECK(mt::RoleLine(mt::LocalMember{true, 0}, 2, false) == "match-wait role member=0 of 2 xuid_match=0");
  CHECK(mt::RoleLine(mt::LocalMember{false, 0}, 3, false) == "match-wait role watcher of 3 xuid_match=0");
  CHECK(mt::RoleLine(mt::LocalMember{false, 0}, 200, true) == "match-wait role watcher of 200 xuid_match=1");
}

static void GaveUpLineText() {
  CHECK(mt::GaveUpLine(4097) == "match-wait gave up after 8 capped, tick 4097");
  CHECK(mt::GaveUpLine(0) == "match-wait gave up after 8 capped, tick 0");
}

static void TickDeltaCountsAdvance() {
  CHECK(mt::StepTickDelta(kMatch, kMatch, 100, 103) == 3);
  CHECK(mt::StepTickDelta(kMatch, kMatch, 100, 100) == 0);
  CHECK(mt::StepTickDelta(kMatch, kMatch, 0, 0xFFFFFFFFu) == 0xFFFFFFFFu);
  CHECK(mt::StepTickDelta(0, 0, 7, 8) == 1);
}

static void TickDeltaZeroOnNewMatch() {
  CHECK(mt::StepTickDelta(kMatch, kMatchB, 100, 103) == 0);
  CHECK(mt::StepTickDelta(kMatch, 0, 0, 5) == 0);
}

static void TickDeltaZeroWhenTickFalls() {
  CHECK(mt::StepTickDelta(kMatch, kMatch, 100, 99) == 0);
  CHECK(mt::StepTickDelta(kMatch, kMatch, 0xFFFFFFFFu, 0) == 0);
}

static void ClampsCvarValues() {
  CHECK(mt::ClampMatchWaitMs(-1) == 0 && mt::ClampMatchWaitMs(0) == 0 && mt::ClampMatchWaitMs(16) == 16 &&
        mt::ClampMatchWaitMs(17) == 16 && mt::ClampMatchWaitMs(INT_MAX) == 16 && mt::ClampMatchWaitMs(INT_MIN) == 0 &&
        mt::ClampMatchWaitMs(9) == 9);
  CHECK(mt::ClampMatchRepeats(-1) == 0 && mt::ClampMatchRepeats(0) == 0 && mt::ClampMatchRepeats(4) == 4 &&
        mt::ClampMatchRepeats(5) == 4 && mt::ClampMatchRepeats(INT_MAX) == 4 && mt::ClampMatchRepeats(INT_MIN) == 0 &&
        mt::ClampMatchRepeats(2) == 2);
  CHECK(mt::ClampMatchScope(-1) == 0 && mt::ClampMatchScope(0) == 0 && mt::ClampMatchScope(1) == 1 &&
        mt::ClampMatchScope(2) == 1 && mt::ClampMatchScope(INT_MAX) == 1 && mt::ClampMatchScope(INT_MIN) == 0);
}

static void MatchIdWatchSeesEveryChange() {
  mt::MatchIdWatch w;
  CHECK(w.Changed(0));  // the first call, id 0 included
  CHECK(!w.Changed(0));
  CHECK(w.Changed(kMatch));
  CHECK(!w.Changed(kMatch));
  CHECK(w.Changed(0));  // back to 0 is a change
  CHECK(w.Changed(kMatchB));
  mt::MatchIdWatch x;
  CHECK(x.Changed(kMatch) && !x.Changed(kMatch));
}

static void RoleOncePerMatchAtState3() {
  mt::RoleOnce r;
  CHECK(!r.Due(0, 1));  // not running yet
  CHECK(r.Due(0, 3));   // id 0 is an ordinary id
  CHECK(!r.Due(0, 3));
  CHECK(!r.Due(0, 1) && !r.Due(0, 3));
  CHECK(!r.Due(kMatch, 2));
  CHECK(r.Due(kMatch, 3));
  CHECK(!r.Due(kMatch, 3));
  CHECK(r.Due(kMatchB, 3));
}

static void MeterWindowOncePerSecond() {
  mt::MeterWindow m;
  m.Start(1000);
  CHECK(!m.Due(1000 + 999999));
  CHECK(m.Due(1000 + 1000000));  // the last refused and the first accepted
  CHECK(!m.Due(1000 + 1000001));
  CHECK(!m.Due(1000 + 1999999));
  CHECK(m.Due(1000 + 2000000));
  CHECK(m.Due(1000 + 5500000));   // a 3.5-second gap: one true...
  CHECK(!m.Due(1000 + 5500001));  // ...and it restarts from that call, not from the missed seconds
  CHECK(!m.Due(1000 + 6499999));
  CHECK(m.Due(1000 + 6500000));
  mt::MeterWindow s;
  s.Start(-5000000);  // any clock origin
  CHECK(!s.Due(-4000001) && s.Due(-4000000));
}

// ---- FrameWait: the per-frame give-up wiring (fix round 2, ruling P5-11) ----
// Expected values come from the GiveUp contract in rpo_match.h (kGiveUpAfter = 8 capped waits; a re-arm needs the OTHER
// member's LastInputSeq to rise; only an in-time frame or an uncapped wait resets the count), not from FrameWait.
// FakeSeq answers each sender's sequence number from a list the test sets and records every id it was asked; FakeRun
// stands in for the wait (WaitForOthers in the hook) and returns the WaitResult the test chose, counting its calls.
struct FakeSeq {
  std::vector<std::pair<uint64_t, uint32_t>> seq;  // sender -> value; a sender not listed answers 0
  std::vector<uint64_t> asked;
  void Set(uint64_t sender, uint32_t value) {
    for (auto& s : seq) {
      if (s.first == sender) {
        s.second = value;
        return;
      }
    }
    seq.push_back({sender, value});
  }
  std::function<uint32_t(uint64_t)> Fn() {
    return [this](uint64_t sender) {
      asked.push_back(sender);
      for (const auto& s : seq) {
        if (s.first == sender) return s.second;
      }
      return uint32_t(0);
    };
  }
};
struct FakeRun {
  mt::WaitResult result;
  int calls = 0;
  std::function<mt::WaitResult()> Fn() {
    return [this] {
      ++calls;
      return result;
    };
  }
};

// A frame that waits (every ShouldWait term true), and the two-member view with the local fighter at `local_first` ?
// index 0 : index 1.
static mt::WaitInputs WaitingFrame() { return AllTrue(); }
static mt::NetmatchView LocalAt(bool local_first) {
  return local_first ? TwoMembers(kLocal, kOther) : TwoMembers(kOther, kLocal);
}

// One FrameWait call with the fakes.
static mt::FrameWaitOut Fw(const mt::WaitInputs& w, const mt::NetmatchView& v, mt::GiveUp& g, FakeSeq& s, FakeRun& r) {
  return mt::FrameWait(w, v, mt::FindLocal(v, kLocal), g, s.Fn(), r.Fn());
}

static void FrameWaitAsksOtherMembersSeq() {
  for (const bool first : {true, false}) {
    const mt::NetmatchView v = LocalAt(first);
    CHECK(mt::FindLocal(v, kLocal).is_member && mt::FindLocal(v, kLocal).index == (first ? 0u : 1u));  // precondition
    mt::GiveUp g;
    FakeSeq s;
    s.Set(kLocal, 9);
    s.Set(kOther, 3);
    FakeRun r;
    r.result.hit_cap = false;
    r.result.waited_us = 1234;
    const mt::FrameWaitOut o = Fw(WaitingFrame(), v, g, s, r);
    CHECK(s.asked.size() == 1 && s.asked[0] == kOther);  // the other one, asked once
    CHECK(r.calls == 1);
    CHECK(o.waited && !o.hit_cap && !o.gave_up && o.waited_us == 1234);
    FakeRun capped;
    capped.result.hit_cap = true;
    capped.result.waited_us = 16000;
    const mt::FrameWaitOut c = Fw(WaitingFrame(), v, g, s, capped);
    CHECK(s.asked.size() == 2 && s.asked[1] == kOther);
    CHECK(capped.calls == 1 && c.waited && c.hit_cap && !c.gave_up && c.waited_us == 16000);
  }
}

// 8 capped waits at the other's seq 5: the give-up comes on the 8th and nowhere else.
static void GiveUpAtSeq5(mt::GiveUp& g, FakeSeq& s, FakeRun& r, const mt::NetmatchView& v, int& gave_up_at) {
  gave_up_at = -1;
  for (int i = 0; i < 8; ++i) {
    const mt::FrameWaitOut o = Fw(WaitingFrame(), v, g, s, r);
    if (o.gave_up) gave_up_at = gave_up_at == -1 ? i : -2;  // -2: more than one give-up
  }
}

static void FrameWaitRearmsWhenOtherSeqRises() {
  const mt::NetmatchView v = LocalAt(true);
  mt::GiveUp g;
  FakeSeq s;
  s.Set(kLocal, 5);
  s.Set(kOther, 5);
  FakeRun r;
  r.result.hit_cap = true;
  r.result.waited_us = 16000;
  int at = 0;
  GiveUpAtSeq5(g, s, r, v, at);
  CHECK(at == 7);  // the 8th capped wait
  CHECK(r.calls == 8);
  for (int i = 0; i < 3; ++i) {  // same seq: given up, no wait
    const mt::FrameWaitOut o = Fw(WaitingFrame(), v, g, s, r);
    CHECK(!o.waited && !o.hit_cap && !o.gave_up && o.waited_us == 0);
  }
  CHECK(r.calls == 8);
  s.Set(kOther, 6);  // the other fighter delivered something new
  const mt::FrameWaitOut o = Fw(WaitingFrame(), v, g, s, r);
  CHECK(o.waited && o.hit_cap && !o.gave_up);
  CHECK(r.calls == 9);
}

static void FrameWaitOwnSeqDoesNotRearm() {
  const mt::NetmatchView v = LocalAt(false);  // local index 1: the other is ids[0]
  mt::GiveUp g;
  FakeSeq s;
  s.Set(kLocal, 5);
  s.Set(kOther, 5);
  FakeRun r;
  r.result.hit_cap = true;
  int at = 0;
  GiveUpAtSeq5(g, s, r, v, at);
  CHECK(at == 7);
  s.Set(kLocal, 6);  // only our OWN id's seq rises
  CHECK(!Fw(WaitingFrame(), v, g, s, r).waited);
  s.Set(kLocal, 7);
  CHECK(!Fw(WaitingFrame(), v, g, s, r).waited);
  CHECK(r.calls == 8);
  s.Set(kOther, 6);  // control: the other's rise re-arms in this same fixture
  CHECK(Fw(WaitingFrame(), v, g, s, r).waited);
  CHECK(r.calls == 9);
}

static void FrameWaitFlickerStillGivesUp() {
  const mt::NetmatchView v = LocalAt(true);
  mt::GiveUp g;
  FakeSeq s;
  s.Set(kOther, 5);
  FakeRun r;
  r.result.hit_cap = true;
  mt::WaitInputs off = WaitingFrame();
  off.in_scope = false;  // ShouldWait false for another reason; the input is still missing
  CHECK(!mt::ShouldWait(off) && !off.others_ready);  // precondition
  int gave_up_at = -1, non_wait_waited = 0;
  for (int i = 0; i < 8; ++i) {
    if (Fw(WaitingFrame(), v, g, s, r).gave_up && gave_up_at == -1) gave_up_at = i;
    non_wait_waited += Fw(off, v, g, s, r).waited ? 1 : 0;
  }
  CHECK(gave_up_at == 7);  // after 8 capped waits, the flicker frames between them reset nothing
  CHECK(non_wait_waited == 0);
  CHECK(r.calls == 8);
  CHECK(!Fw(WaitingFrame(), v, g, s, r).waited);  // given up
}

static void FrameWaitInTimeArrivalResets() {
  const mt::NetmatchView v = LocalAt(true);
  mt::GiveUp g;
  FakeSeq s;
  s.Set(kOther, 5);
  FakeRun r;
  r.result.hit_cap = true;
  mt::WaitInputs ready = WaitingFrame();
  ready.others_ready = true;  // the input was there in time: no wait
  CHECK(!mt::ShouldWait(ready));  // precondition
  int gave_up = 0;
  for (int i = 0; i < 7; ++i) gave_up += Fw(WaitingFrame(), v, g, s, r).gave_up ? 1 : 0;
  CHECK(!Fw(ready, v, g, s, r).waited);
  for (int i = 0; i < 7; ++i) gave_up += Fw(WaitingFrame(), v, g, s, r).gave_up ? 1 : 0;
  CHECK(gave_up == 0);  // 7 + 7 with the in-time frame between: no give-up
  CHECK(r.calls == 14);
  CHECK(Fw(WaitingFrame(), v, g, s, r).gave_up);  // control: the 8th since the reset gives up
}

static void FrameWaitNoSeqReadWithoutTwoMembers() {
  mt::NetmatchView five = TwoMembers(kLocal, kOther);
  five.members = 5;
  mt::NetmatchView watcher = TwoMembers(kOther, kThird);  // the local id is not in the view
  CHECK(mt::FindLocal(five, kLocal).is_member && !mt::FindLocal(watcher, kLocal).is_member);  // precondition
  for (const mt::NetmatchView* v : {&five, &watcher}) {
    mt::GiveUp g;
    FakeSeq s;
    s.Set(kOther, 5);
    FakeRun r;
    r.result.hit_cap = true;
    mt::WaitInputs w = WaitingFrame();
    w.members = v->members;
    w.local_is_member = mt::FindLocal(*v, kLocal).is_member;
    CHECK(!mt::ShouldWait(w));  // precondition
    const mt::FrameWaitOut o = Fw(w, *v, g, s, r);
    CHECK(s.asked.empty());
    CHECK(r.calls == 0);
    CHECK(!o.waited && !o.hit_cap && !o.gave_up && o.waited_us == 0);
  }
  // 3-player tag: waits and reads both remote members' seqs
  {
    mt::NetmatchView three = TwoMembers(kLocal, kOther);
    three.members = 3;
    three.ids[2] = kThird;
    mt::GiveUp g;
    FakeSeq s;
    s.Set(kOther, 3);
    s.Set(kThird, 4);
    FakeRun r;
    mt::WaitInputs w = WaitingFrame();
    w.members = 3;
    CHECK(mt::ShouldWait(w));
    const mt::FrameWaitOut o = Fw(w, three, g, s, r);
    CHECK(o.waited && s.asked.size() == 2 && r.calls == 1);
  }
}

// Fix round 2's "Armed before ShouldWait" mutant: Armed must not run on a frame that does not wait (rpo_match.h's
// GiveUp contract). It shows only when the other's seq rises on such a frame and then falls (its row evicted or the
// table cleared, LastInputSeq answering 0) before the next frame that waits: the give-up must still hold there.
static void FrameWaitNoRearmOnFrameThatDoesNotWait() {
  const mt::NetmatchView v = LocalAt(true);
  mt::GiveUp g;
  FakeSeq s;
  s.Set(kOther, 5);
  FakeRun r;
  r.result.hit_cap = true;
  int at = 0;
  GiveUpAtSeq5(g, s, r, v, at);
  CHECK(at == 7);
  mt::WaitInputs off = WaitingFrame();
  off.in_scope = false;
  s.Set(kOther, 6);  // news, on a frame that does not wait
  CHECK(!Fw(off, v, g, s, r).waited);
  s.Set(kOther, 0);  // the row is gone before the next frame that could wait
  CHECK(!Fw(WaitingFrame(), v, g, s, r).waited);
  CHECK(r.calls == 8);
}

// ======== Task 7: the guard against inputs from outside the match table ========
//
// Every expected value is one of the rules 1-8 of rpo_match.h GameMayTake or the RecvGuarded / GuardLine rules there,
// written down before the code. Every frame is explicit. The out-of-range rows (members above 4, sizes 0 to 2) are read
// by the runner's hardening and UB traps: keep them on.

// A view whose four ids are ALL set (IdValue(0..3)) whatever `members` says, so an id past `members` is a live wrong
// answer. ReadNetmatch leaves those 0; GameMayTake must not depend on that.
static mt::NetmatchView FourIds(uint32_t members) {
  mt::NetmatchView v;
  v.state = 3;
  v.members = members;
  v.match_id = kMatch;
  for (int i = 0; i < 4; ++i) v.ids[i] = IdValue(i);
  v.tick = 100;
  return v;
}

static bool Takes(const Bytes& d, const mt::NetmatchView& v) { return mt::GameMayTake(d, v); }
static Bytes From(uint64_t sender, uint32_t frame = 101, int count = 1) {
  return MakeInput(kMatch, sender, frame, count);
}

// Excludes: only ids[0] compared; the match id or the tick read (F1); a count other than 1 refused; a loop that stops
// before the last member.
static void MemberInputPasses() {
  for (int c = 1; c <= 4; ++c) {
    CHECK(Takes(From(kLocal, 101, c), TwoMembers()));
    CHECK(Takes(From(kOther, 101, c), TwoMembers()));
  }
  CHECK(Takes(From(IdValue(3)), FourIds(4)));
  CHECK(Takes(From(IdValue(2)), FourIds(3)));
  CHECK(Takes(MakeInput(kMatch + 1, kOther, 101, 1), TwoMembers()));
  CHECK(Takes(From(kOther, 0), TwoMembers()));
  CHECK(Takes(From(kOther, 0x7FFFFFFFu), TwoMembers()));
  CHECK(Takes(From(kOther, 100000), TwoMembers()));
}

// Excludes: no sender check; a compare of only some of the sender's bytes (a 32-bit half, a byte); ids past `members`
// counted (`<=`, all four, the zero-filled ones); sender 0 special-cased either way; members 0 = "pass everything".
static void NonMemberInputRefused() {
  CHECK(!Takes(From(kThird, 101), TwoMembers()));
  CHECK(!Takes(From(kThird, 0), TwoMembers()));
  CHECK(!Takes(From(kThird, 0x7FFFFFFFu), TwoMembers()));
  for (int k = 0; k <= 7; ++k) {  // rule 8: a sender one byte away from an id is not that id, whichever byte
    CHECK(!Takes(From(kLocal ^ (0x01ull << (8 * k)), 101), TwoMembers()));
    CHECK(!Takes(From(kOther ^ (0x80ull << (8 * k)), 101), TwoMembers()));
  }
  CHECK(Takes(From(IdValue(0), 101), FourIds(1)));
  CHECK(!Takes(From(IdValue(1), 101), FourIds(1)));
  CHECK(!Takes(From(IdValue(3), 101), FourIds(3)));
  CHECK(!Takes(From(IdValue(0), 101), FourIds(0)));
  CHECK(!Takes(From(0, 101), TwoMembers()));  // ids[2] and ids[3] are 0 here, past `members`
  CHECK(!Takes(From(0, 101), FourIds(0)));
  CHECK(Takes(From(0, 101), TwoMembers(kLocal, 0)));  // an id inside the range is 0: no special case
}

// Excludes: a predicate that passes everything while no match runs (state != 3), or refuses everything then.
static void IdleStateRefusesNonMember() {
  for (uint32_t state = 0; state <= 3; ++state) {
    mt::NetmatchView v = TwoMembers();
    v.state = state;
    CHECK(!Takes(From(kThird, 101), v));
    CHECK(Takes(From(kOther, 101), v));
  }
}

// The five wrong lengths, each with the top bit of its frame (101) clear: 52 bytes, 54 bytes, a voice length, count 5,
// count 0 (exactly 25 bytes, so only rule 7 refuses a member's).
static std::vector<Bytes> WrongLengths(uint64_t sender) {
  Bytes b52 = From(sender, 101);
  b52.pop_back();
  Bytes b54 = From(sender, 101);
  b54.push_back(0x5A);
  Bytes voice = From(sender, 101);
  voice[12] = 1;
  return {b52, b54, voice, From(sender, 101, 5), From(sender, 101, 0)};
}
static void WrongLengthsAreAsMeant() {  // the fixture's precondition
  const std::vector<Bytes> all = WrongLengths(kOther);
  const size_t sizes[] = {52, 54, 53, 165, 25};
  CHECK(all.size() == 5);
  for (size_t i = 0; i < 5; ++i) CHECK(all[i].size() == sizes[i] && all[i][2] == 9 && (all[i][21] & 0x80) == 0);
}

// Excludes: a hole the length opens (an input ParseInput refuses handed on unchecked).
static void NonMemberInputOfWrongLengthRefused() {
  for (const Bytes& d : WrongLengths(kThird)) CHECK(!Takes(d, TwoMembers()));
}

// Excludes: rule 7 skipped (the sender alone decides).
static void MemberInputOfWrongLengthRefused() {
  for (const Bytes& d : WrongLengths(kOther)) CHECK(!Takes(d, TwoMembers()));
}

// Excludes: the top bit not read, read at another place, compared with one code, or read after the ParseInput or the
// sender rule. The start control's word (0xFFFFFFFF) was in this list until Task 7b: IllegalStartRefused has it now.
static void ControlFromAnyonePasses() {
  const uint32_t words[] = {0x80000000u, 0xFFFFFFFCu};
  for (uint32_t w : words) {
    for (int count = 0; count <= 1; ++count) {  // 25 and 53 bytes
      CHECK(Takes(From(kThird, w, count), TwoMembers()));
      CHECK(Takes(From(kThird, w, count), FourIds(0)));
      CHECK(Takes(From(kOther, w, count), TwoMembers()));
    }
  }
}

// Excludes: other types judged (`< 9`, `> 9`, any nonzero, no type check). 8 and 10 sit beside 9.
// Since Task 7b type 8 IS judged: its row passes because From(kThird, 101) has byte +21 == 0 (the subtype is not 1).
static void NonType9Passes() {
  const uint8_t types[] = {8, 10, 0, 255};
  for (uint8_t t : types) {
    Bytes d = From(kThird, 101);
    d[2] = t;
    CHECK(Takes(d, TwoMembers()));
  }
  CHECK(Takes(RawBundle(1, 5, FivePieces()), TwoMembers()));
}

// Excludes: a short datagram of another type refused; byte +2 read where there is none (the runner traps). Every byte
// but +2 is 9, so a type read at another place shows.
// Since Task 7b the type-8 rows pass by rule 2's size test (LegalReady judges none under 26 bytes).
static void ShortDatagramPasses() {
  for (size_t n = 0; n <= 24; ++n) {
    Bytes d(n, 9);
    if (n > 2) d[2] = 8;
    CHECK(Takes(d, TwoMembers()));
  }
}

// Excludes (D1, ruling P7-2): a type-9 under 25 bytes handed on, for a member or for a set byte at +21; and the edge's
// two off-by-ones (24 refused, 25 a control and passed).
static void ShortType9Refused() {
  const Bytes full = From(kOther, 101);
  for (size_t n = 3; n <= 24; ++n) {
    Bytes d(full.begin(), full.begin() + n);
    CHECK(!Takes(d, TwoMembers()));
    if (n > 21) {
      d[21] = 0xFF;
      CHECK(!Takes(d, TwoMembers()));
    }
  }
  const Bytes edge = From(kThird, 0x80000000u, 0);
  CHECK(edge.size() == 25 && Takes(edge, TwoMembers()));
}

// Excludes: `members` used raw as the loop's bound (an index past ids: the runner traps), or a count above 4 refused.
static void MembersAboveFourReadsFour() {
  const uint32_t counts[] = {5, 0xFFFFFFFFu};
  for (uint32_t m : counts) {
    CHECK(Takes(From(IdValue(3), 101), FourIds(m)));
    CHECK(!Takes(From(kThird, 101), FourIds(m)));
  }
}

// A strict stand-in for Carrier::RecvForGame: hands out its list in order, then false, and counts the calls.
struct FakeNext {
  std::vector<std::pair<Bytes, uint32_t>> items;
  size_t taken = 0;
  int calls = 0;
  std::function<bool(Bytes*, uint32_t*)> Fn() {
    return [this](Bytes* d, uint32_t* from) {
      ++calls;
      if (taken >= items.size()) return false;
      *d = items[taken].first;
      *from = items[taken].second;
      ++taken;
      return true;
    };
  }
};
// The view source, counted.
struct FakeView {
  std::optional<mt::NetmatchView> v = TwoMembers();
  int calls = 0;
  std::function<std::optional<mt::NetmatchView>()> Fn() {
    return [this] {
      ++calls;
      return v;
    };
  }
};

// Excludes: false at the first refusal; the refused datagram or its `from` returned; `refused` set instead of added.
static void RecvGuardedSkipsRefused() {
  const Bytes good = From(kOther, 103);
  {
    FakeNext q{{{From(kThird, 101), 11}, {From(kThird, 102), 12}, {good, 13}}};
    FakeView view;
    Bytes d;
    uint32_t from = 0, refused = 0;
    CHECK(mt::RecvGuarded(q.Fn(), view.Fn(), &d, &from, &refused));
    CHECK(d == good);
    CHECK(from == 13);
    CHECK(refused == 2);
    CHECK(q.calls == 3);
  }
  {
    FakeNext q{{{From(kThird, 101), 11}, {From(kThird, 102), 12}, {good, 13}}};
    FakeView view;
    Bytes d;
    uint32_t from = 0, refused = 5;
    CHECK(mt::RecvGuarded(q.Fn(), view.Fn(), &d, &from, &refused));
    CHECK(refused == 7);
  }
}

// Excludes: refusing, or counting, before SetMatchBlock was called (no view); going on to a later datagram.
static void RecvGuardedPassesWithoutView() {
  const Bytes foreign = From(kThird, 101);
  FakeNext q{{{foreign, 11}, {From(kOther, 102), 12}}};
  FakeView view;
  view.v.reset();
  Bytes d;
  uint32_t from = 0, refused = 5;
  CHECK(mt::RecvGuarded(q.Fn(), view.Fn(), &d, &from, &refused));
  CHECK(d == foreign && from == 11);
  CHECK(refused == 5);
  CHECK(q.calls == 1);
}

// Excludes: the view read per datagram (over several refusals), or read before a datagram was taken, or cached from an
// earlier call; a good first datagram followed by another take.
static void RecvGuardedReadsViewOnce() {
  FakeNext q{{{From(kThird, 101), 11}, {From(kThird, 102), 12}, {From(kThird, 103), 13}, {From(kOther, 104), 14}}};
  FakeView view;
  Bytes d;
  uint32_t from = 0, refused = 0;
  CHECK(mt::RecvGuarded(q.Fn(), view.Fn(), &d, &from, &refused));
  CHECK(view.calls == 1);
  CHECK(from == 14);
  const Bytes good = From(kLocal, 101);
  FakeNext first{{{good, 21}, {From(kOther, 102), 22}}};
  FakeView view2;
  refused = 0;
  CHECK(mt::RecvGuarded(first.Fn(), view2.Fn(), &d, &from, &refused));
  CHECK(d == good && from == 21 && refused == 0);
  CHECK(first.taken == 1 && first.calls == 1);  // the second is still queued
  CHECK(view2.calls == 1);
  view2.v = TwoMembers(kLocal, kThird);  // the next call sees the new table: kOther is out, kThird is in
  first.items.push_back({From(kThird, 103), 23});
  CHECK(mt::RecvGuarded(first.Fn(), view2.Fn(), &d, &from, &refused));
  CHECK(from == 23 && refused == 1);
  CHECK(view2.calls == 2);
}

// Excludes: true with the last refused datagram; the view asked with nothing queued; the counter touched then.
static void RecvGuardedFalseWhenOnlyRefused() {
  FakeNext q{{{From(kThird, 101), 11}, {From(kThird, 102), 12}}};
  FakeView view;
  Bytes d;
  uint32_t from = 0, refused = 0;
  CHECK(!mt::RecvGuarded(q.Fn(), view.Fn(), &d, &from, &refused));
  CHECK(refused == 2);
  CHECK(q.calls == 3);
  FakeNext empty;
  FakeView unasked;
  refused = 5;
  CHECK(!mt::RecvGuarded(empty.Fn(), unasked.Fn(), &d, &from, &refused));
  CHECK(unasked.calls == 0);
  CHECK(refused == 5);
}

static bool LineIs(const std::optional<std::string>& line, const char* text) { return line && *line == text; }

// Excludes: no period; the period checked against the first line only (F4), or restarted by a silent call; `>` for the
// period's `>=`; a silent call that consumes the rise; `total > last` for "differs" (the wrap); time 0 as "no line".
static void GuardLineOncePerSecond() {
  constexpr int64_t kP = 1000000;  // kMeterPeriodUs, as a literal
  constexpr int64_t t0 = 5000000;
  {
    mt::GuardLine g;
    CHECK(!g.Due(0, t0));
    CHECK(!g.Due(0, t0 + 10 * kP));
  }
  {
    mt::GuardLine g;
    CHECK(LineIs(g.Due(2, t0), "match-guard nonmember_inputs=2"));
    CHECK(!g.Due(3, t0 + 1));
    CHECK(!g.Due(7, t0 + kP - 1));
    CHECK(LineIs(g.Due(9, t0 + kP), "match-guard nonmember_inputs=9"));
    CHECK(!g.Due(9, t0 + 2 * kP));
    CHECK(!g.Due(9, t0 + 100 * kP));
    CHECK(LineIs(g.Due(10, t0 + 100 * kP + 1), "match-guard nonmember_inputs=10"));
  }
  {  // a rise that stays at the same total over the silent calls is still reported at the period's end
    mt::GuardLine g;
    CHECK(LineIs(g.Due(1, t0), "match-guard nonmember_inputs=1"));
    CHECK(!g.Due(2, t0 + 1));
    CHECK(LineIs(g.Due(2, t0 + kP), "match-guard nonmember_inputs=2"));
  }
  {  // F4
    mt::GuardLine g;
    CHECK(LineIs(g.Due(1, t0), "match-guard nonmember_inputs=1"));
    CHECK(LineIs(g.Due(2, t0 + kP), "match-guard nonmember_inputs=2"));
    CHECK(!g.Due(3, t0 + kP + 1));
    CHECK(LineIs(g.Due(3, t0 + 2 * kP), "match-guard nonmember_inputs=3"));
  }
  {
    mt::GuardLine g;
    CHECK(LineIs(g.Due(1, 0), "match-guard nonmember_inputs=1"));
    CHECK(!g.Due(2, 1));
  }
  {  // the total wraps at 2^32: it differs, so a line
    mt::GuardLine g;
    CHECK(LineIs(g.Due(0xFFFFFFFFu, t0), "match-guard nonmember_inputs=4294967295"));
    CHECK(LineIs(g.Due(0, t0 + kP), "match-guard nonmember_inputs=0"));
  }
}

// ======== Task 7b: start controls and ready messages with illegal values ========
//
// Every value comes from rulings MW-22 and MW-23 (rpo_match.h LegalStart, LegalReady, GameMayTake rules 1-8), written
// down before the code. Start and Ready are STAND-INS for the game's makers (sub_824302F8, sub_82430730), from the desk
// read's layouts: consistency with those layouts only, no captured datagram exists. Each row (or loop of rows) is one
// CHECK on its own line. A StartTaken / ReadyTaken / TakenOf row is 72 cases: from ids[0], ids[1] and a non-member (the
// sender-0 rows: from 0 each time), members 2 and 0, states 0-3, and the view's match id and tick {kMatch, 100},
// {kMatch + 1, 100} and {0, 0} (the game's idle state). Start carries kMatch, Ready carries 0.

// A start control: size 53, +0 u16 = 51, +2 = 9, +3 id, +11 = 0, +13 sender, +21 = 0xFFFFFFFF, +25..+36 zero, +37, +41
// the raw bits of the copy count and the delay, the rest zero. Built whole, then cut or grown to `size`.
static Bytes Start(uint64_t sender, uint32_t c_bits, uint32_t d_bits, size_t size = 53) {
  Bytes b(53, 0);
  PutBE(b, 0, 51, 2);
  b[2] = 9;
  PutBE(b, 3, kMatch, 8);
  PutBE(b, 13, sender, 8);
  PutBE(b, 21, 0xFFFFFFFFu, 4);
  PutBE(b, 37, c_bits, 4);
  PutBE(b, 41, d_bits, 4);
  b.resize(size);
  return b;
}

// A ready message: +0 u16 = size - 2, +2 = 8, +13 sender, +21 subtype, +22 word. Built whole (30 bytes), then resized.
static Bytes Ready(uint64_t sender, uint32_t word, size_t size = 30, uint8_t subtype = 1) {
  Bytes b(30, 0);
  PutBE(b, 0, size - 2, 2);
  b[2] = 8;
  PutBE(b, 13, sender, 8);
  b[21] = subtype;
  PutBE(b, 22, word, 4);
  b.resize(size);
  return b;
}

// How many of the 72 (sender, members, state, match id with its tick) cases GameMayTake takes make(sender)'s datagram
// in. D3: state, match id and tick are not read, so every row expects 0 or kCases.
static constexpr int kCases = 3 * 2 * 4 * 3;
static int TakenOf(const std::function<Bytes(uint64_t)>& make) {
  int taken = 0;
  for (uint64_t sender : {kLocal, kOther, kThird}) {
    for (uint32_t members : {2u, 0u}) {
      for (uint32_t state = 0; state <= 3; ++state) {
        for (uint64_t id : {kMatch, kMatch + 1, uint64_t{0}}) {
          mt::NetmatchView v = TwoMembers();
          v.members = members;
          v.state = state;
          v.match_id = id;
          v.tick = id == 0 ? 0 : 100;
          if (Takes(make(sender), v)) ++taken;
        }
      }
    }
  }
  return taken;
}
static int StartTaken(uint32_t c_bits, uint32_t d_bits, size_t size = 53) {
  return TakenOf([=](uint64_t s) { return Start(s, c_bits, d_bits, size); });
}
static int ReadyTaken(uint32_t word, size_t size = 30, uint8_t subtype = 1) {
  return TakenOf([=](uint64_t s) { return Ready(s, word, size, subtype); });
}
// b with bytes first..last all 0x5A.
static Bytes Filled(Bytes b, size_t first, size_t last) {
  for (size_t i = first; i <= last; ++i) b[i] = 0x5A;
  return b;
}
// The floats 1.0 and 10.0, as bits: the two ends of the delay range.
static constexpr uint32_t kOne = 0x3F800000u, kTen = 0x41200000u;

// Excludes: a range end pulled in, the end's `<=` read as `<`, the two fields swapped or read at another offset,
// a size rule other than >= 45 (== 53, a cap), a rule that judges the sender (0 among them), the member count, the
// state, the match id or the tick (a start refused unless its id is the view's), and bytes +25..+36 or +45.. judged.
static void LegalStartPasses() {
  CHECK(StartTaken(kOne, kOne) == kCases);
  CHECK(StartTaken(kOne, 0x00000000u) == kCases);  // +0.0 (auto 0-frame rollback)
  CHECK(StartTaken(kOne, 0x40000000u) == kCases);  // 2
  CHECK(StartTaken(kOne, 0x40400000u) == kCases);  // 3
  CHECK(StartTaken(kOne, 0x40800000u) == kCases);  // 4
  CHECK(StartTaken(kOne, 0x40A00000u) == kCases);  // 5
  CHECK(StartTaken(kOne, 0x40C00000u) == kCases);  // 6
  CHECK(StartTaken(kOne, 0x40E00000u) == kCases);  // 7
  CHECK(StartTaken(kOne, 0x41000000u) == kCases);  // 8
  CHECK(StartTaken(kOne, 0x41100000u) == kCases);  // 9
  CHECK(StartTaken(kOne, kTen) == kCases);
  CHECK(StartTaken(kOne, kOne, 45) == kCases);
  CHECK(StartTaken(kOne, kTen, 45) == kCases);
  CHECK(StartTaken(kOne, kOne, 60) == kCases);
  CHECK(StartTaken(kOne, kTen, 60) == kCases);
  CHECK(StartTaken(kOne, kTen, 80) == kCases);
  CHECK(TakenOf([](uint64_t) { return Start(0, kOne, kTen); }) == kCases);
  CHECK(TakenOf([](uint64_t s) { return Filled(Start(s, kOne, kTen), 25, 36); }) == kCases);
  CHECK(TakenOf([](uint64_t s) { return Filled(Start(s, kOne, kTen), 45, 52); }) == kCases);
}

// Excludes: either field unchecked, accepted by range or by truncation (1.5 as 1), an off-by-one at either end of the
// delay range, NaN / infinity / negative / huge passed by a one-sided compare, a compare of a rounded or an absolute
// value, a marker word taken as a delay, and the checks limited to non-members, full tables, one state, one match id, a
// set match id or a set tick (TakenOf), to a zero voice length (+11), to 64 bytes or to a nonzero sender.
static void IllegalStartRefused() {
  // the copy count, the delay legal (2.0)
  constexpr uint32_t two = 0x40000000u;
  CHECK(StartTaken(0x00000000u, two) == 0);  // 0.0
  CHECK(StartTaken(0x3F800001u, two) == 0);  // the next float above 1.0
  CHECK(StartTaken(0x40000000u, two) == 0);  // 2.0
  CHECK(StartTaken(0x40A00000u, two) == 0);  // 5.0
  CHECK(StartTaken(0x7FC00000u, two) == 0);  // NaN
  CHECK(StartTaken(0xBF800000u, two) == 0);  // -1.0
  CHECK(StartTaken(0x7F800000u, two) == 0);  // inf
  // the delay, the copy count legal (-0.0 still refused by exact IEEE-754 bit match)
  CHECK(StartTaken(kOne, 0x80000000u) == 0);  // -0.0
  CHECK(StartTaken(kOne, 0x3F000000u) == 0);  // 0.5
  CHECK(StartTaken(kOne, 0x3FC00000u) == 0);  // 1.5
  CHECK(StartTaken(kOne, 0x41280000u) == 0);  // 10.5
  CHECK(StartTaken(kOne, 0x41300000u) == 0);  // 11.0
  CHECK(StartTaken(kOne, 0x42040000u) == 0);  // 33.0
  CHECK(StartTaken(kOne, 0x7FC00000u) == 0);  // NaN
  CHECK(StartTaken(kOne, 0x7F800000u) == 0);  // inf
  CHECK(StartTaken(kOne, 0xFF800000u) == 0);  // -inf
  CHECK(StartTaken(kOne, 0xBF800000u) == 0);  // -1.0
  CHECK(StartTaken(kOne, 0x4F800000u) == 0);  // 4294967296.0
  CHECK(StartTaken(kOne, 0x7F7FFFFFu) == 0);  // FLT_MAX
  CHECK(StartTaken(kOne, 0x3F800001u) == 0);  // the next float above 1.0
  CHECK(StartTaken(kOne, 0x46310002u) == 0);  // the marker of delay 2, which never travels in a start
  // both legal values in the wrong fields
  CHECK(StartTaken(kTen, kOne) == 0);
  // an illegal delay (11.0) behind a forged voice length, in a long datagram, from sender 0
  CHECK(TakenOf([](uint64_t s) {
          Bytes b = Start(s, kOne, 0x41300000u);
          PutBE(b, 11, 1, 2);
          return b;
        }) == 0);
  CHECK(StartTaken(kOne, 0x41300000u, 80) == 0);
  CHECK(TakenOf([](uint64_t) { return Start(0, kOne, 0x41300000u); }) == 0);
  // the bodies ControlFromAnyonePasses had for this word: 25 bytes, and a 53-byte one of MakeInput's filling
  CHECK(TakenOf([](uint64_t s) { return From(s, 0xFFFFFFFFu, 0); }) == 0);
  CHECK(TakenOf([](uint64_t s) { return From(s, 0xFFFFFFFFu, 1); }) == 0);
}

// Excludes: both off-by-ones at 45, `== 53`, the delay read past a short datagram (the runner traps), and rule 4 after
// the start rule. Both fields are legal at every size that holds them.
static void StartSizes() {
  CHECK(StartTaken(kOne, kTen, 44) == 0);
  CHECK(StartTaken(kOne, kTen, 45) == kCases);
  CHECK(StartTaken(kOne, kTen, 52) == kCases);
  CHECK(StartTaken(kOne, kTen, 25) == 0);  // the frame word only
  CHECK(StartTaken(kOne, kTen, 24) == 0);  // rule 4, whatever +21..+23 hold (0xFF here)
}

// Excludes: the start rule widened to other control words (0xFFFFFFFE, every top-bit word) or to their sizes; the word
// compare made a top-bit test; 0x7FFFFFFF taken for a control or a start.
static void OtherControlsUnchanged() {
  const auto control = [](uint32_t word, size_t size) {  // MakeInput's bytes, from a non-member, two members
    Bytes d = From(kThird, word, size == 25 ? 0 : 1);
    d.resize(size);
    return Takes(d, TwoMembers());
  };
  CHECK(control(0xFFFFFFFEu, 25));
  CHECK(control(0xFFFFFFFEu, 45));
  CHECK(control(0xFFFFFFFEu, 53));
  CHECK(control(0xFFFFFFFDu, 25));
  CHECK(control(0xFFFFFFFDu, 45));
  CHECK(control(0xFFFFFFFDu, 53));
  CHECK(control(0xFFFFFFFCu, 25));
  CHECK(control(0xFFFFFFFCu, 45));
  CHECK(control(0xFFFFFFFCu, 53));
  CHECK(control(0x80000000u, 25));
  CHECK(control(0x80000000u, 45));
  CHECK(control(0x80000000u, 53));
  CHECK(control(0xFFFF0000u, 25));
  CHECK(control(0xFFFF0000u, 45));
  CHECK(control(0xFFFF0000u, 53));
  // 0x7FFFFFFF: a plain input (rules 7 and 8)
  CHECK(Takes(From(kOther, 0x7FFFFFFFu), TwoMembers()));
  CHECK(!Takes(From(kThird, 0x7FFFFFFFu), TwoMembers()));
  Bytes d25 = From(kOther, 0x7FFFFFFFu);
  d25.resize(25);
  CHECK(!Takes(d25, TwoMembers()));
  Bytes d45 = From(kOther, 0x7FFFFFFFu);
  d45.resize(45);
  CHECK(!Takes(d45, TwoMembers()));
}

// Excludes: both ends of the plain and of the marker range off by one, the tag compared through a wrong mask or not at
// all, the low half read through an 0xFF mask, the word read at another offset, a signed compare, a size rule that
// judges only the 30-byte message or none past 64 bytes, a legal value inside either range refused (the loops), and the
// check limited to a +0 of size - 2 or a zero voice length (+11).
static void ReadyWordsLegal() {
  for (uint32_t wish = 0; wish <= 10; ++wish) CHECK(ReadyTaken(wish) == kCases);
  for (uint32_t marker = 0x46310001u; marker <= 0x46310008u; ++marker) CHECK(ReadyTaken(marker) == kCases);
  CHECK(ReadyTaken(0, 26) == kCases);
  CHECK(ReadyTaken(10, 26) == kCases);
  CHECK(ReadyTaken(0x46310001u, 26) == kCases);
  CHECK(ReadyTaken(0x46310008u, 26) == kCases);
  CHECK(ReadyTaken(10, 40) == kCases);
  CHECK(ReadyTaken(0x46310008u, 40) == kCases);
  CHECK(ReadyTaken(11) == 0);
  CHECK(ReadyTaken(0x7FFFFFFFu) == 0);
  CHECK(ReadyTaken(0xFFFFFFFFu) == 0);
  CHECK(ReadyTaken(0x46310000u) == 0);
  CHECK(ReadyTaken(0x46310009u) == 0);
  CHECK(ReadyTaken(0x46300001u) == 0);
  CHECK(ReadyTaken(0x46310100u) == 0);
  CHECK(ReadyTaken(0x4632FFFFu) == 0);
  CHECK(ReadyTaken(0x46310101u) == 0);
  CHECK(ReadyTaken(0x46310108u) == 0);
  CHECK(ReadyTaken(0x4631FF01u) == 0);
  CHECK(ReadyTaken(0x0001000Au) == 0);
  CHECK(ReadyTaken(0x8000000Au) == 0);
  CHECK(ReadyTaken(0x0100000Au) == 0);
  CHECK(ReadyTaken(11, 40) == 0);
  CHECK(ReadyTaken(0x46310009u, 40) == 0);
  CHECK(ReadyTaken(11, 80) == 0);
  // the game takes any split of its 30 bytes with BE16(+0) + BE16(+11) + 2 == 30; here 0 + 28 + 2
  CHECK(TakenOf([](uint64_t s) {
          Bytes b = Ready(s, 11);
          PutBE(b, 0, 0, 2);
          PutBE(b, 11, 28, 2);
          return b;
        }) == 0);
}

// The delay rule's fighter marker (rpo_delay.h FighterMark: 0x4632 in the high half, the wish 1..10 in bits 8-15, the
// frames 2..8 in bits 0-7), built here from that layout, not through rpo_delay.h. Excludes: the marker dropped (the guard
// unchanged), either field's range off by one at either end, the two fields swapped, the tag compared through a wrong
// mask or not at all (0x4633), and a size rule that judges only the 30-byte message.
static void ReadyFighterMarkers() {
  for (uint32_t frames = 1; frames <= 8; ++frames) {
    for (uint32_t wish = 1; wish <= 10; ++wish) {
      const uint32_t marker = 0x46320000u | (wish << 8) | frames;
      CHECK(ReadyTaken(marker) == kCases);
      CHECK(ReadyTaken(marker, 26) == kCases);
      CHECK(ReadyTaken(marker, 40) == kCases);
    }
  }
  CHECK(ReadyTaken(0x46320000u) == 0);  // wish 0, frames 0
  CHECK(ReadyTaken(0x46320002u) == 0);  // wish 0
  CHECK(ReadyTaken(0x46320100u) == 0);  // frames 0
  CHECK(ReadyTaken(0x46320109u) == 0);  // frames 9
  CHECK(ReadyTaken(0x46320B02u) == 0);  // wish 11
  CHECK(ReadyTaken(0x46330102u) == 0);  // another tag, both fields legal
  CHECK(ReadyTaken(0x46320109u, 40) == 0);
}

// Excludes: the subtype unchecked, a subtype other than 1 judged, the word read where there is none (the runner traps),
// and the two off-by-ones at 26 bytes.
static void ReadyOtherSubtypesPass() {
  CHECK(ReadyTaken(0xFFFFFFFFu, 30, 0) == kCases);
  CHECK(ReadyTaken(0xFFFFFFFFu, 30, 2) == kCases);
  CHECK(ReadyTaken(0xFFFFFFFFu, 30, 41) == kCases);
  CHECK(ReadyTaken(0xFFFFFFFFu, 25) == kCases);  // subtype 1, +22..+24 are 0xFF: a byte short of the word
  CHECK(ReadyTaken(0xFFFFFFFFu, 21) == kCases);  // no byte +21
  CHECK(ReadyTaken(11, 26) == 0);                // the edge: +22..+25 are the word
}

// Excludes: an illegal start or ready word handed to the game, counted other than once each, or its `from` returned; the
// view asked per datagram.
static void RecvGuardedRefusesIllegalStart() {
  const Bytes good = From(kOther, 101);
  FakeNext q{{{Start(kLocal, kOne, 0x41300000u), 11}, {Ready(kOther, 11), 12}, {good, 13}}};
  FakeView view;
  Bytes d;
  uint32_t from = 0, refused = 0;
  CHECK(mt::RecvGuarded(q.Fn(), view.Fn(), &d, &from, &refused));
  CHECK(d == good);
  CHECK(from == 13);
  CHECK(refused == 2);
  CHECK(q.calls == 3);
  CHECK(view.calls == 1);
}

// ======== Task 8a: the take before the match step ========
//
// ClassifyStep / ShouldTake / TakeInputs: expected values from the brief (the StepClass rule, ShouldWait's terms, the
// game's 21-byte rule), never from the code. FakeArrivals (above) stands in for the carrier's table.

static mt::StepClass Cls(const mt::NetmatchView& v, FakeArrivals& a, uint64_t local = kLocal, bool online = true) {
  return mt::ClassifyStep(v, local, online, a.Fn());
}

static void ClassifyStepKinds() {
  for (const bool local_first : {true, false}) {
    const uint8_t own = local_first ? 1 : 2, other = local_first ? 2 : 1;
    mt::NetmatchView v = LocalAt(local_first);  // T = 101, bits[5]
    v.bits[5] = other;
    FakeArrivals unread;
    unread.have = {{kOther, 101}};
    CHECK(Cls(v, unread) == mt::StepClass::kBit);
    CHECK(unread.calls.empty());  // asked only when the bit is clear
    v.bits[5] = 3;
    CHECK(Cls(v, unread) == mt::StepClass::kBit);
    for (const uint8_t bits : {uint8_t(0), own, uint8_t(0xFC)}) {  // the own bit (and bits 2..7) says nothing
      v.bits[5] = bits;
      FakeArrivals there;
      there.have = {{kOther, 101}};
      CHECK(Cls(v, there) == mt::StepClass::kTable);
      CHECK(there.calls.size() == 1 && there.calls[0].first == kOther && there.calls[0].second == 101);
      FakeArrivals near;  // the frames beside T, and the own input: not the other's input for T
      near.have = {{kOther, 100}, {kOther, 102}, {kLocal, 101}};
      CHECK(Cls(v, near) == mt::StepClass::kNeither);
      CHECK(near.calls.size() == 1 && near.calls[0].first == kOther && near.calls[0].second == 101);
    }
  }
}

// One row per condition term false: kNone, whether the bit is set or only the table has it, and the table is not asked.
static bool NoneBothWays(mt::NetmatchView v, uint64_t local, bool online) {
  bool ok = true;
  for (const uint8_t bits : {uint8_t(0), uint8_t(0xFF)}) {
    v.bits[5] = bits;
    FakeArrivals a;
    a.have = {{kOther, 101}, {kLocal, 101}, {kThird, 101}};
    ok = Cls(v, a, local, online) == mt::StepClass::kNone && a.calls.empty() && ok;
  }
  return ok;
}
static void ClassifyStepConditions() {
  FakeArrivals all;  // the same view with every term true is not kNone (else every row below is vacuous)
  all.have = {{kOther, 101}};
  CHECK(Cls(TwoMembers(), all) == mt::StepClass::kTable);
  CHECK(NoneBothWays(TwoMembers(), kLocal, false));  // no online room
  for (const uint32_t state : {0u, 1u, 2u, 4u, 0xFFFFFFFFu}) {
    mt::NetmatchView v = TwoMembers();
    v.state = state;
    CHECK(NoneBothWays(v, kLocal, true));
  }
  for (const uint32_t members : {0u, 1u, 5u, 0xFFFFFFFFu}) {
    mt::NetmatchView v = TwoMembers();  // ids[0], ids[1] stay filled, so only the count decides
    v.ids[2] = kThird;
    v.members = members;
    CHECK(NoneBothWays(v, kLocal, true));
  }
  // 3-player tag classification: kBit when both remote bits set, kTable when one in table, kNeither when one missing.
  {
    mt::NetmatchView v = TwoMembers();
    v.members = 3;
    v.ids[2] = kThird;
    v.bits[5] = 0b110;  // remote 1 and 2 both in bits
    FakeArrivals empty;
    CHECK(Cls(v, empty) == mt::StepClass::kBit && empty.calls.empty());
    v.bits[5] = 0b010;  // remote 1 in bit, remote 2 in table
    FakeArrivals third_only;
    third_only.have = {{kThird, 101}};
    CHECK(Cls(v, third_only) == mt::StepClass::kTable);
    CHECK(Cls(v, empty) == mt::StepClass::kNeither);
  }
  // PreSendTracker (send-before-wait state machine)
  {
    mt::PreSendTracker ps;
    CHECK(!ps.WasPreSent(kMatch, 101));
    CHECK(ps.ShouldPreSend(kMatch, 101));
    CHECK(ps.WasPreSent(kMatch, 101));
    CHECK(!ps.ShouldPreSend(kMatch, 101));  // stalled frame: must NOT re-send or overwrite
    ps.OnAdvanced(kMatch, 100);             // still stalled at 100: stays armed
    CHECK(ps.WasPreSent(kMatch, 101));
    ps.OnAdvanced(kMatch, 101);             // advanced to 101: cleared
    CHECK(!ps.WasPreSent(kMatch, 101));
    CHECK(ps.ShouldPreSend(kMatch, 102));
    ps.OnAdvanced(kMatch + 1, 101);         // match id changed: cleared
    CHECK(!ps.WasPreSent(kMatch, 102));
    CHECK(ps.ShouldPreSend(kMatch, 0));     // wraparound: tick 0xFFFFFFFF -> next_tick 0
    ps.OnAdvanced(kMatch, 0xFFFFFFFFu);     // still stalled at 0xFFFFFFFF
    CHECK(ps.WasPreSent(kMatch, 0));
    ps.OnAdvanced(kMatch, 0);               // advanced to 0: cleared
    CHECK(!ps.WasPreSent(kMatch, 0));
  }
  CHECK(NoneBothWays(TwoMembers(), kThird, true));  // a watcher
  CHECK(NoneBothWays(TwoMembers(), 0, true));       // no local id
  CHECK(NoneBothWays(TwoMembers(0, kOther), 0, true));
}

static void ClassifyStepTickIndex() {
  struct Row {
    uint32_t tick, t;
    size_t at;  // T & 31
  };
  for (const Row& r : {Row{30, 31, 31}, Row{31, 32, 0}, Row{32, 33, 1}, Row{0xFFFFFFFFu, 0, 0}}) {
    mt::NetmatchView v = TwoMembers();
    v.tick = r.tick;
    v.bits[r.at] = 2;
    FakeArrivals none;
    CHECK(Cls(v, none) == mt::StepClass::kBit);
    for (uint8_t& b : v.bits) b = 2;  // every other byte set: the index is T & 31 and nothing near it
    v.bits[r.at] = 0;
    FakeArrivals there;
    there.have = {{kOther, r.t}};
    CHECK(Cls(v, there) == mt::StepClass::kTable);
    CHECK(there.calls.size() == 1 && there.calls[0].second == r.t);
  }
}

static void ShouldTakeTerms() {
  const mt::NetmatchView v = TwoMembers();  // end_armed 0
  CHECK(mt::ShouldTake(mt::StepClass::kTable, v, true, 6));
  CHECK(mt::ShouldTake(mt::StepClass::kTable, v, true, 1));
  CHECK(!mt::ShouldTake(mt::StepClass::kBit, v, true, 6));
  CHECK(!mt::ShouldTake(mt::StepClass::kNeither, v, true, 6));
  CHECK(!mt::ShouldTake(mt::StepClass::kNone, v, true, 6));
  CHECK(!mt::ShouldTake(mt::StepClass::kTable, v, false, 6));
  CHECK(!mt::ShouldTake(mt::StepClass::kTable, v, true, 0));
  CHECK(!mt::ShouldTake(mt::StepClass::kTable, v, true, -1));
  for (const uint32_t armed : {1u, 0x80000000u}) {
    mt::NetmatchView e = v;
    e.end_armed = armed;
    CHECK(!mt::ShouldTake(mt::StepClass::kTable, e, true, 6));
  }
}

// A scripted recv_one: the lengths in order, then `rest` for ever; dispatch records its argument.
struct FakeRecv {
  std::vector<int> script;
  int rest = -1;
  int calls = 0;
  std::vector<int> got;
  int Take(int max) {
    return mt::TakeInputs(
        max,
        [this] {
          const size_t at = size_t(calls++);
          if (calls > 1000) return -1;  // a runaway loop ends here and fails on the count
          return at < script.size() ? script[at] : rest;
        },
        [this](int n) { got.push_back(n); });
  }
};

static void TakeInputsStopsAtNone() {
  FakeRecv first;
  CHECK(first.Take(64) == 0 && first.calls == 1 && first.got.empty());
  FakeRecv other;  // any negative length is "none"
  other.script = {53, -7, 81};
  CHECK(other.Take(64) == 1 && other.calls == 2 && other.got == std::vector<int>{53});
  FakeRecv zero;
  zero.script = {53, 0, 81};
  CHECK(zero.Take(64) == 1 && zero.calls == 2 && zero.got == std::vector<int>{53});
}

static void TakeInputsShortNotDispatched() {
  FakeRecv r;
  r.script = {20, 21, 1, 53};
  CHECK(r.Take(64) == 2 && r.calls == 5 && (r.got == std::vector<int>{21, 53}));
}

static void TakeInputsBounded() {
  FakeRecv r;
  r.rest = 53;
  CHECK(r.Take(3) == 3 && r.calls == 3 && r.got.size() == 3);
  FakeRecv s;  // the bound is on recv_one calls, not on dispatches
  s.script = {20, 53};
  s.rest = 81;
  CHECK(s.Take(2) == 1 && s.calls == 2 && s.got == std::vector<int>{53});
  FakeRecv none;
  none.rest = 53;
  CHECK(none.Take(0) == 0 && none.calls == 0);
  FakeRecv full;
  full.rest = 53;
  CHECK(mt::kTakeMax == 64);
  CHECK(full.Take(mt::kTakeMax) == 64 && full.calls == 64);
}

static void TakeInputsDispatchesInOrder() {
  FakeRecv r;
  r.script = {137, 53, 109, 81};
  CHECK(r.Take(64) == 4 && r.calls == 5 && (r.got == std::vector<int>{137, 53, 109, 81}));
}

// ---- the game's order in one pass: Top, PreSlots, Step, Read (plan check F7) ----
// A fake game: its bits and tick, the carrier's ring (frames, all the other member's inputs of this match) and arrival
// table. The Step is the game's rule (sub_8242F6E0): it needs the other's bit for T = tick + 1, then clears it and
// counts the tick, else it stalls. Read is the game's socket read, AFTER the step: every ring input goes into the bits.
struct FakePass {
  uint32_t tick = 100;
  uint8_t bits[32] = {};
  std::deque<uint32_t> ring;
  FakeArrivals table;
  FakeClock clock;
  mt::GiveUp giveup;
  int recv_calls = 0;
  // the last pass
  mt::FrameWaitOut wait;
  mt::StepClass cls = mt::StepClass::kNone;
  int taken = 0;
  bool advanced = false;

  mt::NetmatchView View() const {
    mt::NetmatchView v = TwoMembers();  // the local fighter is member 0, the other member 1
    v.tick = tick;
    for (size_t i = 0; i < 32; ++i) v.bits[i] = bits[i];
    return v;
  }
  void Arrive(uint32_t frame) {  // the carrier's I/O thread
    ring.push_back(frame);
    table.have.emplace_back(kOther, frame);
  }
  void Give(uint32_t frame) { bits[frame & 31] |= 2; }  // the game's own handling of member 1's input
  // One pass; arrives_in_wait: the frame that arrives while the frame-top wait waits. The table's calls are not read.
  void Pass(int cap_ms, std::optional<uint32_t> arrives_in_wait, bool pre_slots = true) {
    // Top
    const mt::NetmatchView v = View();
    const mt::LocalMember me = mt::FindLocal(v, kLocal);
    const mt::WaitInputs w = mt::ReadWaitInputs(v, kLocal, true, true, cap_ms, table.Fn());
    wait = mt::FrameWait(
        w, v, me, giveup, [](uint64_t) { return uint32_t(0); },
        [&] {
          return mt::WaitForOthers(
              cap_ms, [this] { return clock.t; },
              [&] { return mt::ReadWaitInputs(v, kLocal, true, true, cap_ms, table.Fn()).others_ready; },
              [&](int64_t) {
                clock.t += 1000;
                if (arrives_in_wait) Arrive(*arrives_in_wait);
                arrives_in_wait.reset();
                return true;
              });
        });
    // PreSlots
    cls = mt::StepClass::kNone;
    taken = 0;
    if (pre_slots) {
      const mt::NetmatchView p = View();
      cls = mt::ClassifyStep(p, kLocal, true, table.Fn());
      uint32_t buffer = 0;
      if (mt::ShouldTake(cls, p, true, cap_ms)) {
        taken = mt::TakeInputs(
            mt::kTakeMax,
            [&] {
              ++recv_calls;
              if (ring.empty()) return -1;
              buffer = ring.front();
              ring.pop_front();
              return 53;
            },
            [&](int) { Give(buffer); });
      }
    }
    // Step
    const uint32_t t = tick + 1;
    advanced = (bits[t & 31] & 2) != 0;
    if (advanced) {
      bits[t & 31] = 0;
      ++tick;
    }
    // Read
    for (const uint32_t f : ring) Give(f);
    ring.clear();
  }
};

// The M3c defect, kept as the control: the wait ends because the input came, and the step of that pass still stalls.
static void PassOrderWaitAloneStalls() {
  FakePass g;
  g.Pass(6, 101, false);
  CHECK(g.wait.waited && !g.wait.hit_cap && g.wait.waited_us == 1000);
  CHECK(!g.advanced && g.tick == 100);
  g.Pass(6, std::nullopt, false);  // one pass later the game has read it
  CHECK(!g.wait.waited && g.advanced && g.tick == 101);
}

static void PassOrderTakeAdvances() {
  FakePass g;
  g.Pass(6, 101);
  CHECK(g.wait.waited && !g.wait.hit_cap && g.wait.waited_us == 1000);
  CHECK(g.cls == mt::StepClass::kTable);
  CHECK(g.taken == 1 && g.recv_calls == 2 && g.ring.empty());
  CHECK(g.advanced && g.tick == 101);
}

static void PassOrderBitNeedsNoTake() {
  FakePass g;
  g.Give(101);     // read in an earlier pass
  g.Arrive(102);   // the next tick's input is in the ring: not needed by this pass's step, so left for its read
  g.Pass(6, std::nullopt);
  CHECK(g.cls == mt::StepClass::kBit);
  CHECK(!g.wait.waited && g.recv_calls == 0 && g.taken == 0);
  CHECK(g.advanced && g.tick == 101);
  g.Pass(6, std::nullopt);  // the pass's read took it
  CHECK(g.cls == mt::StepClass::kBit && g.recv_calls == 0 && g.advanced && g.tick == 102);
}

static void PassOrderNothingArrivedStalls() {
  FakePass g;
  g.Arrive(102);  // 101 is lost; a later input is in the ring
  g.Pass(6, std::nullopt);
  CHECK(g.cls == mt::StepClass::kNeither);
  CHECK(g.wait.waited && g.wait.hit_cap);
  CHECK(g.recv_calls == 0 && g.taken == 0 && !g.advanced && g.tick == 100);
}

static void PassOrderWaitZeroNeverTakes() {
  FakePass g;
  g.Arrive(101);
  g.Pass(0, std::nullopt);
  CHECK(g.cls == mt::StepClass::kTable);
  CHECK(!g.wait.waited && g.recv_calls == 0 && g.taken == 0 && !g.advanced && g.tick == 100);
  g.Pass(0, std::nullopt);
  CHECK(g.cls == mt::StepClass::kBit && g.advanced && g.tick == 101);
}

// ======== Task 8b, Part 1: the end acknowledgement and the dropper of the test switch ========
//
// The rows are the dispatch's D1 and its order of work, written down before the code. EndCtl is a STAND-IN for the
// game's control makers (the layout in rpo_match.h): +0 u16 = 51, +2 type, +3 id, +13 sender, +21 the frame word, the
// rest zero. Built whole (53 bytes), then cut or grown to `size`.
static Bytes EndCtl(uint32_t word, size_t size = 53, uint8_t type = 9) {
  Bytes b(53, 0);
  PutBE(b, 0, 51, 2);
  b[2] = type;
  PutBE(b, 3, kMatch, 8);
  PutBE(b, 13, kOther, 8);
  PutBE(b, 21, word, 4);
  b.resize(size);
  return b;
}
static constexpr uint32_t kEndAckWord = 0xFFFFFFFCu;  // -4

// Excludes: another control taken (-3 for -4), the type not read, a size rule of 24 or 26, a cap on the size, a frame
// word compared in part (one of its bytes, or the low ones).
static void IsEndAckRows() {
  CHECK(mt::IsEndAck(EndCtl(kEndAckWord)));
  CHECK(mt::IsEndAck(EndCtl(kEndAckWord, 25)));  // the shortest
  CHECK(mt::IsEndAck(EndCtl(kEndAckWord, 26)));
  CHECK(mt::IsEndAck(EndCtl(kEndAckWord, 137)));
  CHECK(!mt::IsEndAck(EndCtl(kEndAckWord, 24)));
  CHECK(!mt::IsEndAck(EndCtl(kEndAckWord, 3)));
  CHECK(!mt::IsEndAck(Bytes{}));
  CHECK(!mt::IsEndAck(EndCtl(0xFFFFFFFDu)));  // -3, the lead's end notice
  CHECK(!mt::IsEndAck(EndCtl(0xFFFFFFFEu)));  // -2
  CHECK(!mt::IsEndAck(EndCtl(0xFFFFFFFFu)));  // -1, the start
  CHECK(!mt::IsEndAck(EndCtl(0xFFFFFFFBu)));
  CHECK(!mt::IsEndAck(EndCtl(0x80000005u)));  // a resend request
  CHECK(!mt::IsEndAck(EndCtl(5)));            // a plain input
  CHECK(!mt::IsEndAck(EndCtl(0xFCu)));        // another, whose frame 252 ends as the word does
  CHECK(!mt::IsEndAck(EndCtl(0x00FFFFFCu)));  // and each byte of the word is read
  CHECK(!mt::IsEndAck(EndCtl(0xFF00FFFCu)));
  CHECK(!mt::IsEndAck(EndCtl(0xFFFF00FCu)));
  CHECK(!mt::IsEndAck(EndCtl(kEndAckWord, 53, 8)));
}

// Excludes: 999 and 1001 for 1000, `last` not updated by one that passes (the third row would be dropped, 1998 ms after
// the first) or by one that is dropped, a dropper that counts instead of timing.
static void EndAckDropperTimes() {
  mt::EndAckDropper d;
  const Bytes ack = EndCtl(kEndAckWord);
  CHECK(d.Drop(ack, 5000));     // the first
  CHECK(!d.Drop(ack, 5999));    // 999 ms later: passes, and the second starts again
  CHECK(!d.Drop(ack, 6998));    // 999 ms after that
  CHECK(d.Drop(ack, 7998));     // 1000 ms after that
  CHECK(!d.Drop(ack, 8997));    // 999 ms after the dropped one
  CHECK(!d.Drop(ack, 8997));    // at once
  CHECK(d.Drop(ack, 20000));
}

// now 0 is a time like any other: a first one at 0 is dropped, and the second is counted from it.
static void EndAckDropperFromZero() {
  mt::EndAckDropper d;
  const Bytes ack = EndCtl(kEndAckWord);
  CHECK(d.Drop(ack, 0));
  CHECK(!d.Drop(ack, 999));
  mt::EndAckDropper e;
  CHECK(e.Drop(ack, 0));
  CHECK(e.Drop(ack, 1000));
}

// The unsigned difference. Excludes: a difference of wider or signed values (the wrap rows), a signed 32-bit difference
// (the half-range row: 0x80000000 ms later is long after, not before).
static void EndAckDropperWraps() {
  const Bytes ack = EndCtl(kEndAckWord);
  mt::EndAckDropper late, early, far;
  CHECK(late.Drop(ack, 0xFFFFFF00u));
  CHECK(late.Drop(ack, 0x2E8u));  // 0x100 + 0x2E8 = 1000 ms later
  CHECK(early.Drop(ack, 0xFFFFFF00u));
  CHECK(!early.Drop(ack, 0x2E7u));  // 999
  CHECK(far.Drop(ack, 1000u));
  CHECK(far.Drop(ack, 1000u + 0x80000000u));
}

// Datagrams that are no end ack are never dropped, never count as the first one and never move `last`.
static void EndAckDropperOthers() {
  const Bytes ack = EndCtl(kEndAckWord);
  const std::vector<Bytes> others = {EndCtl(0xFFFFFFFDu), EndCtl(0xFFFFFFFEu), EndCtl(0xFFFFFFFFu), EndCtl(5),
                                     EndCtl(kEndAckWord, 53, 8), EndCtl(kEndAckWord, 24), Bytes{}};
  int dropped = 0, first_lost = 0, moved = 0;
  for (const Bytes& o : others) {
    mt::EndAckDropper first;
    if (first.Drop(o, 5000)) ++dropped;
    if (!first.Drop(ack, 5001)) ++first_lost;  // still the first end ack
    if (first.Drop(o, 5900)) ++dropped;
    if (!first.Drop(ack, 6001)) ++moved;  // 1000 ms after 5001, not 101 after the other one
  }
  CHECK(dropped == 0);
  CHECK(first_lost == 0);
  CHECK(moved == 0);
}

// ======== Task 8b, Part 2: the end notice, what is kept of it, and when it is sent again ========
//
// The rows are the dispatch's D1 and D4 and the brief's, written down before the code; EndCtl is the stand-in above.
static constexpr uint32_t kNoticeWord = 0xFFFFFFFDu;  // -3

// Excludes: the rows of IsEndAckRows, with the other word.
static void IsEndNoticeRows() {
  CHECK(mt::IsEndNotice(EndCtl(kNoticeWord)));
  CHECK(mt::IsEndNotice(EndCtl(kNoticeWord, 25)));  // the shortest
  CHECK(mt::IsEndNotice(EndCtl(kNoticeWord, 26)));
  CHECK(mt::IsEndNotice(EndCtl(kNoticeWord, 137)));
  CHECK(!mt::IsEndNotice(EndCtl(kNoticeWord, 24)));
  CHECK(!mt::IsEndNotice(EndCtl(kNoticeWord, 3)));
  CHECK(!mt::IsEndNotice(Bytes{}));
  CHECK(!mt::IsEndNotice(EndCtl(kEndAckWord)));  // -4
  CHECK(!mt::IsEndNotice(EndCtl(0xFFFFFFFEu)));  // -2
  CHECK(!mt::IsEndNotice(EndCtl(0xFFFFFFFFu)));  // -1
  CHECK(!mt::IsEndNotice(EndCtl(0x80000005u)));  // a resend request
  CHECK(!mt::IsEndNotice(EndCtl(5)));            // a plain input
  CHECK(!mt::IsEndNotice(EndCtl(0xFDu)));        // another, whose frame 253 ends as the word does
  CHECK(!mt::IsEndNotice(EndCtl(0x00FFFFFDu)));
  CHECK(!mt::IsEndNotice(EndCtl(0xFF00FFFDu)));
  CHECK(!mt::IsEndNotice(EndCtl(0xFFFF00FDu)));
  CHECK(!mt::IsEndNotice(EndCtl(kNoticeWord, 53, 8)));
}

// The view's state and id decide. Excludes: a state rule other than == 2, part of the id compared, the id read elsewhere.
static void IsCurrentEndNoticeRows() {
  const Bytes d = EndCtl(kNoticeWord);  // id kMatch
  mt::NetmatchView v;
  v.state = 2;
  v.match_id = kMatch;
  CHECK(mt::IsCurrentEndNotice(d, v));
  CHECK(mt::IsCurrentEndNotice(EndCtl(kNoticeWord, 25), v));
  for (uint32_t state : {0u, 1u, 3u, 4u, 0x102u}) {
    v.state = state;
    CHECK(!mt::IsCurrentEndNotice(d, v));
  }
  v.state = 2;
  // One element type: on Linux uint64_t is unsigned long and kMatch ^ 0x...ull is unsigned long long, so a braced list of
  // both does not deduce (the Linux job's compile error); the array converts each value to uint64_t.
  const uint64_t ids[] = {uint64_t(0), kMatch + 1, kMatch ^ 0x100000000ull, kMatch ^ 0x8000000000000000ull, kOther};
  for (uint64_t id : ids) {
    v.match_id = id;
    CHECK(!mt::IsCurrentEndNotice(d, v));
  }
  Bytes zero = d;
  PutBE(zero, 3, 0, 8);
  v.match_id = 0;
  CHECK(mt::IsCurrentEndNotice(zero, v));  // id 0 is an ordinary value here
}

static constexpr uint64_t kEndA = 0x0A0A0A0A00000001ull, kEndB = 0x0B0B0B0B00000002ull;
using Dests = std::vector<uint32_t>;

static bool KeptIs(const mt::EndKeep& k, uint64_t id, const Bytes& d, const Dests& to) {
  Bytes got_d{9, 9};
  Dests got_to{99};
  return k.For(id, &got_d, &got_to) && got_d == d && got_to == to;
}
static bool KeptNone(const mt::EndKeep& k, uint64_t id) {  // false, and the outputs untouched
  Bytes d{9, 9};
  Dests to{99};
  return !k.For(id, &d, &to) && d == Bytes{9, 9} && to == Dests{99};
}

// Excludes: a destination replaced or doubled, the first bytes kept, a cap of 3 or 5, the fifth pushing one out, the
// fifth's bytes lost, For ignoring the id, another id merged in.
static void EndKeepRows() {
  mt::EndKeep k;
  CHECK(KeptNone(k, kEndA));
  CHECK(KeptNone(k, 0));  // nothing kept is not "id 0 kept"
  Bytes b1{1, 2, 3};
  k.Note(kEndA, b1, 11);
  b1[0] = 77;  // its own copy
  CHECK(KeptIs(k, kEndA, {1, 2, 3}, {11}));
  CHECK(KeptNone(k, kEndB));
  CHECK(KeptNone(k, 0));
  k.Note(kEndA, Bytes{4, 5}, 22);
  CHECK(KeptIs(k, kEndA, {4, 5}, {11, 22}));
  k.Note(kEndA, Bytes{6, 7, 8, 9}, 11);
  CHECK(KeptIs(k, kEndA, {6, 7, 8, 9}, {11, 22}));
  k.Note(kEndA, Bytes{6}, 22);
  CHECK(KeptIs(k, kEndA, {6}, {11, 22}));
  k.Note(kEndA, Bytes{7}, 33);
  k.Note(kEndA, Bytes{8}, 0);  // a destination like any other
  CHECK(KeptIs(k, kEndA, {8}, {11, 22, 33, 0}));
  k.Note(kEndA, Bytes{9, 1}, 55);  // the fifth: ignored; the bytes are the newest all the same
  CHECK(KeptIs(k, kEndA, {9, 1}, {11, 22, 33, 0}));
  k.Note(kEndB, Bytes{3}, 66);
  CHECK(KeptIs(k, kEndB, {3}, {66}));
  CHECK(KeptNone(k, kEndA));
  k.Note(kEndA, Bytes{2}, 22);  // back: nothing of before is left
  CHECK(KeptIs(k, kEndA, {2}, {22}));
  k.Clear();
  CHECK(KeptNone(k, kEndA));
  CHECK(KeptNone(k, 0));
  k.Note(kEndA, Bytes{5}, 44);
  CHECK(KeptIs(k, kEndA, {5}, {44}));
}

// Id 0 is an ordinary id: kept, added to, replaced, cleared.
static void EndKeepIdZero() {
  mt::EndKeep k;
  k.Note(0, Bytes{1}, 11);
  CHECK(KeptIs(k, 0, {1}, {11}));
  k.Note(0, Bytes{2}, 22);
  CHECK(KeptIs(k, 0, {2}, {11, 22}));
  CHECK(KeptNone(k, kEndA));
  k.Clear();
  CHECK(KeptNone(k, 0));
  k.Note(kEndA, Bytes{3}, 33);
  k.Note(0, Bytes{4}, 44);
  CHECK(KeptIs(k, 0, {4}, {44}));
  CHECK(KeptNone(k, kEndA));
}

using EndAct = mt::EndResend::Act;
// n frames of (state, id); the 1-based frames that gave `act`.
static std::vector<int> FramesOf(mt::EndResend& r, int n, uint32_t state, uint64_t id, EndAct act) {
  std::vector<int> out;
  for (int i = 1; i <= n; ++i) {
    if (r.OnFrame(state, id) == act) out.push_back(i);
  }
  return out;
}
static bool Quiet(mt::EndResend& r, int n, uint32_t state, uint64_t id) {
  return int(FramesOf(r, n, state, id, EndAct::kNone).size()) == n;
}

// Excludes: 7 or 9 for 8, a count from the frame before the match end, a count restarted by a send.
static void EndResendEveryEighth() {
  mt::EndResend r;
  CHECK(r.OnFrame(3, kEndA) == EndAct::kNone);  // the frame before: the same id, state 3
  CHECK(Quiet(r, 7, 2, kEndA));
  CHECK(r.sent() == 0);
  CHECK(r.OnFrame(2, kEndA) == EndAct::kSend);  // frame 8
  CHECK(r.sent() == 1);
  CHECK(Quiet(r, 7, 2, kEndA));
  CHECK(r.OnFrame(2, kEndA) == EndAct::kSend);  // frame 16
  CHECK(r.sent() == 2);
}

// Frames 600 (the 75th send), 608 (gave up, once), 616 and on: nothing, whatever the state-2 time; then kLeft.
static void EndResendCap() {
  std::vector<int> want;
  for (int i = 8; i <= 600; i += 8) want.push_back(i);
  mt::EndResend r, g, l;
  for (mt::EndResend* x : {&r, &g, &l}) CHECK(x->OnFrame(3, kEndA) == EndAct::kNone);
  CHECK(FramesOf(r, 5000, 2, kEndA, EndAct::kSend) == want);
  CHECK(want.size() == 75 && r.sent() == 75);
  CHECK(FramesOf(g, 5000, 2, kEndA, EndAct::kGaveUp) == std::vector<int>{608});
  CHECK(FramesOf(l, 5000, 2, kEndA, EndAct::kLeft).empty());
  CHECK(r.OnFrame(0, kEndA) == EndAct::kLeft);  // after the give-up too
  CHECK(r.sent() == 75);
  CHECK(Quiet(r, 20, 0, kEndA));
  CHECK(r.OnFrame(2, kEndA) == EndAct::kNone);  // a new count: the give-up does not outlive the old one
  CHECK(r.sent() == 0);
  CHECK(Quiet(r, 6, 2, kEndA));
  CHECK(r.OnFrame(2, kEndA) == EndAct::kSend);
  CHECK(FramesOf(g, 1, 2, kEndB, EndAct::kLeft) == std::vector<int>{1});  // another id ends a given-up count as well
  CHECK(Quiet(g, 7, 2, kEndB));
  CHECK(g.OnFrame(2, kEndB) == EndAct::kSend);
}

// State 2 left with the same id, with id 0 (the game's end: +0 and +8 zeroed together), to state 3 or 1: kLeft once.
static void EndResendLeft() {
  const std::pair<uint32_t, uint64_t> to[] = {{0, kEndA}, {0, 0}, {3, kEndA}, {1, kEndA}, {3, kEndB}};
  for (const auto& [state, id] : to) {
    mt::EndResend r;
    r.OnFrame(3, kEndA);
    CHECK(FramesOf(r, 8, 2, kEndA, EndAct::kSend) == std::vector<int>{8});
    CHECK(r.OnFrame(state, id) == EndAct::kLeft);
    CHECK(r.sent() == 1);
    CHECK(Quiet(r, 20, state, id));
    CHECK(r.sent() == 1);  // until the next count starts
    r.OnFrame(3, kEndB);
    CHECK(r.sent() == 1);
    CHECK(r.OnFrame(2, kEndB) == EndAct::kNone);
    CHECK(r.sent() == 0);
  }
}

// No kLeft without a send: 7 counted frames, then each way out; and a short count after a long one.
static void EndResendNoLeftWithoutSend() {
  const std::pair<uint32_t, uint64_t> to[] = {{0, kEndA}, {0, 0}, {3, kEndA}, {2, kEndB}, {3, kEndB}};
  for (const auto& [state, id] : to) {
    mt::EndResend r;
    r.OnFrame(3, kEndA);
    CHECK(Quiet(r, 7, 2, kEndA));
    CHECK(r.OnFrame(state, id) == EndAct::kNone);
    CHECK(r.sent() == 0);
  }
  mt::EndResend r;
  r.OnFrame(3, kEndA);
  FramesOf(r, 8, 2, kEndA, EndAct::kSend);
  CHECK(r.OnFrame(0, kEndA) == EndAct::kLeft);
  CHECK(Quiet(r, 3, 2, kEndA));
  CHECK(Quiet(r, 1, 0, kEndA));  // sent() was 1 before this count
}

// Another id inside state 2: kLeft for the old one if it sent, and the new one counts from the next frame.
static void EndResendIdChange() {
  mt::EndResend r;
  r.OnFrame(3, kEndA);
  FramesOf(r, 16, 2, kEndA, EndAct::kSend);
  CHECK(r.OnFrame(2, kEndB) == EndAct::kLeft);
  CHECK(r.sent() == 2);
  CHECK(Quiet(r, 7, 2, kEndB));
  CHECK(r.OnFrame(2, kEndB) == EndAct::kSend);
  CHECK(r.sent() == 1);
  mt::EndResend s;  // silent: the old one's 7 frames are not carried over
  s.OnFrame(3, kEndA);
  CHECK(Quiet(s, 7, 2, kEndA));
  CHECK(Quiet(s, 8, 2, kEndB));
  CHECK(s.OnFrame(2, kEndB) == EndAct::kSend);
  mt::EndResend t;  // the frame before had another id, in state 3
  t.OnFrame(3, kEndA);
  CHECK(Quiet(t, 8, 2, kEndB));
  CHECK(t.OnFrame(2, kEndB) == EndAct::kSend);
  mt::EndResend u;  // two ids taking turns never count
  bool quiet = true;
  for (int i = 0; i < 100; ++i) quiet = Quiet(u, 1, 2, i % 2 ? kEndA : kEndB) && quiet;
  CHECK(quiet);
}

// The first frame ever has no id before it, id 0 included.
static void EndResendFirstFrame() {
  for (uint64_t id : {kEndA, uint64_t(0)}) {
    mt::EndResend r;
    CHECK(Quiet(r, 8, 2, id));
    CHECK(r.OnFrame(2, id) == EndAct::kSend);
    mt::EndResend after;  // id 0 is an ordinary id
    after.OnFrame(3, id);
    CHECK(Quiet(after, 7, 2, id));
    CHECK(after.OnFrame(2, id) == EndAct::kSend);
  }
}

// One frame of another state restarts the count; a state other than 2 never counts.
static void EndResendFlickerAndOtherStates() {
  mt::EndResend r;
  r.OnFrame(3, kEndA);
  CHECK(Quiet(r, 7, 2, kEndA));
  CHECK(r.OnFrame(3, kEndA) == EndAct::kNone);
  CHECK(Quiet(r, 7, 2, kEndA));
  CHECK(r.OnFrame(2, kEndA) == EndAct::kSend);
  CHECK(r.OnFrame(0, kEndA) == EndAct::kLeft);
  CHECK(Quiet(r, 7, 2, kEndA));
  CHECK(r.OnFrame(2, kEndA) == EndAct::kSend);
  CHECK(r.sent() == 1);
  for (uint32_t state : {0u, 1u, 3u, 4u, 0x102u}) {
    mt::EndResend o;
    CHECK(Quiet(o, 2000, state, kEndA) && o.sent() == 0);
  }
}

// Reset: silent (no kLeft later), sent() 0, and the next frame is a first one again.
static void EndResendReset() {
  mt::EndResend r;
  r.OnFrame(3, kEndA);
  FramesOf(r, 8, 2, kEndA, EndAct::kSend);
  r.Reset();
  CHECK(r.sent() == 0);
  CHECK(Quiet(r, 1, 0, kEndA));
  r.Reset();
  CHECK(Quiet(r, 8, 2, kEndA));  // the first does not count
  CHECK(r.OnFrame(2, kEndA) == EndAct::kSend);
  mt::EndResend g;  // after a give-up
  g.OnFrame(3, kEndA);
  FramesOf(g, 700, 2, kEndA, EndAct::kSend);
  g.Reset();
  CHECK(Quiet(g, 8, 2, kEndA));
  CHECK(g.OnFrame(2, kEndA) == EndAct::kSend);
  CHECK(g.sent() == 1);
  mt::EndResend h;  // the id of before a Reset is forgotten (id 0 too)
  h.OnFrame(3, 0);
  h.Reset();
  CHECK(Quiet(h, 8, 2, 0));
  CHECK(h.OnFrame(2, 0) == EndAct::kSend);
}

static void EndLineTexts() {
  CHECK(mt::EndResendLine(1, 0x00000A11CE00BEEFull) == "match-end resend to=1 id=00000a11ce00beef");
  CHECK(mt::EndResendLine(0, 0) == "match-end resend to=0 id=0000000000000000");
  CHECK(mt::EndResendLine(3, 0xFEDCBA9876543210ull) == "match-end resend to=3 id=fedcba9876543210");
  CHECK(mt::EndLeftLine(1) == "match-end left state 2 after 1 resends");
  CHECK(mt::EndLeftLine(75) == "match-end left state 2 after 75 resends");
  CHECK(mt::EndGaveUpLine() == "match-end resend gave up after 75");
}

// ---- Match-box plan Task 1: the match box's delay and fighters ----
//
// BoxView builds a view by hand (ids in table order, the rest 0, as ReadNetmatch leaves them) so each row sets only
// what it tests. Every BoxMatchOf value row compares the whole BoxMatch with ==, so a slot past others_count that is
// not 0 shows. The ids are distinct 64-bit values with distinct high and low halves (a truncation to 32 bits shows).
// BoxPing's ping_of is a table lookup; an id outside the table has no ping, and every call is recorded.

static mt::NetmatchView BoxView(uint32_t state, uint32_t members, std::initializer_list<uint64_t> ids,
                                uint32_t delay) {
  mt::NetmatchView v;
  v.state = state;
  v.members = members;
  uint32_t i = 0;
  for (uint64_t id : ids) v.ids[i++] = id;
  v.delay = delay;
  return v;
}

static mt::BoxMatch Box(uint32_t delay, std::initializer_list<uint64_t> others) {
  mt::BoxMatch b;
  b.delay = delay;
  for (uint64_t id : others) b.others[b.others_count++] = id;
  return b;
}

struct PingTable {
  std::vector<std::pair<uint64_t, std::optional<uint32_t>>> rows;
  std::vector<uint64_t> asked;
  std::optional<uint32_t> operator()(uint64_t id) {
    asked.push_back(id);
    for (const auto& r : rows) {
      if (r.first == id) return r.second;
    }
    return std::nullopt;
  }
};

static std::optional<uint32_t> PingOf(const mt::BoxMatch& m, PingTable& t) {
  return mt::BoxPing(m, [&t](uint64_t id) { return t(id); });
}

static void TestMatchBox() {
  constexpr uint64_t kMe = 0x1E1E1E1E00000001ull;
  constexpr uint64_t kA = 0xA1A2A3A4A5A6A7A8ull;
  constexpr uint64_t kB = 0xB1B2B3B4B5B6B7B8ull;
  constexpr uint64_t kC = 0xC1C2C3C4C5C6C7C8ull;
  constexpr uint64_t kD = 0xD1D2D3D4D5D6D7D8ull;

  // PublishedBox (called first in main: nothing published before this)
  CHECK(!mt::PublishedBox().has_value());  // none before any publish
  mt::PublishBox(Box(4, {kA}));
  CHECK(mt::PublishedBox() == Box(4, {kA}));  // the value after PublishBox
  mt::PublishBox(Box(7, {kA, kB, kC}));
  CHECK(mt::PublishedBox() == Box(7, {kA, kB, kC}));  // the newest value replaces the one before
  mt::PublishBox(std::nullopt);
  CHECK(!mt::PublishedBox().has_value());  // none after PublishBox(nullopt)

  // BoxMatchOf: values
  CHECK(mt::BoxMatchOf(BoxView(3, 2, {kA, kMe}, 4), kMe) == Box(4, {kA}));            // the base row
  CHECK(mt::BoxMatchOf(BoxView(3, 2, {kMe, kB}, 4), kMe) == Box(4, {kB}));            // local id first
  CHECK(mt::BoxMatchOf(BoxView(3, 4, {kA, kMe, kB, kC}, 4), kMe) == Box(4, {kA, kB, kC}));  // members 4
  CHECK(mt::BoxMatchOf(BoxView(3, 4, {kA, kB, kC, kMe}, 4), kMe) == Box(4, {kA, kB, kC}));  // local id in the last slot
  CHECK(mt::BoxMatchOf(BoxView(3, 3, {kA, kB, kMe}, 4), kMe) == Box(4, {kA, kB}));          // members 3
  CHECK(mt::BoxMatchOf(BoxView(3, 5, {kA, kMe, kB, kC}, 4), kMe) == Box(4, {kA, kB, kC}));  // members 5: clamped to 4
  CHECK(mt::BoxMatchOf(BoxView(3, 9, {kA, kMe, kB, kC}, 4), kMe) == Box(4, {kA, kB, kC}));  // members 9: clamped to 4
  CHECK(mt::BoxMatchOf(BoxView(3, 2, {kA, kMe, kC, kD}, 4), kMe) == Box(4, {kA}));  // ids past members are not read
  CHECK(mt::BoxMatchOf(BoxView(3, 2, {0, kMe}, 4), kMe) == Box(4, {0}));            // an other id of 0 is kept
  CHECK(mt::BoxMatchOf(BoxView(3, 2, {kA, kMe}, 1), kMe) == Box(1, {kA}));          // delay 1: the lowest that passes
  CHECK(mt::BoxMatchOf(BoxView(3, 2, {kA, kMe}, 10), kMe) == Box(10, {kA}));        // delay 10: the highest that passes

  // BoxMatchOf: none
  CHECK(!mt::BoxMatchOf(BoxView(2, 2, {kA, kMe}, 4), kMe).has_value());  // state 2
  CHECK(!mt::BoxMatchOf(BoxView(0, 2, {kA, kMe}, 4), kMe).has_value());  // state 0
  CHECK(!mt::BoxMatchOf(BoxView(4, 2, {kA, kMe}, 4), kMe).has_value());  // state 4
  CHECK(!mt::BoxMatchOf(BoxView(3, 2, {kA, kB}, 4), kMe).has_value());   // the local id is not a member (a watcher)
  CHECK(!mt::BoxMatchOf(BoxView(3, 2, {kA, kMe}, 4), 0).has_value());    // local id 0
  CHECK(!mt::BoxMatchOf(BoxView(3, 2, {0, kB}, 4), 0).has_value());      // local id 0 beside a slot holding 0
  CHECK(!mt::BoxMatchOf(BoxView(3, 1, {kMe}, 4), kMe).has_value());      // members 1
  CHECK(!mt::BoxMatchOf(BoxView(3, 2, {kA, kMe}, 0), kMe).has_value());  // delay 0
  CHECK(!mt::BoxMatchOf(BoxView(3, 2, {kA, kMe}, 11), kMe).has_value()); // delay 11

  // BoxPing
  {
    PingTable t{{{kA, 42u}}, {}};
    CHECK(PingOf(Box(4, {kA}), t) == std::optional<uint32_t>(42));  // one other
  }
  {
    PingTable t{{{kA, 10u}, {kB, 90u}, {kC, 50u}}, {}};
    CHECK(PingOf(Box(4, {kA, kB, kC}), t) == std::optional<uint32_t>(90));  // the largest in the middle
    CHECK((t.asked == std::vector<uint64_t>{kA, kB, kC}));                  // ping_of is called with the ids, in order
  }
  {
    PingTable t{{{kA, 90u}, {kB, 10u}, {kC, 50u}}, {}};
    CHECK(PingOf(Box(4, {kA, kB, kC}), t) == std::optional<uint32_t>(90));  // the largest first
  }
  {
    PingTable t{{{kA, 10u}, {kB, 50u}, {kC, 90u}}, {}};
    CHECK(PingOf(Box(4, {kA, kB, kC}), t) == std::optional<uint32_t>(90));  // the largest last
  }
  {
    PingTable t{{{kA, 10u}, {kB, std::nullopt}}, {}};
    CHECK(!PingOf(Box(4, {kA, kB}), t).has_value());  // the missing one last
  }
  {
    PingTable t{{{kA, std::nullopt}, {kB, 10u}}, {}};
    CHECK(!PingOf(Box(4, {kA, kB}), t).has_value());  // the missing one first
  }
  {
    PingTable t{{{kA, 0u}}, {}};
    CHECK(PingOf(Box(4, {kA}), t) == std::optional<uint32_t>(0));  // a ping of 0 is a ping
  }
  {
    PingTable t{{{0, std::nullopt}}, {}};
    CHECK(!PingOf(Box(4, {0}), t).has_value());  // other id 0 with no ping
  }
  {
    PingTable t{{{kA, 42u}}, {}};
    CHECK(!PingOf(Box(4, {}), t).has_value());  // others_count 0: none (ruling MB-T1b)
  }
}

// ---- Custom costumes Task 7: scene generator resync gate & per-match tracker ----
static void TestSceneGenResync() {
  // ShouldResyncSceneGenerator: true iff in_room && custom_sync
  CHECK(!mt::ShouldResyncSceneGenerator(false, false));
  CHECK(!mt::ShouldResyncSceneGenerator(false, true));
  CHECK(!mt::ShouldResyncSceneGenerator(true, false));
  CHECK(mt::ShouldResyncSceneGenerator(true, true));

  // Retail-only match: zero resync frames, emits once on netmatch state 0
  {
    mt::SceneGenTracker tr;
    CHECK(!tr.FinishIfEnded(0, 0).has_value());
    CHECK(!tr.FinishAndReset().has_value());
    CHECK(!tr.OnFightStep(101, false, false, false).has_value());
    CHECK(!tr.OnFightStep(101, false, false, false).has_value());
    CHECK(!tr.FinishIfEnded(3, 101).has_value());
    const auto done = tr.FinishIfEnded(0, 101);
    CHECK(done.has_value());
    if (done) {
      CHECK(!done->custom_sync);
      CHECK(done->gen_sync_frames == 0);
      CHECK(done->gen_sync_locked == 0);
      CHECK(mt::SceneGenSyncLine(*done) == "scene-gen sync: custom_sync=0 gen_sync_frames=0 gen_sync_locked=0");
    }
    CHECK(!tr.FinishIfEnded(0, 0).has_value());
  }

  // Mixed match: counts resynced and locked frames, emits on match_id change
  {
    mt::SceneGenTracker tr;
    CHECK(!tr.OnFightStep(202, true, true, false).has_value());
    CHECK(!tr.OnFightStep(202, true, false, true).has_value());
    CHECK(!tr.OnFightStep(202, true, true, false).has_value());
    CHECK(!tr.FinishIfEnded(3, 202).has_value());
    const auto done = tr.FinishIfEnded(3, 203);
    CHECK(done.has_value());
    if (done) {
      CHECK(done->custom_sync);
      CHECK(done->gen_sync_frames == 2);
      CHECK(done->gen_sync_locked == 1);
      CHECK(mt::SceneGenSyncLine(*done) == "scene-gen sync: custom_sync=1 gen_sync_frames=2 gen_sync_locked=1");
    }
    CHECK(!tr.FinishAndReset().has_value());
  }

  // Direct match_id switch inside OnFightStep flushes old match and starts fresh
  {
    mt::SceneGenTracker tr;
    CHECK(!tr.OnFightStep(301, true, true, false).has_value());
    CHECK(!tr.OnFightStep(301, true, true, false).has_value());
    const auto prev = tr.OnFightStep(302, false, false, false);
    CHECK(prev.has_value());
    if (prev) {
      CHECK(prev->custom_sync);
      CHECK(prev->gen_sync_frames == 2);
      CHECK(prev->gen_sync_locked == 0);
    }
    const auto next = tr.FinishAndReset();
    CHECK(next.has_value());
    if (next) {
      CHECK(!next->custom_sync);
      CHECK(next->gen_sync_frames == 0);
      CHECK(next->gen_sync_locked == 0);
    }
    CHECK(!tr.FinishAndReset().has_value());
  }
}

int main() {
  TestMatchBox();  // first: PublishedBox's "none before any publish" needs no publish before it (match-box Task 1)
  AcceptsCounts1To4();
  RefusesCount5();
  ParseInputRefusesLengthNotOfCountForm();
  RefusesInputWithVoice();
  ParseInputReadsFields();
  ParseInputRefusesControl();
  AcceptsFrame7FFFFFFF();
  ParseInputRefusesWrongLength();
  ParseInputRefusesOtherType();
  ParseInputRefusesCount0();
  ParseInputAndIsBundleSafeOnTinyInputs();
  PrefixSweepRefusesEveryTruncation();
  PlainInputIsNotBundle();
  BundleStartsWithMagicAndIsBundle();
  IsBundleNearMiss();
  PrimaryOnlyIsUnchanged();
  RoundTripFivePieces();
  AcceptsBundleOfOne();
  RefusesTruncatedHeader();
  RefusesWrongMagic();
  RefusesVersion2();
  RefusesVersion0And255();
  RefusesCount0();
  RefusesCount6();
  RefusesTrailingByte();
  RefusesShortPiece();
  RefusesTruncatedLengthField();
  RefusesRepeatOfOtherSender();
  RefusesRepeatOfOtherMatch();
  RefusesNestedBundle();
  RefusesNonInputPiece();
  RefusesBadPrimary();
  NoteFirstTimeTrueThenFalse();
  HasNeedsMatchAndSender();
  NewMatchIdForgetsOldFrames();
  LateInputOfReplacedMatchIsIgnored();
  MemberCannotClearAnotherRow();
  WindowSlides();
  NinthMemberEvictsStalestRow();
  EvictionPicksStalestNotFirst();
  SenderChangeClearsRow();
  JumpOf64ClearsWindow();
  Frame64BehindIsRefused();
  HasSkipsRowsOfOtherMatchOrSender();
  FrameBelowWindowIsFalseAndHarmless();
  ClearKeepsSeqRising();
  LastNoteSeqRisesOnlyOnNewFrames();
  WindowHandlesFramesNearUint32Max();
  LowFrames();
  ZeroIdsAreOrdinary();
  LastNoteSeqTwoRowsSameSender();
  HasAnyRow();
  OnlyOneReplacedIdIsRemembered();
  AllTrueWaits();
  DefaultWaitInputsDoNotWait();
  OnlineRoomOffDoesNotWait();
  OutOfScopeDoesNotWait();
  StateOneDoesNotWait();
  StateNotThreeDoesNotWait();
  ThreeMembersDoNotWait();
  MembersNotTwoDoNotWait();
  EndArmedDoesNotWait();
  NotMemberDoesNotWait();
  OthersReadyDoesNotWait();
  CapZeroIsOff();
  NegativeCapIsOff();
  GiveUpAfterEightCapped();
  UncappedWaitResetsCount();
  InTimeFrameResetsCount();
  OutOfScopeFrameDoesNotResetCount();
  SilentPeerWithFlickerCostsEightWaits();
  ResetOnNewMatch();
  GiveUpAgainAfterRearm();
  ArmedWithSameSeqStaysFalse();
  RearmedStaysArmedWhenSeqFalls();
  PendingSurvivesFramesWithoutWait();
  RearmNeedsGreaterSeq();
  ArmedDoesNotTouchPending();
  ResetClearsCountAndPending();
  MeterLineFieldsInOrder();
  MeterLineSelectScope();
  // Task 5
  OtherMembersBitMeansReady();
  TableEntryMeansReady();
  NeitherMeansNotReady();
  LocalNotInTableIsWatcher();
  TickIsCounterPlusOne();
  ThreeMembersReported();
  BitOfMemberIndexNotOfPosition();
  TickWrapsToZero();
  AllOthersNeededNotAny();
  ZeroLocalIdIsNeverMember();
  OneMemberIsReady();
  ReadWaitInputsCopiesFields();
  FindLocalReadsAtMostFourIds();
  ReadWaitInputsReadsAtMostFourIds();
  ReadNetmatchDecodesBigEndian();
  ReadNetmatchReadsAtMostFourIds();
  LocalIdAtBounds();
  WaitEndsWhenReady();
  WaitStopsAtCap();
  WaitDeadlineFixedAtStart();
  WaitReadyAtEntryNoWait();
  WaitCapZeroOrNegativeNoWait();
  WaitRemainingZeroIsCapped();
  WaitReadyAtDeadlineNotCapped();
  WaitedNeverNegative();
  StepNotCalledLastFrameIsOutOfScope();
  SelectCallerOutOfScopeAtZero();
  SelectCallerInScopeAtOne();
  TakeClears();
  TwoStepsInOneFrameEitherFight();
  RoleLineMemberAndWatcher();
  GaveUpLineText();
  TickDeltaCountsAdvance();
  TickDeltaZeroOnNewMatch();
  TickDeltaZeroWhenTickFalls();
  ClampsCvarValues();
  MatchIdWatchSeesEveryChange();
  RoleOncePerMatchAtState3();
  MeterWindowOncePerSecond();
  FrameWaitAsksOtherMembersSeq();
  FrameWaitRearmsWhenOtherSeqRises();
  FrameWaitOwnSeqDoesNotRearm();
  FrameWaitFlickerStillGivesUp();
  FrameWaitInTimeArrivalResets();
  FrameWaitNoSeqReadWithoutTwoMembers();
  FrameWaitNoRearmOnFrameThatDoesNotWait();
  // Task 7
  MemberInputPasses();
  NonMemberInputRefused();
  IdleStateRefusesNonMember();
  WrongLengthsAreAsMeant();
  NonMemberInputOfWrongLengthRefused();
  MemberInputOfWrongLengthRefused();
  ControlFromAnyonePasses();
  NonType9Passes();
  ShortDatagramPasses();
  ShortType9Refused();
  MembersAboveFourReadsFour();
  RecvGuardedSkipsRefused();
  RecvGuardedPassesWithoutView();
  RecvGuardedReadsViewOnce();
  RecvGuardedFalseWhenOnlyRefused();
  GuardLineOncePerSecond();
  // Task 7b
  LegalStartPasses();
  IllegalStartRefused();
  StartSizes();
  OtherControlsUnchanged();
  ReadyWordsLegal();
  ReadyFighterMarkers();  // delay rule Task 1
  ReadyOtherSubtypesPass();
  RecvGuardedRefusesIllegalStart();
  // Task 8a
  ClassifyStepKinds();
  ClassifyStepConditions();
  ClassifyStepTickIndex();
  ShouldTakeTerms();
  TakeInputsStopsAtNone();
  TakeInputsShortNotDispatched();
  TakeInputsBounded();
  TakeInputsDispatchesInOrder();
  PassOrderWaitAloneStalls();
  PassOrderTakeAdvances();
  PassOrderBitNeedsNoTake();
  PassOrderNothingArrivedStalls();
  PassOrderWaitZeroNeverTakes();
  // Task 8b
  IsEndAckRows();
  EndAckDropperTimes();
  EndAckDropperFromZero();
  EndAckDropperWraps();
  EndAckDropperOthers();
  IsEndNoticeRows();
  IsCurrentEndNoticeRows();
  EndKeepRows();
  EndKeepIdZero();
  EndResendEveryEighth();
  EndResendCap();
  EndResendLeft();
  EndResendNoLeftWithoutSend();
  EndResendIdChange();
  EndResendFirstFrame();
  EndResendFlickerAndOtherStates();
  EndResendReset();
  EndLineTexts();
  // Custom costumes Task 7
  TestSceneGenResync();
  // Wave 2: 5.1 resend upper-bound deadlock, 5.2 case 0x0F OOB roster check, 5.4 packet 0x0B departed host
  {  // 5.1: delay == 1 requesting tick + 1 (already sent in last_sent)
    CHECK(mt::ResendDelayOverride(0x80000000u | 11u, 10, 1, 11) == 2u);  // tick 10, delay 1 -> needs 2
    CHECK(mt::ResendDelayOverride(0x80000000u | 12u, 10, 1, 12) == 3u);  // Send-Before-Wait tick + delay + 1
    CHECK(mt::ResendDelayOverride(0x80000000u | 10u, 10, 1, 11) == 0u);  // <= tick + delay - 1 already accepted
    CHECK(mt::ResendDelayOverride(0x80000000u | 13u, 10, 1, 12) == 0u);  // > last_sent: never sent yet
    CHECK(mt::ResendDelayOverride(0x80000000u | 11u, 10, 1, 42) == 0u);  // overwritten in 32-slot ring (42 - 11 >= 31)
    CHECK(mt::ResendDelayOverride(11u, 10, 1, 11) == 0u);                // normal frame, not resend request
    CHECK(mt::ResendDelayOverride(0xFFFFFFFDu, 10, 1, 11) == 0u);        // control frame >= 0xFFFFFFFC
  }
  {  // 1b: frame 0 is neutral at a delay of 0. Addresses by hand: ring 0x830C1CFC, 0xE00 a member, 0x1C a sub-slot.
    mt::NetmatchView v;
    v.state = 3;
    v.members = 2;
    v.ids[0] = kOther;
    v.ids[1] = kLocal;
    v.tick = 0;
    v.delay = 0;
    const std::optional<uint32_t> none;
    CHECK(mt::FirstTickInputAt(v, kLocal, 0) == std::optional<uint32_t>(0x830C2AFCu));  // member 1, sub-slot 0 (joiner)
    CHECK(mt::FirstTickInputAt(v, kLocal, 1) == std::optional<uint32_t>(0x830C2B18u));  // sub-slot 1
    CHECK(mt::FirstTickInputAt(v, kOther, 1) == std::optional<uint32_t>(0x830C1D18u));  // member 0 (the host starts at 1)
    CHECK(mt::FirstTickInputAt(v, kLocal, 3) == std::optional<uint32_t>(0x830C2B50u));  // the last sub-slot
    CHECK(mt::FirstTickInputAt(v, kLocal, 4) == none);                                  // past the slot
    CHECK(mt::FirstTickInputAt(v, kThird, 0) == none);                                  // a spectator stores nothing
    CHECK(mt::FirstTickInputAt(v, 0, 0) == none);
    v.delay = 1;  // the store went to frame 1: a real input
    CHECK(mt::FirstTickInputAt(v, kLocal, 0) == none);
    v.delay = 0;
    v.tick = 1;
    CHECK(mt::FirstTickInputAt(v, kLocal, 0) == none);
    v.tick = 32;  // the same ring slot 32 ticks later
    CHECK(mt::FirstTickInputAt(v, kLocal, 0) == none);
    v.tick = 0xFFFFFFFFu;  // tick + delay wraps to 0
    v.delay = 1;
    CHECK(mt::FirstTickInputAt(v, kLocal, 0) == none);
    v.tick = 0;
    v.delay = 0;
    v.state = 2;  // no match runs
    CHECK(mt::FirstTickInputAt(v, kLocal, 0) == none);
  }
  {  // 5.2: room_HostOnClientRequest (82434D48) case 0x0F mode 3 XUID roster bounds check
    const uint64_t roster[2] = {kLocal, kOther};
    CHECK(mt::Mode3ChoiceHasMember(0x0F, 3, 7, 7, 2, roster, kOther));
    CHECK(!mt::Mode3ChoiceHasMember(0x0F, 3, 7, 7, 2, roster, kThird));   // missing XUID -> reject OOB
    CHECK(!mt::Mode3ChoiceHasMember(0x0F, 3, 7, 7, 0, roster, kLocal));   // empty roster -> reject OOB
    CHECK(mt::Mode3ChoiceHasMember(0x0F, 2, 7, 7, 2, roster, kThird));    // mode 2 uses safe room_SetMemberChoiceByXuid
    CHECK(mt::Mode3ChoiceHasMember(0x1E, 3, 7, 7, 2, roster, kThird));    // non-0x0F sub-kind untouched
    CHECK(mt::Mode3ChoiceHasMember(0x0F, 3, 7, 8, 2, roster, kThird));    // mismatched room_seq ignored by guest anyway
  }
  {  // 5.4: packet 0x0B departed-host fallback
    uint8_t pkt[0x15] = {};
    // length check: u16(pkt+0) + u16(pkt+0xB) + 2 == 0x15 -> 0x13 + 0 + 2 == 0x15
    pkt[0] = 0x00; pkt[1] = 0x13;
    pkt[2] = 0x0B;
    for (int i = 0; i < 8; ++i) pkt[0x0D + i] = uint8_t(kOther >> (56 - 8 * i));
    CHECK(mt::IsHostDepartPacket0B(pkt, 0x15, 2, kOther, kLocal));
    CHECK(!mt::IsHostDepartPacket0B(pkt, 0x14, 2, kOther, kLocal));       // wrong len
    CHECK(!mt::IsHostDepartPacket0B(pkt, 0x15, 1, kOther, kLocal));       // < 2 members
    CHECK(!mt::IsHostDepartPacket0B(pkt, 0x15, 2, kThird, kLocal));       // sender != current host (0x0A already handled)
    CHECK(!mt::IsHostDepartPacket0B(pkt, 0x15, 2, kOther, kOther));       // sender == local
    pkt[2] = 0x0A;
    CHECK(!mt::IsHostDepartPacket0B(pkt, 0x15, 2, kOther, kLocal));       // wrong type
  }
  {  // 5.5: spectator idle XZ drift convergence
    float ox = 0.0f, oz = 0.0f;
    CHECK(!mt::ConvergeSpectatorXZ(1.0f, 2.0f, 1.0f, 2.0f, &ox, &oz));     // exact match
    CHECK(!mt::ConvergeSpectatorXZ(1.0f, 2.0f, 1.01f, 2.0f, &ox, &oz));    // <= 0.02f deadzone
    CHECK(!mt::ConvergeSpectatorXZ(1.0f, 2.0f, 2.5f, 2.0f, &ox, &oz));     // > 1.0f already snapped by guest
    CHECK(mt::ConvergeSpectatorXZ(1.0f, 2.0f, 1.4f, 2.0f, &ox, &oz));      // sub-meter drift converges 25%
    CHECK(ox > 1.09f && ox < 1.11f && oz > 1.99f && oz < 2.01f);
  }
  {  // Tag spectator stage/camera sync trailer (sub_824F5F48 / sub_824F60B8)
    static_assert(mt::kTagStageTrailerOffset == 12u);
    static_assert(mt::kTagStageTrailerOffset + mt::kTagStageTrailerBytes == 23u);  // 76 + 23 == 99-byte record
    CHECK(mt::ClassifyRelayStage(6, 0) == mt::TagStageKind::kStage6);
    CHECK(mt::ClassifyRelayStage(21, 4) == mt::TagStageKind::kStage6);
    CHECK(mt::ClassifyRelayStage(8, 0) == mt::TagStageKind::kStage8);
    CHECK(mt::ClassifyRelayStage(21, 3) == mt::TagStageKind::kStage8);
    CHECK(mt::ClassifyRelayStage(21, 0) == mt::TagStageKind::kTiered);
    CHECK(mt::ClassifyRelayStage(0, 0) == mt::TagStageKind::kTiered);
    CHECK(mt::ClassifyRelayStage(14, 1) == mt::TagStageKind::kTiered);

    // Tiered stages always emit 0xA5; Stage 8 always emits 0xA8; Stage 6 alternates 0xA8 (1/4) and 0xA6 (3/4).
    CHECK(mt::SelectTagStageMagic(mt::TagStageKind::kTiered, 0) == mt::kTagStageMagicTier);
    CHECK(mt::SelectTagStageMagic(mt::TagStageKind::kTiered, 1) == mt::kTagStageMagicTier);
    CHECK(mt::SelectTagStageMagic(mt::TagStageKind::kStage8, 0) == mt::kTagStageMagicStage8);
    CHECK(mt::SelectTagStageMagic(mt::TagStageKind::kStage8, 3) == mt::kTagStageMagicStage8);
    CHECK(mt::SelectTagStageMagic(mt::TagStageKind::kStage6, 0) == mt::kTagStageMagicStage8);
    CHECK(mt::SelectTagStageMagic(mt::TagStageKind::kStage6, 1) == mt::kTagStageMagicStage6);
    CHECK(mt::SelectTagStageMagic(mt::TagStageKind::kStage6, 2) == mt::kTagStageMagicStage6);
    CHECK(mt::SelectTagStageMagic(mt::TagStageKind::kStage6, 3) == mt::kTagStageMagicStage6);
    CHECK(mt::SelectTagStageMagic(mt::TagStageKind::kStage6, 4) == mt::kTagStageMagicStage8);

    // Backwards-compatible: 0x00 from older hosts is rejected for all stage kinds; cross-kind magics rejected.
    CHECK(!mt::AcceptTagStageMagic(0x00, mt::TagStageKind::kTiered));
    CHECK(!mt::AcceptTagStageMagic(0x00, mt::TagStageKind::kStage6));
    CHECK(!mt::AcceptTagStageMagic(0x00, mt::TagStageKind::kStage8));
    CHECK(mt::AcceptTagStageMagic(mt::kTagStageMagicTier, mt::TagStageKind::kTiered));
    CHECK(!mt::AcceptTagStageMagic(mt::kTagStageMagicStage6, mt::TagStageKind::kTiered));
    CHECK(!mt::AcceptTagStageMagic(mt::kTagStageMagicStage8, mt::TagStageKind::kTiered));
    CHECK(mt::AcceptTagStageMagic(mt::kTagStageMagicStage6, mt::TagStageKind::kStage6));
    CHECK(mt::AcceptTagStageMagic(mt::kTagStageMagicStage8, mt::TagStageKind::kStage6));
    CHECK(!mt::AcceptTagStageMagic(mt::kTagStageMagicTier, mt::TagStageKind::kStage6));
    CHECK(mt::AcceptTagStageMagic(mt::kTagStageMagicStage8, mt::TagStageKind::kStage8));
    CHECK(!mt::AcceptTagStageMagic(mt::kTagStageMagicStage6, mt::TagStageKind::kStage8));
    CHECK(!mt::AcceptTagStageMagic(mt::kTagStageMagicTier, mt::TagStageKind::kStage8));
  }
  {  // Spectator smoothness: ParseSpectatorBlock (type 0x10, kind 4/5, size 0x29D)
    auto make_spec = [](uint64_t sender, uint32_t stream_key, uint32_t kind, uint32_t block_seq,
                        uint64_t group_head) {
      Bytes b(mt::kSpectatorBlockSize, 0);
      PutBE(b, 0, mt::kSpectatorBlockSize - 2u, 2);  // +0 u16 gameDataLen
      b[2] = 0x10u;                                  // +2 type 16
      PutBE(b, 0x0Du, sender, 8);
      PutBE(b, 0x15u, stream_key, 4);
      PutBE(b, 0x1Du, kind, 4);
      PutBE(b, 0x21u, block_seq, 4);
      PutBE(b, 0x27Du, group_head, 8);
      return b;
    };

    const Bytes p4 = make_spec(kOther, 0x1234u, 4u, 77u, kLocal);
    const auto info4 = mt::ParseSpectatorBlock(p4);
    CHECK(info4.has_value());
    CHECK(info4->sender_id == kOther);
    CHECK(info4->stream_key == 0x1234u);
    CHECK(info4->kind == 4u);
    CHECK(info4->block_seq == 77u);
    CHECK(info4->group_head == kLocal);

    // Kind 5 with bit 31 set (masked by retail 824395E0) is valid.
    const Bytes p5 = make_spec(kOther, 0x5678u, 0x80000005u, 999u, 0u);
    const auto info5 = mt::ParseSpectatorBlock(p5);
    CHECK(info5.has_value());
    CHECK(info5->kind == 5u);
    CHECK(info5->block_seq == 999u);

    // Rejects wrong kind (e.g. kind 10 close, kind 0xB viewer table), wrong type, wrong size, wrong header len.
    CHECK(!mt::ParseSpectatorBlock(make_spec(kOther, 1u, 10u, 0u, 0u)).has_value());
    CHECK(!mt::ParseSpectatorBlock(make_spec(kOther, 1u, 0xBu, 0u, 0u)).has_value());
    Bytes bad_type = p4;
    bad_type[2] = 9u;
    CHECK(!mt::ParseSpectatorBlock(bad_type).has_value());
    Bytes bad_size = p4;
    bad_size.pop_back();
    CHECK(!mt::ParseSpectatorBlock(bad_size).has_value());
    Bytes bad_len = p4;
    PutBE(bad_len, 0, mt::kSpectatorBlockSize - 3u, 2);
    CHECK(!mt::ParseSpectatorBlock(bad_len).has_value());
    Bytes bad_voice = p4;
    PutBE(bad_voice, 0x0Bu, 1u, 2);  // voice_len non-zero breaks gameDataLen + voiceLen + 2 == 0x29D
    CHECK(!mt::ParseSpectatorBlock(bad_voice).has_value());
  }
  {  // Spectator smoothness: RecoverSpectatorRing (sub_8243ADF8 post-step skip)
    mt::SpectatorRingView r{};
    r.state = 5u;
    r.cur_chunk = 10u;
    r.sub_frame = 0u;
    r.record_idx = (10u & 3u) * 6u;
    r.stream_key = 42u;
    r.stall_frames = mt::kSpectatorSkipGraceFrames - 1u;  // still within grace window
    r.slot_state[10u & 3u] = 0u;
    r.slot_state[11u & 3u] = 1u;
    CHECK(!mt::RecoverSpectatorRing(&r));
    CHECK(r.cur_chunk == 10u && r.slot_state[11u & 3u] == 1u);

    // At grace threshold: skips missing chunk 10 -> starts buffered chunk 11 immediately.
    r.stall_frames = mt::kSpectatorSkipGraceFrames;
    CHECK(mt::RecoverSpectatorRing(&r));
    CHECK(r.cur_chunk == 11u);
    CHECK(r.sub_frame == 0u);
    CHECK(r.record_idx == (11u & 3u) * 6u);
    CHECK(r.stall_frames == 0u);
    CHECK(r.slot_state[11u & 3u] == 2u);

    // Picks smallest filled offset when both +2 and +3 are filled.
    mt::SpectatorRingView r2{};
    r2.state = 5u;
    r2.cur_chunk = 20u;
    r2.stall_frames = mt::kSpectatorSkipGraceFrames;
    r2.slot_state[20u & 3u] = 0u;
    r2.slot_state[21u & 3u] = 0u;
    r2.slot_state[22u & 3u] = 1u;
    r2.slot_state[23u & 3u] = 1u;
    CHECK(mt::RecoverSpectatorRing(&r2));
    CHECK(r2.cur_chunk == 22u);
    CHECK(r2.slot_state[22u & 3u] == 2u);
    CHECK(r2.slot_state[23u & 3u] == 1u);
    CHECK(r2.record_idx == (22u & 3u) * 6u);

    // No-op when no future slot is filled (preserves retail stall_frames > 60 stream-end timeout).
    mt::SpectatorRingView end_r{};
    end_r.state = 5u;
    end_r.cur_chunk = 30u;
    end_r.stall_frames = 55u;
    CHECK(!mt::RecoverSpectatorRing(&end_r));
    CHECK(end_r.cur_chunk == 30u && end_r.stall_frames == 55u);

    // No-op when already playing, or when state != 5 (fighter recording or idle).
    mt::SpectatorRingView playing{};
    playing.state = 5u;
    playing.cur_chunk = 10u;
    playing.stall_frames = 10u;
    playing.slot_state[10u & 3u] = 2u;
    playing.slot_state[11u & 3u] = 1u;
    CHECK(!mt::RecoverSpectatorRing(&playing));

    mt::SpectatorRingView fighter{};
    fighter.state = 1u;
    fighter.cur_chunk = 10u;
    fighter.stall_frames = 10u;
    fighter.slot_state[11u & 3u] = 1u;
    CHECK(!mt::RecoverSpectatorRing(&fighter));

    // Handles uint32_t cur_chunk wraparound cleanly.
    mt::SpectatorRingView wrap{};
    wrap.state = 5u;
    wrap.cur_chunk = 0xFFFFFFFFu;
    wrap.stall_frames = mt::kSpectatorSkipGraceFrames;
    wrap.slot_state[3u] = 0u;
    wrap.slot_state[0u] = 1u;  // chunk 0
    CHECK(mt::RecoverSpectatorRing(&wrap));
    CHECK(wrap.cur_chunk == 0u);
    CHECK(wrap.slot_state[0u] == 2u);
    CHECK(wrap.record_idx == 0u);
  }
  {  // Spectator smoothness: SpectatorPlayTracker (blocks loc_82439720 late-duplicate rewind)
    mt::SpectatorPlayTracker tr;
    // Before any chunk has played (e.g. chunk 11 arrived before chunk 10 on stream open), allow out-of-order 10.
    tr.ObserveStep(5u, 7u, 11u, 1u);
    CHECK(!tr.ShouldDropLateRewind(5u, 7u, 11u, 1u, 4u, 7u, 10u));

    // Once chunk 10 has played, finishing 10 -> stalling on missing 11: late duplicate of 10 or 9 MUST be dropped.
    tr.ObserveStep(5u, 7u, 10u, 2u);
    CHECK(tr.ShouldDropLateRewind(5u, 7u, 11u, 0u, 4u, 7u, 10u));
    CHECK(tr.ShouldDropLateRewind(5u, 7u, 11u, 0u, 5u, 7u, 9u));
    // Kind 10 (stream close), forward chunks (>= cur_chunk), wrong stream_key, or currently playing slot are untouched.
    CHECK(!tr.ShouldDropLateRewind(5u, 7u, 11u, 0u, 10u, 7u, 10u));
    CHECK(!tr.ShouldDropLateRewind(5u, 7u, 11u, 0u, 4u, 7u, 11u));
    CHECK(!tr.ShouldDropLateRewind(5u, 7u, 11u, 0u, 4u, 7u, 12u));
    CHECK(!tr.ShouldDropLateRewind(5u, 7u, 11u, 0u, 4u, 8u, 10u));
    CHECK(!tr.ShouldDropLateRewind(5u, 7u, 11u, 2u, 4u, 7u, 10u));
    // Beyond retail's <3 rewind window (e.g. 11 - 8 == 3): retail already ignores it; guard returns false.
    CHECK(!tr.ShouldDropLateRewind(5u, 7u, 11u, 0u, 4u, 7u, 8u));

    // After skipping missing chunk 11 to play chunk 12, late arrival of 11 when cur_chunk == 13 is also dropped.
    tr.ObserveStep(5u, 7u, 12u, 2u);
    CHECK(tr.ShouldDropLateRewind(5u, 7u, 13u, 0u, 4u, 7u, 11u));
    CHECK(tr.ShouldDropLateRewind(5u, 7u, 13u, 0u, 4u, 7u, 12u));

    // Stream reset (state != 5 or new stream_key) clears history so new match starts fresh.
    tr.ObserveStep(0u, 7u, 0u, 0u);
    CHECK(!tr.ShouldDropLateRewind(5u, 7u, 11u, 0u, 4u, 7u, 10u));

    // Wraparound across 0xFFFFFFFF -> 0: chunk 0 played, stalled on chunk 1, late 0xFFFFFFFF must be dropped.
    tr.ObserveStep(5u, 9u, 0xFFFFFFFFu, 2u);
    tr.ObserveStep(5u, 9u, 0u, 2u);
    CHECK(tr.ShouldDropLateRewind(5u, 9u, 1u, 0u, 4u, 9u, 0u));
    CHECK(tr.ShouldDropLateRewind(5u, 9u, 1u, 0u, 4u, 9u, 0xFFFFFFFFu));
  }
  {  // Lobby leave / host-migration fixes: ShouldUpdateMigratedHostAddr
    auto make_0c = [](uint8_t members, uint64_t sid) {
      const size_t len = 58u + size_t(members) * 62u;
      std::vector<uint8_t> pkt(len, 0u);
      const uint16_t body = static_cast<uint16_t>(len - 2u);
      pkt[0] = static_cast<uint8_t>(body >> 8);
      pkt[1] = static_cast<uint8_t>(body & 0xFFu);
      pkt[2] = 12u;
      for (int i = 0; i < 8; ++i) pkt[29u + i] = static_cast<uint8_t>(sid >> (56 - i * 8));
      pkt[53] = members;
      return pkt;
    };
    const uint64_t kSid = 0x8011223344556677ull;
    const uint32_t kNewHostAddr = 0x0A000002u;
    const auto p = make_0c(2u, kSid);
    // Same-SID 0x0C on guest in lobby (state 2) or match (state 139): must update host in_addr.
    CHECK(mt::ShouldUpdateMigratedHostAddr(p, kNewHostAddr, kSid, 0u, 1u, 0u, 2u));
    CHECK(mt::ShouldUpdateMigratedHostAddr(p, kNewHostAddr, kSid, 0u, 1u, 0u, 139u));
    // Different SID: retail's sub_824480D8 -> sub_824486C8 handles it normally.
    CHECK(!mt::ShouldUpdateMigratedHostAddr(p, kNewHostAddr, kSid + 1u, 0u, 1u, 0u, 2u));
    // Host, not in session, non-zero substate, wrong session state, or zero addr: must NOT update.
    CHECK(!mt::ShouldUpdateMigratedHostAddr(p, kNewHostAddr, kSid, 1u, 1u, 0u, 2u));
    CHECK(!mt::ShouldUpdateMigratedHostAddr(p, kNewHostAddr, kSid, 0u, 0u, 0u, 2u));
    CHECK(!mt::ShouldUpdateMigratedHostAddr(p, kNewHostAddr, kSid, 0u, 1u, 1u, 2u));
    CHECK(!mt::ShouldUpdateMigratedHostAddr(p, kNewHostAddr, kSid, 0u, 1u, 0u, 72u));
    CHECK(!mt::ShouldUpdateMigratedHostAddr(p, 0u, kSid, 0u, 1u, 0u, 2u));
    // Wrong packet type or bad length: rejected.
    auto bad_type = p;
    bad_type[2] = 10u;
    CHECK(!mt::ShouldUpdateMigratedHostAddr(bad_type, kNewHostAddr, kSid, 0u, 1u, 0u, 2u));
    auto short_pkt = p;
    short_pkt.pop_back();
    CHECK(!mt::ShouldUpdateMigratedHostAddr(short_pkt, kNewHostAddr, kSid, 0u, 1u, 0u, 2u));
  }
  {  // Lobby leave / host-migration fixes: MemberDepartureTracker
    const std::array<uint8_t, 16> tok1 = {1, 2, 3};
    const std::array<uint8_t, 16> tok2 = {4, 5, 6};
    const uint64_t p1 = 0x0009000000000001ull;
    const uint64_t p2 = 0x0009000000000002ull;
    const uint64_t p3 = 0x0009000000000003ull;
    const uint64_t p4 = 0x0009000000000004ull;

    mt::MemberDepartureTracker tr;
    // Initial 3-player room: everyone present -> no evictions.
    const uint64_t srv3[] = {p1, p2, p3};
    const uint64_t ros3[] = {p1, p2, p3};
    auto r = tr.Tick(1000u, tok1, srv3, p1, true, ros3, {});
    CHECK(r.evict_roster.empty() && r.prune_waitlist.empty());

    // Host sees p3 leave MEMBERS while p3 is still stuck in DOA4 roster (0x06 dropped):
    // Before 500ms grace -> waits for normal UDP 0x06; at 500ms -> evicts p3.
    const uint64_t srv2[] = {p1, p2};
    r = tr.Tick(1100u, tok1, srv2, p1, true, ros3, {});
    CHECK(r.evict_roster.empty());
    r = tr.Tick(1599u, tok1, srv2, p1, true, ros3, {});
    CHECK(r.evict_roster.empty());
    r = tr.Tick(1600u, tok1, srv2, p1, true, ros3, {});
    CHECK(r.evict_roster.size() == 1u && r.evict_roster[0] == p3);

    // Newly joining p4 whose UDP packet beats TCP MEMBERS (never seen in MEMBERS):
    // Survives past 500ms (uses 2000ms unseen grace), cancelled once MEMBERS catches up.
    const uint64_t ros_join[] = {p1, p2, p4};
    r = tr.Tick(2000u, tok1, srv2, p1, true, ros_join, {});
    CHECK(r.evict_roster.empty());
    r = tr.Tick(3500u, tok1, srv2, p1, true, ros_join, {});
    CHECK(r.evict_roster.empty());
    const uint64_t srv_joined[] = {p1, p2, p4};
    r = tr.Tick(3600u, tok1, srv_joined, p1, true, ros_join, {});
    CHECK(r.evict_roster.empty());

    // Wait-list entry already absent from DOA4 roster is pruned IMMEDIATELY (0ms).
    const uint64_t wl_stale[] = {p3, p2};
    r = tr.Tick(3700u, tok1, srv_joined, p1, true, ros_join, wl_stale);
    CHECK(r.evict_roster.empty());
    CHECK(r.prune_waitlist.size() == 1u && r.prune_waitlist[0] == p3);

    // Guest observing non-host p3 leave uses longer guest grace (1500ms) so host 0x0A arrives first;
    // guest observing slot 0 (host p1) leave uses fast host grace (500ms).
    mt::MemberDepartureTracker gtr;
    r = gtr.Tick(1000u, tok1, srv3, p2, false, ros3, {});
    CHECK(r.evict_roster.empty());
    const uint64_t srv_no_p3[] = {p1, p2};
    r = gtr.Tick(1100u, tok1, srv_no_p3, p2, false, ros3, {});
    CHECK(r.evict_roster.empty());
    r = gtr.Tick(2599u, tok1, srv_no_p3, p2, false, ros3, {});
    CHECK(r.evict_roster.empty());
    r = gtr.Tick(2600u, tok1, srv_no_p3, p2, false, ros3, {});
    CHECK(r.evict_roster.size() == 1u && r.evict_roster[0] == p3);

    mt::MemberDepartureTracker gtr_host_gone;
    r = gtr_host_gone.Tick(1000u, tok1, srv3, p2, false, ros3, {});
    const uint64_t srv_no_p1[] = {p2, p3};
    r = gtr_host_gone.Tick(1100u, tok1, srv_no_p1, p2, false, ros3, {});
    CHECK(r.evict_roster.empty());
    r = gtr_host_gone.Tick(1600u, tok1, srv_no_p1, p2, false, ros3, {});
    CHECK(r.evict_roster.size() == 1u && r.evict_roster[0] == p1);

    // Token change resets seen/pending history; local_xuid is never evicted even if absent from MEMBERS.
    const uint64_t srv_other[] = {p2};
    r = gtr_host_gone.Tick(1700u, tok2, srv_other, p1, true, ros3, {});
    CHECK(r.evict_roster.empty());
    r = gtr_host_gone.Tick(4000u, tok2, srv_other, p1, true, ros3, {});
    CHECK(r.evict_roster.size() == 1u && r.evict_roster[0] == p3);  // p1 (local) never evicted, p2 present
  }
  {  // Rage-quit / unclean disconnect dual-silence fast eviction: ShouldEvictSilentPeer
    // Host evicts any silent peer at >= 360 DOA4 frames (6s) AND >= 6000ms carrier silence,
    // provided local server link is fresh (< 4000ms).
    CHECK(!mt::ShouldEvictSilentPeer(true, false, false, 359u, 6000u, 500u));
    CHECK(!mt::ShouldEvictSilentPeer(true, false, false, 360u, 5999u, 500u));
    CHECK(mt::ShouldEvictSilentPeer(true, false, false, 360u, 6000u, 500u));
    CHECK(mt::ShouldEvictSilentPeer(true, false, true, 360u, 6000u, 3999u));

    // Never evict when local link to server is stale or unknown (protects against local Wi-Fi drop).
    CHECK(!mt::ShouldEvictSilentPeer(true, false, true, 600u, 10000u, std::nullopt));
    CHECK(!mt::ShouldEvictSilentPeer(true, false, true, 600u, 10000u, 4000u));

    // Never evict a peer whose carrier has never received traffic yet (e.g. brand-new joiner).
    CHECK(!mt::ShouldEvictSilentPeer(true, false, true, 600u, std::nullopt, 500u));

    // Guest observing silent host (slot 0) uses fast 6.0s threshold (triggers host migration early).
    CHECK(!mt::ShouldEvictSilentPeer(false, true, false, 359u, 6000u, 500u));
    CHECK(!mt::ShouldEvictSilentPeer(false, true, false, 360u, 5999u, 500u));
    CHECK(mt::ShouldEvictSilentPeer(false, true, false, 360u, 6000u, 500u));

    // Guest observing active match opponent uses 7.5s threshold (gives host 1.5s head start to send 0x0A).
    CHECK(!mt::ShouldEvictSilentPeer(false, false, true, 360u, 6000u, 500u));
    CHECK(!mt::ShouldEvictSilentPeer(false, false, true, 449u, 7500u, 500u));
    CHECK(!mt::ShouldEvictSilentPeer(false, false, true, 450u, 7499u, 500u));
    CHECK(mt::ShouldEvictSilentPeer(false, false, true, 450u, 7500u, 500u));

    // Guest observing non-host, non-opponent spectator never evicts unilaterally.
    CHECK(!mt::ShouldEvictSilentPeer(false, false, false, 1000u, 15000u, 500u));
  }
  {  // Select-scene low-delay step scope & non-blocking take: ShouldStepInScope / ShouldTakeArrived
    CHECK(mt::ShouldStepInScope(0, true, 4u));    // fight always in scope
    CHECK(mt::ShouldStepInScope(1, false, 4u));   // scope=1 enables select at any delay
    CHECK(mt::ShouldStepInScope(0, false, 1u));   // select at delay=1 in scope
    CHECK(mt::ShouldStepInScope(0, false, 2u));   // select at delay=2 in scope (eliminates 40Hz select stalls!)
    CHECK(!mt::ShouldStepInScope(0, false, 3u));  // higher delay select stays out of wait scope when scope=0
    CHECK(!mt::ShouldStepInScope(0, false, 0u));

    mt::NetmatchView v{};
    v.end_armed = 0;
    CHECK(mt::ShouldTakeArrived(mt::StepClass::kTable, v, 16));
    CHECK(!mt::ShouldTakeArrived(mt::StepClass::kTable, v, 0));
    CHECK(!mt::ShouldTakeArrived(mt::StepClass::kBit, v, 16));
    CHECK(!mt::ShouldTakeArrived(mt::StepClass::kNeither, v, 16));
    v.end_armed = 1;
    CHECK(!mt::ShouldTakeArrived(mt::StepClass::kTable, v, 16));
  }
  {  // Room keepalive (0x15 type-5) classification & live game-traffic silence refresh
    std::array<uint8_t, 21> ka{};
    ka[0] = 0x00;
    ka[1] = 0x13;  // header length = 19 (21 - 2)
    ka[2] = 0x05;  // type 5 keepalive
    ka[11] = 0x00;
    ka[12] = 0x00;  // sub = 0
    ka[13] = 0x00;
    ka[14] = 0x09;
    ka[20] = 0x54;  // sender XUID
    CHECK(mt::IsRoomKeepalivePacket(ka));

    // Reject wrong length, wrong header length, wrong type, or non-zero sub.
    CHECK(!mt::IsRoomKeepalivePacket(std::span<const uint8_t>(ka.data(), 20)));
    std::array<uint8_t, 22> ka_long{};
    std::copy(ka.begin(), ka.end(), ka_long.begin());
    CHECK(!mt::IsRoomKeepalivePacket(ka_long));
    auto bad_len = ka;
    bad_len[1] = 0x14;
    CHECK(!mt::IsRoomKeepalivePacket(bad_len));
    auto bad_type = ka;
    bad_type[2] = 0x09;
    CHECK(!mt::IsRoomKeepalivePacket(bad_type));
    auto bad_sub = ka;
    bad_sub[12] = 0x01;
    CHECK(!mt::IsRoomKeepalivePacket(bad_sub));

    // Silence refresh: only when DOA4 silence >= 600f (10s) AND kChanGame traffic arrived < 4000ms ago.
    CHECK(!mt::ShouldRefreshKeepaliveSilence(599u, 0u));
    CHECK(!mt::ShouldRefreshKeepaliveSilence(599u, 3999u));
    CHECK(mt::ShouldRefreshKeepaliveSilence(600u, 0u));
    CHECK(mt::ShouldRefreshKeepaliveSilence(600u, 3999u));
    CHECK(mt::ShouldRefreshKeepaliveSilence(1199u, 1500u));
    CHECK(!mt::ShouldRefreshKeepaliveSilence(600u, 4000u));
    CHECK(!mt::ShouldRefreshKeepaliveSilence(1200u, 5000u));
    CHECK(!mt::ShouldRefreshKeepaliveSilence(1200u, std::nullopt));
  }
  {  // The join request (type 0) and accept (type 1), by type and exact length
    const auto packet = [](uint8_t type, size_t size) {
      mt::Bytes d(size, 0);
      d[0] = uint8_t((size - 2) >> 8);
      d[1] = uint8_t(size - 2);
      d[2] = type;
      return d;
    };
    const mt::Bytes request = packet(0, 43);
    CHECK(mt::IsJoinPacket(request));
    for (size_t n = 1; n <= 8; ++n) {
      mt::Bytes accept = packet(1, 0xDA + 0x3E * n);
      accept[0xD5] = uint8_t(n);
      CHECK(mt::IsJoinPacket(accept));
      accept[0xD5] = uint8_t(n + 1);  // the count and the length disagree
      CHECK(!mt::IsJoinPacket(accept));
    }
    CHECK(!mt::IsJoinPacket(packet(0, 42)) && !mt::IsJoinPacket(packet(0, 44)));
    CHECK(!mt::IsJoinPacket(packet(1, 43)) && !mt::IsJoinPacket(packet(1, 0xDA)));
    for (const uint8_t type : {2, 5, 8, 9, 10}) CHECK(!mt::IsJoinPacket(packet(type, 43)));
    mt::Bytes voice = request;  // a voice part
    voice[12] = 1;
    CHECK(!mt::IsJoinPacket(voice));
    mt::Bytes bad_len = request;
    bad_len[1] = 40;
    CHECK(!mt::IsJoinPacket(bad_len));
    CHECK(!mt::IsJoinPacket({}) && !mt::IsJoinPacket(std::span<const uint8_t>(request.data(), 2)));
  }
  {  // lobby datagrams and rollback: LobbyReplay
    const auto packet = [](uint8_t type, uint8_t mark = 0, size_t size = 43) {
      mt::Bytes d(size, mark);
      d[0] = uint8_t((size - 2) >> 8);
      d[1] = uint8_t(size - 2);
      d[2] = type;
      return d;
    };
    for (int type = 0; type < 32; ++type) {
      const bool no = type == 4 || type == 5 || type == 7 || type == 9 || type == 12 || type == 13 || type == 22;
      CHECK(mt::ReplaysAfterRollback(packet(uint8_t(type))) == !no);
    }
    CHECK(!mt::ReplaysAfterRollback({}) && !mt::ReplaysAfterRollback(mt::Bytes(20, 0)));  // shorter than a header

    // everything the replay owes, by its mark byte; `take`: the game takes it (as LivePort::Recv does)
    const auto owed = [](mt::LobbyReplay& r, bool take = false) {
      std::string s;
      while (const auto g = r.Next()) {
        s += char(g->d[20]);
        if (take) r.Took(g->from, g->d);
      }
      return s;
    };
    {  // the cut is made at the head of its tick: what was taken under it or later is undone, what was before is not
      mt::LobbyReplay r;
      r.Head(10);
      r.Took(7, packet(0, 'a'));
      r.Head(11);
      r.Took(7, packet(0, 'b'));
      r.Took(8, packet(10, 'c'));
      r.Head(11);  // a stalled frame: the same tick again
      r.Took(8, packet(10, 'd'));
      r.Head(12);
      r.Took(9, packet(6, 'e'));
      CHECK(!r.Next());
      CHECK((r.Rewind(11) == std::vector<uint8_t>{0, 10, 10, 6}));  // the types, in the order they came
      const auto g = r.Next();
      CHECK(g && g->from == 7 && g->d == packet(0, 'b'));
      if (g) r.Took(g->from, g->d);  // under tick 11: the first re-simulated tick
      r.Head(12);
      CHECK(owed(r, true) == "cde");
      CHECK(r.Rewind(12).size() == 3);  // undone once more: only those of tick 12
      CHECK(owed(r) == "cde");
      CHECK(r.Rewind(0).size() == 2 && owed(r) == "ab");
      CHECK(r.Rewind(0).size() == 0);
    }
    {  // a second load before the game took everything: the undone ones go in front of the ones still owed
      mt::LobbyReplay r;
      r.Head(5);
      for (const char c : {'a', 'b', 'c'}) r.Took(1, packet(0, uint8_t(c)));
      CHECK(r.Rewind(5).size() == 3);
      const auto g = r.Next();
      CHECK(g.has_value());
      if (g) r.Took(g->from, g->d);
      CHECK(r.Rewind(5).size() == 1 && owed(r) == "abc");
    }
    {  // off: nothing is noted, and what is owed is still given; a new fight starts with an empty note
      mt::LobbyReplay r;
      r.Took(1, packet(0, 'x'));  // before the first head
      CHECK(r.noted() == 0 && r.Rewind(0).size() == 0);
      r.Head(5);
      r.Took(1, packet(0, 'a'));
      r.Took(1, packet(0, 'b'));
      CHECK(r.Rewind(5).size() == 2);
      r.Off();
      CHECK(owed(r, true) == "ab" && r.noted() == 0);
      r.Head(3);
      r.Took(1, packet(0, 'c'));
      r.Off();
      r.Head(3);
      CHECK(r.Rewind(0).size() == 0 && owed(r).empty());
      r.Head(3);
      r.Took(1, packet(0, 'd'));
      CHECK(r.Rewind(3).size() == 1);
      r.Took(1, packet(0, 'e'));
      r.Clear();
      CHECK(!r.Next() && r.noted() == 0 && r.Rewind(0).size() == 0);
    }
    {  // inputs, keepalives and chat are not noted; old ones go, and a flood keeps the newest
      mt::LobbyReplay r;
      r.Head(1000);
      for (const uint8_t type : {uint8_t(5), uint8_t(7), uint8_t(9), uint8_t(22)}) r.Took(1, packet(type));
      CHECK(r.noted() == 0);
      r.Took(1, packet(0, 'a'));
      r.Head(1000 + mt::LobbyReplay::kKeepTicks);
      CHECK(r.noted() == 1);
      r.Head(1001 + mt::LobbyReplay::kKeepTicks);
      CHECK(r.noted() == 0);
      for (size_t i = 0; i < mt::LobbyReplay::kMaxNoted + 5; ++i) r.Took(1, packet(0, uint8_t(i)));
      CHECK(r.noted() == mt::LobbyReplay::kMaxNoted);
      CHECK(r.Rewind(0).size() == mt::LobbyReplay::kMaxNoted);
      const auto g = r.Next();
      CHECK(g && g->d[20] == 5);
    }
  }
  std::printf("%s: %d checks, %d failures\n", g_failures ? "FAILED" : "PASSED", g_checks, g_failures);
  return g_failures ? 1 : 0;
}

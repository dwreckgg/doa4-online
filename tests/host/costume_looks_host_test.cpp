// Host test for src/doa4_costume_looks.h: Alpha-152's six Christmas looks, their colours and smoke sets at a frame, and
// what the hooks decide from the game's memory (which smoke pictures, which mesh is the nose, the box round her outline).
// The looks' numbers are the lines of the try-out the user approved. The other expected values were worked out in
// doubles, apart from the code under test. No SDK, no game data: the memory is made up here.
#include "../../src/doa4_costume_looks.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <unordered_map>
#include <vector>

#include "../../src/doa4_colour_costumes.h"

namespace {

namespace cl = doa4::costume_looks;
namespace cc = doa4::colour_costumes;
using cc::Slot;

int g_checks = 0, g_failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      std::fflush(stdout);                                        \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

bool Near(float got, double want, double within = 2e-5) {
  if (std::abs(double(got) - want) <= within) return true;
  std::printf("  got %.7g, want %.7g\n", double(got), want);
  return false;
}

// Body r g b, outline r g b; the fourth words are the game's own, 0.4 and 10, in every row.
using Six = std::array<double, 6>;
bool IsRow(const cc::AlphaRow& got, const Six& want, double within = 2e-5) {
  bool same = got.refract[3] == 0.4f && got.outline[3] == 10.0f;
  for (size_t c = 0; c < 3; ++c) same = Near(got.refract[c], want[c], within) && Near(got.outline[c], want[3 + c], within) && same;
  return same;
}

struct Memory {
  std::unordered_map<uint32_t, uint8_t> bytes;
  size_t writes = 0;
  doa4::GuestBytes g{[this](uint32_t a) {
                       const auto it = bytes.find(a);
                       return it == bytes.end() ? uint8_t(0) : it->second;
                     },
                     [this](uint32_t, uint8_t) { ++writes; }};
  Memory() = default;
  Memory(const Memory&) = delete;
  Memory& operator=(const Memory&) = delete;
  void Put(uint32_t a, uint32_t v) {
    for (uint32_t i = 0; i < 4; ++i) bytes[a + i] = uint8_t(v >> (24 - 8 * i));
  }
  void Put(uint32_t a, float v) { Put(a, std::bit_cast<uint32_t>(v)); }
};

// ---- the looks ----

struct Want {
  Slot slot;
  std::vector<Six> rows;
  uint32_t cycle;
  std::vector<uint8_t> smoke;
  bool tint, nose;
};
const Six kRudolph = {0.50, 0.29, 0.14, 0.95, 0.64, 0.30};
const std::array<Six, 4> kTree = {Six{1.15, 0.15, 0.17, 0.90, 0.12, 0.12}, Six{1.60, 1.02, 0.16, 0.80, 0.50, 0.08},
                                  Six{0.16, 1.05, 0.28, 0.10, 0.80, 0.20}, Six{0.30, 0.65, 1.95, 0.12, 0.30, 0.95}};
const std::vector<Want> kLooks = {
    {Slot::kAlphaSanta, {{1.10, 0.16, 0.18, 0.80, 0.78, 0.80}}, 0, {}, false, false},
    {Slot::kAlphaCandyCane, {{2.05, 1.75, 1.80, 0.95, 0.05, 0.09}}, 0, {}, false, false},
    {Slot::kAlphaEvergreen, {{0.15, 0.82, 0.28, 0.90, 0.50, 0.05}}, 0, {}, false, false},
    {Slot::kAlphaSnowQueen, {{1.10, 1.75, 2.45, 0.42, 0.58, 0.78}}, 0, {}, false, false},
    {Slot::kAlphaTreeLights, {kTree[0], kTree[1], kTree[2], kTree[3]}, 96, {0, 3, 1, 2}, true, false},
    {Slot::kAlphaRudolph, {kRudolph, kRudolph, kRudolph, kRudolph, kRudolph}, 132, {0, 1, 2, 3, 3}, false, true},
};

const cl::Look& LookOf(Slot slot) {  // a check of its own, and never null
  static const cl::Look none{{cc::AlphaRow{}}, 0, {}, false, {}};
  const cl::Look* const look = cl::LookFor(slot);
  CHECK(look != nullptr);
  return look && !look->rows.empty() ? *look : none;
}

void TestLooks() {
  size_t with_look = 0;
  for (const cc::SlotDef& d : cc::Slots()) with_look += cl::LookFor(d.slot) != nullptr;
  CHECK(with_look == 6);
  for (const Want& want : kLooks) {
    const cl::Look& look = LookOf(want.slot);
    CHECK(look.rows.size() == want.rows.size());
    for (size_t i = 0; i < want.rows.size(); ++i) CHECK(i < look.rows.size() && IsRow(look.rows[i], want.rows[i], 1e-7));
    CHECK(look.cycle == want.cycle);
    CHECK(look.smoke == want.smoke);
    CHECK(look.tint == want.tint);
    CHECK(look.nose.has_value() == want.nose);
    // What a stand-in and a private match show, and what stands in the table: the first colour.
    const std::optional<cc::AlphaRow> fixed = cc::AlphaRowFor(want.slot);
    CHECK(fixed && IsRow(*fixed, want.rows[0], 1e-7));
  }
  const cl::Look& rudolph = LookOf(Slot::kAlphaRudolph);
  CHECK(rudolph.nose == (std::array<float, 3>{1.75f, 0.04f, 0.05f}));
}

// ---- the colour of a frame ----

Six Part(const Six& a, const Six& b, double faded) {
  Six s;
  for (size_t c = 0; c < 6; ++c) s[c] = a[c] + faded * (b[c] - a[c]);
  return s;
}

void TestRowAt() {
  const cl::Look& tree = LookOf(Slot::kAlphaTreeLights);
  CHECK(IsRow(cl::RowAt(tree, 0), kTree[0], 1e-7));
  CHECK(IsRow(cl::RowAt(tree, 43), kTree[0], 1e-7));  // held for 45 % of 96 frames: up to and with 43
  CHECK(IsRow(cl::RowAt(tree, 44), Part(kTree[0], kTree[1], 0.000682)));
  CHECK(IsRow(cl::RowAt(tree, 61), {1.268946, 0.379962, 0.167357, 0.873568, 0.220443, 0.109427}));  // 26.4 %; straight: 33.7 %
  CHECK(IsRow(cl::RowAt(tree, 95), {1.599522, 1.019076, 0.160011, 0.800106, 0.499596, 0.080043}));  // 99.9 %
  CHECK(IsRow(cl::RowAt(tree, 96), kTree[1], 1e-7));
  CHECK(IsRow(cl::RowAt(tree, 192), kTree[2], 1e-7));
  CHECK(IsRow(cl::RowAt(tree, 253), {0.197005, 0.944270, 0.721421, 0.105286, 0.667838, 0.398243}));  // 61 of the third
  CHECK(IsRow(cl::RowAt(tree, 288), kTree[3], 1e-7));
  CHECK(IsRow(cl::RowAt(tree, 383), {1.149097, 0.150531, 0.171891, 0.899171, 0.120191, 0.120882}));  // the last into the first
  CHECK(IsRow(cl::RowAt(tree, 384), kTree[0], 1e-7));
  // The counter's end: 0xFFFFFFFF is frame 63 of the third colour (4294967295 = 44739242 * 96 + 63), then it begins again.
  CHECK(IsRow(cl::RowAt(tree, 0xFFFFFFFF), Part(kTree[2], kTree[3], 0.316406)));
  CHECK(IsRow(cl::RowAt(tree, 0), kTree[0], 1e-7));

  const cl::Look& rudolph = LookOf(Slot::kAlphaRudolph);
  for (uint32_t frame : {0u, 59u, 60u, 100u, 131u, 132u, 659u, 660u, 0xFFFFFFFFu}) CHECK(IsRow(cl::RowAt(rudolph, frame), kRudolph, 1e-7));
  const cl::Look& santa = LookOf(Slot::kAlphaSanta);
  for (uint32_t frame : {0u, 61u, 96u, 0xFFFFFFFFu}) CHECK(IsRow(cl::RowAt(santa, frame), kLooks[0].rows[0], 1e-7));
}

void TestSmokeSet() {
  struct Turn {
    Slot slot;
    uint32_t cycle, at[3];
    std::vector<int> sets;
  };
  for (const Turn& t : {Turn{Slot::kAlphaTreeLights, 96, {61, 70, 79}, {0, 3, 1, 2}}, Turn{Slot::kAlphaRudolph, 132, {84, 96, 109}, {0, 1, 2, 3, 3}}}) {
    const cl::Look& look = LookOf(t.slot);
    const uint32_t colours = uint32_t(t.sets.size());
    for (uint32_t round : {0u, 7u}) {
      for (uint32_t i = 0; i < colours; ++i) {
        const uint32_t begins = (round * colours + i) * t.cycle;
        const int now = t.sets[i], next = t.sets[(i + 1) % colours];
        for (uint32_t asker = 0; asker < 3; ++asker) {
          CHECK(cl::SmokeSetAt(look, begins, asker) == now);
          CHECK(cl::SmokeSetAt(look, begins + t.at[asker] - 1, asker) == now);
          CHECK(cl::SmokeSetAt(look, begins + t.at[asker], asker) == next);
          CHECK(cl::SmokeSetAt(look, begins + t.cycle - 1, asker) == next);
        }
      }
    }
    CHECK(cl::SmokeSetAt(look, 0, 2) == t.sets[0]);
  }
  // Frame 63 of the third colour: the first asker has changed over, the others have not.
  const cl::Look& tree = LookOf(Slot::kAlphaTreeLights);
  CHECK(cl::SmokeSetAt(tree, 0xFFFFFFFF, 0) == 2 && cl::SmokeSetAt(tree, 0xFFFFFFFF, 1) == 1);
  CHECK(cl::SmokeSetAt(tree, 0, 0) == 0);
  for (uint32_t frame : {0u, 61u, 0xFFFFFFFFu}) CHECK(cl::SmokeSetAt(LookOf(Slot::kAlphaSnowQueen), frame, 1) == -1);
}

// ---- her smoke ----

void TestSmokeMove() {
  CHECK(cl::SmokeMove(1, 30, 3) == 90);
  CHECK(cl::SmokeMove(31, 60, 3) == 60);
  CHECK(cl::SmokeMove(91, 120, 0) == uint32_t(-90));
  CHECK(cl::SmokeMove(45, 50, 1) == 0);  // it is there
  CHECK(cl::SmokeMove(12, 12, 2) == 60);
  CHECK(cl::SmokeMove(30, 30, 3) == 90 && cl::SmokeMove(60, 60, 0) == uint32_t(-30));  // the last picture of a set
  CHECK(cl::SmokeMove(1, 30, -1) == 0);                                  // the game's own choice
  CHECK(cl::SmokeMove(30, 31, 3) == 0 && cl::SmokeMove(1, 60, 3) == 0);  // not one set
  CHECK(cl::SmokeMove(0, 0, 2) == 0 && cl::SmokeMove(0, 29, 2) == 0);    // a stopped one
  CHECK(cl::SmokeMove(121, 150, 0) == 0 && cl::SmokeMove(91, 121, 0) == 0 && cl::SmokeMove(173, 178, 1) == 0);
  CHECK(cl::SmokeMove(121, 121, 0) == 0);
}

void TestSheetMove() {
  const cl::Look& tree = LookOf(Slot::kAlphaTreeLights);
  // Which asker a sheet is comes from its address: these are askers 0, 1 and 2.
  constexpr uint32_t kFirst = 0x40000500, kSecond = kFirst + 0x40, kThird = kFirst + 0x80;
  static_assert((kFirst >> 4) % 3 == 0 && (kSecond >> 4) % 3 == 1 && (kThird >> 4) % 3 == 2);
  const auto anim = [](Memory& m, uint32_t at, uint32_t mode, uint32_t first, uint32_t end, uint32_t stay) {
    m.Put(at + 12, mode), m.Put(at + 16, first + 4), m.Put(at + 24, first), m.Put(at + 28, end), m.Put(at + 32, stay);
  };
  Memory m;
  for (uint32_t at : {kFirst, kSecond, kThird}) anim(m, at, 2, 1, 31, 2);
  for (uint32_t at : {kFirst, kSecond, kThird}) CHECK(cl::SheetMove(m.g, at, tree, 60) == 0);
  CHECK(cl::SheetMove(m.g, kFirst, tree, 61) == 90 && cl::SheetMove(m.g, kSecond, tree, 61) == 0);
  CHECK(cl::SheetMove(m.g, kSecond, tree, 69) == 0 && cl::SheetMove(m.g, kSecond, tree, 70) == 90);
  CHECK(cl::SheetMove(m.g, kThird, tree, 78) == 0 && cl::SheetMove(m.g, kThird, tree, 79) == 90);
  anim(m, kFirst, 2, 91, 121, 2);  // set 3, which is the second colour's; the third's is 1
  CHECK(cl::SheetMove(m.g, kFirst, tree, 96) == 0);
  CHECK(cl::SheetMove(m.g, kFirst, tree, 192) == uint32_t(-60));
  m.Put(kFirst + 16, 7u);  // its range decides, not the picture it shows
  CHECK(cl::SheetMove(m.g, kFirst, tree, 192) == uint32_t(-60));
  // Not one of the big sheets: a puff that runs once, one whose pictures stay another time, no smoke at all.
  anim(m, kFirst, 1, 1, 31, 2);
  CHECK(cl::SheetMove(m.g, kFirst, tree, 96) == 0);
  for (uint32_t stay : {0u, 1u, 3u}) {
    anim(m, kFirst, 2, 1, 31, stay);
    CHECK(cl::SheetMove(m.g, kFirst, tree, 96) == 0);
  }
  anim(m, kFirst, 2, 121, 151, 2);
  CHECK(cl::SheetMove(m.g, kFirst, tree, 96) == 0);
  anim(m, kFirst, 2, 0, 0, 2);
  CHECK(cl::SheetMove(m.g, kFirst, tree, 96) == 0);
  anim(m, kFirst, 2, 1, 31, 2);
  CHECK(cl::SheetMove(m.g, kFirst, LookOf(Slot::kAlphaSanta), 96) == 0);
  CHECK(cl::SheetMove(m.g, kFirst, tree, 96) == 90);  // the same one, to show that it would have moved
  CHECK(m.writes == 0);
}

void TestPictures() {
  CHECK(cl::PuffPicture(1, 17) == 17);  // set 0: as the game drew it
  CHECK(cl::PuffPicture(31, 1) == 31 && cl::PuffPicture(61, 17) == 77 && cl::PuffPicture(91, 30) == 120);
  CHECK(cl::PuffPicture(31, 45) == 45);     // already among the set's
  CHECK(cl::PuffPicture(173, 20) == 20);    // no smoke
  Memory m;
  constexpr uint32_t kFile = 0x41230000;
  m.Put(kFile + 20, 0x500u);            // the header's block
  m.Put(kFile + 0x500 + 24, 7u);        // picture 0 is entry 7
  m.Put(kFile + 16 * 40 + 20, 0x9A40u);  // entry 40 = picture 33
  m.Put(kFile + 16 * 39 + 20, 0x9A00u), m.Put(kFile + 16 * 41 + 20, 0x9A80u);
  CHECK(cl::PictureAt(m.g, kFile, 33) == kFile + 0x9A40 + 12);
}

// ---- her kick trail, the nose ----

void TestTrailColour() {
  const cl::Look& tree = LookOf(Slot::kAlphaTreeLights);
  const cc::AlphaRow red = cl::RowAt(tree, 0), blue = cl::RowAt(tree, 288);
  // Red, outline 0.90 0.12 0.12: 1.15 (over full, cut), 0.153333, 0.153333, times 255.
  CHECK(cl::TrailColour(red, 1.0f) == 0xFFFF2727);
  CHECK(cl::TrailColour(red, 0.8f) == 0xFFEB1F1F);   // 0.92, 0.122667: cut only after the fade
  CHECK(cl::TrailColour(blue, 0.8f) == 0xFF1E4AEB);  // 0.12 0.30 0.95: 0.116211, 0.290526, 0.92
  CHECK(cl::TrailColour(red, 0.0f) == 0xFF000000);
  CHECK(cl::TrailColour(red, 1.6f) == 0xFFFF2727 && cl::TrailColour(red, -0.5f) == 0xFF000000);
  (void)cl::TrailColour(red, std::numeric_limits<float>::quiet_NaN());  // whatever it is, no crash
  cc::AlphaRow dark = red;
  dark.outline[0] = dark.outline[1] = 0.0f, dark.outline[2] = 0.001f;
  CHECK(cl::TrailColour(dark, 1.0f) == 0xFF00001D);  // next to nothing stays so: 0.115, not full strength
}

void TestNose() {
  Memory m;
  constexpr uint32_t kMesh = 0x40010000;
  m.Put(kMesh + 0x20, 0x80u), m.Put(kMesh + 0xBC, 0x584D4E00u);
  CHECK(cl::IsNose(m.g, kMesh));
  m.Put(kMesh + 0xBC, 0x584D4E01u);  // her bells: brown like her
  CHECK(!cl::IsNose(m.g, kMesh));
  m.Put(kMesh + 0xBC, 0x584D4800u);  // a hat
  CHECK(!cl::IsNose(m.g, kMesh));
  m.Put(kMesh + 0xBC, 0x584D4E00u), m.Put(kMesh + 0x20, 0u);  // no colour block: what stands there is something else
  CHECK(!cl::IsNose(m.g, kMesh));
}

// ---- the box round her outline ----

constexpr float kView[4][4] = {{1.2f, 0.1f, 0.0f, 0.0f}, {0.05f, 1.6f, 0.0f, 0.0f}, {0.02f, -0.03f, 1.0f, 1.0f}, {-0.3f, -0.9f, 0.25f, 0.5f}};

struct Pose {
  float head[4][3];
  std::array<std::array<float, 3>, 15> joint;
};
Pose Standing(float z = 4.0f) {
  Pose p{{{0, 0, -1}, {0, 1, 0}, {1, 0, 0}, {0.5f, 1.0f, z}}, {}};  // her head turned a quarter
  for (size_t k = 0; k < 15; ++k) p.joint[k] = {0.29f + 0.03f * float(k), 0.07f * float(k), z == 4.0f ? 4.0f + 0.02f * float(k) : z};
  return p;
}
void PutPose(Memory& m, uint32_t fighter, const Pose& p) {
  for (uint32_t r = 0; r < 4; ++r)
    for (uint32_t c = 0; c < 4; ++c) m.Put(0x830335F0 + r * 16 + c * 4, kView[r][c]);
  for (uint32_t r = 0; r < 4; ++r)
    for (uint32_t c = 0; c < 3; ++c) m.Put(0x8302F090 + fighter * 0x800 + 0x40 + r * 16 + c * 4, p.head[r][c]);
  for (uint32_t k = 0; k < 15; ++k)
    for (uint32_t c = 0; c < 3; ++c) m.Put(0x83032938 + fighter * 0x200 + k * 16 + c * 4, p.joint[k][c]);
  const uint32_t after = 0x83032938 + fighter * 0x200 + 15 * 16;  // not one of the fifteen: far off to the side
  m.Put(after, 50.0f), m.Put(after + 4, 50.0f), m.Put(after + 8, 4.0f);
}
bool IsZoom(const std::optional<cl::Zoom>& got, const std::array<double, 4>& want) {
  if (!got) return false;
  return Near(got->scale[0], want[0], 2e-4) && Near(got->scale[1], want[1], 2e-4) && Near(got->shift[0], want[2], 2e-4) &&
         Near(got->shift[1], want[3], 2e-4);
}

void TestZoom() {
  const std::array<double, 4> kTurned = {7.37875, 1.28495, -0.63488, 0.14203};  // her joints alone: up and down 2.44279, -0.11296
  const std::array<double, 4> kFront = {3.71262, 1.35701, -0.37795, 0.12616}, kTilted = {3.65041, 1.33866, -0.09935, 0.13020};
  {
    Memory m;
    PutPose(m, 0, Standing());
    CHECK(IsZoom(cl::ZoomWithAntlers(m.g, 0), kTurned));
    // Seen from the front the antlers make the box wider too; and with her head on one side.
    Pose p = Standing();
    p.head[0][0] = 1, p.head[0][2] = 0, p.head[2][0] = 0, p.head[2][2] = 1;
    PutPose(m, 0, p);
    CHECK(IsZoom(cl::ZoomWithAntlers(m.g, 0), kFront));
    p.head[0][0] = 0.8f, p.head[0][1] = 0.6f, p.head[1][0] = -0.6f, p.head[1][1] = 0.8f;
    PutPose(m, 0, p);
    CHECK(IsZoom(cl::ZoomWithAntlers(m.g, 0), kTilted));
  }
  {
    Memory m;  // every fighter has joints and bones of her own
    PutPose(m, 0, Standing(0.6f)), PutPose(m, 1, Standing()), PutPose(m, 2, Standing());
    CHECK(IsZoom(cl::ZoomWithAntlers(m.g, 1), kTurned) && IsZoom(cl::ZoomWithAntlers(m.g, 2), kTurned));
    // Close by: too large to be enlarged up and down, so not shifted there either.
    CHECK(IsZoom(cl::ZoomWithAntlers(m.g, 0), {1.45591, 1.0, -0.50441, 0.0}));
  }
  {
    Memory m;
    Pose p = Standing();
    p.joint[14] = {3.0f, 0.5f, 4.2f};  // the last joint counts
    PutPose(m, 0, p);
    CHECK(IsZoom(cl::ZoomWithAntlers(m.g, 0), {1.21973, 1.28495, -0.45969, 0.14203}));
    p.joint[14] = {9.0f, 9.0f, -0.46f};  // behind the camera, or as good as: it does not
    PutPose(m, 0, p);
    CHECK(IsZoom(cl::ZoomWithAntlers(m.g, 0), {7.91309, 1.28495, -0.65008, 0.14203}));
  }
  {
    Memory m;
    PutPose(m, 0, Standing(-6.0f));
    CHECK(!cl::ZoomWithAntlers(m.g, 0));
    CHECK(m.writes == 0);
  }
}

}  // namespace

int main() {
  TestLooks();
  TestRowAt();
  TestSmokeSet();
  TestSmokeMove();
  TestSheetMove();
  TestPictures();
  TestTrailColour();
  TestNose();
  TestZoom();
  if (g_failures) {
    std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
    return 1;
  }
  std::printf("PASSED: %d checks, 0 failures\n", g_checks);
  return 0;
}

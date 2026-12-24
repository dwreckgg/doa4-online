// Alpha-152's six Christmas looks: their colours, as the user settled them in the try-out, and what they come to in one
// frame of the game. Two of them change colour: the tree lights, and Rudolph, whose body stays brown while his smoke goes
// round. Everything here is worked out anew from the game's own memory (its frame counter, who wears what), so a rewind
// needs nothing of it. Only reads; no SDK; host-tested by tests/host/costume_looks_host_test.cpp. The hooks that write are
// in doa4_costume_moves_hooks.cpp and, for the body and outline colour, doa4_alpha_colours_hooks.cpp.

#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "doa4_colour_costumes.h"
#include "doa4_guest.h"

namespace doa4::costume_looks {

struct Look {
  std::vector<colour_costumes::AlphaRow> rows;  // body and outline colour, one after the other
  uint32_t cycle = 0;                           // frames a colour; 0 = still, there is only the first
  std::vector<uint8_t> smoke;                   // the smoke set (0..3) of her file that goes with each row; empty: the game's own
  bool tint = false;                            // her kick trail, grey in her file, is drawn in her outline's colour
  std::optional<std::array<float, 3>> nose;     // the body colour of the mesh marked as the nose; whoever has it has antlers
};

// Alpha's six; null for every other slot.
inline const Look* LookFor(colour_costumes::Slot slot) {
  using colour_costumes::AlphaRow, colour_costumes::Slot;
  static constexpr AlphaRow kBrown{{0.50f, 0.29f, 0.14f, 0.4f}, {0.95f, 0.64f, 0.30f, 10.0f}};
  static const Look santa{{{{1.10f, 0.16f, 0.18f, 0.4f}, {0.80f, 0.78f, 0.80f, 10.0f}}}, 0, {}, false, {}};
  static const Look candy_cane{{{{2.05f, 1.75f, 1.80f, 0.4f}, {0.95f, 0.05f, 0.09f, 10.0f}}}, 0, {}, false, {}};
  static const Look evergreen{{{{0.15f, 0.82f, 0.28f, 0.4f}, {0.90f, 0.50f, 0.05f, 10.0f}}}, 0, {}, false, {}};
  static const Look snow_queen{{{{1.10f, 1.75f, 2.45f, 0.4f}, {0.42f, 0.58f, 0.78f, 10.0f}}}, 0, {}, false, {}};
  static const Look tree_lights{{{{1.15f, 0.15f, 0.17f, 0.4f}, {0.90f, 0.12f, 0.12f, 10.0f}},
                                 {{1.60f, 1.02f, 0.16f, 0.4f}, {0.80f, 0.50f, 0.08f, 10.0f}},
                                 {{0.16f, 1.05f, 0.28f, 0.4f}, {0.10f, 0.80f, 0.20f, 10.0f}},
                                 {{0.30f, 0.65f, 1.95f, 0.4f}, {0.12f, 0.30f, 0.95f, 10.0f}}},
                                96,  // 1.6 s
                                {0, 3, 1, 2},
                                true,
                                {}};
  static const Look rudolph{{kBrown, kBrown, kBrown, kBrown, kBrown}, 132 /* 2.2 s */, {0, 1, 2, 3, 3}, false, {{1.75f, 0.04f, 0.05f}}};
  switch (slot) {
    case Slot::kAlphaSanta:
      return &santa;
    case Slot::kAlphaCandyCane:
      return &candy_cane;
    case Slot::kAlphaEvergreen:
      return &evergreen;
    case Slot::kAlphaSnowQueen:
      return &snow_queen;
    case Slot::kAlphaTreeLights:
      return &tree_lights;
    case Slot::kAlphaRudolph:
      return &rudolph;
    default:
      return nullptr;
  }
}

// ---- the colour of a frame ----

// The game adds one for every frame it shows, at the frame's end (sub_824F4398), in menus and while it is paused too.
inline constexpr uint32_t kFrameCounter = 0x831013E4;

// The row of a frame, and how far it has faded into the next one: n of d. A colour is held for 45 % of its time.
struct Phase {
  size_t row = 0;
  uint64_t n = 0, d = 1;
};
inline Phase PhaseAt(const Look& look, uint32_t frame) {
  if (!look.cycle) return {};
  const uint64_t into = uint64_t{100} * (frame % look.cycle), held = uint64_t{45} * look.cycle;
  return {frame / look.cycle % look.rows.size(), into > held ? into - held : 0, uint64_t{55} * look.cycle};
}

// Body and outline colour.
inline colour_costumes::AlphaRow RowAt(const Look& look, uint32_t frame) {
#pragma clang fp contract(off)
  const Phase at = PhaseAt(look, frame);
  colour_costumes::AlphaRow row = look.rows[at.row];
  const colour_costumes::AlphaRow& next = look.rows[(at.row + 1) % look.rows.size()];
  const float t = float(at.n) / float(at.d), faded = t * t * (3.0f - 2.0f * t);
  for (size_t c = 0; c < 3; ++c) {
    row.refract[c] += faded * (next.refract[c] - row.refract[c]);
    row.outline[c] += faded * (next.outline[c] - row.outline[c]);
  }
  return row;
}

// The smoke set that goes with her colour, 0..3, or -1 for the game's own choice. Askers 0, 1 and 2 change over when the
// fade is a quarter, half and three quarters done, so that not all of her smoke changes in one frame; in whole numbers.
inline int SmokeSetAt(const Look& look, uint32_t frame, uint32_t asker) {
  if (look.smoke.empty()) return -1;
  constexpr uint32_t kTurn[3] = {3264, 5000, 6736};  // where t * t * (3 - 2 * t) is 1/4, 1/2 and 3/4, in 1/10000
  const Phase at = PhaseAt(look, frame);
  const bool over = 10000 * at.n > kTurn[asker % 3] * at.d;
  return look.smoke[(at.row + over) % look.smoke.size()];
}

// ---- her smoke ----

// A sprite animation of the game: +0 the address of its picture, +8 the model slot whose file has the pictures, +12 how it
// runs (2 = round and round), +16 the picture shown, +24 the first, +28 the one after the last, +32 how long each stays.
// Pictures 1 to 120 of her file are four smoke sets of 30.
inline constexpr uint32_t kSetPictures = 30, kSmokePictures = 120;

// What to add to pictures first..last, which are of one smoke set, to be at the same place of `set` (it may wrap below
// zero). 0 for any others, and for set -1.
inline uint32_t SmokeMove(uint32_t first, uint32_t last, int set) {
  if (set < 0 || first < 1 || last > kSmokePictures || (first - 1) / kSetPictures != (last - 1) / kSetPictures) return 0;
  return kSetPictures * (uint32_t(set) - (first - 1) / kSetPictures);
}

// The same for an animation under way: only the big sheets that stay round her, whose pictures stay two frames each. A
// single puff keeps the colour it began with, but for the game's rare one (sub_82735E18, kind 1: pictures 31 to 60, round
// and round): it passes the same test and changes over in flight too.
inline uint32_t SheetMove(const GuestBytes& g, uint32_t anim, const Look& look, uint32_t frame) {
  if (g.ReadBe32(anim + 12) != 2 || g.ReadBe32(anim + 32) != 2) return 0;
  return SmokeMove(g.ReadBe32(anim + 24), g.ReadBe32(anim + 28) - 1, SmokeSetAt(look, frame, (anim >> 4) % 3));
}

// A puff starts at a picture that the game draws by lot among those of set 0, also when its range has been moved to
// another set: the picture it starts at.
inline uint32_t PuffPicture(uint32_t first, uint32_t drawn) {
  return first > kSetPictures && first <= kSmokePictures && drawn <= kSetPictures ? first - 1 + drawn : drawn;
}

// The address of picture `number` of a loaded file, as the game works it out (sub_82736BA8).
inline uint32_t PictureAt(const GuestBytes& g, uint32_t file, uint32_t number) {
  const uint32_t first = g.ReadBe32(file + g.ReadBe32(file + 20) + 24);
  return file + g.ReadBe32(file + 16 * (first + number) + 20) + 12;
}

// ---- her kick trail ----

// The blend constant of one ribbon, 0xFFRRGGBB: the outline's colour at full strength, times the ribbon's fade.
inline uint32_t TrailColour(const colour_costumes::AlphaRow& row, float fade) {
  const float top = std::max({0.01f, row.outline[0], row.outline[1], row.outline[2]});
  const float strength = std::max(0.0f, std::min(1.0f, fade));
  uint32_t colour = 0xFF;
  for (size_t c = 0; c < 3; ++c) {
    const float part = std::max(0.0f, std::min(1.0f, 1.15f * row.outline[c] / top * strength));
    colour = colour << 8 | uint32_t(part * 255.0f + 0.5f);
  }
  return colour;
}

// ---- the nose ----

inline constexpr uint32_t kNoseMark = 0x584D4E00;  // 'XMN' + 0, the last word of the mesh's colour block

inline bool IsNose(const GuestBytes& g, uint32_t mesh) {
  return g.ReadBe32(mesh + 0x20) == 0x80 && g.ReadBe32(mesh + 0x80 + 0x3C) == kNoseMark;
}

// ---- the box round her outline ----

// The game draws her outline in a picture that shows a box round fifteen of her joints (sub_8245C8D0): it projects them
// (x y z 1, 16 bytes each) and sets how much larger the box is shown, 0.85 / its size and never below 1, and the shift
// that brings its middle to the picture's (none where it is not enlarged). Antlers reach out of that box.
inline constexpr uint32_t kJoints = 0x83032938, kJointsPerFighter = 0x200, kJointCount = 15;
inline constexpr uint32_t kViewProjection = 0x830335F0;                                    // 4 rows of 4
inline constexpr uint32_t kBones = 0x8302F090, kBonesPerFighter = 0x800, kHeadBone = 0x40;  // 32 matrices a fighter; 1 = the head
inline constexpr uint32_t kZoomScale = 0x82C4D0C4, kZoomShift = 0x831A61CC;                 // x and y each

// The antlers' outermost points in the head's space.
inline constexpr float kAntlers[][3] = {
    {0.186f, 0.336f, -0.034f}, {0.342f, 0.743f, 0.058f}, {-0.332f, 0.749f, 0.060f}, {0.358f, 0.315f, 0.027f},
    {0.426f, 0.523f, -0.030f}, {0.402f, 0.523f, -0.054f}, {0.426f, 0.503f, -0.030f}, {0.414f, 0.503f, -0.051f},
    {0.357f, 0.685f, 0.071f}, {-0.104f, 0.304f, 0.137f}, {-0.348f, 0.315f, 0.037f}, {-0.426f, 0.523f, -0.030f},
    {-0.414f, 0.523f, -0.051f}, {-0.426f, 0.503f, -0.030f}, {-0.414f, 0.503f, -0.051f}, {-0.337f, 0.685f, 0.083f},
    {-0.357f, 0.685f, 0.071f}};

struct Zoom {
  float scale[2], shift[2];
};

// The zoom for a box round the joints and the antlers; nullopt when none of them is in front of the camera.
inline std::optional<Zoom> ZoomWithAntlers(const GuestBytes& g, uint32_t fighter) {
#pragma clang fp contract(off)
  const auto number = [&g](uint32_t at) { return std::bit_cast<float>(g.ReadBe32(at)); };
  float view[16];
  for (uint32_t k = 0; k < 16; ++k) view[k] = number(kViewProjection + k * 4);
  float low[2] = {1e9f, 1e9f}, high[2] = {-1e9f, -1e9f};
  const auto add = [&](float x, float y, float z) {
    float q[4];
    for (size_t c = 0; c < 4; ++c) q[c] = x * view[c] + y * view[4 + c] + z * view[8 + c] + view[12 + c];
    if (!(q[3] > 0.05f)) return;  // behind the camera
    for (size_t c = 0; c < 2; ++c) low[c] = std::min(low[c], q[c] / q[3]), high[c] = std::max(high[c], q[c] / q[3]);
  };
  for (uint32_t k = 0; k < kJointCount; ++k) {
    const uint32_t at = kJoints + fighter * kJointsPerFighter + k * 16;
    add(number(at), number(at + 4), number(at + 8));
  }
  float head[4][3];
  for (uint32_t r = 0; r < 4; ++r) {
    for (uint32_t c = 0; c < 3; ++c) head[r][c] = number(kBones + fighter * kBonesPerFighter + kHeadBone + r * 16 + c * 4);
  }
  for (const float(&p)[3] : kAntlers) {
    float at[3];
    for (size_t c = 0; c < 3; ++c) at[c] = head[0][c] * p[0] + head[1][c] * p[1] + head[2][c] * p[2] + head[3][c];
    add(at[0], at[1], at[2]);
  }
  if (low[0] > high[0]) return std::nullopt;
  Zoom zoom;
  for (size_t c = 0; c < 2; ++c) {
    zoom.scale[c] = std::max(1.0f, 0.85f / std::max(high[c] - low[c], 1e-4f));
    zoom.shift[c] = zoom.scale[c] > 1.0f ? (c ? 1.0f : -1.0f) * zoom.scale[c] * 0.5f * (high[c] + low[c]) : 0.0f;
  }
  return zoom;
}

}  // namespace doa4::costume_looks

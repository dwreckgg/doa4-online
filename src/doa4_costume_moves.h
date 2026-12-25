// What moves on the Christmas costumes: the tail of the Santa hats, the lights of the tree and Santa's four presents.
// Plain state, one SlotState for each model slot, and what one step of the game (60 a second) does to it. No SDK and
// none of the game's memory; host-tested by tests/host/costume_moves_host_test.cpp.
//
// The state is saved for a rewind, and what is made of it (vertices, colours, which present may go) lands in memory
// that two PCs compare. So the numbers are whole ones, or float and double with +, -, *, / and sqrt in one fixed order.
// exp, pow, sin and cos are not used: two C libraries may differ in the last bit, and in the hat one bit grows to
// centimetres within some hundred steps. What the try-out had from pow, sin and cos is in tables.
//
// Nothing here is locked: only the thread that steps the game may call Live, Snapshot, Restore, Enter, TakeRewrite and
// StepPicture. A model slot is below kModelSlots; none of them checks that, the hooks do.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

#include "doa4_costume_art.h"

namespace doa4::costume_moves {

inline constexpr size_t kModelSlots = 4, kRings = 21;
inline constexpr uint32_t kPresents = 4;

struct V3 {
  float x = 0, y = 0, z = 0;
};
// The game's row-vector convention: world = local * r + t.
struct Frame {
  std::array<V3, 3> r;
  V3 t;
};

// ---- the state ----
//
// All zero is the start of everything. Every number is 4 bytes wide, so that a State has no unset bytes between them:
// it is saved, compared and hashed as bytes.

struct HatState {
  uint32_t placed = 0;          // 0: the next step puts the hat on the head as it was modelled
  Frame prev;                   // the head at the last step
  std::array<V3, kRings> p, v;  // the rings' middles in the world (metres), and their own motion (metres a second)
};
struct LightState {
  uint32_t level = 0;  // 0 dark .. kLit
  uint32_t ticks = 0;  // steps since they came on
};
struct PileState {
  uint32_t life = 0, full = 0;  // her life, and the most she had
  uint32_t lost = 0;            // the life she lost since the last present went
  uint32_t damage = 0;          // the blow that is being taken off her life
  uint32_t fallen = 0;          // presents that were off her back at the last step
  uint32_t same_blow = 0;       // 1: one went in the reaction she is still in
  uint32_t set_up = 0;          // 1: all four were put on her back since this state began
};
struct SlotState {
  uint32_t costume = 0;  // 0: none of ours, else the colour costume's Slot + 1
  uint32_t model = 0;    // the load row's number, never an address: other costumes load at the same place
  HatState hat;
  LightState light;
  PileState pile;
};
using State = std::array<SlotState, kModelSlots>;
static_assert(std::is_trivially_copyable_v<State>);
static_assert(sizeof(State) == kModelSlots * 4 * (2 + (1 + 12 + 2 * 3 * kRings) + 2 + 7));

State& Live();
State Snapshot();
void Restore(const State& state);  // and every slot's picture is to be written again

// The live state of a model slot, for a fighter who wears `costume` in the file `model`. It starts from zero when one
// of them is not what it was at the last call, and its picture is then to be written again. Every step in which she is
// shown calls it; in the others the state stands still.
SlotState& Enter(size_t model_slot, uint8_t costume, uint32_t model);

// True once after a Restore, or after Enter started the slot from zero: the game's memory may then not hold what the
// state says, so all of it is to be written, also what did not change in this step. Not part of the state. It is one
// mark for all pictures of the slot: lights and hat share it, so it is taken once per slot and step (StepPicture).
bool TakeRewrite(size_t model_slot);

// ---- the hat ----

// A tube of 21 rings of 22 vertices, bottom to tip, then the fur band, then the pompom. The rings' middles are a chain:
// the lowest five sit on the head, the rest are little weights that are pulled back to where the hat was modelled,
// stiffly near the head and loosely at the tip. Gravity acts only as far as it differs from an upright head's, so a
// still, upright head wears the hat as it was modelled; leaning, turning and landing swing it.
class Hat {
 public:
  explicit Hat(const costume_art::HatShape& shape);
  // False: these are not a hat's vertices. Step then does nothing and Shape gives them as they are.
  bool ok() const { return ok_; }
  // The rows of `head` have length 1. A head that is farther away than one step can take it puts the hat back on it.
  void Step(HatState& state, const Frame& head) const;
  // The vertices in the head's space, laid out as HatShape::rest.
  void Shape(const HatState& state, std::vector<float>& out) const;

 private:
  V3 At(size_t vertex) const;
  void Put(std::vector<float>& out, size_t vertex, const Frame& turn, V3 from, V3 to) const;

  std::vector<float> rest_;
  std::array<V3, kRings> centre_{};    // the rings' middles as modelled, in the head's space
  std::array<float, kRings> link_{};   // from the ring below
  std::array<float, kRings> reach_{};  // along the tail, from the last ring that sits on the head
  std::array<float, kRings> gap_{};    // the nearest it may come to body_
  V3 body_;                            // the middle of the head
  size_t pompom_ = 0;                  // its first vertex
  bool ok_ = false;
};

// ---- the lights ----

inline constexpr uint32_t kLit = 420;

// The game's cloak is their switch: on in 14 steps, off in 30.
void StepLights(LightState& light, bool cloaked);
// How bright a GlowMesh of this group is, 0 to 256: groups 0, 1 and 2 blink in turn, 3 (the star) breathes.
uint32_t Brightness256(const LightState& light, uint32_t group);

// A vertex colour at that brightness.
constexpr uint32_t Dimmed(uint32_t full, uint32_t brightness256) {
  uint32_t out = 0xFF000000;
  for (uint32_t shift = 0; shift < 24; shift += 8) out |= ((full >> shift & 255) * brightness256 >> 8) << shift;
  return out;
}

// ---- the picture: lights and hat in one step of the game ----

// What the game says of her in this step. The head is the bone as it stands in the game's memory: its rows may have any
// length. held: the game stands still, in its pause and online while it waits for another PC; its own cloth and loose
// items stand still by the same byte. A PC that waits runs more frames than the other one, not more steps.
struct Seen {
  bool held, cloaked;
  Frame head;
};
// What of the picture is to be written now.
struct Picture {
  bool bulbs = false, hat = false;
  bool fixed_rings = false;  // the vertices that never move, too
};
// Takes the slot's rewrite mark. hat: null when she has none.
Picture StepPicture(size_t model_slot, bool lights, const Hat* hat, const Seen& seen);

// Brings the head's rows to length 1. False: the bone has no pose yet (a length outside 0.2 to 5). It is part of the
// hat's sums and stands under the same rules for floats, because the hat makes one bit into centimetres.
bool UnitRows(Frame& head);

// The vertices below this one never move: the lowest rings, without the one that is bent by its neighbour.
inline constexpr size_t kFixedVertices = 4 * 22;

// ---- the presents ----

// Where a present hangs. Made by a local program from their shapes: do not edit by hand.
struct Present {
  float at[3];                             // its middle, in the space of the bone her backpack hangs on
  uint16_t lean, turn;                     // round x, then round y; 65536 = a full turn
  float radius, half_height, upside_down;  // half its width, half its height, and that with the bow under it
};
// In the order they come off: the top of the pile first, the big one last.
inline constexpr Present kPresentAt[kPresents] = {
    {{-0.0040f, 0.5044f, -0.2840f}, 64080, 59346, 0.0520f, 0.0440f, 0.0780f},
    {{-0.1000f, 0.4114f, -0.2580f}, 64444, 62259, 0.0575f, 0.0520f, 0.0860f},
    {{0.0940f, 0.4214f, -0.2620f}, 64444, 2549, 0.0610f, 0.0630f, 0.0970f},
    {{0.0000f, 0.2684f, -0.2720f}, 0, 0, 0.0788f, 0.0825f, 0.1165f},
};

// Whether all four are to be put on her back before this step; the pile then begins anew. there: the game's memory shows
// them as ours (PresentsThere). Nothing else is asked: a rewind brings back this state and that memory, so the replayed
// step answers as the first one did, and as the other PC's.
bool BeginPile(PileState& pile, bool there);

// What the game says of her in this step.
struct Blow {
  uint32_t life, damage;  // above 10000 her life is endless (Watch, training) and only the damage counts
  bool reeling, struck;   // in the reaction to a blow, and the step in which it landed
};
// Her life for a Blow. In Sparring (mode, the game's mode byte: 9, with a tag partner 10; Command Training is a part of
// both) the game takes no blow off her life: it is endless there, as the game itself writes it in Watch.
uint32_t LifeIn(uint32_t mode, uint32_t life);
// Which of the presents still on her back the next blow may take. The game lets one go when the blow's damage,
// together with the damage her life bar does not show yet (the earlier blows of a combo), is at least its strength, and
// only in a reaction that throws her into the air or goes on into another move, as a fall does. A blow that only
// staggers her takes none.
struct Release {
  bool write;        // false: the presents stay as they are
  uint32_t ready;    // the first so many of them may go
  uint8_t strength;  // of the first
};
// The strength of the nth of them, counted from 0: after the first, only a heavy blow takes one.
uint8_t StrengthOf(const Release& release, uint32_t nth);

// One is due when she lost 35 percent of a full life bar since the last one went. on_her_back: 0 to 4.
Release StepPile(PileState& pile, const Blow& blow, uint32_t on_her_back);
// The same for a fighter in one frame of the game. held: as in Seen; nothing is counted and nothing written. partner: a
// tag partner, of whom the game keeps no life and no blow; nothing is counted and none of her presents may go.
Release StepPresents(PileState& pile, bool held, bool partner, const Blow& blow, uint32_t on_her_back);

}  // namespace doa4::costume_moves

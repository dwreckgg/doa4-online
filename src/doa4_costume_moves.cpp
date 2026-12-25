// The steps of the hat, the lights and the presents. The order of the sums is the try-out's and part of the result: the
// host test holds the SHA-1 of every number of a fixed run.
#include "doa4_costume_moves.h"

#include <algorithm>
#include <cmath>
#include <utility>

// Two PCs must get the same bits: no a * b + c in one rounding, and no sums in another order than written here. This
// holds for the compiler's own default too; only -ffp-contract=fast goes over it (CMakeLists.txt gives =off).
#pragma clang fp contract(off)
#ifdef __FAST_MATH__
#error "doa4_costume_moves.cpp: fast-math is on; compile it without"
#endif

namespace doa4::costume_moves {

namespace {

State g_live;
std::array<bool, kModelSlots> g_rewrite{};

// ---- places and frames ----

V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float Length(V3 a) { return std::sqrt(Dot(a, a)); }
V3 Unit(V3 a) {
  const float n = Length(a);
  return n > 1e-9f ? a * (1.0f / n) : V3{0, 1, 0};
}

V3 Turn(const Frame& f, V3 a) { return f.r[0] * a.x + f.r[1] * a.y + f.r[2] * a.z; }
V3 Point(const Frame& f, V3 a) { return Turn(f, a) + f.t; }
V3 TurnBack(const Frame& f, V3 a) { return {Dot(a, f.r[0]), Dot(a, f.r[1]), Dot(a, f.r[2])}; }

// `turn` followed by the smallest rotation that takes direction a to b.
Frame Follow(const Frame& turn, V3 a, V3 b) {
  const V3 axis = Cross(a, b);
  const float s = Length(axis), c = Dot(a, b);
  if (s < 1e-6f) return turn;
  const V3 k = axis * (1.0f / s);
  Frame out = turn;
  for (V3& r : out.r) r = r * c + Cross(k, r) * s + k * (Dot(k, r) * (1.0f - c));
  return out;
}

// ---- how the hat swings ----

constexpr size_t kColumns = 22, kFloats = 8;  // the vertices of a ring, the numbers of a vertex
constexpr size_t kCloth = kRings * kColumns;
constexpr size_t kOnHead = 5, kTip = kRings - 1;  // how many rings sit on the head; the last ring
constexpr int kParts = 4;                         // of a step
constexpr float kPart = 1.0f / 60.0f / kParts;    // seconds

// The feel the user settled on (swing 5 of 10), as the try-out computed it.
constexpr float kCarry = 0.400000006f;    // the share of the head's motion the tail makes with it at once: a blow
                                          // throws the head 30 cm in three steps, and a free tail would fly round it
constexpr float kLimit = 0.99999994f;     // the farthest swing, as a share of the way along the tail
constexpr float kTopSpeed = 3.63318038f;  // the tip's, as seen from the head
// How stiffly each free ring is pulled back (hertz; 5.5 at the head, falling with the 0.55th power of the way), and how
// soon it comes to rest (1: without swinging past).
constexpr std::array<float, kRings - kOnHead> kHertz = {
    4.60224485f, 4.18560934f, 3.85723805f, 3.57561946f, 3.32433772f, 3.09485579f, 2.88204694f, 2.68254209f,
    2.49398375f, 2.3146441f,  2.14321184f, 1.97866273f, 1.82017803f, 1.66709208f, 1.51885366f, 1.375f};
constexpr std::array<float, kRings - kOnHead> kDamping = {
    0.593435228f, 0.576870501f, 0.560305715f, 0.543740928f, 0.527176201f, 0.510611415f, 0.494046658f, 0.477481902f,
    0.460917115f, 0.444352359f, 0.427787602f, 0.411222816f, 0.394658059f, 0.378093302f, 0.361528516f, 0.344963759f};

// e to the power of -x, for x of 0 and more, to about 2e-7 of itself. The series for x / 16, then squared four times.
// From 18 on 1 - e^-x is 1 as a float, so a larger x need not be told from 20.
float ExpMinus(float x) {
  const double part = std::min(x, 20.0f) / 16.0;
  double e = 1.0;
  for (int n = 12; n > 0; --n) e = 1.0 - e * part / n;
  for (int n = 0; n < 4; ++n) e *= e;
  return static_cast<float>(e);
}

V3 Along(const std::array<V3, kRings>& middles, size_t i) {
  return Unit(middles[std::min(i + 1, kTip)] - middles[i > 0 ? i - 1 : 0]);
}

}  // namespace

// ---- the state ----

State& Live() { return g_live; }
State Snapshot() { return g_live; }
void Restore(const State& state) {
  g_live = state;
  g_rewrite.fill(true);
}

SlotState& Enter(size_t model_slot, uint8_t costume, uint32_t model) {
  if (costume == 0) model = 0;
  SlotState& slot = g_live[model_slot];
  if (slot.costume != costume || slot.model != model) {
    slot = {};
    slot.costume = costume;
    slot.model = model;
    g_rewrite[model_slot] = true;
  }
  return slot;
}

bool TakeRewrite(size_t model_slot) { return std::exchange(g_rewrite[model_slot], false); }

// ---- the picture ----

bool UnitRows(Frame& head) {
  Frame unit = head;
  for (V3& row : unit.r) {
    const float length = Length(row);
    if (!(length > 0.2f && length < 5.0f)) return false;
    row = row * (1.0f / length);
  }
  head = unit;
  return true;
}

Picture StepPicture(size_t model_slot, bool lights, const Hat* hat, const Seen& seen) {
  SlotState& slot = g_live[model_slot];
  const bool all = TakeRewrite(model_slot);
  Picture picture{lights && all, hat && all, hat && all};
  if (seen.held) return picture;
  if (lights) {
    // Dark is written once: in the step in which they go out.
    const bool lit = slot.light.level > 0;
    StepLights(slot.light, seen.cloaked);
    picture.bulbs = picture.bulbs || lit || slot.light.level > 0;
  }
  if (Frame head = seen.head; hat && UnitRows(head)) {
    hat->Step(slot.hat, head);
    picture.hat = true;
  }
  return picture;
}

// ---- the hat ----

Hat::Hat(const costume_art::HatShape& shape) : rest_(shape.rest) {
  if (rest_.size() < (kCloth + 1) * kFloats || rest_.size() % kFloats != 0) return;
  for (const float f : rest_) {
    if (!std::isfinite(f) || std::fabs(f) > 16.0f) return;
  }
  for (size_t i = 0; i < kRings; ++i) {
    V3 sum;
    for (size_t k = 0; k < kColumns; ++k) sum = sum + At(i * kColumns + k);
    centre_[i] = sum * (1.0f / kColumns);
  }
  float radius = 0;
  for (size_t k = 0; k < kColumns; ++k) radius = std::max(radius, Length(At(k) - centre_[0]));
  if (radius < 0.05f || radius > 0.3f) return;
  for (size_t i = 1; i < kRings; ++i) {
    link_[i] = Length(centre_[i] - centre_[i - 1]);
    if (link_[i] < 0.001f || link_[i] > 0.08f) return;
    reach_[i] = i < kOnHead ? 0 : reach_[i - 1] + link_[i];
  }
  body_ = centre_[0] - V3{0, 0.02f, 0};
  for (size_t i = 0; i < kRings; ++i) gap_[i] = std::min(Length(centre_[i] - body_) * 0.97f, radius + 0.012f);
  // The pompom: what comes last and is nearer the tip than the band is.
  pompom_ = rest_.size() / kFloats;
  while (pompom_ > kCloth && Length(At(pompom_ - 1) - centre_[kTip]) < 0.075f) --pompom_;
  ok_ = true;
}

void Hat::Step(HatState& state, const Frame& head) const {
  if (!ok_) return;
  const Frame& prev = state.prev;
  // Not "farther than 0.45": a place that is no number has to end here too, or the hat would never come back.
  if (!state.placed || !(Length(Point(head, centre_[kTip]) - Point(prev, centre_[kTip])) <= 0.45f)) {
    for (size_t i = 0; i < kRings; ++i) state.p[i] = Point(head, centre_[i]);
    state.v = {};
    state.prev = head;
    state.placed = 1;
    return;
  }
  auto& p = state.p;
  const V3 gravity = V3{0, -9.81f, 0} - Turn(head, V3{0, -9.81f, 0});
  for (int part = 1; part <= kParts; ++part) {
    const float a = static_cast<float>(part) / kParts, b = static_cast<float>(part - 1) / kParts;
    std::array<V3, kRings> old = p;
    for (size_t i = 0; i < kRings; ++i) {
      const V3 from = Point(prev, centre_[i]), to = Point(head, centre_[i]);
      const V3 target = from + (to - from) * a, before = from + (to - from) * b;
      if (i < kOnHead) {
        p[i] = target;
        continue;
      }
      const float w = 6.2831853f * kHertz[i - kOnHead];
      old[i] = p[i] = p[i] + (target - before) * kCarry;
      const V3 rest = (target - before) * ((1.0f - kCarry) / kPart);  // the head's motion that is left
      V3 swing = state.v[i] - rest;                                   // as seen from the head
      swing = swing + (gravity + (target - p[i]) * (w * w) - swing * (2.0f * kDamping[i - kOnHead] * w)) * kPart;
      const float speed = Length(swing), top = kTopSpeed * std::max(reach_[i] / reach_[kTip], 0.1f);
      if (speed > top) swing = swing * (top / speed);
      p[i] = p[i] + (swing + rest) * kPart;
      // From 60 percent of the farthest swing on it comes ever less nearer to it.
      const V3 off = p[i] - target;
      const float far = Length(off), end = kLimit * reach_[i], soft = 0.6f * end;
      if (far > soft) {
        p[i] = target + off * ((soft + (end - soft) * (1.0f - ExpMinus((far - soft) / (end - soft)))) / far);
      }
    }
    const V3 body = Point(prev, body_) + (Point(head, body_) - Point(prev, body_)) * a;
    for (int pass = 0; pass < 3; ++pass) {
      for (size_t i = kOnHead; i < kRings; ++i) {  // the cloth does not stretch
        const V3 d = p[i] - p[i - 1];
        const float length = std::max(Length(d), 1e-5f);
        const V3 fix = d * ((length - link_[i]) / length);
        if (i == kOnHead) {
          p[i] = p[i] - fix;
        } else {
          p[i] = p[i] - fix * 0.7f;
          p[i - 1] = p[i - 1] + fix * 0.3f;
        }
      }
      for (size_t i = kOnHead; i < kRings; ++i) {  // nor does it go into the head
        const V3 d = p[i] - body;
        if (Length(d) < gap_[i]) p[i] = body + Unit(d) * gap_[i];
      }
    }
    for (size_t i = kOnHead; i < kRings; ++i) state.v[i] = (p[i] - old[i]) * (1.0f / kPart);
  }
  state.prev = head;
}

void Hat::Shape(const HatState& state, std::vector<float>& out) const {
  out = rest_;
  if (!ok_ || !state.placed) return;
  std::array<V3, kRings> middle;
  for (size_t i = 0; i < kRings; ++i) {
    middle[i] = i < kOnHead ? centre_[i] : TurnBack(state.prev, state.p[i] - state.prev.t);
  }
  // The ring's turn away from its modelled direction, carried up the chain.
  Frame turn{{V3{1, 0, 0}, V3{0, 1, 0}, V3{0, 0, 1}}, {}};
  for (size_t i = kOnHead - 1; i < kRings; ++i) {
    if (i >= kOnHead) turn = Follow(turn, Turn(turn, Along(centre_, i)), Along(middle, i));
    for (size_t k = 0; k < kColumns; ++k) Put(out, i * kColumns + k, turn, centre_[i], middle[i]);
  }
  for (size_t k = pompom_; k < rest_.size() / kFloats; ++k) Put(out, k, turn, centre_[kTip], middle[kTip]);
}

V3 Hat::At(size_t vertex) const {
  return {rest_[vertex * kFloats], rest_[vertex * kFloats + 1], rest_[vertex * kFloats + 2]};
}

void Hat::Put(std::vector<float>& out, size_t vertex, const Frame& turn, V3 from, V3 to) const {
  const size_t at = vertex * kFloats;
  const V3 place = to + Turn(turn, At(vertex) - from);
  const V3 normal = Turn(turn, {rest_[at + 3], rest_[at + 4], rest_[at + 5]});
  const float all[6] = {place.x, place.y, place.z, normal.x, normal.y, normal.z};
  for (size_t k = 0; k < 6; ++k) out[at + k] = all[k];
}

// ---- the lights ----

namespace {

// 256 * (0.75 + 0.25 * cos(t / 54 of a turn)), rounded down.
constexpr uint16_t kChase[54] = {
    256, 255, 254, 252, 249, 245, 241, 235, 230, 224, 217, 210, 203, 195, 188, 180, 173, 166,
    160, 153, 148, 142, 138, 134, 131, 129, 128, 128, 128, 129, 131, 134, 138, 142, 148, 153,
    160, 166, 173, 180, 188, 195, 203, 210, 217, 224, 230, 235, 241, 245, 249, 252, 254, 255};
// 256 * (0.86 + 0.14 * sin(t / 10)), rounded down. A turn is 62.8 steps.
constexpr uint16_t kBreath[63] = {
    220, 223, 227, 230, 234, 237, 240, 243, 245, 248, 250, 252, 253, 254, 255, 255, 255, 255,
    255, 254, 252, 251, 249, 246, 244, 241, 238, 235, 232, 228, 225, 221, 218, 214, 211, 207,
    204, 201, 198, 195, 193, 190, 188, 187, 186, 185, 184, 184, 184, 184, 185, 186, 188, 190,
    192, 194, 197, 200, 203, 206, 210, 213, 217};

}  // namespace

void StepLights(LightState& light, bool cloaked) {
  light.level = cloaked ? std::min(light.level + kLit / 14, kLit) : light.level - std::min(light.level, kLit / 30);
  light.ticks = light.level != 0 ? light.ticks + 1 : 0;
}

uint32_t Brightness256(const LightState& light, uint32_t group) {
  // Each group is 18 steps behind the one before it: 36 ahead, of 54.
  const uint32_t full = group == 3 ? kBreath[light.ticks % 63] : kChase[(light.ticks + 36 * group) % 54];
  return full * light.level / kLit;
}

// ---- the presents ----

uint8_t StrengthOf(const Release& release, uint32_t nth) {
  if (nth == 0) return release.strength;
  return static_cast<uint8_t>(std::clamp(release.strength + 20, 55, 255));
}

bool BeginPile(PileState& pile, bool there) {
  if (pile.set_up && there) return false;
  pile = {};
  pile.set_up = 1;
  return true;
}

uint32_t LifeIn(uint32_t mode, uint32_t life) { return mode == 9 || mode == 10 ? 0xFFFF : life; }

Release StepPile(PileState& pile, const Blow& blow, uint32_t on_her_back) {
  const bool endless = blow.life > 10000;
  pile.full = endless ? 240 : std::max(pile.full, blow.life);
  if (endless) {
    pile.lost += blow.damage - std::min(blow.damage, pile.damage);
  } else {
    pile.lost += pile.life - std::min(pile.life, blow.life);
  }
  pile.life = endless ? 0 : blow.life;
  pile.damage = blow.damage;
  const uint32_t fallen = kPresents - on_her_back;
  if (fallen != pile.fallen) {
    pile.same_blow = fallen > pile.fallen;
    pile.lost = 0;
    pile.fallen = fallen;
  }
  if (!blow.reeling) pile.same_blow = 0;

  // Who may go is settled before a blow lands, or as it lands.
  if (blow.reeling && !blow.struck) return {false, 0, 0};
  const uint64_t lost = pile.lost, share = uint64_t{pile.full} * 35;  // share: of a hundred
  if (pile.full != 0 && !pile.same_blow) {
    if (lost * 100 >= share) return {true, 2, 1};  // due: the next blow that throws her, however weak
    if (pile.fallen == 0) return {true, 2, 30};    // the first goes a little sooner than the game's own hats
    if (lost * 200 >= share) return {true, 2, 40};  // half due: a strong one, as the game's hats need
  }
  return {true, 0, 255};
}

Release StepPresents(PileState& pile, bool held, bool partner, const Blow& blow, uint32_t on_her_back) {
  if (held) return {false, 0, 0};
  if (partner) return {true, 0, 255};
  return StepPile(pile, blow, on_her_back);
}

}  // namespace doa4::costume_moves

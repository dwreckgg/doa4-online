// Host test for src/doa4_costume_moves.h/.cpp: the swinging hat, the lights and the presents as plain state. The pinned
// numbers come from the try-out these were ported from, run on the same input. The head moves on a path made up here;
// the hats are the two in the program's own art pack. No SDK, no game data. Three SHA-1s cover every byte of a fixed
// run: Windows and Linux have to give the same ones.
#include "../../src/doa4_costume_moves.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../src/doa4_costume_art.h"
#include "../../src/doa4_costume_moves_model.h"
#include "../../src/doa4_gamefiles.h"

// The made-up head path below is part of the pinned runs, so its sums stand under the same rule as the code's.
#pragma clang fp contract(off)

namespace {

using namespace doa4::costume_moves;
using doa4::costume_art::HatShape;
using Bytes = std::vector<uint8_t>;

int g_checks = 0;
int g_fails = 0;
const char* g_group = "";

void Check(bool ok, const std::string& what, int line) {
  ++g_checks;
  if (!ok) {
    ++g_fails;
    std::printf("FAIL %s:%d [%s] : %s\n", __FILE__, line, g_group, what.c_str());
    std::fflush(stdout);
  }
}

#define CHECK(expr) Check(static_cast<bool>(expr), #expr, __LINE__)

template <typename... Numbers>
std::string Text(const char* format, Numbers... numbers) {
  char out[256];
  std::snprintf(out, sizeof out, format, numbers...);
  return out;
}

template <typename T>
void Append(Bytes& out, const T& value) {
  const auto* from = reinterpret_cast<const uint8_t*>(&value);
  out.insert(out.end(), from, from + sizeof value);
}

void Append(Bytes& out, const std::vector<float>& values) {
  for (const float f : values) Append(out, f);
}

template <typename T>
bool Same(const T& a, const T& b) {
  return std::memcmp(&a, &b, sizeof a) == 0;
}

// The SHA-1 is also printed, so that the logs of two systems can be laid side by side.
void CheckRun(const char* what, const Bytes& made, const char* sha1, int line) {
  const std::string got = doa4::gamefiles::Sha1Hex(made.data(), made.size());
  std::printf("%s: %zu bytes, SHA-1 %s\n", what, made.size(), got.c_str());
  Check(got == sha1, std::string(what) + ": SHA-1 " + got + ", the pin is " + sha1, line);
}

// ---- places and frames ----

V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Far(V3 a, V3 b) {
  const V3 d = a - b;
  return std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
}
// The larger one; what is no number is the worst.
float Worse(float a, float b) { return std::isnan(a) || a > b ? a : b; }
V3 InWorld(const Frame& f, V3 a) { return f.r[0] * a.x + f.r[1] * a.y + f.r[2] * a.z + f.t; }

// A frame at `at`, leaned round x and then turned round y; both as the tangent of half the angle, which needs no sine.
Frame FrameAt(float lean, float turn, V3 at) {
  const float cl = (1 - lean * lean) / (1 + lean * lean), sl = 2 * lean / (1 + lean * lean);
  const float ct = (1 - turn * turn) / (1 + turn * turn), st = 2 * turn / (1 + turn * turn);
  return {{V3{ct, 0, -st}, V3{sl * st, cl, sl * ct}, V3{cl * st, -sl, cl * ct}}, at};
}

float Ease(float x) {  // 0 up to 0, 1 from 1 on
  x = std::clamp(x, 0.0f, 1.0f);
  return x * x * (3 - 2 * x);
}

float Wave(int step, int period) {  // -1 to 1
  const float x = static_cast<float>(step % period) / static_cast<float>(period);
  const float saw = x < 0.5f ? 4 * x - 1 : 3 - 4 * x;
  return saw * (1.5f - 0.5f * saw * saw);
}

// The made-up head: it sways; from step 90 a jab throws it back by 30 cm in three steps; from 150 it turns round; it
// hops at 200 and lands at 236; from 270 it goes down on its back; at 330 it is moved by a little less than a jump, at
// 350 by a little more.
constexpr int kHeadSteps = 380, kAlmostJump = 330, kJump = 350;

Frame HeadAt(int n) {
  V3 at{0.03f * Wave(n, 120), 1.6f + 0.01f * Wave(n, 64), 0};
  float lean = 0.06f * Wave(n, 90), turn = 0.1f * Wave(n, 150);
  if (n >= 90) {
    const float back = n < 93 ? static_cast<float>(n - 89) / 3 : 1 - Ease(static_cast<float>(n - 92) / 30);
    at.z -= 0.30f * back;
    lean -= 0.25f * back;
  }
  turn += 1.7f * Ease(static_cast<float>(n - 150) / 14);
  if (n >= 200 && n < 236) {
    const float t = static_cast<float>(n - 200) / 60;
    at.y += t * (2.943f - 4.905f * t);
  }
  const float down = Ease(static_cast<float>(n - 270) / 20);
  lean += 2.0f * down;
  at.y -= 1.2f * down;
  if (n >= kAlmostJump) at.x += 0.44f;
  if (n >= kJump) at.x += 0.46f;
  return FrameAt(lean, turn, at);
}

// ---- the hats ----

constexpr size_t kColumns = 22, kFloats = 8, kCloth = kRings * kColumns, kOnHead = 5, kTip = kRings - 1;

HatShape PackHat(std::string_view slot) {
  std::string why;
  const auto* pack = doa4::costume_art::BuiltIn(&why);
  const auto moves = pack ? doa4::costume_art::ReadMoves(*pack, slot, &why) : std::nullopt;
  if (moves && moves->hat) return *moves->hat;
  std::printf("no hat of %s: %s\n", std::string(slot).c_str(), why.c_str());
  return {};
}

const HatShape& SpartanHat() {
  static const HatShape hat = PackHat("spartan_santa");
  return hat;
}
const HatShape& AlphaHat() {
  static const HatShape hat = PackHat("alpha_santa");
  return hat;
}

V3 VertexOf(const std::vector<float>& shape, size_t vertex) {
  const size_t at = vertex * kFloats;
  return at + 2 < shape.size() ? V3{shape[at], shape[at + 1], shape[at + 2]} : V3{};
}

// What the test itself measures on a hat.
struct Measured {
  std::array<V3, kRings> middle;
  std::array<float, kRings> gap;  // the nearest a ring may come to `head`
  V3 head;
};
Measured Measure(const HatShape& hat) {
  Measured m;
  for (size_t i = 0; i < kRings; ++i) {
    V3 sum;
    for (size_t k = 0; k < kColumns; ++k) sum = sum + VertexOf(hat.rest, i * kColumns + k);
    m.middle[i] = sum * (1.0f / kColumns);
  }
  float radius = 0;
  for (size_t k = 0; k < kColumns; ++k) radius = std::max(radius, Far(VertexOf(hat.rest, k), m.middle[0]));
  m.head = m.middle[0] - V3{0, 0.02f, 0};
  for (size_t i = 0; i < kRings; ++i) m.gap[i] = std::min(Far(m.middle[i], m.head) * 0.97f, radius + 0.012f);
  return m;
}

// How far the tip is moved by a step of the head.
float TipMove(const Measured& m, const Frame& from, const Frame& to) {
  return Far(InWorld(from, m.middle[kTip]), InWorld(to, m.middle[kTip]));
}

// The tail's tip in the world after steps 0, 10, 20 .. of the made-up head.
struct TipPin {
  V3 spartan, alpha;
};
constexpr TipPin kTipPin[] = {
    {{-0.187580f, 1.771254f, -0.062993f}, {-0.172575f, 1.725373f, -0.054995f}},  // 0
    {{-0.184173f, 1.774485f, -0.067125f}, {-0.168917f, 1.728485f, -0.060197f}},  // 10
    {{-0.177207f, 1.785825f, -0.051552f}, {-0.161222f, 1.739563f, -0.048400f}},  // 20
    {{-0.168065f, 1.794928f, -0.010024f}, {-0.151446f, 1.748802f, -0.012274f}},  // 30
    {{-0.154178f, 1.792701f, 0.032078f}, {-0.137694f, 1.747036f, 0.025291f}},  // 40
    {{-0.137394f, 1.783869f, 0.052085f}, {-0.121637f, 1.738345f, 0.043586f}},  // 50
    {{-0.128288f, 1.775544f, 0.045322f}, {-0.112963f, 1.729628f, 0.038486f}},  // 60
    {{-0.135031f, 1.774233f, 0.023523f}, {-0.119259f, 1.728081f, 0.020333f}},  // 70
    {{-0.153867f, 1.780264f, -0.001305f}, {-0.137207f, 1.734199f, -0.000751f}},  // 80
    {{-0.173985f, 1.793528f, -0.095406f}, {-0.155965f, 1.749354f, -0.085583f}},  // 90
    {{-0.173110f, 1.859708f, -0.451829f}, {-0.152309f, 1.826936f, -0.439770f}},  // 100
    {{-0.195061f, 1.784103f, -0.230921f}, {-0.173406f, 1.775931f, -0.213541f}},  // 110
    {{-0.188044f, 1.830096f, 0.031008f}, {-0.179379f, 1.764851f, 0.035907f}},  // 120
    {{-0.196846f, 1.789354f, 0.059529f}, {-0.160421f, 1.748655f, 0.044136f}},  // 130
    {{-0.179904f, 1.783169f, -0.020525f}, {-0.156414f, 1.739071f, -0.014510f}},  // 140
    {{-0.164087f, 1.790412f, -0.037911f}, {-0.154458f, 1.749558f, -0.039017f}},  // 150
    {{-0.060437f, 1.797142f, 0.143790f}, {-0.038291f, 1.752934f, 0.125061f}},  // 160
    {{0.098004f, 1.814756f, 0.215873f}, {0.106702f, 1.770564f, 0.195788f}},  // 170
    {{0.114844f, 1.820770f, 0.159557f}, {0.101960f, 1.760365f, 0.149728f}},  // 180
    {{0.077714f, 1.776960f, 0.156578f}, {0.062486f, 1.720917f, 0.133492f}},  // 190
    {{0.058198f, 1.778173f, 0.162831f}, {0.053443f, 1.728555f, 0.140151f}},  // 200
    {{0.097327f, 2.165725f, 0.132910f}, {0.083052f, 2.119519f, 0.119015f}},  // 210
    {{0.117560f, 2.334591f, 0.124107f}, {0.093472f, 2.287976f, 0.112953f}},  // 220
    {{0.096748f, 2.141010f, 0.122771f}, {0.070428f, 2.093572f, 0.113089f}},  // 230
    {{0.067821f, 1.757486f, 0.160216f}, {0.058103f, 1.726376f, 0.116366f}},  // 240
    {{0.035454f, 1.783792f, 0.150454f}, {-0.003094f, 1.754506f, 0.137464f}},  // 250
    {{0.037233f, 1.782259f, 0.165962f}, {0.025684f, 1.756684f, 0.153671f}},  // 260
    {{0.040620f, 1.776559f, 0.170978f}, {0.037058f, 1.731418f, 0.156439f}},  // 270
    {{0.308754f, 1.219233f, -0.021465f}, {0.265515f, 1.193523f, -0.011192f}},  // 280
    {{0.313221f, 0.084579f, 0.047430f}, {0.243256f, 0.128535f, 0.093029f}},  // 290
    {{0.240337f, 0.145681f, -0.029008f}, {0.205406f, 0.187702f, -0.065968f}},  // 300
    {{0.341231f, 0.110450f, -0.003031f}, {0.300290f, 0.170508f, -0.011724f}},  // 310
    {{0.327753f, 0.101076f, 0.046132f}, {0.272205f, 0.137964f, 0.046186f}},  // 320
    {{0.675834f, 0.090080f, 0.041069f}, {0.622551f, 0.134972f, 0.048990f}},  // 330
    {{0.816381f, 0.247823f, -0.016269f}, {0.772506f, 0.300453f, -0.014912f}},  // 340
    {{1.091756f, 0.309327f, 0.065866f}, {1.051582f, 0.336859f, 0.070591f}},  // 350
    {{1.132443f, 0.177575f, 0.048282f}, {1.094529f, 0.203271f, 0.050659f}},  // 360
    {{1.170871f, 0.090550f, 0.019994f}, {1.116911f, 0.154328f, 0.032770f}},  // 370
};

// A vertex of the shape after a step: its place and its normal, in the head's space.
struct VertexPin {
  int step;
  size_t vertex;
  float at[6];
};
constexpr VertexPin kVertexPin[] = {
    {95, 271, {-0.086135f, 0.338787f, -0.114544f, -0.9693f, -0.1616f, -0.1856f}},
    {95, 1357, {-0.130269f, 0.276889f, 0.111442f, 0.0662f, -0.6054f, 0.7969f}},
    {122, 271, {-0.102728f, 0.342659f, -0.074942f, -0.7801f, -0.6250f, 0.0284f}},
    {122, 1357, {-0.130449f, 0.267452f, 0.101093f, -0.0193f, 0.0292f, 0.9994f}},
    {240, 271, {-0.087652f, 0.302279f, -0.085246f, -0.4500f, -0.8900f, -0.0727f}},
    {240, 1357, {-0.158500f, 0.107317f, -0.034868f, 0.6092f, -0.2472f, -0.7529f}},
    {300, 271, {-0.105737f, 0.379033f, -0.082177f, -0.9675f, 0.2520f, -0.0215f}},
    {300, 1357, {-0.009971f, 0.322374f, 0.110937f, 0.6206f, -0.5021f, 0.6029f}},
};

// All bytes of the three runs. The try-out's code gives the same for the hats, and the same presents at every step.
constexpr char kHatRunPin[] = "05c4e5ad51717f524706608704e6162b797c0238";
constexpr char kLightRunPin[] = "778564f97a14bc481b77eca41e8aba3bf78502a2";
constexpr char kPresentRunPin[] = "0b914f709ff4d7648b8fb397f62603738eeb6c30";

void CheckTip(const char* whose, int step, V3 got, V3 want, int line) {
  Check(Far(got, want) <= 1e-4f,
        Text("%s, step %d: the tip is at %.6f %.6f %.6f, %.3f mm from the pin", whose, step, got.x, got.y, got.z,
             Far(got, want) * 1000),
        line);
}

void hat_path() {
  g_group = "hat_path";
  const Hat spartan(SpartanHat()), alpha(AlphaHat());
  CHECK(spartan.ok());
  CHECK(alpha.ok());
  const Measured size[2] = {Measure(SpartanHat()), Measure(AlphaHat())};
  // The path has one move on each side of what counts as a jump (0.45 m).
  for (const Measured& m : size) {
    const float almost = TipMove(m, HeadAt(kAlmostJump - 1), HeadAt(kAlmostJump));
    const float jump = TipMove(m, HeadAt(kJump - 1), HeadAt(kJump));
    CHECK(almost > 0.43f && almost < 0.45f);
    CHECK(jump > 0.45f && jump < 0.47f);
  }

  HatState state[2];
  std::vector<float> shape[2];
  Bytes run;
  int in_head = 0, at_gap = 0;
  float moved = 0;
  for (int n = 0; n < kHeadSteps; ++n) {
    const Frame head = HeadAt(n);
    for (int h = 0; h < 2; ++h) {
      const Hat& hat = h ? alpha : spartan;
      hat.Step(state[h], head);
      hat.Shape(state[h], shape[h]);
      Append(run, state[h]);
      Append(run, shape[h]);
      moved = std::max(moved, Far(state[h].p[kTip], InWorld(head, size[h].middle[kTip])));
      for (size_t i = kOnHead; i < kRings; ++i) {
        const float far = Far(state[h].p[i], InWorld(head, size[h].head));
        in_head += far < size[h].gap[i] - 1e-5f;
        at_gap += far < size[h].gap[i] + 1e-5f;
      }
    }
    if (n % 10 == 0 && n / 10 < static_cast<int>(std::size(kTipPin))) {
      CheckTip("Spartan's hat", n, state[0].p[kTip], kTipPin[n / 10].spartan, __LINE__);
      CheckTip("Alpha's hat", n, state[1].p[kTip], kTipPin[n / 10].alpha, __LINE__);
    }
    for (const VertexPin& pin : kVertexPin) {
      if (pin.step != n) continue;
      for (size_t k = 0; k < 6; ++k) {
        const size_t at = pin.vertex * kFloats + k;
        const float got = at < shape[0].size() ? shape[0][at] : -1000.0f;
        Check(std::fabs(got - pin.at[k]) <= (k < 3 ? 1e-4f : 1e-3f),
              Text("step %d, vertex %zu, number %zu: %.6f, the pin is %.6f", n, pin.vertex, k, got, pin.at[k]),
              __LINE__);
      }
    }
  }
  CHECK(std::size(kTipPin) == 38);
  CHECK(moved > 0.05f);  // it swings
  Check(in_head == 0, Text("%d times a ring was nearer the head than it may be", in_head), __LINE__);
  Check(at_gap > 0, "the path pushes the tail against the head", __LINE__);
  CheckRun("hat, 380 steps of two hats", run, kHatRunPin, __LINE__);
}

// The first step and a jump put the hat on the head as it was modelled; a still, upright head does not move it then.
void hat_put_on() {
  g_group = "hat_put_on";
  const Hat hat(SpartanHat());
  const Measured m = Measure(SpartanHat());
  HatState state;
  std::vector<float> shape;
  hat.Shape(state, shape);
  CHECK(!shape.empty() && shape == SpartanHat().rest);  // before the first step

  const auto as_modelled = [&](const Frame& head) {
    float worst = 0;
    for (size_t i = 0; i < kRings; ++i) worst = Worse(worst, Far(state.p[i], InWorld(head, m.middle[i])));
    hat.Shape(state, shape);
    for (size_t k = 0; k < shape.size() / kFloats; ++k) {
      worst = Worse(worst, Far(VertexOf(shape, k), VertexOf(SpartanHat().rest, k)));
    }
    return worst;
  };
  const Frame leaned = FrameAt(0.5f, 0.3f, {1, 2, 3});
  hat.Step(state, leaned);
  CHECK(state.placed == 1 && Same(state.prev, leaned) && Same(state.v, HatState{}.v));
  CHECK(as_modelled(leaned) < 1e-4f);
  for (int n = 0; n < 30; ++n) hat.Step(state, leaned);
  CHECK(as_modelled(leaned) > 0.01f);  // a leaned head's tail hangs
  CHECK(!Same(state.v, HatState{}.v));

  const Frame upright = FrameAt(0, 0, {5, 2, 3});
  hat.Step(state, upright);
  CHECK(Same(state.prev, upright) && Same(state.v, HatState{}.v) && as_modelled(upright) < 1e-4f);
  for (int n = 0; n < 300; ++n) hat.Step(state, upright);
  CHECK(as_modelled(upright) < 1e-4f);

  // The first step puts it on also where it is no jump from a state of zeros: near the middle of the world.
  state = {};
  const Frame middle = FrameAt(0, 0, {0, 0, 0});
  CHECK(Far(InWorld(middle, m.middle[kTip]), {}) < 0.45f);
  hat.Step(state, middle);
  CHECK(state.placed == 1 && as_modelled(middle) < 1e-4f);
  hat.Step(state, upright);

  // A head that is nowhere for one step does not leave the hat nowhere for good.
  hat.Step(state, FrameAt(0, 0, {std::numeric_limits<float>::quiet_NaN(), 2, 3}));
  hat.Step(state, upright);
  CHECK(as_modelled(upright) < 1e-4f);
}

// A tail that is a metre away from its head (which no path here reaches) is back within its limit after one step.
HatState ThrownOff(const Hat& hat, const Frame& head) {
  HatState state;
  hat.Step(state, head);
  for (size_t i = kOnHead; i < kRings; ++i) state.p[i] = state.p[i] + V3{0.6f, 0.0f, 0.8f};
  hat.Step(state, head);
  return state;
}
constexpr V3 kThrownTipPin{-0.034214f, 1.825868f, 0.135587f}, kThrownFirstPin{-0.015380f, 1.880008f, -0.042977f};

void hat_thrown_off() {
  g_group = "hat_thrown_off";
  const HatState state = ThrownOff(Hat(SpartanHat()), HeadAt(0));
  CheckTip("thrown off", 0, state.p[kTip], kThrownTipPin, __LINE__);
  CheckTip("thrown off, the first free ring", 0, state.p[kOnHead], kThrownFirstPin, __LINE__);
}

void hat_refusals() {
  g_group = "hat_refusals";
  const std::vector<float>& rest = SpartanHat().rest;
  const auto ok = [](std::vector<float> vertices) {
    HatShape shape;
    shape.rest = std::move(vertices);
    return Hat(shape).ok();
  };
  const auto with = [&](size_t at, float value) {
    std::vector<float> changed = rest;
    if (at < changed.size()) changed[at] = value;
    return changed;
  };
  const auto first = [&](size_t floats) {
    return std::vector<float>(rest.begin(), rest.begin() + static_cast<ptrdiff_t>(std::min(floats, rest.size())));
  };
  CHECK(ok(rest));
  CHECK(ok(first((kCloth + 1) * kFloats)));  // the cloth and one vertex are the least
  CHECK(!ok(first(kCloth * kFloats)));
  CHECK(!ok(first((kCloth + 2) * kFloats - 1)));
  // Any number of any vertex, here the last one's last.
  CHECK(ok(with(rest.size() - 1, 16.0f)) && ok(with(rest.size() - 1, -16.0f)));
  CHECK(!ok(with(rest.size() - 1, 16.01f)) && !ok(with(rest.size() - 1, -16.01f)));
  CHECK(!ok(with(rest.size() - 1, std::numeric_limits<float>::quiet_NaN())));
  CHECK(!ok(with(rest.size() - 1, std::numeric_limits<float>::infinity())));

  // Rings of one radius, `apart` above each other.
  const auto tube = [](float radius, float apart, float last_apart) {
    std::vector<float> out;
    for (size_t i = 0; i < kRings; ++i) {
      const float y = static_cast<float>(i) * apart + (i == kTip ? last_apart - apart : 0.0f);
      for (size_t k = 0; k < kColumns; ++k) out.insert(out.end(), {k % 2 ? radius : -radius, y, 0, 0, 1, 0, 0, 0});
    }
    out.insert(out.end(), {0, static_cast<float>(kTip) * apart, 0, 0, 1, 0, 0, 0});
    return out;
  };
  CHECK(ok(tube(0.1f, 0.02f, 0.02f)));
  CHECK(ok(tube(0.1f, 0.02f, 0.0011f)) && !ok(tube(0.1f, 0.02f, 0.0009f)));  // the last ring too near the one below
  CHECK(ok(tube(0.1f, 0.02f, 0.0799f)) && !ok(tube(0.1f, 0.02f, 0.0801f)));  // or too far from it
  CHECK(ok(tube(0.0501f, 0.02f, 0.02f)) && !ok(tube(0.0499f, 0.02f, 0.02f)));
  CHECK(ok(tube(0.2999f, 0.02f, 0.02f)) && !ok(tube(0.3001f, 0.02f, 0.02f)));

  // A hat without a band: the pompom's one vertex comes right after the cloth, and all of it moves as on the whole hat.
  HatShape small;
  small.rest = first(kCloth * kFloats);
  if (rest.size() > kFloats) small.rest.insert(small.rest.end(), rest.end() - kFloats, rest.end());
  const Hat whole(SpartanHat()), bandless(small);
  HatState on_whole, on_bandless;
  for (int n = 0; n < 120; ++n) {
    whole.Step(on_whole, HeadAt(n));
    bandless.Step(on_bandless, HeadAt(n));
  }
  std::vector<float> large, little;
  whole.Shape(on_whole, large);
  bandless.Shape(on_bandless, little);
  CHECK(bandless.ok() && Same(on_whole, on_bandless));
  CHECK(little.size() == (kCloth + 1) * kFloats && large.size() > little.size() &&
        std::equal(little.begin(), little.end() - kFloats, large.begin()) &&
        std::equal(little.end() - kFloats, little.end(), large.end() - kFloats));

  // What is not a hat stays as it is.
  HatShape few;
  few.rest = first(3 * kFloats);
  const Hat none(few);
  HatState state;
  none.Step(state, HeadAt(0));
  CHECK(Same(state, HatState{}));
  state.placed = 1;
  std::vector<float> shape;
  none.Shape(state, shape);
  CHECK(shape.size() == 3 * kFloats && shape == few.rest);
}

// The recorded runs are the game's own movement, so they are not in the repository. A line of the file: model slot, the
// head's three rows, its place, and if it is known the tip's place by the try-out's code, in the world. Spartan's hat.
void hat_recorded() {
  g_group = "hat_recorded";
  const char* name = std::getenv("DOA4_XMAS_HAT_FRAMES");
  if (!name || !*name) {
    std::printf("recorded head frames: SKIPPED (DOA4_XMAS_HAT_FRAMES is not set)\n");
    return;
  }
  const Hat hat(SpartanHat());
  const Measured m = Measure(SpartanHat());
  HatState state[kModelSlots];
  std::ifstream in(name);
  std::string line;
  int steps = 0, tips = 0, in_head = 0, bad_lines = 0;
  float worst = 0;
  while (std::getline(in, line)) {
    std::istringstream numbers(line);
    uint32_t slot = 0;
    std::vector<float> f;
    numbers >> slot;
    for (float x; numbers >> x;) f.push_back(x);
    if (slot >= kModelSlots || (f.size() != 12 && f.size() != 15)) {
      ++bad_lines;
      continue;
    }
    const Frame head{{V3{f[0], f[1], f[2]}, V3{f[3], f[4], f[5]}, V3{f[6], f[7], f[8]}}, {f[9], f[10], f[11]}};
    HatState& s = state[slot];
    hat.Step(s, head);
    ++steps;
    for (size_t i = kOnHead; i < kRings; ++i) in_head += !(Far(s.p[i], InWorld(head, m.head)) >= m.gap[i] - 1e-5f);
    if (f.size() == 15) {
      ++tips;
      worst = Worse(worst, Far(s.p[kTip], {f[12], f[13], f[14]}));
    }
  }
  std::printf("recorded head frames: %d steps, %d tips compared, at most %.6f mm apart\n", steps, tips, worst * 1000);
  CHECK(steps >= 600);
  CHECK(bad_lines == 0);
  CHECK(in_head == 0);
  CHECK(worst <= 1e-4f);
}

// ---- the lights ----

LightState Lit(uint32_t ticks) { return {kLit, ticks}; }

void lights_steps() {
  g_group = "lights_steps";
  LightState light;
  StepLights(light, false);
  CHECK(light.level == 0 && light.ticks == 0);
  for (uint32_t n = 1; n <= 20; ++n) {  // on in 14 steps
    StepLights(light, true);
    Check(light.level == std::min(n * 30, 420u) && light.ticks == n, Text("on, step %u: %u", n, light.level), __LINE__);
  }
  for (uint32_t n = 1; n <= 29; ++n) {  // off in 30
    StepLights(light, false);
    Check(light.level == 420 - n * 14 && light.ticks == 20 + n, Text("off, step %u: %u", n, light.level), __LINE__);
  }
  StepLights(light, false);
  CHECK(light.level == 0 && light.ticks == 0);
  StepLights(light, true);
  StepLights(light, false);
  StepLights(light, false);
  CHECK(light.level == 2 && light.ticks == 3);
  StepLights(light, false);  // not below dark
  CHECK(light.level == 0 && light.ticks == 0);
}

void lights_brightness() {
  g_group = "lights_brightness";
  constexpr double kTurn = 6.283185307179586;
  int worst = 0;
  for (uint32_t t = 0; t < 5 * 54; ++t) {
    for (uint32_t group = 0; group < 3; ++group) {
      const double wave = 0.5 + 0.5 * std::cos((t / 54.0 - group / 3.0) * kTurn);
      const int want = static_cast<int>((0.5 + 0.5 * wave) * 256);
      worst = std::max(worst, std::abs(static_cast<int>(Brightness256(Lit(t), group)) - want));
    }
  }
  CHECK(worst <= 1);  // of 256
  worst = 0;
  bool again = true;
  for (uint32_t t = 0; t < 63; ++t) {
    const int want = static_cast<int>((0.86 + 0.14 * std::sin(t * 0.1)) * 256);
    worst = std::max(worst, std::abs(static_cast<int>(Brightness256(Lit(t), 3)) - want));
    again = again && Brightness256(Lit(t + 63 * 5), 3) == Brightness256(Lit(t), 3);
  }
  CHECK(worst <= 1);
  CHECK(again);

  // The brightest and the darkest; the groups are 18 steps apart, in this order.
  CHECK(Brightness256(Lit(54), 0) == 256 && Brightness256(Lit(54 + 27), 0) == 128);
  CHECK(Brightness256(Lit(54 + 18), 1) == 256 && Brightness256(Lit(54 + 36), 2) == 256);
  CHECK(Brightness256(Lit(54 + 9), 0) == 224);
  // While they come on or go off: that share of it, rounded down.
  CHECK(Brightness256({210, 54}, 0) == 128 && Brightness256({210, 54 + 9}, 0) == 112);
  CHECK(Brightness256({30, 1}, 0) == 255 * 30 / 420 && Brightness256({30, 1}, 3) == 223 * 30 / 420);
  for (uint32_t group = 0; group < 4; ++group) CHECK(Brightness256({0, 54}, group) == 0);

  // Lit for 200 steps, off, and on again before they are dark.
  LightState light;
  Bytes run;
  for (int n = 0; n < 300; ++n) {
    StepLights(light, n < 200 || (n >= 220 && n < 260));
    for (uint32_t group = 0; group < 4; ++group) Append(run, Brightness256(light, group));
  }
  CheckRun("lights, 300 steps", run, kLightRunPin, __LINE__);
}

// ---- the presents ----

constexpr uint32_t kEndless = 65535;

// She and the game, as far as the presents need them: a present goes when it may and the blow is at least its strength.
struct Santa {
  struct Item {
    bool on = true, ready = false;
    uint8_t strength = 255;
  };
  uint32_t life = 240, damage = 0;
  std::array<Item, kPresents> items;
  Release release{};

  uint32_t OnHerBack() const {
    return static_cast<uint32_t>(std::count_if(items.begin(), items.end(), [](const Item& i) { return i.on; }));
  }
  // One step; blow: how strong the one is that lands in it, 0 for none. Gives how many presents went.
  uint32_t Step(PileState& pile, bool reeling, uint32_t blow = 0) {
    release = StepPile(pile, {life, damage, reeling, blow != 0}, OnHerBack());
    if (release.write) {
      uint32_t nth = 0;
      for (Item& item : items) {
        if (!item.on) continue;
        item.ready = nth < release.ready;
        item.strength = StrengthOf(release, nth++);
      }
    }
    uint32_t went = 0;
    for (Item& item : items) {
      if (!item.on || !item.ready || !blow || blow < item.strength) continue;
      item.on = false;
      ++went;
    }
    return went;
  }
  // A blow that takes `cost` of her life, 20 steps of reeling, 10 steps on her feet.
  uint32_t Hit(PileState& pile, uint32_t blow, uint32_t cost) {
    if (life < kEndless) life -= std::min(life, cost);
    damage = cost;
    uint32_t went = Step(pile, true, blow);
    for (int n = 0; n < 20; ++n) went += Step(pile, true);
    damage = 0;
    for (int n = 0; n < 10; ++n) went += Step(pile, false);
    return went;
  }
};

// How many presents go at each blow of a match in which every blow is the same.
std::string Match(uint32_t blow, uint32_t blows, uint32_t life, uint32_t cost) {
  Santa santa;
  santa.life = life;
  PileState pile;
  std::string went;
  santa.Step(pile, false);
  for (uint32_t n = 0; n < blows; ++n) went += static_cast<char>('0' + santa.Hit(pile, blow, cost));
  return went;
}

void presents_pace() {
  g_group = "presents_pace";
  const auto check = [](std::string got, const char* want, int line) {
    Check(got == want, "presents at each blow: " + got + ", the try-out's: " + want, line);
  };
  check(Match(20, 12, 240, 20), "000010000100", __LINE__);  // the 5th and the 10th
  check(Match(30, 8, 240, 30), "10010010", __LINE__);
  check(Match(80, 3, 240, 80), "220", __LINE__);
  // Blows that take no life: none goes, but for the first, which a blow of 30 takes at any time.
  check(Match(29, 10, 240, 0), "0000000000", __LINE__);
  check(Match(30, 10, 240, 0), "1000000000", __LINE__);
  // Watch and training: the life never drops, the damage counts, as if of a bar of 240.
  check(Match(20, 21, kEndless, 20), "000010000100001000010", __LINE__);
  check(Match(30, 11, kEndless, 30), "10010010010", __LINE__);
}

// She has lost `lost` of a full bar since a present went, and stands.
Release AfterLosing(uint32_t full, uint32_t lost, uint32_t fallen) {
  PileState pile;
  pile.life = pile.full = full;
  pile.fallen = fallen;
  return StepPile(pile, {full - lost, 0, false, false}, kPresents - fallen);
}

void presents_due() {
  g_group = "presents_due";
  const auto is = [](Release r, uint32_t ready, uint32_t strength) {
    return r.write && r.ready == ready && (ready == 0 || r.strength == strength);
  };
  // 35 percent of 240 is 84, half of that 42.
  CHECK(is(AfterLosing(240, 41, 1), 0, 0) && is(AfterLosing(240, 42, 1), 2, 40));
  CHECK(is(AfterLosing(240, 83, 1), 2, 40) && is(AfterLosing(240, 84, 1), 2, 1));
  // The first goes sooner: a blow of 30 takes it at any time.
  CHECK(is(AfterLosing(240, 0, 0), 2, 30) && is(AfterLosing(240, 83, 0), 2, 30) && is(AfterLosing(240, 84, 0), 2, 1));
  // Shares that are not whole: of 250 it is 87.5 and 43.75, of 10 it is 3.5 and 1.75.
  CHECK(is(AfterLosing(250, 43, 2), 0, 0) && is(AfterLosing(250, 44, 2), 2, 40));
  CHECK(is(AfterLosing(250, 87, 2), 2, 40) && is(AfterLosing(250, 88, 2), 2, 1));
  CHECK(is(AfterLosing(10, 1, 3), 0, 0) && is(AfterLosing(10, 2, 3), 2, 40));
  CHECK(is(AfterLosing(10, 3, 3), 2, 40) && is(AfterLosing(10, 4, 3), 2, 1));
  // 10000 is the longest life that can end.
  CHECK(is(AfterLosing(10000, 3499, 1), 2, 40) && is(AfterLosing(10000, 3500, 1), 2, 1));
  PileState pile;
  pile.fallen = 1;
  StepPile(pile, {10000, 84, false, false}, 3);
  CHECK(pile.full == 10000 && pile.lost == 0 && pile.life == 10000);
  pile = {};
  pile.fallen = 1;
  StepPile(pile, {10001, 84, false, false}, 3);
  CHECK(pile.full == 240 && pile.lost == 84 && pile.life == 0);

  // Before the game has given her a life nothing may go, not even the first.
  PileState fresh;
  CHECK(is(StepPile(fresh, {0, 0, false, false}, 4), 0, 0));
  CHECK(is(StepPile(fresh, {240, 0, false, false}, 4), 2, 30));
  // The most she had is what counts, not what she has.
  CHECK(is(StepPile(fresh, {157, 0, false, false}, 4), 2, 30) && fresh.full == 240 && fresh.lost == 83);
  CHECK(is(StepPile(fresh, {156, 0, false, false}, 4), 2, 1) && fresh.lost == 84);
  CHECK(is(StepPile(fresh, {200, 0, false, false}, 4), 2, 1) && fresh.lost == 84);  // life that comes back is not lost
}

void presents_strength() {
  g_group = "presents_strength";
  const auto strengths = [](uint8_t first) {
    const Release r{true, 2, first};
    return std::array<int, 4>{StrengthOf(r, 0), StrengthOf(r, 1), StrengthOf(r, 2), StrengthOf(r, 3)};
  };
  CHECK((strengths(1) == std::array{1, 55, 55, 55}));
  CHECK((strengths(30) == std::array{30, 55, 55, 55}));
  CHECK((strengths(40) == std::array{40, 60, 60, 60}));
  CHECK((strengths(35) == std::array{35, 55, 55, 55}) && (strengths(36) == std::array{36, 56, 56, 56}));
  CHECK((strengths(235) == std::array{235, 255, 255, 255}) && (strengths(236) == std::array{236, 255, 255, 255}));
}

void presents_reeling() {
  g_group = "presents_reeling";
  Santa santa;
  PileState pile;
  santa.Step(pile, false);
  santa.life -= 90;
  CHECK(santa.Step(pile, true, 20) == 1);  // due as the blow lands, and it is taken by the same blow
  CHECK(santa.release.write && santa.release.ready == 2 && santa.release.strength == 1);
  CHECK(santa.items[1].ready);

  // In the reaction nothing is settled: the second was ready and stays it.
  santa.life -= 90;
  santa.Step(pile, true);
  CHECK(!santa.release.write && santa.items[1].ready && santa.items[1].strength == 55);
  CHECK(pile.same_blow == 1 && pile.fallen == 1 && pile.lost == 0);  // counted from the step after the fall
  santa.life -= 45;
  santa.Step(pile, true);
  CHECK(!santa.release.write && pile.lost == 45);
  // Half due again, but the next blow of the same combination takes none, however strong.
  CHECK(santa.Step(pile, true, 90) == 0);
  CHECK(santa.release.write && santa.release.ready == 0 && !santa.items[1].ready && pile.same_blow == 1);
  // On her feet again, what she lost meanwhile counts.
  santa.life -= 2;
  santa.Step(pile, false);
  CHECK(pile.same_blow == 0 && pile.lost == 47 && santa.release.ready == 2 && santa.release.strength == 40);
}

void presents_new_match() {
  g_group = "presents_new_match";
  // Some fell: with all four back what she lost counts from 0.
  PileState pile;
  StepPile(pile, {240, 0, false, false}, 4);
  StepPile(pile, {200, 0, false, false}, 3);
  StepPile(pile, {120, 0, false, false}, 3);
  CHECK(pile.lost == 80 && pile.fallen == 1);
  Release r = StepPile(pile, {240, 0, false, false}, 4);
  CHECK(pile.lost == 0 && pile.fallen == 0 && pile.same_blow == 0 && pile.life == 240 && pile.full == 240);
  CHECK(r.write && r.ready == 2 && r.strength == 30);
  // Coming back is not falling: a blow that lands in that very step may take one.
  StepPile(pile, {240, 0, false, false}, 2);
  r = StepPile(pile, {240, 0, true, true}, 4);
  CHECK(pile.same_blow == 0 && r.write && r.ready == 2);
  // The step in which one is seen to be gone counts nothing: what she lost in it went with it.
  StepPile(pile, {200, 0, true, true}, 3);
  CHECK(pile.lost == 0 && pile.same_blow == 1 && pile.life == 200);

  // None fell: what she lost is carried on.
  pile = {};
  StepPile(pile, {240, 0, false, false}, 4);
  StepPile(pile, {180, 0, false, false}, 4);
  StepPile(pile, {240, 0, false, false}, 4);
  CHECK(pile.lost == 60);
}

void presents_endless() {
  g_group = "presents_endless";
  PileState pile;
  pile.fallen = 1;
  const auto lost = [&](uint32_t life, uint32_t damage) {
    StepPile(pile, {life, damage, false, false}, 3);
    return pile.lost;
  };
  CHECK(lost(kEndless, 30) == 30);
  CHECK(lost(kEndless, 30) == 30);  // the same blow still
  CHECK(lost(kEndless, 50) == 50);  // and 20 more
  CHECK(lost(kEndless, 10) == 50);
  CHECK(lost(kEndless, 0) == 50);
  CHECK(lost(kEndless, 30) == 80);
  CHECK(lost(240, 30) == 80);  // a real life begins: nothing is lost by that
  CHECK(lost(200, 90) == 120);  // where the life drops the damage does not count
}
void presents_training() {
  g_group = "presents_training";
  // Read from the game's memory in Sparring, frames 3857 to 3886: a string of three blows, each one step on its own in the
  // damage, and a life of 300 in every step.
  const uint32_t damages[] = {0, 10, 0, 0, 12, 0, 0, 27, 0, 0};
  const auto strings = [&](uint32_t mode, int count) {
    PileState pile;
    Release r{};
    for (int n = 0; n < count; ++n) {
      for (uint32_t damage : damages) r = StepPile(pile, {LifeIn(mode, 300), damage, false, false}, 3);
    }
    return std::pair{pile.lost, r.strength};
  };
  // The step in which the first is seen to be gone counts nothing, and it has no damage.
  CHECK((strings(9, 1) == std::pair{49u, uint8_t{40}}) && (strings(9, 2) == std::pair{98u, uint8_t{1}}));
  CHECK((strings(10, 2) == std::pair{98u, uint8_t{1}}));
  CHECK((strings(5, 2) == std::pair{0u, uint8_t{255}}));  // Versus: only lost life counts
  for (uint32_t mode = 0; mode < 256; ++mode) {
    const bool training = mode == 9 || mode == 10;
    CHECK((LifeIn(mode, 300) > 10000) == training && (training || LifeIn(mode, 300) == 300));
    CHECK(LifeIn(mode, kEndless) > 10000);  // Watch
  }
  CHECK(LifeIn(9, 0) > 10000);
}

// Four Santas through 2000 steps of blows, combinations, new matches; the fourth is in training.
void presents_random() {
  g_group = "presents_random";
  Restore(State{});
  uint32_t seed = 20261224;
  const auto dice = [&seed](uint32_t sides) {
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 16) % sides;
  };
  Santa santa[kModelSlots];
  uint32_t reaction[kModelSlots] = {};
  santa[3].life = kEndless;
  Bytes run;
  uint32_t most = 0, fell = 0, held = 0, matches = 0;
  for (int n = 0; n < 2000; ++n) {
    for (size_t slot = 0; slot < kModelSlots; ++slot) {
      Santa& s = santa[slot];
      uint32_t blow = 0;
      if (s.life != 0 && dice(reaction[slot] ? 12 : 25) == 0) {
        blow = 5 + dice(86);
        s.damage += blow;
        if (s.life < kEndless) s.life -= std::min(s.life, blow);
        reaction[slot] = 15 + dice(30);
      }
      if (dice(s.life == 0 ? 60 : 900) == 0) {  // a new match, or she is picked again
        if (s.life < kEndless) s.life = 240;
        s.items = {};
        ++matches;
      }
      PileState& pile = Enter(slot, 1, 100 + static_cast<uint32_t>(slot)).pile;
      const uint32_t went = s.Step(pile, reaction[slot] != 0, blow);
      most = std::max(most, went);
      fell += went;
      held += !s.release.write;
      if (reaction[slot] != 0 && --reaction[slot] == 0) s.damage = 0;
      // The pin is from the try-out, whose pile had no set_up: only what comes before it is hashed.
      const uint8_t* const from = reinterpret_cast<const uint8_t*>(&pile);
      run.insert(run.end(), from, from + offsetof(PileState, set_up));
      Append(run, static_cast<uint32_t>(s.release.write));
      if (!s.release.write) continue;
      Append(run, s.release.ready);
      for (uint32_t k = 0; k < kPresents && s.release.ready; ++k) {
        const uint32_t strength = StrengthOf(s.release, k);
        Append(run, strength);
      }
    }
  }
  CHECK(most == 2);  // never more at one blow
  CHECK(fell > 50 && held > 500 && matches > 10);
  CheckRun("presents, 2000 random steps of four", run, kPresentRunPin, __LINE__);
}

void presents_table() {
  g_group = "presents_table";
  Bytes table;  // the try-out's own table has this SHA-1
  Append(table, kPresentAt);
  CHECK(table.size() == kPresents * 28);
  CHECK(doa4::gamefiles::Sha1Hex(table.data(), table.size()) == "e7a72b410f6b733a58a47123f2bfaf3865acb1a9");
}

// ---- the state ----

// Both hats, the lights and the presents at step n of the same story, with what the game would be given.
Bytes StepAll(int n) {
  static const Hat spartan(SpartanHat()), alpha(AlphaHat());
  Bytes out;
  std::vector<float> shape;
  SlotState& a = Enter(0, 1, 30);
  spartan.Step(a.hat, HeadAt(n));
  spartan.Shape(a.hat, shape);
  Append(out, shape);
  const uint32_t on_her_back = n < 104 ? 4 : n < 131 ? 3 : 1;
  const Blow blow{240u - 30u * static_cast<uint32_t>(n / 26), 0, n % 26 < 12, n % 26 == 0};
  const Release r = StepPile(a.pile, blow, on_her_back);
  Append(out, static_cast<uint32_t>(r.write));
  Append(out, r.write ? r.ready : 0);
  SlotState& b = Enter(1, 5, 31);
  alpha.Step(b.hat, HeadAt(n + 60));
  alpha.Shape(b.hat, shape);
  Append(out, shape);
  StepLights(b.light, n / 37 % 2 == 0);
  for (uint32_t group = 0; group < 4; ++group) Append(out, Brightness256(b.light, group));
  return out;
}

Bytes StepsAll(int from, int to) {
  Bytes out;
  for (int n = from; n < to; ++n) {
    const Bytes step = StepAll(n);
    out.insert(out.end(), step.begin(), step.end());
  }
  return out;
}

void rewind_all() {
  g_group = "rewind_all";
  Restore(State{});
  StepsAll(0, 100);
  const State at_100 = Snapshot();
  const Bytes first_20 = StepsAll(100, 120), then_20 = StepsAll(120, 140);
  const State at_140 = Snapshot();
  // Everything moves in those 40 steps, or their sameness would say little.
  CHECK(!Same(at_100[0].hat.p, at_140[0].hat.p) && !Same(at_100[0].hat.v, at_140[0].hat.v));
  CHECK(!Same(at_100[1].hat.p, at_140[1].hat.p) && !Same(at_100[1].hat.prev, at_140[1].hat.prev));
  CHECK(!Same(at_100[1].light, at_140[1].light) && !Same(at_100[0].pile, at_140[0].pile));

  Restore(at_100);
  CHECK(Same(Snapshot(), at_100) && Same(Live(), at_100));
  CHECK(StepsAll(100, 120) == first_20);
  const State again_120 = Snapshot();  // taken after a rewind
  CHECK(StepsAll(120, 140) == then_20 && Same(Snapshot(), at_140));
  Restore(again_120);
  CHECK(StepsAll(120, 140) == then_20 && Same(Snapshot(), at_140));
}

void slots_apart() {
  g_group = "slots_apart";
  const Hat spartan(SpartanHat()), alpha(AlphaHat());
  const auto step = [&](size_t slot, int n) {
    SlotState& s = Enter(slot, static_cast<uint8_t>(1 + slot), 40 + static_cast<uint32_t>(slot));
    (slot ? alpha : spartan).Step(s.hat, HeadAt(slot ? n + 50 : n));
    StepLights(s.light, slot ? n < 90 : n % 20 < 10);
    StepPile(s.pile, {240u - static_cast<uint32_t>(slot ? n : n / 2), 0, false, false}, slot ? 3 : 4);
  };
  const auto run = [&](bool zero, bool two) {
    Restore(State{});
    for (int n = 0; n < 120; ++n) {
      if (zero) step(0, n);
      if (two) step(2, n);
    }
    return Snapshot();
  };
  const State one = run(true, false), other = run(false, true), both = run(true, true);
  CHECK(both[0].hat.placed == 1 && both[2].hat.placed == 1 && !Same(both[0].hat, both[2].hat));
  CHECK(Same(both[0], one[0]) && Same(both[2], other[2]));
  for (const size_t slot : {1, 3}) CHECK(Same(both[slot], SlotState{}));
  CHECK(Same(one[2], SlotState{}) && Same(other[0], SlotState{}));
}

SlotState StartOf(uint32_t costume, uint32_t model) {
  SlotState s;
  s.costume = costume;
  s.model = model;
  return s;
}

void slot_changes() {
  g_group = "slot_changes";
  const Hat hat(SpartanHat());
  int n = 0;
  const auto steps = [&](uint8_t costume, uint32_t model, int count) {
    for (int k = 0; k < count; ++k, ++n) {
      SlotState& s = Enter(1, costume, model);
      hat.Step(s.hat, HeadAt(n));
      StepLights(s.light, true);
      StepPile(s.pile, {240, 0, false, false}, 4);
    }
  };
  Restore(State{});
  const auto from_zero = [](uint8_t costume, uint32_t model) {
    return Same(Enter(1, costume, model), StartOf(costume, model));
  };
  CHECK(from_zero(3, 77));
  CHECK(&Enter(1, 3, 77) == &Live()[1]);
  steps(3, 77, 5);
  CHECK(Live()[1].light.ticks == 5 && Live()[1].hat.placed == 1 && Live()[1].pile.life == 240);  // it goes on
  CHECK(from_zero(4, 77));  // another costume
  steps(4, 77, 3);
  CHECK(from_zero(3, 77));  // and back, three steps later
  steps(3, 77, 3);
  CHECK(from_zero(3, 78));  // the same costume in another file
  steps(3, 78, 3);
  CHECK(from_zero(3, 77));
  steps(3, 77, 3);
  CHECK(Same(Enter(1, 0, 77), SlotState{}));  // none of ours: nothing is kept, whatever its file
  CHECK(from_zero(3, 77));
  for (const size_t slot : {0, 2, 3}) CHECK(Same(Live()[slot], SlotState{}));
}

void rewrites() {
  g_group = "rewrites";
  const auto taken = [] {  // what each slot says, once
    std::string out;
    for (size_t slot = 0; slot < kModelSlots; ++slot) out += TakeRewrite(slot) ? '1' : '0';
    return out;
  };
  taken();
  Restore(State{});
  CHECK(taken() == "1111");
  CHECK(taken() == "0000");
  Enter(2, 3, 77);
  Enter(2, 3, 77);  // it waits until it is taken
  CHECK(taken() == "0010");
  Enter(2, 3, 77);
  CHECK(taken() == "0000");
  Enter(2, 4, 77);
  Enter(1, 4, 77);
  CHECK(taken() == "0110");
  Enter(2, 4, 78);
  CHECK(taken() == "0010");
  // A rewind to the very same state asks for it too: the state cannot tell what was written since.
  Restore(Snapshot());
  CHECK(taken() == "1111");
}

// ---- the picture: the head's rows, a step, a frame in which the game stands still ----

uint32_t Bits(float v) { return std::bit_cast<uint32_t>(v); }

void unit_rows() {
  g_group = "unit_rows";
  // The pins come from exact fractions, rounded to a float once after every operation.
  Frame f;
  f.r = {V3{0.98f, 0.13f, -0.07f}, V3{-0.2f, 1.9f, 0.35f}, V3{0.001f, -0.3f, 0.4f}};
  f.t = {7, 8, 9};
  CHECK(UnitRows(f));
  const uint32_t want[9] = {0x3F7D24A1, 0x3E065221, 0xBD90A737, 0xBDD2E283, 0x3F7A6CFC, 0x3E388633, 0x3B03125E, 0xBF199986, 0x3F4CCCB2};
  for (int i = 0; i < 9; ++i) CHECK(Bits((&f.r[i / 3].x)[i % 3]) == want[i]);
  CHECK(f.t.x == 7 && f.t.y == 8 && f.t.z == 9);
  // Both ends of the length are outside, in each row; a frame that is refused stays as it was.
  const float nan = std::numeric_limits<float>::quiet_NaN();
  for (size_t row = 0; row < 3; ++row) {
    for (const auto& [length, good] : {std::pair{0.2f, false}, {0.2001f, true}, {4.999f, true}, {5.0f, false}, {0.0f, false}, {nan, false}}) {
      Frame g = HeadAt(0);
      g.r[row] = {0, 0, length};
      const Frame before = g;
      CHECK(UnitRows(g) == good);
      if (!good) CHECK(std::memcmp(&g, &before, sizeof g) == 0);
      if (good) CHECK(std::abs(g.r[row].z - 1) < 1e-6f);  // x * (1 / x) may miss 1 by a bit
    }
  }
}

// A head whose rows are not of length 1, as the game's.
Frame Scaled(Frame f, float by) {
  for (V3& r : f.r) r = r * by;
  return f;
}
bool Same(const HatState& a, const HatState& b) { return std::memcmp(&a, &b, sizeof a) == 0; }

void picture_steps() {
  g_group = "picture_steps";
  const Hat hat(SpartanHat());
  Restore(State{});
  Enter(1, 5, 9);
  // The hat and the lights in one step, against the parts by hand.
  HatState by_hand;
  LightState light;
  bool swung = false, right = true;
  for (int n = 0; n < 40; ++n) {
    const bool cloaked = n >= 3 && n < 20;
    const Picture p = StepPicture(1, true, &hat, {false, cloaked, Scaled(HeadAt(200 + n), 1.25f)});
    Frame unit = Scaled(HeadAt(200 + n), 1.25f);
    UnitRows(unit);
    const HatState before = by_hand;
    hat.Step(by_hand, unit);
    swung = swung || !Same(before, by_hand);
    StepLights(light, cloaked);
    right = right && Same(Live()[1].hat, by_hand) && Live()[1].light.level == light.level && Live()[1].light.ticks == light.ticks;
    right = right && p.hat && p.fixed_rings == (n == 0);
    // Dark: written at the start, from the step they come on to the step they are out again, not after.
    right = right && p.bulbs == (n == 0 || (n >= 3 && n < 50));
  }
  CHECK(right);
  CHECK(swung);
  while (light.level > 0) {
    StepLights(light, false);
    CHECK(StepPicture(1, true, &hat, {false, false, HeadAt(0)}).bulbs);  // the last of them writes the dark
  }
  CHECK(Live()[1].light.level == 0);
  CHECK(!StepPicture(1, true, &hat, {false, false, HeadAt(0)}).bulbs);
  // Only slot 1 moved.
  State others = Snapshot();
  others[1] = {};
  const State none{};
  CHECK(std::memcmp(&others, &none, sizeof none) == 0);

  // After a rewind everything is written once more, also what does not change.
  Restore(Snapshot());
  Picture p = StepPicture(1, true, &hat, {false, false, HeadAt(0)});
  CHECK(p.bulbs && p.hat && p.fixed_rings);
  p = StepPicture(1, true, &hat, {false, false, HeadAt(0)});
  CHECK(!p.bulbs && p.hat && !p.fixed_rings);

  // Who has no hat or no lights gets none of either, with the mark set and without.
  Restore(State{});
  p = StepPicture(2, false, &hat, {false, true, HeadAt(0)});
  CHECK(!p.bulbs && p.hat && Live()[2].light.level == 0);
  p = StepPicture(3, true, nullptr, {false, true, HeadAt(0)});
  CHECK(p.bulbs && !p.hat && !p.fixed_rings && Live()[3].hat.placed == 0 && Live()[3].light.level > 0);
}

void picture_held() {
  g_group = "picture_held";
  const Hat hat(AlphaHat());
  Restore(State{});
  Enter(0, 5, 9);
  for (int n = 0; n < 12; ++n) StepPicture(0, true, &hat, {false, true, HeadAt(200 + n)});
  const State before = Snapshot();
  Frame far_away = HeadAt(230);
  far_away.t.x += 2;
  // While the game stands still nothing moves and nothing is written, whatever is there to be seen.
  bool still = true;
  for (int n = 0; n < 5; ++n) {
    const Picture p = StepPicture(0, true, &hat, {true, n % 2 == 0, far_away});
    still = still && !p.bulbs && !p.hat && !p.fixed_rings;
  }
  CHECK(still);
  CHECK(std::memcmp(&before, &Live(), sizeof before) == 0);
  // After a rewind the picture is written also then, and only once.
  Restore(before);
  Picture p = StepPicture(0, true, &hat, {true, false, far_away});
  CHECK(p.bulbs && p.hat && p.fixed_rings);
  CHECK(std::memcmp(&before, &Live(), sizeof before) == 0);
  p = StepPicture(0, true, &hat, {true, false, far_away});
  CHECK(!p.bulbs && !p.hat && !p.fixed_rings);
  // Two PCs, one of which waited for some frames: the same state after the same steps.
  const auto run = [&](bool waits) {
    Restore(State{});
    Enter(0, 5, 9);
    for (int n = 0; n < 60; ++n) {
      for (int w = 0; waits && n % 7 == 3 && w < 3; ++w) StepPicture(0, true, &hat, {true, n >= 10, HeadAt(200 + n)});
      StepPicture(0, true, &hat, {false, n >= 10, HeadAt(200 + n)});
    }
    return Snapshot();
  };
  const State one = run(false), other = run(true);
  CHECK(one[0].light.ticks == 50);
  CHECK(std::memcmp(&one, &other, sizeof one) == 0);
}

void picture_no_pose() {
  g_group = "picture_no_pose";
  const Hat hat(SpartanHat());
  Restore(State{});
  Enter(0, 5, 9);
  Frame none = HeadAt(0);
  none.r[1] = {};
  Picture p = StepPicture(0, true, &hat, {false, true, none});
  CHECK(p.hat && p.fixed_rings);  // the mark is taken, so it is written as it was modelled
  CHECK(Live()[0].hat.placed == 0);
  CHECK(Live()[0].light.level > 0);
  p = StepPicture(0, true, &hat, {false, true, none});
  CHECK(!p.hat && !p.fixed_rings && p.bulbs);
  p = StepPicture(0, true, &hat, {false, true, HeadAt(0)});
  CHECK(p.hat && Live()[0].hat.placed == 1);
}

void dimmed() {
  g_group = "dimmed";
  CHECK(Dimmed(0xFFFF8001, 256) == 0xFFFF8001);
  CHECK(Dimmed(0xFFFF8001, 0) == 0xFF000000);
  CHECK(Dimmed(0xFFFF8001, 128) == 0xFF7F4000);  // 255 * 128 >> 8 = 127, 128 * 128 >> 8 = 64, 1 * 128 >> 8 = 0
  CHECK(Dimmed(0x00102030, 255) == 0xFF0F1F2F);
}

void presents_held() {
  g_group = "presents_held";
  const auto same = [](const PileState& a, const PileState& b) { return std::memcmp(&a, &b, sizeof a) == 0; };
  PileState pile, by_hand;
  const Blow blows[] = {{240, 0, false, false}, {200, 40, true, true}, {200, 40, true, false}, {150, 50, false, false}, {150, 0, false, false}};
  for (const Blow& b : blows) {
    const Release want = StepPile(by_hand, b, 4), got = StepPresents(pile, false, false, b, 4);
    CHECK(want.write == got.write && want.ready == got.ready && want.strength == got.strength && same(pile, by_hand));
  }
  CHECK(pile.lost == 90);
  // The game stands still: nothing is counted, also not a present that is seen to be gone, and nothing is written.
  const PileState before = pile;
  CHECK(!StepPresents(pile, true, false, {60, 90, true, true}, 2).write);
  CHECK(same(pile, before));
  // A tag partner: nothing is counted, and none of hers may go.
  const Release partner = StepPresents(pile, false, true, {60, 90, false, false}, 2);
  CHECK(partner.write && partner.ready == 0);
  CHECK(same(pile, before));
  CHECK(!StepPresents(pile, true, true, {60, 90, false, false}, 2).write);
}

// ---- who wears what, and a loaded model file ----

using doa4::colour_costumes::Slot;

struct Memory {
  std::map<uint32_t, uint8_t> bytes;
  uint32_t lowest = ~0u;  // that was read: what follows a null pointer reads near 0, where this memory only gives zeros
  doa4::GuestBytes Guest() {
    return {[this](uint32_t a) {
              lowest = std::min(lowest, a);
              const auto at = bytes.find(a);
              return at == bytes.end() ? uint8_t{0} : at->second;
            },
            [](uint32_t, uint8_t) {}};
  }
  void Put(uint32_t a, uint32_t v) {
    for (uint32_t i = 0; i < 4; ++i) bytes[a + i] = uint8_t(v >> (24 - 8 * i));
  }
  uint32_t Get(uint32_t a) { return Guest().ReadBe32(a); }
};

// ---- the presents' set-up ----

// Santa in one model slot, stepped as the hook does it. What a rewind brings back is a copy of this and of the State.
constexpr uint32_t kRecord = 0x832582E0, kFirst = 0x142;
struct InGame {
  Memory m;
  void Item(uint32_t k, uint32_t at, uint8_t v) { m.bytes[kRecord + 0x3C30 + k * 0xE0 + at] = v; }
  void Load() { m.bytes[kRecord + 5] = 0; }   // the game loads a model: a record without loose items
  void Falls(uint32_t k) { Item(k, 1, 2); }
  uint32_t Count() {
    uint32_t on = 0;
    for (uint32_t k = 0; k < kPresents; ++k) on += m.Guest().Read(kRecord + 0x3C30 + k * 0xE0 + 1) == 1;
    return on;
  }
  bool Step(uint32_t life, uint32_t model = 12) {  // true: all four were put on her back
    PileState& pile = Enter(1, 10, model).pile;
    const bool set_up = BeginPile(pile, PresentsThere(m.Guest(), kRecord, kFirst));
    if (set_up) {
      m.bytes[kRecord + 5] = 4;
      for (uint32_t k = 0; k < kPresents; ++k) {
        Item(k, 1, 1), Item(k, 10, uint8_t(kFirst >> 8)), Item(k, 11, uint8_t(kFirst + k));
        m.Put(kRecord + 0x3C30 + k * 0xE0 + 0x34, Bits(kPresentAt[k].radius));
      }
    }
    StepPresents(pile, false, false, {life, 0, false, false}, Count());
    return set_up;
  }
};
void MatchStarts() { Restore(State{}); }  // online: what the hook of sub_824302F8 does

void set_up_rewound() {
  g_group = "set_up_rewound";
  MatchStarts();
  InGame her;
  her.Load();
  const State state = Snapshot();
  const InGame memory = her;
  CHECK(her.Step(240) && her.Count() == 4);
  const State first = Snapshot();
  CHECK(first[1].pile.set_up == 1 && first[1].pile.life == 240);
  Restore(state), her = memory;
  CHECK(her.Step(240) && her.Count() == 4 && Same(Snapshot(), first));
  // And a rewind to the frame after it does not do it again.
  Restore(first);
  CHECK(!her.Step(240) && her.Count() == 4);
}

// An online tag match, the second fight: Santa is still loaded, two of her presents are gone, and she is first stepped in
// a predicted frame. A rewind crosses it; the other PC steps the frame once.
void set_up_tag_partner() {
  g_group = "set_up_tag_partner";
  MatchStarts();
  InGame her;
  her.Load();
  CHECK(her.Step(240));
  her.Falls(0), her.Falls(1);
  CHECK(!her.Step(100) && her.Count() == 2);

  MatchStarts();
  const State state = Snapshot();
  const InGame memory = her;
  CHECK(her.Step(240) && her.Count() == 4);
  const State first = Snapshot();
  const auto bytes = her.m.bytes;
  Restore(state), her = memory;
  CHECK(her.Count() == 2);  // the rewind brought the frame's start back
  CHECK(her.Step(240));
  CHECK(her.Count() == 4 && her.m.bytes == bytes);
  CHECK(Same(Snapshot(), first));
}

void set_up_once() {
  g_group = "set_up_once";
  MatchStarts();
  InGame her;
  her.Load();
  her.Step(240), her.Falls(0), her.Step(150), her.Step(130);
  CHECK(Live()[1].pile.lost == 20 && Live()[1].pile.fallen == 1);
  // The model is kept, the state is cleared: once, and nothing comes back in the middle of a round.
  MatchStarts();
  CHECK(her.Step(240) && her.Count() == 4);
  CHECK(!her.Step(240));
  her.Falls(0);
  CHECK(!her.Step(150) && !her.Step(150) && her.Count() == 3 && Live()[1].pile.fallen == 1);
  CHECK(her.Step(240, 13) && her.Count() == 4);  // another costume of hers
  CHECK(!her.Step(240, 13));
}

void set_up_items_lost() {
  g_group = "set_up_items_lost";
  MatchStarts();
  InGame her;
  her.Load();
  her.Step(240), her.Falls(0), her.Step(200), her.Step(180);
  CHECK(Live()[1].pile.set_up == 1 && Live()[1].pile.lost == 20);
  her.Load();  // offline: the same costume again, its state goes on
  CHECK(her.Step(240) && her.Count() == 4);
  CHECK(Live()[1].pile.lost == 0 && Live()[1].pile.fallen == 0 && Live()[1].pile.full == 240 && Live()[1].pile.set_up == 1);
  CHECK(!her.Step(240));
  her.Step(180);  // and when none of them had gone: what she lost before does not count for the first
  CHECK(Live()[1].pile.lost == 60);
  her.Load();
  CHECK(her.Step(240) && Live()[1].pile.lost == 0 && Live()[1].pile.life == 240);
}

void presents_there() {
  g_group = "presents_there";
  MatchStarts();
  InGame her;
  const auto there = [&her] { return PresentsThere(her.m.Guest(), kRecord, kFirst); };
  const auto left = [&her] { return PresentsLeft(her.m.Guest(), kRecord, kFirst); };
  CHECK(!there() && !left());
  her.Step(240);
  CHECK(there() && left());
  for (uint32_t k = 0; k < kPresents; ++k) her.Falls(k);
  CHECK(there() && left());  // where they are does not count
  her.m.Put(kRecord + 0x3C30 + 0x34, Bits(0.06f));  // four items of someone else, by chance the same object
  CHECK(there() && !left());
  her.m.Put(kRecord + 0x3C30 + 0x34, Bits(0.052f));
  CHECK(left());
  for (uint8_t count : {0, 3, 5}) {
    her.m.bytes[kRecord + 5] = count;
    CHECK(!there() && !left());
  }
  her.m.bytes[kRecord + 5] = 4;
  her.Item(0, 11, uint8_t(kFirst + 1));
  CHECK(!there());
  her.Item(0, 11, uint8_t(kFirst)), her.Item(0, 10, 0);  // 0x42, not 0x142
  CHECK(!there());
}

void draw_side() {
  g_group = "draw_side";
  // Slot k's word points to an object, that to a holder, that to the file: slot 1 has file A, slot 2 file B, slot 3 none.
  constexpr uint32_t kA = 0x40200000, kB = 0x40300000, kObjects = 0x40001000, kHolders = 0x40002000;
  Memory m;
  const auto put = [&m](uint32_t slot, uint32_t file) {
    m.Put(0x830B5340 + 4 * slot, kObjects + 16 * slot), m.Put(kObjects + 16 * slot, kHolders + 16 * slot), m.Put(kHolders + 16 * slot, file);
  };
  put(1, kA), put(2, kB);
  const auto g = m.Guest();
  CHECK(FileIn(g, 1) == kA && FileIn(g, 2) == kB && FileIn(g, 3) == 0);
  m.Put(kObjects + 16, 0);
  CHECK(FileIn(g, 1) == 0 && m.lowest >= kObjects);
  put(1, kA);

  // The cloak byte of slot 1 (0x8302F048 + 12 * slot, + 1).
  CHECK(CloakToHide(g, 1, kA) == 0);
  m.bytes[0x8302F048 + 12 + 1] = 2;
  CHECK(CloakToHide(g, 1, kA) == 2 && CloakToHide(g, 1, 0) == 0 && CloakToHide(g, 1, kB) == 0 && CloakToHide(g, 2, kB) == 0);
  m.bytes[0x8302F048 + 36 + 1] = 2;
  CHECK(CloakToHide(g, 3, 0) == 0);  // an empty slot
  CHECK(!CloakToPutBack(g, 1, 2));  // the taunt is over
  m.bytes[0x8302F048 + 12] = 0x20;
  CHECK(CloakToPutBack(g, 1, 2) && !CloakToPutBack(g, 1, 0) && !CloakToPutBack(g, 2, 2));

  const uint32_t a = kObjects + 16, b = kObjects + 32;  // the model objects
  const auto present = [&](uint32_t slot, uint32_t file, uint32_t object, uint32_t number) { return ShowsPresent(g, slot, file, 70, object, number); };
  for (uint32_t number : {70, 73}) CHECK(present(1, kA, a, number));
  for (uint32_t number : {69, 74, 0}) CHECK(!present(1, kA, a, number));
  CHECK(!present(1, kA, b, 70) && !present(1, 0, a, 70) && !present(1, kA, 0, 70) && !present(3, 0, 0, 70));
  // Slot 1 is stepped no more and holds B; its file A is now slot 0's, another fighter's.
  put(0, kA), put(1, kB);
  CHECK(!present(1, kA, kObjects, 70));
}

void who_wears_what() {
  g_group = "who_wears_what";
  using doa4::colour_costumes::LoadedSlot;
  using doa4::colour_costumes::SlotDef;
  const auto def = [](Slot slot, const char* name, uint8_t character) { return SlotDef{slot, name, character, -1, 0, 0, 0, 0, ""}; };
  const SlotDef santa = def(Slot::kSpartanSanta, "spartan_santa", 18), tree = def(Slot::kSpartanTree, "spartan_tree", 18),
                alpha = def(Slot::kAlphaSanta, "alpha_santa", 16), red = def(Slot::kAlphaRed, "alpha_red", 16),
                someone = def(Slot::kSpartanSanta, "someone", 3);  // of a character that has no costumes of ours
  doa4::colour_costumes::Status status;
  status.slots = {{&santa, nullptr, false}, {&tree, nullptr, true}, {&alpha, nullptr, false}, {&red, nullptr, false}, {nullptr, nullptr, false},
                  {&someone, nullptr, false}};
  const auto row = [](uint8_t character, uint32_t model, std::string label) {
    doa4::costumes::Applied a;
    a.character = character, a.model = model, a.label = std::move(label);
    return a;
  };
  const Wardrobe w = WardrobeOf({row(18, 11, "colour spartan_santa"), row(18, 12, "colour spartan_tree"), row(16, 12, "colour alpha_santa"),
                                 row(16, 1, "colour alpha_red"), row(18, 13, "Kasumi swimsuit"), row(18, 14, "spartan_santa"),
                                 row(3, 15, "colour spartan_santa"), row(16, 16, "colour spartan_santa"), row(18, 256 + 7, "colour spartan_santa"),
                                 row(3, 17, "colour someone")},
                                status);
  int spartans = 0, alphas = 0;
  for (size_t m = 0; m < 256; ++m) spartans += w.spartan[m].has_value(), alphas += w.alpha[m].has_value();
  CHECK(spartans == 1 && w.spartan[11] == Slot::kSpartanSanta);  // the tree is on its stand-in
  CHECK(alphas == 2 && w.alpha[12] == Slot::kAlphaSanta && w.alpha[1] == Slot::kAlphaRed);

  // The rows of the game's load slots: 44 bytes each, + 5 the character, + 6 the model.
  Memory m;
  const auto load = [&](uint32_t slot, uint8_t character, uint8_t model) {
    m.bytes[0x830ADBEC + 44 * slot + 5] = character, m.bytes[0x830ADBEC + 44 * slot + 6] = model;
  };
  load(0, 18, 11), load(1, 16, 12), load(2, 18, 12), load(3, 11, 11);
  const auto worn = [&](uint32_t slot) {
    const Slot* s = WornBy(w, m.Guest(), slot);
    return s ? int(*s) : -1;
  };
  CHECK(worn(0) == int(Slot::kSpartanSanta));
  CHECK(worn(1) == int(Slot::kAlphaSanta));
  CHECK(worn(2) == -1);
  CHECK(worn(3) == -1);
  load(4, 18, 11);  // what stands behind the four rows is not one
  CHECK(worn(4) == -1);
  load(3, 16, 11);
  CHECK(worn(3) == -1);
  CHECK(ModelIn(m.Guest(), 1) == 12);
}

// What the hooks of Alpha's looks ask for, by who is in a model slot. Slot 0: Rudolph, 1: Tree Lights, 2: her red one, 3: a
// Spartan with the model number of Rudolph.
struct LooksWorn : Memory {
  Wardrobe w;
  LooksWorn() {
    w.alpha[12] = Slot::kAlphaRudolph, w.alpha[11] = Slot::kAlphaTreeLights, w.alpha[2] = Slot::kAlphaRed;
    w.spartan[12] = Slot::kSpartanTree;
    Load(0, 16, 12), Load(1, 16, 11), Load(2, 16, 2), Load(3, 18, 12);
  }
  void Load(uint32_t slot, uint8_t character, uint8_t model) {
    bytes[0x830ADBEC + 44 * slot + 5] = character, bytes[0x830ADBEC + 44 * slot + 6] = model;
  }
  void Frame(uint32_t frame) { Put(0x831013E4, frame); }
};

void looks_new_smoke() {
  g_group = "looks_new_smoke";
  LooksWorn m;
  constexpr uint32_t kAnim = 0x83200000;
  const auto move = [&](uint32_t slot, uint32_t first, uint32_t last) {
    m.Put(kAnim + 8, slot);
    return int32_t(NewSmokeMove(m.w, m.Guest(), kAnim, first, last));
  };
  // Rudolph: 132 frames a colour, held for 45 %, the smoke sets 0 1 2 3 3. New smoke changes over half way through the fade:
  // 132 * (0.45 + 0.55 / 2) = 95.7. (Asker 0 would do it at 132 * (0.45 + 0.55 * 0.3264) = 83.1, asker 2 at 108.3.)
  m.Frame(95);
  CHECK(move(0, 1, 30) == 0);
  CHECK(move(0, 31, 60) == -30);
  m.Frame(96);
  CHECK(move(0, 1, 30) == 30);
  CHECK(move(0, 31, 60) == 0);
  // Tree Lights in the same frame are at the start of their second colour: 96 frames each, the sets 0 3 1 2.
  CHECK(move(1, 1, 30) == 90);
  // Anyone else keeps the pictures the game gives.
  CHECK(move(2, 1, 30) == 0);
  CHECK(move(3, 1, 30) == 0);
  CHECK(move(4, 1, 30) == 0);
}

void looks_ribbon() {
  g_group = "looks_ribbon";
  LooksWorn m;
  // The first trail word says whose ribbon it is; the other three say another slot.
  const auto colour = [&](uint32_t slot, float fade) {
    m.Put(0x83028B6C, slot), m.Put(0x8302907C, 0), m.Put(0x83029078, 0), m.Put(0x82FE055C, 0);
    m.Put(0x8357AEAC, std::bit_cast<uint32_t>(fade));  // the last constant colour's fourth word
    return RibbonColour(m.w, m.Guest());
  };
  // Tree Lights' first outline 0.90 0.12 0.12: the largest at full strength, the others 1.15 * 0.12 / 0.90 of 255 = 39.
  m.Frame(0);
  CHECK(colour(1, 1.0f) == 0xFFFF2727);
  CHECK(colour(1, 0.5f) == 0xFF931414);  // 1.15 / 2 of 255 = 147, and 20
  m.Frame(96);                           // the second: 0.80 0.50 0.08
  CHECK(colour(1, 1.0f) == 0xFFFFB71D);
  // Rudolph's trail has its colour in the file: drawn as ever. So has everyone else's.
  CHECK(colour(0, 1.0f) == 0);
  CHECK(colour(2, 1.0f) == 0);
  CHECK(colour(3, 1.0f) == 0);
  CHECK(colour(0xFFFFFFFF, 1.0f) == 0);  // the word after a reset
}

void looks_antlers() {
  g_group = "looks_antlers";
  LooksWorn m;
  const auto put = [&m](uint32_t at, float v) { m.Put(at, std::bit_cast<uint32_t>(v)); };
  // Player 1's joints from 0 to 1.4 to the side, 4 in front of a plain camera; her head 1 up, without a turn (its antlers all
  // in one point). Player 0 has no pose, so nothing of hers is in front of the camera.
  put(0x830335F0, 1.0f), put(0x830335F0 + 5 * 4, 1.0f), put(0x830335F0 + 11 * 4, 1.0f);
  for (uint32_t k = 0; k < 15; ++k) put(0x83032938 + 0x200 + k * 16, 0.1f * float(k)), put(0x83032938 + 0x200 + k * 16 + 8, 4.0f);
  put(0x8302F090 + 0x800 + 0x40 + 3 * 16 + 4, 1.0f), put(0x8302F090 + 0x800 + 0x40 + 3 * 16 + 8, 4.0f);
  const auto zoom = [&](uint32_t player, uint8_t slot) {
    m.bytes[0x83033B40 + 156 * player + 33] = slot;
    return ZoomForAntlers(m.w, m.Guest(), player);
  };
  // The box is 0.35 wide and 0.25 high: 0.85 / 0.35 and 0.85 / 0.25, its middle moved to the picture's.
  const auto rudolph = zoom(1, 0);
  const auto near = [](float a, double b) { return std::abs(double(a) - b) < 1e-5; };
  CHECK(rudolph && near(rudolph->scale[0], 0.85 / 0.35) && near(rudolph->scale[1], 3.4) && near(rudolph->shift[0], -0.425) &&
        near(rudolph->shift[1], 0.425));
  // Without a nose there are no antlers: the game's own numbers stay.
  CHECK(!zoom(1, 1));
  CHECK(!zoom(1, 2));
  CHECK(!zoom(1, 3));
  // It is the player's pose, not the slot's: Rudolph on player 0, who is not to be seen.
  CHECK(!zoom(0, 0));
}

// A loaded file as the game holds it, with a hat (buffers 2 and 4), two bulb meshes (1 and 3) and four presents (objects
// 5 to 8). Its buffers lie at physical addresses, the last one at a plain one.
constexpr uint32_t kFile = 0x40200000, kBuffers = 5;
struct LoadedFile : Memory {
  uint32_t Block(uint32_t k) { return kFile + 0x1000 + 0x100 * k + 12; }
  uint32_t BufferAt(uint32_t k) { return (k == 4 ? 0x50000000 : 0xA0000000) + 0x01000000 + 0x100000 * k; }
  uint32_t Object(uint32_t k) { return kFile + 0x20000 + 0x40 * k; }
  uint32_t Mesh(uint32_t k) { return kFile + 0x30000 + 0x100 * k; }
  void Size(uint32_t k, uint32_t bytes) { Put(Block(10 + k) + 16, 0x90000000 | bytes); }
  explicit LoadedFile(const doa4::costume_art::MoveData& moves) {
    for (uint32_t k = 0; k < 20; ++k) Put(kFile + 16 * k + 20, 0x1000 + 0x100 * k);
    Put(Block(0) + 16, kBuffers), Put(Block(0) + 20, 10);
    for (uint32_t k = 0; k < kBuffers; ++k) Put(Block(10 + k) + 12, (k == 4 ? BufferAt(k) : BufferAt(k) - 0xA0000000) | 3);
    for (const bool twin : {false, true}) {
      const uint32_t k = twin ? moves.hat->twin_buffer : moves.hat->head_buffer;
      Size(k, uint32_t(moves.hat->rest.size() * 4));
      for (uint32_t i = 0; i < moves.hat->rest.size(); ++i)
        Put(BufferAt(k) + 4 * i, Bits(moves.hat->rest[i] + (twin && i % 8 < 3 ? moves.hat->twin_offset[i % 8] : 0.0f)));
    }
    for (const auto& mesh : moves.glow) {
      Size(mesh.buffer, uint32_t(mesh.full.size() * 24));
      for (uint32_t k = 0; k < mesh.full.size(); ++k) Put(BufferAt(mesh.buffer) + 24 * k + 12, 0xFF000000);
    }
    // Block 1 stands for the geometry: the word at 0x24 is its offset, without the 12 bytes.
    const uint32_t geometry = kFile + 0x8000, table = kFile + 0x9000;
    Put(kFile + 0x24, 0x8000), Put(geometry + 0x20, 9), Put(geometry + 0x2C, table);
    for (uint32_t k = 0; k < 9; ++k) {
      Put(table + 4 * k, Object(k)), Put(Object(k) + 0x14, 2), Put(Object(k) + 0x20, Object(k) + 0x30);
      Put(Object(k) + 0x30, Mesh(2 * k)), Put(Object(k) + 0x34, Mesh(2 * k + 1));
      Put(Mesh(2 * k + 1) + 0x20, 0x80);
      if (k >= 5) Put(Mesh(2 * k + 1) + 0x80 + 0x3C, 0x584D5000 + k - 5);
    }
  }
};

doa4::costume_art::MoveData MadeUpMoves() {
  doa4::costume_art::MoveData moves;
  moves.hat = SpartanHat();
  moves.hat->head_buffer = 2, moves.hat->twin_buffer = 4;
  moves.hat->twin_offset[0] = 0.5f, moves.hat->twin_offset[1] = -0.25f, moves.hat->twin_offset[2] = 1.5f;
  moves.glow = {{1, 0, {0xFFFF8001, 0xFF102030}}, {3, 3, {0xFFFFFFFF}}};
  moves.first_present = 5;
  return moves;
}

void places_found() {
  g_group = "places_found";
  const auto moves = MadeUpMoves();
  std::string why;
  LoadedFile file(moves);
  const auto places = PlacesIn(file.Guest(), kFile, moves, &why);
  CHECK(places.has_value());
  CHECK(places && places->hat[0] == 0xA1200000 && places->hat[1] == 0x51400000);
  CHECK(places && places->bulbs == (std::vector<uint32_t>{0xA1100000, 0xA1300000}));
  CHECK(VertexBuffer(file.Guest(), kFile, 1) == (std::pair{0xA1100000u, 48u}));
  CHECK(VertexBuffer(file.Guest(), kFile, 5).first == 0);
  // Nothing moves: nothing is asked of the file.
  CHECK(PlacesIn(Memory{}.Guest(), 0, {}, &why).has_value());

  // The hooks have written to it already: a hat that hangs over, lights half on.
  for (uint32_t v = 88; v < moves.hat->rest.size() / 8; ++v)
    for (uint32_t part = 0; part < 6; ++part) file.Put(file.BufferAt(2) + 32 * v + 4 * part, Bits(9.0f));
  file.Put(file.BufferAt(1) + 12, 0xFF7F4000);
  file.Put(file.BufferAt(3) + 12, 0xFFFFFFFF);
  CHECK(PlacesIn(file.Guest(), kFile, moves, &why).has_value());
}

void places_refused() {
  g_group = "places_refused";
  const auto moves = MadeUpMoves();
  // Each row spoils one thing in a good file; `says` is what the reason has to name.
  const uint32_t hat_bytes = uint32_t(moves.hat->rest.size() * 4);
  const LoadedFile good(moves);
  const auto refused = [&](const auto& spoil, std::string_view says) {
    LoadedFile file = good;
    spoil(file);
    std::string why;
    const bool ok = !PlacesIn(file.Guest(), kFile, moves, &why) && why.find(says) != std::string::npos && file.lowest >= kFile;
    if (!ok) std::printf("  [%s] %s\n", std::string(says).c_str(), why.c_str());
    return ok;
  };
  CHECK(refused([](LoadedFile& f) { f.Put(f.Block(0) + 16, 4); }, "vertex buffer 4 is not the hat's size"));
  CHECK(refused([&](LoadedFile& f) { f.Size(2, hat_bytes - 32); }, "vertex buffer 2 is not the hat's size"));
  CHECK(refused([&](LoadedFile& f) { f.Size(4, hat_bytes + 32); }, "vertex buffer 4 is not the hat's size"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.Block(12) + 12, 3); }, "vertex buffer 2 is not the hat's size"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.BufferAt(2), Bits(9.0f)); }, "vertex buffer 2 is not the hat: vertex 0"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.BufferAt(4) + 87 * 32 + 20, Bits(9.0f)); }, "vertex buffer 4 is not the hat: vertex 87"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.BufferAt(4) + 100 * 32 + 28, Bits(9.0f)); }, "vertex buffer 4 is not the hat: vertex 100"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.BufferAt(2) + 4, 0x7FC00000); }, "vertex buffer 2 is not the hat: vertex 0"));
  CHECK(refused([](LoadedFile& f) { f.Size(1, 24); }, "vertex buffer 1 is not the bulbs' size"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.Block(13) + 12, 0); }, "vertex buffer 3 is not the bulbs' size"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.BufferAt(1) + 12, 0x00000000); }, "vertex buffer 1 is not the bulbs: vertex 0"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.BufferAt(1) + 24 + 12, 0xFF102031); }, "vertex buffer 1 is not the bulbs: vertex 1"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.BufferAt(1) + 24 + 12, 0xFF110000); }, "vertex buffer 1 is not the bulbs: vertex 1"));
  CHECK(refused([](LoadedFile& f) { f.Put(kFile + 0x8020, 8); }, "object 8 is not present 3"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.Mesh(13) + 0xBC, 0x584D5000); }, "object 6 is not present 1"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.Mesh(11) + 0x20, 0x40); }, "object 5 is not present 0"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.Object(7) + 0x14, 1); }, "object 7 is not present 2"));
  CHECK(refused([](LoadedFile& f) { f.Put(kFile + 0x9000 + 20, 0); }, "object 5 is not present 0"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.Object(5) + 0x20, 0); }, "object 5 is not present 0"));
  CHECK(refused([](LoadedFile& f) { f.Put(kFile + 0x802C, 0); }, "object 5 is not present 0"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.Object(5) + 0x34, 0); }, "object 5 is not present 0"));
  CHECK(refused([](LoadedFile& f) { f.Put(f.Object(5) + 0x14, 257); }, "object 5 is not present 0"));
  // And the same file without a fault is taken.
  std::string why;
  CHECK(PlacesIn(LoadedFile(good).Guest(), kFile, moves, &why).has_value());
}

// The real numbers of the pack are taken as they are: every costume that has moving parts finds them in a file that is
// made after its own description.
void places_of_the_pack() {
  g_group = "places_of_the_pack";
  std::string why;
  const auto* pack = doa4::costume_art::BuiltIn(&why);
  int hats = 0, lights = 0, presents = 0;
  for (const char* name : {"spartan_santa", "spartan_tree", "spartan_sweater", "spartan_nutcracker", "alpha_santa", "alpha_candy_cane",
                           "alpha_evergreen", "alpha_snow_queen", "alpha_tree_lights", "alpha_rudolph"}) {
    const auto moves = pack ? doa4::costume_art::ReadMoves(*pack, name, &why) : std::nullopt;
    CHECK(moves.has_value());
    if (!moves) continue;
    hats += moves->hat.has_value(), lights += !moves->glow.empty(), presents += moves->first_present >= 0;
  }
  CHECK(hats == 2 && lights == 1 && presents == 1);
}

}  // namespace

// The rewind's announce must name the page that is written, not the one before it (a model's vertices lie at 0xF8......).
void saved_page() {
  g_group = "saved_page";
  CHECK(AnnouncedAt(0xF865AB00) == 0xB865BB00);
  CHECK(AnnouncedAt(0xE0000000) == 0xA0001000);
  CHECK(AnnouncedAt(0xFFFFE123) == 0xBFFFF123);
  for (uint32_t same : {0x8321FB80u, 0x7018F010u, 0xB865BB00u, 0xDFFFFFFCu}) CHECK(AnnouncedAt(same) == same);
}

int main() {
  saved_page();
  unit_rows();
  picture_steps();
  picture_held();
  picture_no_pose();
  dimmed();
  presents_held();
  set_up_rewound();
  set_up_tag_partner();
  set_up_once();
  set_up_items_lost();
  presents_there();
  draw_side();
  who_wears_what();
  looks_new_smoke();
  looks_ribbon();
  looks_antlers();
  places_found();
  places_refused();
  places_of_the_pack();
  hat_path();
  hat_put_on();
  hat_thrown_off();
  hat_refusals();
  hat_recorded();
  lights_steps();
  lights_brightness();
  presents_table();
  presents_pace();
  presents_due();
  presents_strength();
  presents_reeling();
  presents_new_match();
  presents_endless();
  presents_training();
  presents_random();
  rewind_all();
  slots_apart();
  slot_changes();
  rewrites();
  if (g_fails == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_fails);
  return 1;
}

// What moves on the Christmas costumes, in the game: the hooks around the state of doa4_costume_moves.h.
//
// The game steps its shown fighters once a frame in fx_StepAllEffects (sub_82354DB0, main thread, after the fight's step
// and before anything is drawn). For each it calls sub_8234F030, and in there, in this order, sub_8234F538, her cloth,
// and sub_82337708 (her model's record and its loose items):
//   sub_8234F538  sets her cloak (active camo) from a state byte her taunt sets. After it: the lights and the hat. A
//                 costume with lights lights them up instead: the cloak's flag is taken back at once.
//   sub_82337708  before it: Santa's presents. They are the game's own loose items (as Bass's hat is), objects of her file
//                 drawn on a bone until a blow throws them off. The game would let all four go at once, so only the next
//                 one or two are ever ready to go, and not before she has lost some more life.
// and on the draw side, which may run on the stage drawers' threads too:
//   sub_8234F9A8  draws a fighter: a cloaked Spartan is skipped there, or drawn see-through. While it draws, that state
//                 byte of a costume with lights reads 0.
//   sub_82334FE8  draws one object. In the shadow and mirror passes the game draws only items numbered 0x1000 + n, twins
//                 with a place of their own among the four; a present is its own twin.
//
// A rewind: the driver's cut and load are at the frame's head (np_session.cpp, sub_824F4498), so the saved state and the
// saved memory are both from after the last frame's hooks and before this one's. What this file keeps besides the state
// (Loaded, Shown) belongs to the loaded model, not to a moment of the match, and every step sets it again.
//
// Installed only where the lobby's costume list is used (InstallLobbyCostumes): in a private match nothing moves.

#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <rex/logging/log_category.h>
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>

#include "doa4_costume_art.h"
#include "doa4_costume_moves.h"
#include "doa4_costume_moves_hooks.h"
#include "doa4_costume_moves_model.h"
#include "generated/default/dead_or_alive_4_funcs.h"
#include "net/np_session.h"
#include "rollback/rb_announce.h"

extern "C" {
REX_EXTERN(__imp__sub_8234F538);
REX_EXTERN(__imp__sub_82337708);
REX_EXTERN(__imp__sub_82334FE8);
REX_EXTERN(__imp__sub_8234F9A8);
}

namespace doa4::costume_moves {
namespace {

constexpr uint32_t kModelObjects = 0x830B5340;                                         // by model slot
constexpr uint32_t kCloakFlag = 0x830C9550, kCloakCount = 0x830C9540;                  // words by model slot; 0 = no cloak
constexpr uint32_t kTaunt = 0x8302F048, kTauntEach = 12;                               // by model slot: +0 request (0x20), +1 cloaked
constexpr uint32_t kBones = 0x8302F090, kBonesPerFighter = 0x800, kHeadBone = 0x40;    // 32 matrices a fighter; 1 = the head
constexpr uint32_t kStandsStill = 0x82FCCC3F;                                          // Seen::held; her cloth and items read it too
constexpr uint32_t kFrameCounter = 0x831013E4;                                         // for the log
constexpr uint32_t kFighters = 0x83033B40, kFighterStride = 156;                       // the two in front
// A model slot's record: + 5 how many loose items, + 0x3C30 four of them. An item: +0 what it may do (5 = come off, 0 =
// nothing), +1 where it is (0 gone, 1 on its bone, 2 loose), +4 the strength of the blow that takes it, +10 its object.
constexpr uint32_t kRecords = 0x8321FB80, kRecordStride = 0x38760, kItemCount = 5, kItems = 0x3C30, kItemStride = 0xE0;
constexpr uint32_t kDescBytes = 60, kGameFrame = 0x200;

// ---- the costumes that have moving parts ----

struct Moving {
  std::string name;
  costume_art::MoveData data;
  std::unique_ptr<const Hat> hat;
};
Wardrobe g_wardrobe;
std::array<std::unique_ptr<const Moving>, colour_costumes::kSlotCount> g_moving;  // by Slot
std::atomic<bool> g_installed{false};  // set once, before any code of the game runs

bool Installed() { return g_installed.load(std::memory_order_acquire); }

// Which file of a model slot has lights, and which has presents from which object number on. The step writes them, before
// anything of its frame is drawn; the draw threads read them.
struct Shown {
  std::atomic<uint32_t> lights_file{0}, presents_file{0}, first_present{0};
};
Shown g_shown[kModelSlots];

// The model that was checked last in a model slot.
struct Loaded {
  uint32_t file = 0, model = 0;
  const Moving* moving = nullptr;
  bool good = false;
  Places places;
};
Loaded g_loaded[kModelSlots];
std::array<bool, kModelSlots> g_set_up_again{};  // an online match started: her presents are to be put on her back anew

// ---- the game's memory ----

GuestBytes Guest(uint8_t* base) {
  return GuestBytes{[base](uint32_t a) { return uint8_t(REX_LOAD_U8(a)); }, [](uint32_t, uint8_t) {}};
}
float LoadF(uint8_t* base, uint32_t a) { return std::bit_cast<float>(uint32_t(REX_LOAD_U32(a))); }

// A run of bytes into the game's memory, announced once.
void Write(uint8_t* base, uint32_t address, const uint8_t* bytes, size_t count) {
  uint8_t* const to = REX_RAW_ADDR(address);
  DOA4_RB_ANNOUNCE(base + AnnouncedAt(address), count);
  std::memcpy(to, bytes, count);
}
// Big-endian, into a run that is made here first.
void Put(uint8_t* at, uint32_t v) {
  at[0] = uint8_t(v >> 24), at[1] = uint8_t(v >> 16), at[2] = uint8_t(v >> 8), at[3] = uint8_t(v);
}
void Put(uint8_t* at, float v) { Put(at, std::bit_cast<uint32_t>(v)); }
void Put16(uint8_t* at, uint32_t v) { at[0] = uint8_t(v >> 8), at[1] = uint8_t(v); }

// Calls a function of the game from inside one, below the caller's stack frame; the caller finds its registers as before.
template <typename F>
void CallGame(PPCContext& ctx, F f) {
  const PPCContext before = ctx;
  const uint32_t csr = ctx.fpscr.GetCSR();
  ctx.r1.u64 = ctx.r1.u32 - kGameFrame;
  f(ctx);
  ctx = before;
  ctx.fpscr.SetCSR(csr);
}

// The model file in a slot, 0 for none.
uint32_t FileIn(uint8_t* base, uint32_t slot) {
  const uint32_t object = REX_LOAD_U32(kModelObjects + slot * 4);
  const uint32_t holder = object ? REX_LOAD_U32(object) : 0;
  return holder ? REX_LOAD_U32(holder) : 0;
}

// The model in this slot, when it is a costume of ours that has moving parts and its file is what the art pack says; its
// state is then entered. Null, and the slot's state empty, for everyone else.
const Loaded* Wearing(uint8_t* base, uint32_t slot) {
  const GuestBytes guest = Guest(base);
  const colour_costumes::Slot* costume = WornBy(g_wardrobe, guest, slot);
  const Moving* moving = costume ? g_moving[size_t(*costume)].get() : nullptr;
  const uint32_t file = moving ? FileIn(base, slot) : 0;
  Loaded& l = g_loaded[slot];
  if (file) {
    const uint32_t model = ModelIn(guest, slot);
    if (l.file != file || l.moving != moving || l.model != model) {
      std::string why;
      std::optional<Places> places = PlacesIn(guest, file, moving->data, &why);
      l = Loaded{file, model, moving, places.has_value(), places ? std::move(*places) : Places{}};
      if (l.good) {
        REXLOG_INFO("[doa4][MOVES] {} in model slot {} (model {}):{}{}{}", moving->name, slot, model, moving->hat ? " hat" : "",
                    moving->data.glow.empty() ? "" : " lights", moving->data.first_present >= 0 ? " presents" : "");
      } else {
        REXLOG_WARN("[doa4][MOVES] {} in model slot {} (model {}): nothing moves, its file is not as expected: {}", moving->name, slot,
                    model, why);
      }
    }
    if (l.good) {
      Enter(slot, uint8_t(size_t(*costume) + 1), model);
      return &l;
    }
  }
  Enter(slot, 0, 0);
  return nullptr;
}

// ---- the lights and the hat ----

void WriteBulbs(uint8_t* base, const Loaded& l, const LightState& light) {
  for (size_t m = 0; m < l.places.bulbs.size(); ++m) {
    const costume_art::GlowMesh& mesh = l.moving->data.glow[m];
    const uint32_t brightness = Brightness256(light, mesh.group), count = uint32_t(mesh.full.size());
    for (uint32_t k = 0; k < count; ++k) {
      REX_STORE_U32(l.places.bulbs[m] + k * kBulbStride + kBulbColour, Dimmed(mesh.full[k], brightness));
    }
  }
}

void WriteHat(uint8_t* base, const Loaded& l, const HatState& hat, bool fixed_rings) {
  // The step is on one thread and does not wait in here.
  static std::vector<float> shape;
  static std::vector<uint8_t> vertices;
  l.moving->hat->Shape(hat, shape);
  const float (&twin)[3] = l.moving->data.hat->twin_offset;
  const uint32_t count = uint32_t(shape.size() / 8), first = fixed_rings ? 0 : uint32_t(kFixedVertices);
  vertices.resize(size_t{count - first} * kHatStride);
  for (size_t b = 0; b < 2; ++b) {
    for (uint32_t k = first; k < count; ++k) {
      const float* const v = shape.data() + size_t{k} * 8;
      uint8_t* const to = vertices.data() + size_t{k - first} * kHatStride;
      for (uint32_t i = 0; i < 8; ++i) Put(to + 4 * i, b && i < 3 ? v[i] + twin[i] : v[i]);  // the last two never change
    }
    Write(base, l.places.hat[b] + first * kHatStride, vertices.data(), vertices.size());
  }
}

void StepLightsAndHat(uint8_t* base, uint32_t fighter, uint32_t slot) {
  const Loaded* const l = Wearing(base, slot);
  const bool lights = l && !l->moving->data.glow.empty();
  g_shown[slot].lights_file.store(lights ? l->file : 0, std::memory_order_relaxed);
  if (!l) return;

  Seen seen{REX_LOAD_U8(kStandsStill) != 0, false, {}};
  if (lights && REX_LOAD_U32(kCloakFlag + slot * 4) != 0) {
    seen.cloaked = true;
    REX_STORE_U32(kCloakFlag + slot * 4, 0);
    REX_STORE_U32(kCloakCount + slot * 4, 0);
  }
  const uint32_t bone = kBones + fighter * kBonesPerFighter + kHeadBone;
  const auto row = [&](uint32_t r) { return V3{LoadF(base, bone + r * 16), LoadF(base, bone + r * 16 + 4), LoadF(base, bone + r * 16 + 8)}; };
  seen.head = {{row(0), row(1), row(2)}, row(3)};

  const SlotState& state = Live()[slot];
  const uint32_t level = state.light.level;
  const Picture picture = StepPicture(slot, lights, l->moving->hat.get(), seen);
  if (lights && (level == 0) != (state.light.level == 0)) {
    REXLOG_INFO("[doa4][MOVES] {}: lights {} (model slot {}, frame {})", l->moving->name, level ? "off" : "on", slot,
                uint32_t(REX_LOAD_U32(kFrameCounter)));
  }
  if (picture.bulbs) WriteBulbs(base, *l, state.light);
  if (picture.hat) WriteHat(base, *l, state.hat, picture.fixed_rings);
}

// ---- the presents ----

// Makes the slot's four loose items: the game's own function does it from the 60 bytes a costume's .cat has for an item.
void PutOnHerBack(PPCContext& ctx, uint8_t* base, uint32_t record, uint32_t first_present) {
  std::array<uint8_t, kPresents * kItemStride> items{};
  for (uint32_t k = 0; k < kPresents; ++k) Put(&items[k * kItemStride + 0x80], record);
  Write(base, record + kItems, items.data(), items.size());
  for (uint32_t k = 0; k < kPresents; ++k) {
    const Present& p = kPresentAt[k];
    const uint32_t item = record + kItems + k * kItemStride, desc = ctx.r1.u32 - kGameFrame + 0x100;
    uint8_t d[kDescBytes] = {};
    d[0] = 5;  // comes off; lies with the bow under it at another height
    d[3] = 255;
    Put(d + 8, 0.06f + 0.015f * float(k & 1));  // how much of a blow's speed it takes along
    Put(d + 12, 0.002f), Put(d + 16, 0.35f);    // gravity and bounce, as the game's hats have them
    Put(d + 20, p.radius), Put(d + 24, p.half_height), Put(d + 56, p.upside_down);
    for (uint32_t i = 0; i < 3; ++i) Put(d + 28 + i * 4, p.at[i]);
    Put16(d + 44, p.lean), Put16(d + 46, p.turn);
    Put16(d + 50, first_present + k);
    Write(base, desc, d, sizeof(d));
    CallGame(ctx, [&](PPCContext& c) {
      c.r3.u64 = item, c.r4.u64 = desc;
      sub_8233F568(c, base);
    });
  }
  REX_STORE_U8(record + kItemCount, uint8_t(kPresents));
}

// A run that shows that the two-PC checks see a costume that touches the match: a present that falls draws one of the
// fight's random numbers. Never in a release.
bool TestDraw() {
#ifdef DOA4_RPO_RELEASE
  return false;
#else
  static const bool on = [] {
    const char* v = np::TestSwitch("DOA4_MOVES_TEST_DRAW");
    if (v) REXLOG_WARN("[doa4][MOVES] test switch DOA4_MOVES_TEST_DRAW: a falling present draws a random number of the fight");
    return v != nullptr;
  }();
  return on;
#endif
}

void StepHerPresents(PPCContext& ctx, uint8_t* base, uint32_t fighter, uint32_t slot) {
  const Loaded* const l = Wearing(base, slot);
  Shown& shown = g_shown[slot];
  const uint32_t record = kRecords + slot * kRecordStride, items = record + kItems;
  const uint32_t before = shown.presents_file.load(std::memory_order_relaxed);
  const auto hold = [&](uint32_t first) { return REX_LOAD_U8(record + kItemCount) == kPresents && REX_LOAD_U16(items + 10) == first; };
  if (!l || l->moving->data.first_present < 0) {
    if (before && hold(shown.first_present.load(std::memory_order_relaxed))) REX_STORE_U8(record + kItemCount, 0);
    shown.presents_file.store(0, std::memory_order_release);
    return;
  }
  const uint32_t first = uint32_t(l->moving->data.first_present);
  PileState& pile = Live()[slot].pile;
  if (before != l->file || !hold(first) || g_set_up_again[slot]) {
    if (!hold(first) && REX_LOAD_U8(record + kItemCount) != 0) return;  // she has loose items of her own: none known
    PutOnHerBack(ctx, base, record, first);
    pile = {};
    g_set_up_again[slot] = false;
    shown.first_present.store(first, std::memory_order_relaxed);
    shown.presents_file.store(l->file, std::memory_order_release);
  }

  uint32_t on = 0;
  for (uint32_t k = 0; k < kPresents; ++k) on += REX_LOAD_U8(items + k * kItemStride + 1) == 1;
  const bool partner = fighter >= 2;  // the game keeps no such record of a tag partner
  Blow blow{};
  if (!partner) {
    const uint32_t who = kFighters + fighter * kFighterStride;
    blow = {REX_LOAD_U16(who + 0x24), REX_LOAD_U16(who + 0x26), REX_LOAD_U8(who + 0x37) == 9, REX_LOAD_U8(who + 0x5D) == 1};
  }
  const uint32_t fallen = pile.fallen;
  const Release release = StepPresents(pile, REX_LOAD_U8(kStandsStill) != 0, partner, blow, on);
  if (pile.fallen != fallen) {
    REXLOG_INFO("[doa4][MOVES] {}: {} presents on her back, were {} (model slot {}, frame {}, life {})", l->moving->name, on,
                kPresents - fallen, slot, uint32_t(REX_LOAD_U32(kFrameCounter)), blow.life);
    if (pile.fallen > fallen && TestDraw()) CallGame(ctx, [&](PPCContext& c) { sub_824061A0(c, base); });
  }
  if (!release.write) return;
  for (uint32_t k = 0, nth = 0; k < kPresents; ++k) {
    const uint32_t item = items + k * kItemStride;
    if (REX_LOAD_U8(item + 1) != 1) continue;
    REX_STORE_U8(item, nth < release.ready ? 5 : 0);
    REX_STORE_U8(item + 4, StrengthOf(release, nth));
    ++nth;
  }
}

// ---- the draw side ----

// The byte itself (a second taunt turns it off, a replay keeps it) is put back.
struct Unhide {
  explicit Unhide(uint8_t* b) : base(b) {
    for (uint32_t s = 0; s < kModelSlots; ++s) {
      const uint32_t at = kTaunt + s * kTauntEach + 1, file = g_shown[s].lights_file.load(std::memory_order_relaxed);
      if (!file || !(kept[s] = REX_LOAD_U8(at))) continue;
      if (FileIn(base, s) == file) {
        REX_STORE_U8(at, 0);
      } else {
        kept[s] = 0;
      }
    }
  }
  ~Unhide() {
    for (uint32_t s = 0; s < kModelSlots; ++s) {
      const uint32_t at = kTaunt + s * kTauntEach;
      if (kept[s] && (REX_LOAD_U8(at) & 0x20)) REX_STORE_U8(at + 1, kept[s]);  // not when it ended meanwhile
    }
  }
  Unhide(const Unhide&) = delete;
  Unhide& operator=(const Unhide&) = delete;
  uint8_t* base;
  uint8_t kept[kModelSlots] = {};
};

bool IsPresent(uint8_t* base, uint32_t model_object, uint32_t number) {
  const uint32_t holder = model_object ? REX_LOAD_U32(model_object) : 0, file = holder ? REX_LOAD_U32(holder) : 0;
  if (!file) return false;
  for (const Shown& s : g_shown) {
    if (s.presents_file.load(std::memory_order_acquire) != file) continue;
    if (number - s.first_present.load(std::memory_order_relaxed) < kPresents) return true;
  }
  return false;
}

}  // namespace

size_t Install(const std::vector<costumes::Applied>& applied, const colour_costumes::Status& status) {
  g_wardrobe = WardrobeOf(applied, status);
  std::string why, names;
  const costume_art::Pack* const pack = costume_art::BuiltIn(&why);
  if (!pack) REXLOG_WARN("[doa4][MOVES] no art pack, nothing moves: {}", why);
  size_t count = 0;
  for (const colour_costumes::LoadedSlot& s : status.slots) {
    if (!pack || !s.def || s.stand_in || !costume_art::IsArtSlot(s.def->name)) continue;
    const auto& models = s.def->character == kAlpha ? g_wardrobe.alpha : g_wardrobe.spartan;
    size_t model = 0;
    while (model < models.size() && models[model] != s.def->slot) ++model;
    if (model == models.size()) continue;  // not in the game's tables
    auto moving = std::make_unique<Moving>();
    if (auto data = costume_art::ReadMoves(*pack, s.def->name, &why)) {
      moving->data = std::move(*data);
    } else {
      REXLOG_WARN("[doa4][MOVES] {}: nothing moves: {}", s.def->name, why);
      continue;
    }
    if (moving->data.hat) moving->hat = std::make_unique<const Hat>(*moving->data.hat);
    if (moving->hat && !moving->hat->ok()) {
      REXLOG_WARN("[doa4][MOVES] {}: nothing moves: its hat is not one", s.def->name);
      continue;
    }
    if (!moving->hat && moving->data.glow.empty() && moving->data.first_present < 0) continue;
    moving->name = s.def->name;
    names += (names.empty() ? "" : ", ") + moving->name + " = model " + std::to_string(model);
    g_moving[size_t(s.def->slot)] = std::move(moving);
    ++count;
  }
  REXLOG_INFO("[doa4][MOVES] costumes with moving parts: {}", names.empty() ? std::string("none") : names);
  g_installed.store(count > 0, std::memory_order_release);
  return count;
}

const colour_costumes::Slot* WornBy(const GuestBytes& guest, uint32_t model_slot) { return WornBy(g_wardrobe, guest, model_slot); }

void OnlineMatchStarts() {
  if (!Installed()) return;
  Restore(State{});
  g_set_up_again.fill(true);
}

}  // namespace doa4::costume_moves

namespace cm = doa4::costume_moves;

REX_HOOK_RAW(sub_8234F538) {
  const uint32_t fighter = ctx.r3.u32, slot = ctx.r4.u32;
  __imp__sub_8234F538(ctx, base);
  if (cm::Installed() && fighter < 4 && slot < cm::kModelSlots) cm::StepLightsAndHat(base, fighter, slot);
}

REX_HOOK_RAW(sub_82337708) {
  if (cm::Installed()) {
    const uint32_t fighter = ctx.r3.u32 & 0xFF, slot = ctx.r4.u32 & 0xFF;
    if (fighter < 4 && slot < cm::kModelSlots) cm::StepHerPresents(ctx, base, fighter, slot);
  }
  __imp__sub_82337708(ctx, base);
}

REX_HOOK_RAW(sub_8234F9A8) {
  if (!cm::Installed()) {
    __imp__sub_8234F9A8(ctx, base);
    return;
  }
  const cm::Unhide unhide(base);
  __imp__sub_8234F9A8(ctx, base);
}

REX_HOOK_RAW(sub_82334FE8) {
  if (cm::Installed()) {
    const uint32_t number = ctx.r4.u32 & 0x1FFF;
    const bool twins_only = (REX_LOAD_U32(ctx.r1.u32 + 100) & 7) != 0;
    if (twins_only && number >= 62 && number < 0x800 && cm::IsPresent(base, ctx.r3.u32, number)) ctx.r4.u64 = number | 0x1000;
  }
  __imp__sub_82334FE8(ctx, base);
}

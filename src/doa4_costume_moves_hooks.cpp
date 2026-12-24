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
// Alpha-152's looks that change colour (doa4_costume_looks.h: the tree lights and Rudolph). Her body and outline colour are
// set in doa4_alpha_colours_hooks.cpp; the rest is here, all of it on the thread that draws the frame:
//   sub_82736BA8  gives a sprite animation its pictures: her smoke gets those of her colour now.
//   sub_82736968  starts a puff at a picture drawn by lot: moved into that set too.
//   sub_82737318  one step of an animation: the big sheets that stay round her change over, one after the other.
//   sub_8234C188  draws one ribbon of her kick trail, grey in her file: in her outline's colour.
//   sub_8245C0A8  draws one object of her body, and
//   sub_8245BF38  sets up one mesh of it: the one marked as the nose gets a body colour of its own, the next hers again.
//   sub_8245D538  draws her body and outline, and
//   sub_8245C8D0  works out there how her outline's picture is enlarged: with the antlers in it.
// What a hook changes for the time of a call of the game (the ribbon's blend, the body colour, the outline's zoom) it puts
// back when that call returns. None of these calls gives way to another fiber.
//
// A rewind: the driver's cut and load are at the frame's head (np_session.cpp, sub_824F4498), so the saved state and the
// saved memory are both from after the last frame's hooks and before this one's. What this file keeps besides the state
// (Loaded, Shown) belongs to the loaded model, not to a moment of the match, and every step sets it again. The looks keep
// nothing: they follow the frame counter in the game's memory.
//
// Installed only where the lobby's costume list is used (InstallLobbyCostumes): in a private match nothing moves.

#include <algorithm>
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

#include "doa4_alpha_colours.h"
#include "doa4_costume_art.h"
#include "doa4_costume_looks.h"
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
REX_EXTERN(__imp__sub_82736BA8);
REX_EXTERN(__imp__sub_82736968);
REX_EXTERN(__imp__sub_82737318);
REX_EXTERN(__imp__sub_8234C188);
REX_EXTERN(__imp__sub_8245C0A8);
REX_EXTERN(__imp__sub_8245BF38);
REX_EXTERN(__imp__sub_8245D538);
REX_EXTERN(__imp__sub_8245C8D0);
}

namespace doa4::costume_moves {
namespace {

using costume_looks::kBones, costume_looks::kBonesPerFighter, costume_looks::kFrameCounter, costume_looks::kHeadBone;
constexpr uint32_t kCloakFlag = 0x830C9550, kCloakCount = 0x830C9540;                  // words by model slot; 0 = no cloak
constexpr uint32_t kStandsStill = 0x82FCCC3F;                                          // Seen::held; her cloth and items read it too
constexpr uint32_t kFighters = 0x83033B40, kFighterStride = 156;                       // the two in front
constexpr uint32_t kRecords = 0x8321FB80, kRecordStride = 0x38760;                     // by model slot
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

// The model in this slot, when it is a costume of ours that has moving parts and its file is what the art pack says; its
// state is then entered. Null, and the slot's state empty, for everyone else.
const Loaded* Wearing(uint8_t* base, uint32_t slot) {
  const GuestBytes guest = Guest(base);
  const colour_costumes::Slot* costume = WornBy(g_wardrobe, guest, slot);
  const Moving* moving = costume ? g_moving[size_t(*costume)].get() : nullptr;
  const uint32_t file = moving ? FileIn(guest, slot) : 0;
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

// A run that shows that the two-PC checks see a costume that touches what the match compares: a present that falls draws
// one of the fight's random numbers. Online it never reaches the fight: the draw comes after the fight's step
// (sub_824F4878: the tasks, then fx_StepAllEffects), and the first task of the next tick seeds that generator again
// (sub_82403CE8). So it shows as one tick's different `gen` hash in rp_fight_hash.txt, one per fall, on the PC that has
// the switch. Never in a release.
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
  const GuestBytes guest = Guest(base);
  Shown& shown = g_shown[slot];
  const uint32_t record = kRecords + slot * kRecordStride, items = record + kItems;
  if (!l || l->moving->data.first_present < 0) {
    for (const auto& m : g_moving) {  // hers may still hang there, in a slot the game has emptied
      const bool left = m && m->data.first_present >= 0 && PresentsLeft(guest, record, uint32_t(m->data.first_present));
      if (left) REX_STORE_U8(record + kItemCount, 0);
    }
    shown.presents_file.store(0, std::memory_order_release);
    return;
  }
  const uint32_t first = uint32_t(l->moving->data.first_present);
  const bool there = PresentsThere(guest, record, first);
  if (!there && REX_LOAD_U8(record + kItemCount) != 0) {  // she has loose items of her own: none known
    shown.presents_file.store(0, std::memory_order_release);
    return;
  }
  PileState& pile = Live()[slot].pile;
  if (BeginPile(pile, there)) PutOnHerBack(ctx, base, record, first);
  shown.first_present.store(first, std::memory_order_relaxed);
  shown.presents_file.store(l->file, std::memory_order_release);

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
    const GuestBytes guest = Guest(base);
    for (uint32_t s = 0; s < kModelSlots; ++s) {
      kept[s] = CloakToHide(guest, s, g_shown[s].lights_file.load(std::memory_order_relaxed));
      if (kept[s]) REX_STORE_U8(kTaunt + s * kTauntEach + 1, 0);
    }
  }
  ~Unhide() {
    const GuestBytes guest = Guest(base);
    for (uint32_t s = 0; s < kModelSlots; ++s) {
      if (CloakToPutBack(guest, s, kept[s])) REX_STORE_U8(kTaunt + s * kTauntEach + 1, kept[s]);
    }
  }
  Unhide(const Unhide&) = delete;
  Unhide& operator=(const Unhide&) = delete;
  uint8_t* base;
  uint8_t kept[kModelSlots] = {};
};

bool IsPresent(uint8_t* base, uint32_t model_object, uint32_t number) {
  const GuestBytes guest = Guest(base);
  for (uint32_t s = 0; s < kModelSlots; ++s) {
    const uint32_t file = g_shown[s].presents_file.load(std::memory_order_acquire);
    if (ShowsPresent(guest, s, file, g_shown[s].first_present.load(std::memory_order_relaxed), model_object, number)) return true;
  }
  return false;
}

// ---- Alpha's looks that change colour ----

namespace ac = alpha_colours;
using costume_looks::Look;

std::atomic<bool> g_looks_installed{false};  // set once, before any code of the game runs

bool LooksInstalled() { return g_looks_installed.load(std::memory_order_acquire); }

// The marks of the hook thread check (doa4_alpha_colours.h), one for each place that writes the game's memory.
ac::HookSite g_puff_site, g_sheet_site, g_ribbon_site, g_nose_site, g_outline_site;

// The look of the model in this slot, null for anyone else.
const Look* LookIn(const GuestBytes& guest, uint32_t slot) {
  const colour_costumes::Slot* const costume = WornBy(g_wardrobe, guest, slot);
  return costume ? costume_looks::LookFor(*costume) : nullptr;
}

// What to add to the pictures first..last that an animation is being given.
uint32_t NewSmokeMove(uint8_t* base, uint32_t anim, uint32_t first, uint32_t last) {
  const Look* const look = LookIn(Guest(base), REX_LOAD_U32(anim + 8));
  return look ? costume_looks::SmokeMove(first, last, costume_looks::SmokeSetAt(*look, REX_LOAD_U32(kFrameCounter), 1)) : 0;
}

void MovePuff(uint8_t* base, uint32_t anim) {
  const uint32_t slot = REX_LOAD_U32(anim + 8), drawn = REX_LOAD_U32(anim + 16);
  const uint32_t picture = costume_looks::PuffPicture(REX_LOAD_U32(anim + 24), drawn);
  const GuestBytes guest = Guest(base);
  if (picture == drawn || !LookIn(guest, slot)) return;
  ac::CheckHookThread("smoke puff hook", g_puff_site);
  REX_STORE_U32(anim + 16, picture);
  REX_STORE_U32(anim, costume_looks::PictureAt(guest, FileIn(guest, slot), picture));
}

void MoveSheet(uint8_t* base, uint32_t anim) {
  const GuestBytes guest = Guest(base);
  const Look* const look = LookIn(guest, REX_LOAD_U32(anim + 8));
  const uint32_t move = look ? costume_looks::SheetMove(guest, anim, *look, REX_LOAD_U32(kFrameCounter)) : 0;
  if (!move) return;
  ac::CheckHookThread("smoke sheet hook", g_sheet_site);
  for (uint32_t at : {16u, 24u, 28u}) REX_STORE_U32(anim + at, REX_LOAD_U32(anim + at) + move);
}

constexpr uint32_t kStates = 0x83579C28, kDevice = kStates + 60;  // the game's render states, and the device they are for
constexpr uint32_t kBlendConstant = 0x44, kSourceBlend = 0x48, kByConstant = 12;
constexpr uint32_t kRibbonFade = 0x8357A970 + 1328 + 12;  // the fourth word of the constant colour that was sent last

// The blend constant for the ribbon about to be drawn, 0 for one that is drawn as ever. The game has just written whose
// it is into the first trail word (sub_8234C2B8, the only caller).
uint32_t RibbonColour(uint8_t* base) {
  const Look* const look = LookIn(Guest(base), REX_LOAD_U32(ac::kTrailWords[0]));
  if (!look || !look->tint) return 0;
  return costume_looks::TrailColour(costume_looks::RowAt(*look, REX_LOAD_U32(kFrameCounter)), LoadF(base, kRibbonFade));
}

// The ribbon's picture is multiplied by its alpha, in which the shader has put its fade: by the blend constant instead.
void DrawRibbon(PPCContext& ctx, uint8_t* base, uint32_t colour) {
  ac::CheckHookThread("ribbon hook", g_ribbon_site);
  const auto get = [&](auto* getter) {
    uint32_t value = 0;
    CallGame(ctx, [&](PPCContext& c) {
      c.r3.u64 = REX_LOAD_U32(kDevice);
      getter(c, base);
      value = c.r3.u32;
    });
    return value;
  };
  const auto set = [&](uint32_t state, uint32_t value) {
    CallGame(ctx, [&](PPCContext& c) {
      c.r3.u64 = kStates, c.r4.u64 = state, c.r5.u64 = value;
      sub_82766248(c, base);
    });
  };
  const uint32_t constant = get(sub_82756B18), source = get(sub_82756720);
  set(kBlendConstant, colour), set(kSourceBlend, kByConstant);
  __imp__sub_8234C188(ctx, base);
  set(kBlendConstant, constant), set(kSourceBlend, source);
}

// While one object of her body is drawn: her body colour (pixel constant 28 of the device) is the nose's for the nose.
class NoseColour {
 public:
  explicit NoseColour(uint8_t* b) : base_(b) { now = this; }
  ~NoseColour() {
    Hers();
    now = nullptr;
  }
  NoseColour(const NoseColour&) = delete;
  NoseColour& operator=(const NoseColour&) = delete;

  void BeforeMesh(uint32_t mesh) {
    Hers();
    if (!costume_looks::IsNose(Guest(base_), mesh)) return;
    const Look* const rudolph = costume_looks::LookFor(colour_costumes::Slot::kAlphaRudolph);
    if (!rudolph || !rudolph->nose) return;
    ac::CheckHookThread("nose hook", g_nose_site);
    uint8_t* const base = base_;
    const uint32_t device = REX_LOAD_U32(kDevice);
    for (uint32_t k = 0; k < 3; ++k) hers_[k] = REX_LOAD_U32(device + kBodyColour + k * 4);
    changed_ = true;
    Send(std::bit_cast<std::array<uint32_t, 3>>(*rudolph->nose));
  }

  static inline NoseColour* now = nullptr;  // the one in use, by the thread that draws

 private:
  static constexpr uint32_t kBodyColour = 6464, kChanged = 24;  // the constant, and the word that says what is to be sent

  void Hers() {
    if (changed_) Send(hers_);
    changed_ = false;
  }
  void Send(const std::array<uint32_t, 3>& colour) {  // as sub_8245C270 does it
    uint8_t* const base = base_;
    const uint32_t device = REX_LOAD_U32(kDevice);
    for (uint32_t k = 0; k < 3; ++k) REX_STORE_U32(device + kBodyColour + k * 4, colour[k]);
    REX_STORE_U64(device + kChanged, REX_LOAD_U64(device + kChanged) | uint64_t{1} << 56);
  }

  uint8_t* base_;
  std::array<uint32_t, 3> hers_{};
  bool changed_ = false;
};

// While her body and outline are drawn: how the outline's picture is enlarged takes the antlers in. The game works it out
// anew for each fighter, and only what is drawn in this call reads it (sub_8245ACF0, sub_8245C270).
class OutlineZoom {
 public:
  explicit OutlineZoom(uint8_t* b) : base_(b) { now = this; }
  ~OutlineZoom() {
    if (changed_) Put(own_);
    now = nullptr;
  }
  OutlineZoom(const OutlineZoom&) = delete;
  OutlineZoom& operator=(const OutlineZoom&) = delete;

  // After the game's own numbers for this player.
  void AddAntlers(uint32_t player) {
    const GuestBytes guest = Guest(base_);
    const Look* const look = LookIn(guest, ac::SlotForPlayer(guest, player));
    if (!look || !look->nose) return;
    const std::optional<costume_looks::Zoom> zoom = costume_looks::ZoomWithAntlers(guest, player);
    if (!zoom) return;
    ac::CheckHookThread("outline hook", g_outline_site);
    uint8_t* const base = base_;
    for (uint32_t k = 0; k < 4; ++k) own_[k] = REX_LOAD_U32(At(k));
    changed_ = true;
    Put(std::bit_cast<std::array<uint32_t, 4>>(*zoom));
  }

  static inline OutlineZoom* now = nullptr;  // as NoseColour's

 private:
  static uint32_t At(uint32_t k) { return (k < 2 ? costume_looks::kZoomScale : costume_looks::kZoomShift) + k % 2 * 4; }
  void Put(const std::array<uint32_t, 4>& words) {
    uint8_t* const base = base_;
    for (uint32_t k = 0; k < 4; ++k) REX_STORE_U32(At(k), words[k]);
  }

  uint8_t* base_;
  std::array<uint32_t, 4> own_{};
  bool changed_ = false;
};

void InstallLooks() {
  std::string names;
  for (const colour_costumes::SlotDef& d : colour_costumes::Slots()) {
    const Look* const look = costume_looks::LookFor(d.slot);
    const auto at = std::find(g_wardrobe.alpha.begin(), g_wardrobe.alpha.end(), std::optional(d.slot));
    if (!look || !look->cycle || at == g_wardrobe.alpha.end()) continue;
    names += (names.empty() ? "" : ", ") + std::string(d.name) + " = model " + std::to_string(at - g_wardrobe.alpha.begin());
  }
  REXLOG_INFO("[doa4][LOOKS] Alpha-152's looks that change colour: {}", names.empty() ? std::string("none") : names);
  g_looks_installed.store(!names.empty(), std::memory_order_release);
}

}  // namespace

size_t Install(const std::vector<costumes::Applied>& applied, const colour_costumes::Status& status) {
  g_wardrobe = WardrobeOf(applied, status);
  InstallLooks();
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
  Restore(State{});  // her presents too are then put on her back anew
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

REX_HOOK_RAW(sub_82736BA8) {
  if (cm::LooksInstalled()) {
    const uint32_t first = ctx.r4.u32, last = ctx.r5.u32;
    if (const uint32_t move = cm::NewSmokeMove(base, ctx.r3.u32, first, last)) ctx.r4.u64 = first + move, ctx.r5.u64 = last + move;
  }
  __imp__sub_82736BA8(ctx, base);
}

REX_HOOK_RAW(sub_82736968) {
  const uint32_t anim = ctx.r3.u32;
  __imp__sub_82736968(ctx, base);
  if (cm::LooksInstalled()) cm::MovePuff(base, anim);
}

REX_HOOK_RAW(sub_82737318) {
  if (cm::LooksInstalled()) cm::MoveSheet(base, ctx.r3.u32);
  __imp__sub_82737318(ctx, base);
}

REX_HOOK_RAW(sub_8234C188) {
  const uint32_t colour = cm::LooksInstalled() ? cm::RibbonColour(base) : 0;
  if (colour) {
    cm::DrawRibbon(ctx, base, colour);
  } else {
    __imp__sub_8234C188(ctx, base);
  }
}

REX_HOOK_RAW(sub_8245C0A8) {
  if (!cm::LooksInstalled()) {
    __imp__sub_8245C0A8(ctx, base);
    return;
  }
  cm::NoseColour nose(base);
  __imp__sub_8245C0A8(ctx, base);
}

REX_HOOK_RAW(sub_8245BF38) {
  const uint32_t mesh = ctx.r3.u32;
  __imp__sub_8245BF38(ctx, base);
  if (cm::NoseColour::now) cm::NoseColour::now->BeforeMesh(mesh);
}

REX_HOOK_RAW(sub_8245D538) {
  if (!cm::LooksInstalled()) {
    __imp__sub_8245D538(ctx, base);
    return;
  }
  cm::OutlineZoom zoom(base);
  __imp__sub_8245D538(ctx, base);
}

REX_HOOK_RAW(sub_8245C8D0) {
  const uint32_t player = ctx.r3.u32;
  __imp__sub_8245C8D0(ctx, base);
  if (cm::OutlineZoom::now) cm::OutlineZoom::now->AddAntlers(player);
}

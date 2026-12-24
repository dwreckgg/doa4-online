// The hooks of QUIT GAME on MODE SELECT (doa4_mode_select.h). The init's copy is in doa4_mode_select_copies.cpp
// (generated).

#include <atomic>
#include <cstdint>
#include <optional>

#include <xmmintrin.h>

#include <rex/ppc/hook.h>
#include <rex/logging/log_category.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>

#include "doa4_mode_select.h"
#include "generated/default/dead_or_alive_4_funcs.h"
#include "net/np_session.h"

extern "C" {
REX_EXTERN(__imp__sub_8252E058);
REX_EXTERN(__imp__sub_8252F680);
REX_EXTERN(__imp__sub_82388170);
}

namespace {

doa4::GuestBytes GuestOf(uint8_t* base) {
  return doa4::GuestBytes{
      [base](uint32_t a) { return *(const uint8_t*)REX_RAW_ADDR(a); },
      [base](uint32_t a, uint8_t v) { *(uint8_t*)REX_RAW_ADDR(a) = v; },
  };
}

// The game's sound `id` at full volume (sub_82543010(id, f1 = 1.0), as MODE SELECT's own confirm).
void PlaySound(PPCContext& __restrict ctx, uint8_t* base, uint32_t id) {
  ctx.r3.u64 = id;
  ctx.f1.f64 = 1.0;
  sub_82543010(ctx, base);
}

// Opens the quit prompt: the legend "(A) Yes (B) No" in the window's own buffer, then the message window (type 3) with the
// question of the game's string 0x23 in the game's language.
void OpenQuitPrompt(PPCContext& __restrict ctx, uint8_t* base) {
  namespace ms = doa4::mode_select;
  ctx.r3.u64 = 0;
  ctx.r4.u64 = ms::kButtonA;
  ctx.r5.u64 = ms::kYesText;
  ctx.r6.u64 = ms::kButtonB;
  ctx.r7.u64 = ms::kNoText;
  sub_823B2CD0(ctx, base);
  const uint32_t legend = ctx.r3.u32;
  ctx.r3.u64 = ms::kQuitPromptText;
  ctx.r4.u64 = 255;
  sub_82388170(ctx, base);  // through the help hook, which passes the game's ids on
  const uint32_t text = ms::QuestionOf(GuestOf(base), ctx.r3.u32);
  ctx.r3.u64 = ms::kPromptType;
  ctx.r4.u64 = ms::kPromptPriority;
  ctx.r5.u64 = text;
  ctx.r6.u64 = legend;
  ctx.r7.u64 = 0;
  sub_823B26D8(ctx, base);
  ms::OpenPrompt();
}

void CloseQuitPrompt(PPCContext& __restrict ctx, uint8_t* base) {
  ctx.r3.u64 = 0;
  sub_823B29B8(ctx, base);
}

}  // namespace

// MODE SELECT's next scene for the chosen mode (r3 = the screen's state, mode at +12): -1 for any mode above 13, which
// changes nothing. For QUIT GAME the same -1, and outside an online session and a replay (both games of a session run this
// same confirm; neither closes for the other player's press) the quit prompt opens (doa4_mode_select.h).
REX_HOOK_RAW(sub_8252E058) {
  using doa4::mode_select::Action;
  const uint32_t mode = REX_LOAD_U32(ctx.r3.u32 + 12);
  const Action action = doa4::mode_select::ActionFor(mode);
  if (action == Action::kNone) {
    __imp__sub_8252E058(ctx, base);
    return;
  }
  ctx.r3.s64 = -1;
  if (doa4::np::Active() || doa4::np::Replaying()) {
    static std::atomic<int> s_logged{0};
    if (s_logged.fetch_add(1) < 8) REXLOG_INFO("[doa4][MODE] QUIT GAME chosen in an online session or a replay: nothing done");
    return;
  }
  REXLOG_INFO("[doa4][MODE] QUIT GAME chosen on MODE SELECT");
  if (!doa4::mode_select::PromptOpen()) {
    // The caller (sub_8252E198) still reads r6, the chosen mode, after this call (the game's own function leaves it): 4 or
    // 6 there open the online notice, 10 starts a fade to scene -1. The prompt's guest calls change r6 and the other
    // volatile registers (the likely cause of the crash half a second after QUIT GAME, a call to guest address 1), so every
    // register comes back as it was, apart from the -1 in r3.
    const PPCContext saved = ctx;
    const unsigned csr = _mm_getcsr();
    OpenQuitPrompt(ctx, base);
    ctx = saved;
    _mm_setcsr(csr);
    ctx.r3.s64 = -1;
  }
}

// MODE SELECT's input for one pad slot (r5 = 0..3, called for each slot once a frame until one returns non-zero). While the
// quit prompt is up: 0 for every slot (the carousel stays where it is), and on slot 0's call the prompt reads the pads.
// Yes closes the window and asks the app to close the game; No closes the window and MODE SELECT goes on.
REX_HOOK_RAW(sub_8252F680) {
  namespace ms = doa4::mode_select;
  if (!ms::PromptOpen()) {
    __imp__sub_8252F680(ctx, base);
    return;
  }
  if (ctx.r5.u32 == 0) {
    const ms::Answer answer = ms::Poll(GuestOf(base));
    if (answer != ms::Answer::kNone) {
      const PPCContext saved = ctx;  // as above: the caller gets back only r3
      const unsigned csr = _mm_getcsr();
      PlaySound(ctx, base, answer == ms::Answer::kYes ? ms::kYesSound : ms::kNoSound);
      CloseQuitPrompt(ctx, base);
      ctx = saved;
      _mm_setcsr(csr);
      if (answer == ms::Answer::kYes) {
        REXLOG_INFO("[doa4][MODE] QUIT GAME: Yes");
        ms::Run(ms::Action::kQuit);
      } else {
        REXLOG_INFO("[doa4][MODE] QUIT GAME: No");
      }
    }
  }
  ctx.r3.u64 = 0;
}

// The string for an id and a language (r3, r4): the item's help line; every other id is the game's.
REX_HOOK_RAW(sub_82388170) {
  const uint32_t id = ctx.r3.u32;
  if (id != doa4::mode_select::kQuitHelp) {
    __imp__sub_82388170(ctx, base);
    return;
  }
  const std::optional<uint32_t> text = doa4::mode_select::HelpString(GuestOf(base), id, ctx.r4.u32);
  if (!text) {
    __imp__sub_82388170(ctx, base);
    return;
  }
  ctx.r3.u64 = *text;
}

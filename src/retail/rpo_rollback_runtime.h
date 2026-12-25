// Runtime wiring for DOA ONLINE lobby rollback netcode (Option A; dead_or_alive_4_rb only).
// On non-rollback builds (!defined(DOA4_ROLLBACK)), every entry point compiles to a zero-overhead no-op.
#pragma once

#include <cstdint>

struct PPCContext;

namespace doa4::rpo::rollback {

enum class FrameHeadAction : uint8_t {
  kInactive = 0,         // RPO rollback inactive: run normal rp::OnFrame, np::OnFrame, fallback ListFrame
  kNormalLive = 1,       // RPO rollback live frame: run rp::OnFrame and np::OnFrame, skip fallback ListFrame
  kSkipRecordAndRp = 2,  // RPO re-sim or just-loaded rollback frame: skip rp::OnFrame, np::OnFrame, fallback ListFrame
};

struct HudState {
  bool active = false;
  uint8_t window = 0;
  uint8_t recent_depth = 0;
};

#if defined(DOA4_ROLLBACK)

bool Enabled();
uint8_t ConfiguredWindow();
bool Active();
bool ResimActive();
bool GpuDiscardActive();
int64_t CurrentCutKey();
int64_t CurrentSimTickKey();
bool TakeSceneDiscontinuity();
HudState HudSnapshot();

// Called at the very top of sub_824F4498 (before doa4::rp::OnFrame and doa4::np::OnFrame) when !doa4::np::Online().
FrameHeadAction OnFrameHead(::PPCContext& ctx, uint8_t* base);

// Called from sub_8242FA90 before __imp__sub_8242FA90.
// Records incoming remote type-9 data inputs into RollbackEngine.
// If an incoming resend request is answered directly from our 128-tick local history, returns true (caller skips __imp__).
bool OnType9Receive(uint8_t* base, uint32_t pkt_addr, uint32_t from_addr);

// Called in state 3 after DOA4 packs a local input for send_tick itself (frame 0 + delay on consumed == 0, the end of a
// match, or lockstep). A tick this copy sent before keeps the bytes it was sent with (rpo_rollback.h SentInputs).
void OnLocalInputStored(uint8_t* base, uint64_t match_id, uint32_t send_tick);

// Called from sub_8242F6E0 before WaitForOthers / __imp__sub_8242F6E0.
// Returns true if rollback handled this tick (caller skips WaitForOthers and sets skip-store/send per out_skip_store_send).
bool OnMatchStepPre(::PPCContext& ctx, uint8_t* base, bool fight, uint32_t pad_buttons, uint32_t pad_floats_addr,
                    bool* out_skip_store_send, bool* out_is_resim);

// Called from sub_8242F6E0 immediately after __imp__sub_8242F6E0.
void OnMatchStepPost(uint8_t* base, bool is_resim);

#else

inline bool Enabled() { return false; }
inline uint8_t ConfiguredWindow() { return 0; }
inline bool Active() { return false; }
inline bool ResimActive() { return false; }
inline bool GpuDiscardActive() { return false; }
inline int64_t CurrentCutKey() { return -1; }
inline int64_t CurrentSimTickKey() { return -1; }
inline bool TakeSceneDiscontinuity() { return false; }
inline HudState HudSnapshot() { return HudState{}; }
inline FrameHeadAction OnFrameHead(::PPCContext&, uint8_t*) { return FrameHeadAction::kInactive; }
inline bool OnType9Receive(uint8_t*, uint32_t, uint32_t) { return false; }
inline void OnLocalInputStored(uint8_t*, uint64_t, uint32_t) {}
inline bool OnMatchStepPre(::PPCContext&, uint8_t*, bool, uint32_t, uint32_t, bool* out_skip_store_send,
                           bool* out_is_resim) {
  if (out_skip_store_send) *out_skip_store_send = false;
  if (out_is_resim) *out_is_resim = false;
  return false;
}
inline void OnMatchStepPost(uint8_t*, bool) {}

#endif

}  // namespace doa4::rpo::rollback

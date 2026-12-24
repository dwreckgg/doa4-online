// W-frame host-state snapshot ring for online rollback (M1):
// Stores the host-side state that must be restored alongside guest memory on a rollback load
// (clocks, 19 determinism counters, MT seed series, pause-reset pad filter state, D3D decl +
// present/ring1/ring2 counters and ring1 timestamp slots). Pure standard C++ (no Windows or SDK
// headers), host-tested by tests/host/rb_host_ring_host_test.cpp.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "doa4_alpha_trail_state.h"
#include "doa4_costume_moves.h"
#include "doa4_pause_reset.h"
#include "rollback/rb_d3d_shader_state.h"
#include "rollback/rb_rewind.h"

namespace doa4::rb {

inline constexpr size_t kHostSnapCounters = 19;
inline constexpr size_t kHostSnapD3dRing1SlotsBytes = 0x400u;

struct HostSnap {
  uint32_t save_frame = 0;
  int64_t np_frame = -1;
  bool valid = false;
  std::string invalid_why;
  rewind::ClockSnapshot clocks;
  std::array<uint32_t, kHostSnapCounters> counters{};
  std::vector<std::pair<uint32_t, uint32_t>> seeds;
  doa4::pause_reset::Pads pause_reset;
  doa4::alpha_colours::TrailArray alpha_trail{};
  doa4::costume_moves::State moves{};
  uint32_t device = 0;
  uint8_t decl[4] = {};
  uint8_t d3d[20] = {};
  uint8_t d3d_ring1_slots[kHostSnapD3dRing1SlotsBytes] = {};
  D3dShaderState d3d_shader_state{};
};

class HostRing {
 public:
  explicit HostRing(size_t capacity = 10);

  void Push(HostSnap snap);
  const HostSnap* FindByNp(int64_t np_frame) const;
  void PruneAfter(int64_t np_frame);
  void Clear();
  size_t Size() const { return entries_.size(); }

 private:
  size_t capacity_;
  std::vector<HostSnap> entries_;
};

}  // namespace doa4::rb

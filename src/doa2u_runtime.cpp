// Third-party code: DOA2U import patch (2026-11-04), used in DOA4 Online with its authors' permission; see THIRD_PARTY_NOTICES.md.
#include "generated/default/dead_or_alive_4_funcs.h"
#include "doa2u_runtime.h"
#include "net/np_session.h"
#include "retail/rpo_rollback_runtime.h"
#include "rollback/rb_announce.h"
#include "doa2u_bridge.h"
#include "doa2u_surface.h"
#include "doa2u_arm_roll.h"
#include "doa2u_guest_chain.h"
#include "doa2u_guest_accessory.h"
#include "doa2u_guest_effects.h"
#include "doa2u_guest_material.h"
#include "doa2u_grid.h"
#include "doa4_sha256.h"
#include "doa4_doa2u_eyes.h"
#include "doa4_doa2u_neck.h"
#include "doa4_doa2u_arms.h"
#include "doa4_doa2u_portrait.h"
#include <rex/logging/log_category.h>
#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace doa4 {
namespace {
namespace d2=doa2u;
struct Mapping { uint32_t source, target, draw_bone, vertices; std::vector<uint32_t> neighbors; };
struct HeadChainRule {uint32_t source;std::vector<uint8_t> signature;};
struct AccessoryRule {uint32_t source,kind;std::vector<uint8_t> signature;};
struct MaterialRule {uint32_t offset,kind;};
struct Package;
struct Instance {
  std::shared_ptr<const Package> package;
  uint32_t resource=0, generation=0;
  bool ready=false;
  uint64_t writes=0, failures=0;
  std::map<uint32_t,uint64_t> object_calls;
  std::map<uint32_t,uint64_t> chain_calls;
  std::map<uint32_t,uint32_t> chain_frames;
  std::map<uint32_t,uint64_t> grid_calls;
  std::array<d2::Matrix,6> wing_frames{};
  bool wings_ready=false;
  d2::ArmRollFrame arm_roll_frame;
  d2::BoneBank arm_roll_source{};
  uint32_t arm_roll_frame_number=UINT32_MAX;
  uint32_t sec4_checked_ptr=0;
  uint8_t sec4_kind=0;  // 0=unchecked, 1=valid_proxy, 2=extruded_prism, 3=empty
  std::vector<uint32_t> paired_hair_infos;  // Relocated ObjInfo addresses of paired two-layer hair (MAIN + ALT)
  uint32_t visor_tx_base_idx=UINT32_MAX,visor_tx_base_desc=0;
  uint32_t visor_tx_env_idx=UINT32_MAX,visor_tx_env_desc=0;
  std::vector<uint32_t> visor_reflect_submeshes;  // Sorted guest addresses of Ayane C20 visor submeshes using sh=12
};
struct Package {
  std::vector<std::string> names;  // every PackageFiles entry that named this model with these role files
  uint32_t bytes=0;
  std::array<uint8_t,32> hash{};
  std::vector<Mapping> mapping;
  d2::Surface surface;
  d2::ArmRollRules arm_roll;
  std::vector<HeadChainRule> head_chains;
  bool hashed_body_lists=false;
  d2::GridRules grids;
  std::vector<AccessoryRule> accessories;
  std::vector<MaterialRule> materials;
  std::optional<doa2u_eyes::Pivots> eyes;  // DOA4 Online, Task 9: the `eyes` role (D2EYE1), when the entry has one
  std::optional<doa2u_neck::Row> neck;  // DOA2U fix 4: the `neck` role (D2NECK1), when the entry has one
  std::optional<doa2u_arms::ArmPivots> arms;  // DOA2U/DOA3 draw-time 2-bone arm pivots derived from D2SURF w=16
};
std::vector<std::shared_ptr<Package>> packages;
std::mutex registry_mutex;
std::map<uint32_t,std::shared_ptr<Instance>> registry;
struct BoundPropSidecar {
  uint32_t resource = 0;
  bool ready = false;
};
std::vector<doa2u::PropSidecar> prop_sidecars;
std::map<uint32_t,BoundPropSidecar> prop_sidecars_bound;  // model -> bound retail prop sidecar (under registry_mutex)
uint32_t next_generation=0;
uint64_t total_writes=0,total_failures=0,total_bindings=0,total_retirements=0;
std::filesystem::path capture_root;
bool capture_enabled=false;
std::filesystem::path capture_logs;      // SetCaptureLogsFolder; empty: captures off
bool installed=false;                    // InstallPackages has run (at most once per process)
std::atomic<bool> active{false};         // doa2u::Active(): a package loaded; set last in InstallPackages, never cleared
std::set<const Package*> bound_logged;   // packages whose "bound" line was written (under registry_mutex)
struct SubmissionSample {
  uint32_t model,resource,generation,target,frame,calls,vertices,stride,pointer;
  d2::Matrix draw;
};
std::map<uint32_t,SubmissionSample> submission_samples;
std::set<std::filesystem::path> submission_files;
uint64_t head_resets=0,head_steps=0,head_failures=0,head_same_frame_steps=0;
uint64_t grid_writes=0,grid_failures=0;
uint64_t accessory_draws=0,accessory_failures=0;
uint64_t material_bindings=0,material_failures=0;
uint64_t shadow_declaration_bindings=0;
uint64_t reflect_shader_bindings=0,pass_stream_redirects=0;
uint64_t eye_corrections=0,eye_failures=0;  // DOA4 Online, Task 9 (under registry_mutex)
uint64_t eye_morph_sanitizations=0;         // DOA4 Online: DOA2U/DOA3 APA[1] closed-eye req>=100 rewrites
uint64_t eyelash_blend_fixes=0;             // DOA4 Online (issue #63): DOA2U route-5 eyelash blend/pass fixes
uint64_t kasumi_c14_dress_material_fixes=0; // DOA4 Online: Kasumi DOA2U C14 unscaled blue dress ambient/specular fixes
uint64_t paired_hair_alpharef_fixes=0;      // DOA4 Online: paired two-layer DOA2U hair MAIN ALPHAREF fixes
uint64_t ayane_c20_visor_fixes=0;           // DOA4 Online (issue #77): Ayane DOA2U C20 visor reflection fixes
uint64_t ayane_c20_visor_material_fixes=0;  // DOA4 Online (issue #77): Ayane DOA2U C20 visor material fixes
uint64_t ayane_c20_visor_shader_bindings=0; // DOA4 Online (issue #77): Ayane DOA2U C20 sh=12 visor shader binds
// Snapshot of active bound DOA2U resource ranges and paired two-layer hair ObjInfo pointers for Pass-8 draw ordering.
// Rebuilt under registry_mutex -> pass8_sort_mutex on bind/retire; read under pass8_sort_mutex in AdjustPass8SortKeys.
struct Pass8SortState {
  std::vector<std::pair<uint32_t,uint32_t>> ranges;  // [resource, resource + bytes)
  std::vector<uint32_t> paired_hair_infos;           // sorted unique ObjInfo guest addresses
};
std::mutex pass8_sort_mutex;
Pass8SortState pass8_sort_state;
void rebuild_pass8_sort_state_locked() {
  Pass8SortState next;
  for(const auto& [model,inst]:registry) {
    if(!inst || !inst->ready || !inst->package || !inst->resource) continue;
    const uint32_t begin=inst->resource;
    const uint32_t end=begin+inst->package->bytes;
    if(end>begin) next.ranges.emplace_back(begin,end);
    next.paired_hair_infos.insert(next.paired_hair_infos.end(),
                                  inst->paired_hair_infos.begin(),inst->paired_hair_infos.end());
  }
  std::sort(next.paired_hair_infos.begin(),next.paired_hair_infos.end());
  next.paired_hair_infos.erase(std::unique(next.paired_hair_infos.begin(),next.paired_hair_infos.end()),
                               next.paired_hair_infos.end());
  std::lock_guard slock(pass8_sort_mutex);
  pass8_sort_state=std::move(next);
}
// DOA2U fix 4 (Task 4, plan P4-P6): the neck draw window. One Window per player, used only under its neck mutex. APPLY
// and RESTORE take the four neck mutexes together, before registry_mutex (neck outer, registry inner); draw() reads one
// player's window under that player's neck mutex alone, holding no other lock, and releases it before any
// registry_mutex use (fix 4b). The counters are under registry_mutex.
std::array<doa2u_neck::Window,4> neck_windows;
std::array<doa2u_arms::Window,4> arm_windows;  // protected by neck_mutexes[p] (same draw window as neck_windows)
std::array<std::mutex,4> neck_mutexes;
bool neck_off=false;  // DOA4_DOA2U_NECK_OFF=1, read in InstallPackages before the hooks are set (plan P8)
bool arms_off=false;  // DOA4_DOA2U_ARMS_OFF=1, read in InstallPackages before the hooks are set
uint64_t neck_calls=0,neck_corrections=0,neck_model=0,neck_mix=0,neck_tworow=0,neck_table=0,neck_character=0,neck_twoslot=0,neck_idle=0,neck_holder=0,neck_rejections_logged=0;
uint64_t arm_calls=0,arm_corrections=0,arm_model=0,arm_skipped_match=0,arm_table=0,arm_mix=0,arm_holder=0,arm_idle=0;
constexpr uint64_t kNeckProgressEvery=600;  // a progress line each time neck_calls crosses a multiple of this (P6)
#ifdef DOA4_DOA2U_EYE_COUNTERS
// DOA2U fix 4 (plan P7, Task 5; test builds only, CMake option DOA4_DOA2U_EYE_COUNTERS): the eye hook's counters, one
// bucket per player p 0..3 and one `other` (player >= 4: eyes() does not range-check its player before the owner test),
// under registry_mutex. A bucket logs its line on its first call and each time its calls cross a multiple of this.
constexpr uint64_t kEyeCountersEvery=600;
struct EyeBucket { uint64_t calls=0,owner=0,nohold=0,noeyes=0,both=0,corrected=0,failed=0; };
std::array<EyeBucket,5> eye_buckets{};
#endif
std::mutex material_mutex;
std::array<uint32_t,5> material_shaders{};
uint32_t shadow_vertex_shader=0;

void require(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }
uint32_t le32(std::span<const uint8_t> data,size_t at) {
  require(at<=data.size() && data.size()-at>=4,"truncated DOA2U live package");
  return uint32_t(data[at])|uint32_t(data[at+1])<<8|uint32_t(data[at+2])<<16|uint32_t(data[at+3])<<24;
}
d2::Matrix matrix(uint8_t* base,uint32_t address) {
  d2::Matrix result;
  for(size_t i=0;i<16;++i) result[i]=std::bit_cast<float>(REX_LOAD_U32(address+i*4));
  return result;
}
struct ContextGuard {
  PPCContext& context;
  PPCContext saved;
  uint32_t host;
  explicit ContextGuard(PPCContext& c):context(c),saved(c),host(c.fpscr.GetCSR()) {}
  ~ContextGuard() { context=saved; context.fpscr.SetCSR(host); }
};
// DOA4 Online (issue #63): DOA2U's route-5 eyelash materials (0x00288AA0 case 5 -> FUN_00287440) enqueue into
// DOA2U's deferred alpha-blended queue A (DAT_00ea66e4, ALPHABLENDENABLE=1), but the third-party importer's
// doa2u_body_writer only checked `route in (1, 3, 4)` for blending. That left all route-5 eyelash submeshes with
// blend=0, src=SRCALPHA(6), dst=INVSRCALPHA(7), op=ADD(0), alphatest=1, alpharef=2, pass_class=2 (opaque binary
// cutout at alpha>=2, turning wispy lashes into thick solid black clumps). Across all 253 DOA2U recipes and all 86
// DOA3 costumes, this exact render-state signature occurs exclusively on the 440 route-5 eyelash submeshes (0 false
// positives). At model bind time (after sub_8277E158 relocates the XPR2 in place), enable alpha blending and move
// matching submeshes to pass_class=8, recomputing each touched ObjInfo's pass_mask (+0x4C).
uint32_t fix_eyelash_alpha_blend(uint8_t* base,uint32_t resource,uint32_t bytes) {
  if(!resource || bytes<64u || REX_LOAD_U32(resource)!=0x58505232u) return 0u;
  if(REX_LOAD_U32(resource+12u)<3u) return 0u;
  constexpr uint32_t kTagUser=0x55534552u;
  if(REX_LOAD_U32(resource+32u)!=kTagUser || REX_LOAD_U32(resource+48u)!=kTagUser) return 0u;
  const auto in_bounds=[&](uint32_t ptr,uint64_t len)->bool {
    return ptr>=resource && uint64_t(ptr-resource)+len<=uint64_t(bytes);
  };
  const uint32_t user1_off=REX_LOAD_U32(resource+36u),user2_off=REX_LOAD_U32(resource+52u);
  if(uint64_t(user1_off)+48u>bytes || uint64_t(user2_off)+48u>bytes) return 0u;
  const uint32_t user1=resource+user1_off+12u,user2=resource+user2_off+12u;
  const uint32_t obj_count=REX_LOAD_U32(user1+20u),info_count=REX_LOAD_U32(user2+20u);
  if(obj_count==0u || obj_count>256u || obj_count!=info_count) return 0u;
  const uint32_t geo_tbl=REX_LOAD_U32(user1+32u),info_tbl=REX_LOAD_U32(user2+32u);
  if(!in_bounds(geo_tbl,uint64_t(obj_count)*4u) || !in_bounds(info_tbl,uint64_t(info_count)*4u)) return 0u;

  uint32_t patched=0u;
  for(uint32_t oi=0;oi<obj_count;++oi) {
    const uint32_t geo=REX_LOAD_U32(geo_tbl+oi*4u);
    const uint32_t info=REX_LOAD_U32(info_tbl+oi*4u);
    if(!in_bounds(geo,64u) || !in_bounds(info,0x54u)) continue;
    const uint32_t sub_count=REX_LOAD_U32(geo+20u),isub_count=REX_LOAD_U32(info+20u);
    if(sub_count==0u || sub_count>256u || sub_count!=isub_count) continue;
    const uint32_t sub_tbl=REX_LOAD_U32(geo+32u),isub_tbl=REX_LOAD_U32(info+32u);
    if(!in_bounds(sub_tbl,uint64_t(sub_count)*4u) || !in_bounds(isub_tbl,uint64_t(isub_count)*4u)) continue;

    bool obj_patched=false;
    for(uint32_t si=0;si<sub_count;++si) {
      const uint32_t sub=REX_LOAD_U32(sub_tbl+si*4u);
      const uint32_t isub=REX_LOAD_U32(isub_tbl+si*4u);
      if(!in_bounds(sub,0x74u) || !in_bounds(isub,20u)) continue;
      if(REX_LOAD_U32(sub+0x50u)==0u &&
         REX_LOAD_U32(sub+0x54u)==6u &&
         REX_LOAD_U32(sub+0x58u)==7u &&
         REX_LOAD_U32(sub+0x5cu)==0u &&
         REX_LOAD_U32(sub+0x60u)==1u &&
         REX_LOAD_U32(sub+0x64u)==2u &&
         REX_LOAD_U32(isub+8u)==2u) {
        REX_STORE_U32(sub+0x50u,1u);
        REX_STORE_U32(isub+8u,8u);
        obj_patched=true;
        ++patched;
      }
    }
    if(obj_patched) {
      uint32_t pass_mask=0u;
      for(uint32_t si=0;si<isub_count;++si) {
        const uint32_t isub=REX_LOAD_U32(isub_tbl+si*4u);
        if(in_bounds(isub,20u)) pass_mask|=REX_LOAD_U32(isub+8u);
      }
      REX_STORE_U32(info+0x4cu,pass_mask);
    }
  }
  return patched;
}
// DOA4 Online: Kasumi's DOA2U C14 (kas15/35/55/75) white dress under the pink/red sheer corset uses neutral white
// textures, but DOA2U's kas15.cat opcode-3 material override sets strong blue-biased ambient [0.5, 0.5, 0.7] and broad
// blue specular [0.32, 0.326, 0.826] (pow=20). The importer halved diffuse ([1.4, 1.5, 1.5] -> [0.7, 0.75, 0.75]) for
// DOA4's brighter lighting without scaling or neutralizing ambient/specular, turning the white dress strongly blue.
// Across all 279 DOA2U/DOA3 .tpr files this exact material signature occurs exclusively on kas15/35/55/75's 20 white
// dress submeshes (0 false positives). Neutralize ambient/diffuse/specular in place at bind time (sub+0x20 is
// self-relative to sub, matching sub_827831A0).
uint32_t fix_kasumi_c14_white_dress_material(uint8_t* base,uint32_t resource,uint32_t bytes) {
  if(!resource || bytes<64u || REX_LOAD_U32(resource)!=0x58505232u) return 0u;
  if(REX_LOAD_U32(resource+12u)<3u) return 0u;
  constexpr uint32_t kTagUser=0x55534552u;
  if(REX_LOAD_U32(resource+32u)!=kTagUser) return 0u;
  const auto in_bounds=[&](uint32_t ptr,uint64_t len)->bool {
    return ptr>=resource && uint64_t(ptr-resource)+len<=uint64_t(bytes);
  };
  const uint32_t user1_off=REX_LOAD_U32(resource+36u);
  if(uint64_t(user1_off)+48u>bytes) return 0u;
  const uint32_t user1=resource+user1_off+12u;
  const uint32_t obj_count=REX_LOAD_U32(user1+20u);
  if(obj_count==0u || obj_count>256u) return 0u;
  const uint32_t geo_tbl=REX_LOAD_U32(user1+32u);
  if(!in_bounds(geo_tbl,uint64_t(obj_count)*4u)) return 0u;

  const auto load_f32=[&](uint32_t addr)->float { return std::bit_cast<float>(REX_LOAD_U32(addr)); };
  const auto store_f32=[&](uint32_t addr,float v) { REX_STORE_U32(addr,std::bit_cast<uint32_t>(v)); };
  const auto approx=[](float a,float b,float eps)->bool { return std::fabs(a-b)<eps; };

  uint32_t patched=0u;
  for(uint32_t oi=0;oi<obj_count;++oi) {
    const uint32_t geo=REX_LOAD_U32(geo_tbl+oi*4u);
    if(!in_bounds(geo,64u)) continue;
    const uint32_t sub_count=REX_LOAD_U32(geo+20u);
    if(sub_count==0u || sub_count>256u) continue;
    const uint32_t sub_tbl=REX_LOAD_U32(geo+32u);
    if(!in_bounds(sub_tbl,uint64_t(sub_count)*4u)) continue;
    for(uint32_t si=0;si<sub_count;++si) {
      const uint32_t sub=REX_LOAD_U32(sub_tbl+si*4u);
      if(!in_bounds(sub,0x74u)) continue;
      const uint32_t mat_rel=REX_LOAD_U32(sub+0x20u);
      if(!mat_rel) continue;
      const uint32_t mat=sub+mat_rel;
      if(!in_bounds(mat,52u)) continue;
      const float ar=load_f32(mat+0x00u),ag=load_f32(mat+0x04u),ab=load_f32(mat+0x08u);
      const float dr=load_f32(mat+0x10u),dg=load_f32(mat+0x14u),db=load_f32(mat+0x18u);
      const float sr=load_f32(mat+0x20u),sg=load_f32(mat+0x24u),sb=load_f32(mat+0x28u);
      const float pw=load_f32(mat+0x30u);
      if(approx(ar,0.5f,0.01f) && approx(ag,0.5f,0.01f) && approx(ab,0.7f,0.01f) &&
         approx(dr,0.7f,0.01f) && approx(dg,0.75f,0.01f) && approx(db,0.75f,0.01f) &&
         approx(sr,0.32f,0.01f) && approx(sg,0.326f,0.01f) && approx(sb,0.826f,0.01f) &&
         approx(pw,20.0f,0.1f)) {
        store_f32(mat+0x00u,0.90f); store_f32(mat+0x04u,0.90f); store_f32(mat+0x08u,0.90f);
        store_f32(mat+0x10u,0.65f); store_f32(mat+0x14u,0.65f); store_f32(mat+0x18u,0.65f);
        store_f32(mat+0x20u,0.18f); store_f32(mat+0x24u,0.18f); store_f32(mat+0x28u,0.18f);
        ++patched;
      }
    }
  }
  return patched;
}
// DOA4 Online: DOA2U two-layer hair pairs draw MAIN (zwrite=1) followed by ALT (zwrite=0) with identical geometry,
// textures, and sort center. Because the importer set ALPHAREF=2 (0.8% opacity) on MAIN, every wispy hair-tip pixel
// writes hair depth to the Z-buffer, punching jagged cutouts through any sheer cloth (like Kasumi C14's pink/red
// corset) or overlapping hair cards behind it, and double-blending semi-transparent fringe. Raising MAIN's ALPHAREF to
// 192 (75% opacity; safe across all 38 paired DOA2U models including tin09 whose max alpha is 204) keeps solid hair
// self-depth sorting intact while letting ALT blend wispy tips once cleanly. Also collects both MAIN and ALT ObjInfo
// addresses so Pass-8 sorting keeps paired hair drawing after the same fighter's nearby body sheer clothing.
uint32_t fix_paired_hair_alpha_ref(uint8_t* base,uint32_t resource,uint32_t bytes,
                                   std::vector<uint32_t>& out_paired_infos) {
  out_paired_infos.clear();
  if(!resource || bytes<64u || REX_LOAD_U32(resource)!=0x58505232u) return 0u;
  if(REX_LOAD_U32(resource+12u)<3u) return 0u;
  constexpr uint32_t kTagUser=0x55534552u;
  if(REX_LOAD_U32(resource+32u)!=kTagUser || REX_LOAD_U32(resource+48u)!=kTagUser) return 0u;
  const auto in_bounds=[&](uint32_t ptr,uint64_t len)->bool {
    return ptr>=resource && uint64_t(ptr-resource)+len<=uint64_t(bytes);
  };
  const uint32_t user1_off=REX_LOAD_U32(resource+36u),user2_off=REX_LOAD_U32(resource+52u);
  if(uint64_t(user1_off)+48u>bytes || uint64_t(user2_off)+48u>bytes) return 0u;
  const uint32_t user1=resource+user1_off+12u,user2=resource+user2_off+12u;
  const uint32_t obj_count=REX_LOAD_U32(user1+20u),info_count=REX_LOAD_U32(user2+20u);
  if(obj_count==0u || obj_count>256u || obj_count!=info_count) return 0u;
  const uint32_t geo_tbl=REX_LOAD_U32(user1+32u),info_tbl=REX_LOAD_U32(user2+32u);
  if(!in_bounds(geo_tbl,uint64_t(obj_count)*4u) || !in_bounds(info_tbl,uint64_t(info_count)*4u)) return 0u;

  struct SubEntry { uint32_t sub; int32_t tex; uint32_t cull; };
  struct ObjPass8 {
    uint32_t info=0;
    std::array<float,3> center{};
    bool valid=false;
    std::vector<SubEntry> zw1,zw0;
  };
  std::vector<ObjPass8> objs(obj_count);
  for(uint32_t oi=0;oi<obj_count;++oi) {
    const uint32_t geo=REX_LOAD_U32(geo_tbl+oi*4u);
    const uint32_t info=REX_LOAD_U32(info_tbl+oi*4u);
    if(!in_bounds(geo,64u) || !in_bounds(info,0x70u)) continue;
    const uint32_t sub_count=REX_LOAD_U32(geo+20u),isub_count=REX_LOAD_U32(info+20u);
    if(sub_count==0u || sub_count>256u || sub_count!=isub_count) continue;
    const uint32_t sub_tbl=REX_LOAD_U32(geo+32u),isub_tbl=REX_LOAD_U32(info+32u);
    if(!in_bounds(sub_tbl,uint64_t(sub_count)*4u) || !in_bounds(isub_tbl,uint64_t(isub_count)*4u)) continue;
    auto& o=objs[oi];
    o.info=info;
    for(unsigned k=0;k<3;++k) o.center[k]=std::bit_cast<float>(REX_LOAD_U32(info+0x60u+k*4u));
    o.valid=true;
    for(uint32_t si=0;si<sub_count;++si) {
      const uint32_t sub=REX_LOAD_U32(sub_tbl+si*4u);
      const uint32_t isub=REX_LOAD_U32(isub_tbl+si*4u);
      if(!in_bounds(sub,0x74u) || !in_bounds(isub,20u)) continue;
      if(REX_LOAD_U32(isub+8u)!=8u) continue;
      if(REX_LOAD_U32(sub+0x50u)!=1u || REX_LOAD_U32(sub+0x54u)!=6u || REX_LOAD_U32(sub+0x58u)!=7u ||
         REX_LOAD_U32(sub+0x5cu)!=0u || REX_LOAD_U32(sub+0x60u)!=1u || REX_LOAD_U32(sub+0x64u)>2u) continue;
      const uint32_t zw=REX_LOAD_U32(sub+0x68u);
      if(zw>1u) continue;
      int32_t tex=-1;
      const uint32_t tex_rel=REX_LOAD_U32(sub+0x1cu);
      if(tex_rel && in_bounds(sub+tex_rel,12u)) tex=int32_t(REX_LOAD_U32(sub+tex_rel+8u));
      const uint32_t cull=REX_LOAD_U32(sub+0x6cu);
      (zw==1u?o.zw1:o.zw0).push_back({sub,tex,cull});
    }
  }
  const auto same_sig=[](const std::vector<SubEntry>& a,const std::vector<SubEntry>& b)->bool {
    if(a.size()!=b.size() || a.empty()) return false;
    for(size_t i=0;i<a.size();++i) if(a[i].tex!=b[i].tex || a[i].cull!=b[i].cull) return false;
    return true;
  };
  const auto same_center=[](const std::array<float,3>& a,const std::array<float,3>& b)->bool {
    return std::fabs(a[0]-b[0])<1e-4f && std::fabs(a[1]-b[1])<1e-4f && std::fabs(a[2]-b[2])<1e-4f;
  };
  uint32_t patched=0u;
  std::vector<bool> patched_obj(obj_count,false);
  std::vector<bool> paired_obj(obj_count,false);
  for(uint32_t a=0;a<obj_count;++a) {
    if(!objs[a].valid || objs[a].zw1.empty()) continue;
    for(uint32_t b=0;b<obj_count;++b) {
      if(b==a || !objs[b].valid || objs[b].zw0.empty()) continue;
      if(!same_center(objs[a].center,objs[b].center)) continue;
      if(!same_sig(objs[a].zw1,objs[b].zw0)) continue;
      if(!patched_obj[a]) {
        for(const auto& s:objs[a].zw1) {
          REX_STORE_U32(s.sub+0x64u,192u);
          ++patched;
        }
        patched_obj[a]=true;
      }
      paired_obj[a]=true;
      paired_obj[b]=true;
    }
  }
  for(uint32_t oi=0;oi<obj_count;++oi) {
    if(paired_obj[oi]) out_paired_infos.push_back(objs[oi].info);
  }
  return patched;
}
// DOA4 Online (issue #77): Ayane's DOA2U Costume 20 (aya18) originally rendered live stage reflections into its helmet
// visor and forearm strips via OG Xbox .cat opcode 13 (overwriting src_tex[19] each frame using src_tex[22] as a 64 KB
// D24S8 scratch depth buffer). Team Ninja baked a placeholder DOA2U Beach stage image into src_tex[19] (TX2D[16] in
// aya18-ed.tpr) and a dummy texture into src_tex[22] (TX2D[19]). Because DOA4 has no DOA2U opcode 13 handler and the
// importer emitted plain sh=2 diffuse submeshes referencing only TX2D[16], the Beach image stayed visible on her
// helmet visor. At bind time:
// 1. Before sub_8277E158 marks payload read-only, match TX2D[16] and TX2D[19] by exact SHA-256 of their 128x128 RGBA8
//    payloads and procedurally paint a cool metallic titanium visor base (TX2D[16]) and a neutral studio-chrome sphere
//    reflection map (TX2D[19]).
// 2. After sub_8277E158 relocates the XPR2 header, place a shared 128-byte 2-stage texture table into the zeroed header
//    padding gap, promote the 6 visor/forearm sh=2 submeshes to 2 stages with sub+0x3C=1 (sphere-map RefMode=0, matching
//    retail DOA4 aya05.tpr) while keeping sub+0x30=2 so planar floor/glass reflections still route through 32-byte
//    reflect_sh1, and bind declaration-based sh12_VS + sh12_PS in material() during normal color passes.
// 3. Neutralize the visor material (amb=0.5, diff=0.25, spec=6.9/6.9/5.92, pow=10) to DOA4 aya05's visor values
//    (amb=1.0, diff=0.5, spec=1.99, pow=5.0) both after bind and after model_init (CAT 0x01000400 material restore).
constexpr std::array<uint8_t,32> kAya18BeachPlaceholderHash={
    0x16,0xde,0x6f,0x76,0x48,0xb2,0xf1,0xa4,0xf0,0xbe,0x3b,0x9d,0x45,0x53,0x32,0x08,
    0x77,0x5b,0xdd,0x2a,0x5b,0xd3,0x8d,0xe3,0x49,0xc2,0xf1,0xf6,0xf0,0x86,0x45,0xad};
constexpr std::array<uint8_t,32> kAya18DepthPlaceholderHash={
    0x29,0x8e,0x18,0x39,0x44,0x5a,0x88,0xd9,0x11,0x72,0xb9,0x0c,0x67,0xfb,0xa3,0xe9,
    0xa4,0xf2,0x96,0x97,0xbc,0x3f,0x6e,0x91,0xf3,0x11,0x22,0x15,0x32,0x6c,0xdc,0x15};
std::array<uint8_t,32> ayane_c20_visor_base_hash=kAya18BeachPlaceholderHash;
std::array<uint8_t,32> ayane_c20_visor_env_hash=kAya18DepthPlaceholderHash;

uint8_t clamp_u8(float v) {
  if(v<=0.0f) return 0u;
  if(v>=255.0f) return 255u;
  return uint8_t(v+0.5f);
}
void paint_ayane_c20_visor_base_rgba(uint8_t* rgba) {
  constexpr float kPi=3.14159265358979323846f;
  for(uint32_t y=0;y<128u;++y) {
    const float v=(float(y)+0.5f)/128.0f;
    const float band=std::exp(-((v-0.48f)/0.24f)*((v-0.48f)/0.24f));
    for(uint32_t x=0;x<128u;++x) {
      const float u=(float(x)+0.5f)/128.0f;
      const float sheen=0.04f*std::cos((u-0.5f)*kPi);
      const float lum=0.42f-0.10f*band+0.05f*(1.0f-v)+sheen;
      uint8_t* px=rgba+(y*128u+x)*4u;
      px[0]=clamp_u8(lum*0.90f*255.0f);
      px[1]=clamp_u8(lum*0.93f*255.0f);
      px[2]=clamp_u8(lum*1.06f*255.0f);
      px[3]=255u;
    }
  }
}
void paint_ayane_c20_visor_env_rgba(uint8_t* rgba) {
  constexpr float kTwoPi=6.28318530717958647692f;
  auto smoothstep=[](float e0,float e1,float x)->float {
    const float t=std::clamp((x-e0)/(e1-e0),0.0f,1.0f);
    return t*t*(3.0f-2.0f*t);
  };
  for(uint32_t y=0;y<128u;++y) {
    const float v=(float(y)+0.5f)/128.0f;
    // Upper studio dome (v < 0.50), crisp dark chrome horizon band (~0.52), cool slate lower bounce (v > 0.56).
    const float upper=1.0f-smoothstep(0.42f,0.53f,v);
    const float lower=smoothstep(0.51f,0.62f,v);
    const float horizon_dip=std::exp(-((v-0.525f)/0.048f)*((v-0.525f)/0.048f));
    const float horizon_rim=std::exp(-((v-0.445f)/0.065f)*((v-0.445f)/0.065f));
    for(uint32_t x=0;x<128u;++x) {
      const float u=(float(x)+0.5f)/128.0f;
      const float dx1=(u-0.32f)/0.14f,dy1=(v-0.25f)/0.16f;
      const float lobe1=std::exp(-(dx1*dx1+dy1*dy1));
      const float dx2=(u-0.74f)/0.13f,dy2=(v-0.28f)/0.15f;
      const float lobe2=std::exp(-(dx2*dx2+dy2*dy2));
      const float diag=0.05f*std::sin((u*1.25f+v*0.65f)*kTwoPi);
      float lum=upper*(0.64f+0.12f*(1.0f-v)+0.24f*lobe1+0.20f*lobe2+0.14f*horizon_rim)
                +lower*(0.40f+0.07f*(v-0.52f)+diag)
                -0.22f*horizon_dip;
      lum=std::clamp(lum,0.14f,0.96f);
      const float alpha=std::clamp(0.24f+0.44f*lum+0.08f*(lobe1+lobe2),0.20f,0.72f);
      uint8_t* px=rgba+(y*128u+x)*4u;
      px[0]=clamp_u8(lum*0.95f*255.0f);
      px[1]=clamp_u8(lum*0.97f*255.0f);
      px[2]=clamp_u8(std::min(1.0f,lum*1.03f)*255.0f);
      px[3]=clamp_u8(alpha*255.0f);
    }
  }
}
bool prepare_ayane_c20_visor_textures(uint8_t* base,uint32_t resource,uint32_t bytes,Instance& inst) {
  if(!resource || bytes<64u || REX_LOAD_U32(resource)!=0x58505232u) return false;
  const uint32_t hdr_sz=REX_LOAD_U32(resource+4u);
  const uint32_t payload=12u+hdr_sz;
  if(payload<32u || payload>bytes) return false;
  const uint32_t res_cnt=REX_LOAD_U32(resource+12u);
  if(res_cnt==0u || res_cnt>4096u || uint64_t(16u)+uint64_t(res_cnt)*16u>payload) return false;

  constexpr uint32_t kTagTx2d=0x54583244u;
  constexpr uint32_t kTexBytes=128u*128u*4u;
  uint32_t tx_idx=0u;
  uint32_t base_idx=UINT32_MAX,base_desc=0u,base_px=0u;
  uint32_t env_idx=UINT32_MAX,env_desc=0u,env_px=0u;
  for(uint32_t i=0u;i<res_cnt;++i) {
    const uint32_t ent=resource+16u+i*16u;
    if(REX_LOAD_U32(ent)!=kTagTx2d) continue;
    const uint32_t cur_tx=tx_idx++;
    const uint32_t off=REX_LOAD_U32(ent+4u),sz=REX_LOAD_U32(ent+8u);
    if(sz<40u || uint64_t(12u)+off+40u>payload) continue;
    const uint32_t desc=resource+12u+off;
    const uint32_t w4=REX_LOAD_U32(desc+16u);
    const uint32_t w5=REX_LOAD_U32(desc+20u);
    const uint32_t w6=REX_LOAD_U32(desc+24u);
    const uint32_t w8=REX_LOAD_U32(desc+32u);
    const uint32_t tiled=(w4>>31)&1u;
    const uint32_t pitch_texels=((w4>>22)&0x1ffu)*32u;
    const uint32_t fmt=w5&0x3fu;
    const uint32_t width=(w6&0x1fffu)+1u;
    const uint32_t height=((w6>>13)&0x1fffu)+1u;
    if(tiled!=0u || pitch_texels!=128u || fmt!=6u || width!=128u || height!=128u || w8!=0u) continue;
    const uint32_t data_off=w5&0xfffff000u;
    if(uint64_t(payload)+data_off+kTexBytes>bytes) continue;
    const uint32_t px_addr=resource+payload+data_off;
    const auto digest=Sha256(std::span<const uint8_t>(REX_RAW_ADDR(px_addr),kTexBytes));
    if(base_desc==0u && digest==ayane_c20_visor_base_hash) {
      base_idx=cur_tx; base_desc=desc; base_px=px_addr;
    } else if(env_desc==0u && digest==ayane_c20_visor_env_hash) {
      env_idx=cur_tx; env_desc=desc; env_px=px_addr;
    }
  }
  if(base_desc==0u) return false;
  paint_ayane_c20_visor_base_rgba(REX_RAW_ADDR(base_px));
  inst.visor_tx_base_idx=base_idx;
  inst.visor_tx_base_desc=base_desc;
  if(env_desc!=0u) {
    paint_ayane_c20_visor_env_rgba(REX_RAW_ADDR(env_px));
    inst.visor_tx_env_idx=env_idx;
    inst.visor_tx_env_desc=env_desc;
  }
  return true;
}
uint32_t fix_ayane_c20_visor_material(uint8_t* base,uint32_t resource,uint32_t bytes) {
  if(!resource || bytes<64u || REX_LOAD_U32(resource)!=0x58505232u) return 0u;
  if(REX_LOAD_U32(resource+12u)<3u) return 0u;
  constexpr uint32_t kTagUser=0x55534552u;
  if(REX_LOAD_U32(resource+32u)!=kTagUser) return 0u;
  const auto in_bounds=[&](uint32_t ptr,uint64_t len)->bool {
    return ptr>=resource && uint64_t(ptr-resource)+len<=uint64_t(bytes);
  };
  const uint32_t user1_off=REX_LOAD_U32(resource+36u);
  if(uint64_t(user1_off)+48u>bytes) return 0u;
  const uint32_t user1=resource+user1_off+12u;
  const uint32_t obj_count=REX_LOAD_U32(user1+20u);
  if(obj_count==0u || obj_count>256u) return 0u;
  const uint32_t geo_tbl=REX_LOAD_U32(user1+32u);
  if(!in_bounds(geo_tbl,uint64_t(obj_count)*4u)) return 0u;

  const auto load_f32=[&](uint32_t addr)->float { return std::bit_cast<float>(REX_LOAD_U32(addr)); };
  const auto store_f32=[&](uint32_t addr,float v) { REX_STORE_U32(addr,std::bit_cast<uint32_t>(v)); };
  const auto approx=[](float a,float b,float eps)->bool { return std::fabs(a-b)<eps; };

  uint32_t patched=0u;
  for(uint32_t oi=0u;oi<obj_count;++oi) {
    const uint32_t geo=REX_LOAD_U32(geo_tbl+oi*4u);
    if(!in_bounds(geo,64u)) continue;
    const uint32_t sub_count=REX_LOAD_U32(geo+20u);
    if(sub_count==0u || sub_count>256u) continue;
    const uint32_t sub_tbl=REX_LOAD_U32(geo+32u);
    if(!in_bounds(sub_tbl,uint64_t(sub_count)*4u)) continue;
    for(uint32_t si=0u;si<sub_count;++si) {
      const uint32_t sub=REX_LOAD_U32(sub_tbl+si*4u);
      if(!in_bounds(sub,0x74u)) continue;
      const uint32_t mat_rel=REX_LOAD_U32(sub+0x20u);
      if(!mat_rel) continue;
      const uint32_t mat=sub+mat_rel;
      if(!in_bounds(mat,52u)) continue;
      const float ar=load_f32(mat+0x00u),ag=load_f32(mat+0x04u),ab=load_f32(mat+0x08u);
      const float dr=load_f32(mat+0x10u),dg=load_f32(mat+0x14u),db=load_f32(mat+0x18u);
      const float sr=load_f32(mat+0x20u),sg=load_f32(mat+0x24u),sb=load_f32(mat+0x28u);
      const float pw=load_f32(mat+0x30u);
      if(approx(ar,0.5f,0.01f) && approx(ag,0.5f,0.01f) && approx(ab,0.5f,0.01f) &&
         approx(dr,0.25f,0.01f) && approx(dg,0.25f,0.01f) && approx(db,0.25f,0.01f) &&
         approx(sr,6.9f,0.05f) && approx(sg,6.9f,0.05f) && approx(sb,5.92f,0.05f) &&
         approx(pw,10.0f,0.1f)) {
        store_f32(mat+0x00u,1.0f); store_f32(mat+0x04u,1.0f); store_f32(mat+0x08u,1.0f);
        store_f32(mat+0x10u,0.5f); store_f32(mat+0x14u,0.5f); store_f32(mat+0x18u,0.5f);
        store_f32(mat+0x20u,1.99f); store_f32(mat+0x24u,1.99f); store_f32(mat+0x28u,1.99f);
        store_f32(mat+0x30u,5.0f);
        ++patched;
      }
    }
  }
  return patched;
}
uint32_t fix_ayane_c20_visor_reflection(uint8_t* base,uint32_t resource,uint32_t bytes,Instance& inst) {
  inst.visor_reflect_submeshes.clear();
  if(!inst.visor_tx_base_desc || !inst.visor_tx_env_desc) return 0u;
  if(!resource || bytes<64u || REX_LOAD_U32(resource)!=0x58505232u) return 0u;
  const uint32_t hdr_sz=REX_LOAD_U32(resource+4u);
  const uint32_t payload=12u+hdr_sz;
  if(payload<64u || payload>bytes) return 0u;
  const uint32_t res_cnt=REX_LOAD_U32(resource+12u);
  if(res_cnt<3u || res_cnt>4096u || uint64_t(16u)+uint64_t(res_cnt)*16u>payload) return 0u;
  constexpr uint32_t kTagUser=0x55534552u;
  if(REX_LOAD_U32(resource+32u)!=kTagUser) return 0u;

  uint64_t max_res_end=16u+uint64_t(res_cnt)*16u;
  for(uint32_t i=0u;i<res_cnt;++i) {
    const uint32_t ent=resource+16u+i*16u;
    const uint32_t off=REX_LOAD_U32(ent+4u),sz=REX_LOAD_U32(ent+8u),name_off=REX_LOAD_U32(ent+12u);
    const uint64_t end=12u+uint64_t(off)+uint64_t(sz);
    if(end<=payload && end>max_res_end) max_res_end=end;
    if(name_off && 12u+uint64_t(name_off)<payload) {
      uint64_t p=12u+uint64_t(name_off);
      while(p<payload && REX_LOAD_U8(resource+uint32_t(p))!=0u) ++p;
      if(p<payload && p+1u>max_res_end) max_res_end=p+1u;
    }
  }
  const uint64_t slot_off=(max_res_end+15u)&~uint64_t(15u);
  if(slot_off+128u>payload) return 0u;
  const uint32_t stage_table=resource+uint32_t(slot_off);
  const uint8_t* raw_slot=REX_RAW_ADDR(stage_table);
  for(uint32_t b=0u;b<128u;++b) {
    if(raw_slot[b]!=0u) return 0u;
  }

  const auto in_bounds=[&](uint32_t ptr,uint64_t len)->bool {
    return ptr>=resource && uint64_t(ptr-resource)+len<=uint64_t(bytes);
  };
  const uint32_t user1_off=REX_LOAD_U32(resource+36u);
  if(uint64_t(user1_off)+48u>bytes) return 0u;
  const uint32_t user1=resource+user1_off+12u;
  const uint32_t obj_count=REX_LOAD_U32(user1+20u);
  if(obj_count==0u || obj_count>256u) return 0u;
  const uint32_t geo_tbl=REX_LOAD_U32(user1+32u);
  if(!in_bounds(geo_tbl,uint64_t(obj_count)*4u)) return 0u;

  std::vector<uint32_t> targets;
  uint32_t template_stage0=0u;
  for(uint32_t oi=0u;oi<obj_count;++oi) {
    const uint32_t geo=REX_LOAD_U32(geo_tbl+oi*4u);
    if(!in_bounds(geo,64u)) continue;
    const uint32_t sub_count=REX_LOAD_U32(geo+20u);
    if(sub_count==0u || sub_count>256u) continue;
    const uint32_t sub_tbl=REX_LOAD_U32(geo+32u);
    if(!in_bounds(sub_tbl,uint64_t(sub_count)*4u)) continue;
    for(uint32_t si=0u;si<sub_count;++si) {
      const uint32_t sub=REX_LOAD_U32(sub_tbl+si*4u);
      if(!in_bounds(sub,0x74u) || sub>=stage_table) continue;
      if(REX_LOAD_U32(sub+0x30u)!=2u || REX_LOAD_U32(sub+0x18u)!=1u) continue;
      const uint32_t tex_rel=REX_LOAD_U32(sub+0x1cu);
      if(!tex_rel) continue;
      const uint32_t st0=sub+tex_rel;
      if(!in_bounds(st0,0x40u)) continue;
      if(REX_LOAD_U32(st0+0x08u)!=inst.visor_tx_base_idx) continue;
      const uint32_t st0_desc=REX_LOAD_U32(st0+0x0cu);
      if(st0_desc!=0u && st0_desc!=inst.visor_tx_base_desc) continue;
      if(!template_stage0) template_stage0=st0;
      targets.push_back(sub);
    }
  }
  if(targets.empty() || !template_stage0) return 0u;

  // Populate shared 2-stage texture table matching retail DOA4 aya05.tpr (stage 0 = metallic base, stage 1 = sphere env).
  for(uint32_t w=0u;w<16u;++w) {
    const uint32_t val=REX_LOAD_U32(template_stage0+w*4u);
    REX_STORE_U32(stage_table+w*4u,val);
    REX_STORE_U32(stage_table+0x40u+w*4u,val);
  }
  if(REX_LOAD_U32(stage_table+0x0cu)==0u) REX_STORE_U32(stage_table+0x0cu,inst.visor_tx_base_desc);
  REX_STORE_U32(stage_table+0x40u+0x00u,1u);
  REX_STORE_U32(stage_table+0x40u+0x04u,5u);
  REX_STORE_U32(stage_table+0x40u+0x08u,inst.visor_tx_env_idx);
  REX_STORE_U32(stage_table+0x40u+0x0cu,inst.visor_tx_env_desc);

  for(const uint32_t sub:targets) {
    REX_STORE_U32(sub+0x18u,2u);
    REX_STORE_U32(sub+0x1cu,stage_table-sub);
    REX_STORE_U32(sub+0x3cu,1u);
  }
  std::sort(targets.begin(),targets.end());
  targets.erase(std::unique(targets.begin(),targets.end()),targets.end());
  inst.visor_reflect_submeshes=std::move(targets);
  return uint32_t(inst.visor_reflect_submeshes.size());
}
void binding(PPCContext& ctx,uint8_t* base,uint32_t object,uint32_t resource,bool begin) {
  try {
    if(begin) {
      { std::lock_guard lock(registry_mutex); if(registry.erase(object)) rebuild_pass8_sort_state_locked(); prop_sidecars_bound.erase(object); }
      if(!resource || REX_LOAD_U32(resource)!=0x58505232) return;
      const uint64_t size=uint64_t(REX_LOAD_U32(resource+4))+12+REX_LOAD_U32(resource+8);
      const bool match_pkg=std::any_of(packages.begin(),packages.end(),[&](const auto& p){return size==p->bytes;});
      const bool match_prop=std::any_of(prop_sidecars.begin(),prop_sidecars.end(),[&](const auto& s){return size==s.bytes;});
      if(!match_pkg && !match_prop) return;
      const auto actual=Sha256(std::span<const uint8_t>(REX_RAW_ADDR(resource),size_t(size)));
      if(match_pkg) {
        const auto selected=std::find_if(packages.begin(),packages.end(),[&](const auto& p){return size==p->bytes && actual==p->hash;});
        if(selected!=packages.end()) {
          auto instance=std::make_shared<Instance>(); instance->resource=resource;
          instance->package=*selected;
          prepare_ayane_c20_visor_textures(base,resource,(*selected)->bytes,*instance);
          std::lock_guard lock(registry_mutex);
          instance->generation=++next_generation; registry[object]=instance;
          return;
        }
      }
      if(match_prop) {
        const auto selected=std::find_if(prop_sidecars.begin(),prop_sidecars.end(),[&](const auto& s){return size==s.bytes && actual==s.hash;});
        if(selected!=prop_sidecars.end()) {
          std::lock_guard lock(registry_mutex);
          prop_sidecars_bound[object]=BoundPropSidecar{resource,false};
        }
      }
    } else {
      std::lock_guard lock(registry_mutex);
      const auto found=registry.find(object);
      if(found==registry.end()) {
        const auto pfound=prop_sidecars_bound.find(object);
        if(pfound==prop_sidecars_bound.end()) return;
        if(ctx.r3.u32!=1 || REX_LOAD_U32(object)!=resource) { prop_sidecars_bound.erase(pfound); return; }
        pfound->second.ready=true;
        return;
      }
      if(ctx.r3.u32!=1 || REX_LOAD_U32(object)!=resource) { registry.erase(found); return; }
      // Run paired-hair detection BEFORE fix_eyelash_alpha_blend: eyelash submeshes live on OBJ 0 alongside paired
      // hair, and moving them into Pass 8 first would add extra zw=1 Pass-8 submeshes to OBJ 0 that OBJ 31 lacks.
      const uint32_t hair_ar_fixed=fix_paired_hair_alpha_ref(
          base,resource,found->second->package->bytes,found->second->paired_hair_infos);
      paired_hair_alpharef_fixes+=hair_ar_fixed;
      const uint32_t eyelash_fixed=fix_eyelash_alpha_blend(base,resource,found->second->package->bytes);
      eyelash_blend_fixes+=eyelash_fixed;
      const uint32_t dress_mat_fixed=fix_kasumi_c14_white_dress_material(base,resource,found->second->package->bytes);
      kasumi_c14_dress_material_fixes+=dress_mat_fixed;
      const uint32_t visor_ref_fixed=fix_ayane_c20_visor_reflection(
          base,resource,found->second->package->bytes,*found->second);
      ayane_c20_visor_fixes+=visor_ref_fixed;
      const uint32_t visor_mat_fixed=fix_ayane_c20_visor_material(base,resource,found->second->package->bytes);
      ayane_c20_visor_material_fixes+=visor_mat_fixed;
      found->second->ready=true; ++total_bindings;
      rebuild_pass8_sort_state_locked();
      REXLOG_INFO("DOA2U surface bound: model={:08X} resource={:08X} generation={} objects={}",
                  object,resource,found->second->generation,found->second->package->mapping.size());
      if(eyelash_fixed) {
        REXLOG_INFO("DOA2U eyelash alpha blend enabled: model={:08X} submeshes={}",object,eyelash_fixed);
      }
      if(dress_mat_fixed) {
        REXLOG_INFO("DOA2U Kasumi C14 white-dress material neutralized: model={:08X} submeshes={}",object,dress_mat_fixed);
      }
      if(visor_ref_fixed || found->second->visor_tx_base_desc) {
        REXLOG_INFO("DOA2U Ayane C20 visor reflection patched: model={:08X} submeshes={} material_submeshes={}",
                    object,visor_ref_fixed,visor_mat_fixed);
      }
      if(hair_ar_fixed) {
        REXLOG_INFO("DOA2U paired hair ALPHAREF raised: model={:08X} submeshes={} paired_objs={}",
                    object,hair_ar_fixed,found->second->paired_hair_infos.size());
      }
      const auto& package=*found->second->package;
      if(bound_logged.insert(&package).second) {
        std::string names;
        for(const auto& name:package.names) names+=(names.empty()?"":", ")+name;
        REXLOG_INFO("[doa4][DOA2U] bound {}",names);
      }
    }
  } catch(const std::exception& e) {
    std::lock_guard lock(registry_mutex); registry.erase(object); ++total_failures;
    REXLOG_ERROR("DOA2U surface binding rejected: {}",e.what());
  }
}
void destroy(uint32_t object) {
  std::lock_guard lock(registry_mutex);
  prop_sidecars_bound.erase(object);
  const auto found=registry.find(object);if(found==registry.end()) return;
  const auto& instance=*found->second;
  REXLOG_INFO("DOA2U surface retired: model={:08X} generation={} writes={} failures={}",
              object,instance.generation,instance.writes,instance.failures);
  registry.erase(found);++total_retirements;
  rebuild_pass8_sort_state_locked();
  std::erase_if(submission_samples,[&](const auto& entry){ return entry.second.model==object; });
}
void write_u32(std::ofstream& f,uint32_t value) {
  std::array<uint8_t,4> bytes{uint8_t(value),uint8_t(value>>8),uint8_t(value>>16),uint8_t(value>>24)};
  f.write(reinterpret_cast<const char*>(bytes.data()),4);
}
void write_matrix(std::ofstream& f,const d2::Matrix& m) {
  for(auto v:m) write_u32(f,std::bit_cast<uint32_t>(float(v)));
}
uint32_t declaration(uint8_t* base,uint32_t model,uint32_t object) {
  const auto resource=REX_LOAD_U32(model);
  const auto user=resource+REX_LOAD_U32(resource+36);
  require(object<REX_LOAD_U32(user+32),"diagnostic object outside resource");
  const auto geo=REX_LOAD_U32(REX_LOAD_U32(user+44)+object*4);
  const auto declarations=REX_LOAD_U32(geo+40);
  require(REX_LOAD_U32(declarations+20)==1,"diagnostic object has multiple declarations");
  return REX_LOAD_U32(REX_LOAD_U32(declarations+32));
}
// Read-only observation after final stream binding, immediately before the
// original indexed draw. This checks the consumer side of sampled CPU writes.
void submit(PPCContext& ctx,uint8_t* base,uint32_t submesh,uint32_t device) {
  ContextGuard context_guard(ctx);
  try {
    const auto decl=REX_LOAD_U32(submesh+12);
    SubmissionSample sample;
    {
      std::lock_guard lock(registry_mutex);
      const auto found=submission_samples.find(decl);
      if(found==submission_samples.end() || found->second.frame!=REX_LOAD_U32(0x831013E4)) return;
      sample=found->second;
    }
    const auto shader=REX_LOAD_U32(device+0x3294);
    const auto file=capture_root/("submit-"+std::to_string(sample.generation)+"-"+
        std::to_string(sample.target)+"-"+std::to_string(sample.calls)+"-"+
        std::to_string(submesh)+"-"+std::to_string(shader)+".bin");
    {
      std::lock_guard lock(registry_mutex);
      if(!submission_files.insert(file).second) return;
    }
    const bool alternate=REX_LOAD_U32(device+0x2c90)==0;
    const auto stream=REX_LOAD_U32(decl);
    const auto buffer=alternate ? REX_LOAD_U32(stream+8) : REX_LOAD_U32(device+0x3110);
    require(buffer && (alternate || REX_LOAD_U32(device+0x310c)==0),"sampled submission has no stream");
    const auto pointer=REX_LOAD_U32(buffer+12)&~3u;
    const uint32_t stride=alternate ? REX_LOAD_U32(stream+4) : REX_LOAD_U8(device+0x3190)*4;
    require(pointer && stride==sample.stride,"sampled submission stride differs");
    std::ofstream f(file,std::ios::binary);require(bool(f),"cannot open submission capture");
    f.write("D2DRAW2\0",8);
    for(auto v:{sample.model,sample.resource,sample.generation,sample.target,sample.frame,sample.calls,
                sample.vertices,stride,sample.pointer,pointer,decl,shader,device,
                REX_LOAD_U32(0x8357A970+0x908),REX_LOAD_U32(device+0x2780),submesh,
                REX_LOAD_U32(submesh+16),REX_LOAD_U32(submesh+20),uint32_t(alternate),
                REX_LOAD_U32(device+0x778),REX_LOAD_U32(device+0x77c)}) write_u32(f,v);
    write_matrix(f,sample.draw);
    for(auto offset:{0u,21u,29u}) write_matrix(f,matrix(base,device+0x780+offset*16));
    f.write(reinterpret_cast<const char*>(REX_RAW_ADDR(pointer)),sample.vertices*stride);
    require(bool(f),"cannot write submission capture");
  } catch(const std::exception& e) {
    REXLOG_ERROR("DOA2U submission observation rejected: {}",e.what());
  }
}
void capture_neighbor(std::ofstream& f,PPCContext& ctx,uint8_t* base,uint32_t model,uint32_t object) {
  const auto resource=REX_LOAD_U32(model);
  const auto user=resource+REX_LOAD_U32(resource+36);
  require(object<REX_LOAD_U32(user+32),"diagnostic neighbor outside resource");
  const auto geo=REX_LOAD_U32(REX_LOAD_U32(user+44)+object*4);
  const auto declarations=REX_LOAD_U32(geo+40);
  require(REX_LOAD_U32(declarations+20)==1,"diagnostic neighbor has multiple declarations");
  const auto decl=REX_LOAD_U32(REX_LOAD_U32(declarations+32));
  const auto stream=REX_LOAD_U32(decl),count=REX_LOAD_U32(decl+20);
  const auto stride=REX_LOAD_U32(stream+4),buffer=REX_LOAD_U32(stream+8);
  require(stride==32 && count<20000 && buffer,"diagnostic neighbor is not an ordinary float stream");
  const auto pointer=REX_LOAD_U32(buffer+12)&~3u;
  require(pointer && (REX_LOAD_U32(buffer+16)&0x3fffffcu)>=count*stride,"diagnostic neighbor stream extent");
  ctx.r3.u64=model;ctx.r4.u64=object;ctx.r5.u64=0;sub_8277EA38(ctx,base);
  write_u32(f,object);write_u32(f,count);write_u32(f,stride);
  write_matrix(f,matrix(base,ctx.r3.u32));
  f.write(reinterpret_cast<const char*>(REX_RAW_ADDR(pointer)),count*stride);
}
std::shared_ptr<Instance> grid_instance(uint8_t* base,uint32_t descriptor) {
  if(!descriptor)return {};
  const auto owner=REX_LOAD_U32(descriptor+124),part=REX_LOAD_U32(descriptor+128);
  if(!owner || part>1)return {};
  const auto holder=REX_LOAD_U32(owner+0x38708+part*4);
  if(!holder)return {};
  const auto model=REX_LOAD_U32(holder);
  std::lock_guard lock(registry_mutex);const auto found=registry.find(model);
  if(found==registry.end() || !found->second->ready || REX_LOAD_U32(model)!=found->second->resource)return {};
  return found->second;
}
void accessory_draw(PPCContext& ctx,uint8_t* base,uint32_t descriptor,uint32_t kind,uint32_t stage) {
  try {
    if(!descriptor || (kind!=0 && kind!=7 && kind!=8) || (kind==8 && (REX_LOAD_U8(descriptor)!=8 || stage>=3)))return;
    const auto owner=REX_LOAD_U32(descriptor+(kind==0?128:72)),part=REX_LOAD_U32(descriptor+(kind==0?132:76));
    if(!owner || part>1)return;
    const auto holder=REX_LOAD_U32(owner+0x38708+part*4);if(!holder)return;
    const auto model=REX_LOAD_U32(holder);std::shared_ptr<Instance> instance;
    {std::lock_guard lock(registry_mutex);const auto found=registry.find(model);
      if(found==registry.end() || !found->second->ready || REX_LOAD_U32(model)!=found->second->resource)return;instance=found->second;}
    const auto& rules=instance->package->accessories;
    const auto signature=d2::AccessorySignature(base,descriptor,kind);
    const auto rule=std::find_if(rules.begin(),rules.end(),[&](const auto& r){return r.kind==kind && r.signature==signature;});
    if(rule==rules.end())return;
    if(kind==7){const auto bank=REX_LOAD_U32(owner+0x38700);require(bank,"wing physical bank");std::lock_guard lock(registry_mutex);for(unsigned k=0;k<6;++k)instance->wing_frames[k]=matrix(base,bank+(k+26)*64);instance->wings_ready=true;return;}
    d2::EmitAccessoryDraw(ctx,base,descriptor,kind,stage);
    {std::lock_guard lock(registry_mutex);++accessory_draws;}
  }catch(const std::exception& e){std::lock_guard lock(registry_mutex);++accessory_failures;if(accessory_failures<=3)REXLOG_ERROR("DOA2U accessory draw rejected: {}",e.what());}
}
void material(PPCContext& ctx,uint8_t* base,uint32_t submesh){
  ContextGuard guard(ctx);
  try{
    constexpr uint32_t shaders=0x8357A970;
    uint32_t kind=0;std::shared_ptr<Instance> selected_instance;
    {std::lock_guard lock(registry_mutex);for(const auto& [model,instance]:registry){
      if(!instance->ready || REX_LOAD_U32(model)!=instance->resource || submesh<instance->resource || submesh-instance->resource>=instance->package->bytes)continue;
      selected_instance=instance;
      for(const auto& rule:instance->package->materials)if(rule.offset==submesh-instance->resource){kind=rule.kind;break;}
      break;
    }}
    // The ordinary caster has a fixed 12-byte fetch and no declaration recipe.
    // Use identical arithmetic with a POSITION recipe for imported 32-byte
    // proxies; restore the native shader before unrelated raw caster draws.
    if(REX_LOAD_U32(shaders+0x940) && !REX_LOAD_U32(shaders+0x9d4) && !REX_LOAD_U32(shaders+0x9d8)){
      const auto current=REX_LOAD_U32(shaders+0x90c),original=REX_LOAD_U32(0x82E6EE90+0x30);
      std::lock_guard shader_lock(material_mutex);
      if(original && (current==original || (shadow_vertex_shader && current==shadow_vertex_shader))){
        uint32_t decl=0;
        if(selected_instance){
          const auto candidate=REX_LOAD_U32(submesh+12),resource=selected_instance->resource,bytes=selected_instance->package->bytes;
          if(candidate>=resource && uint64_t(candidate)-resource+96<=bytes && REX_LOAD_U32(candidate+4)==1 && REX_LOAD_U32(candidate+52)==0x2a23b9 && REX_LOAD_U16(candidate+50)==0 && REX_LOAD_U8(candidate+57)==0){
            const auto stream=REX_LOAD_U32(candidate);if(stream>=resource && uint64_t(stream)-resource+16<=bytes && REX_LOAD_U32(stream+4)==32)decl=candidate;
          }
        }
        if(decl && !shadow_vertex_shader)shadow_vertex_shader=d2::CreateShadowVertexShader(ctx,base);
        // DOA4 Online: a refused shadow shader (not derivable from this image) keeps the native caster shader.
        if(decl && shadow_vertex_shader!=d2::kShaderRefused){
          ctx.r3.u64=shaders;ctx.r4.u64=shadow_vertex_shader;sub_82768738(ctx,base);REX_STORE_U32(decl+28,0);
          std::lock_guard lock(registry_mutex);if(++shadow_declaration_bindings==1)REXLOG_INFO("DOA2U caster uses native arithmetic with declared 32-byte position fetch");
        }else if(current==shadow_vertex_shader){ctx.r3.u64=shaders;ctx.r4.u64=original;sub_82768738(ctx,base);}
      }
      return;
    }
    if(!selected_instance)return;
    if(!selected_instance->visor_reflect_submeshes.empty() &&
       std::binary_search(selected_instance->visor_reflect_submeshes.begin(),
                          selected_instance->visor_reflect_submeshes.end(),submesh)) {
      // Normal color draw only (both VS and PS active, not shadow-override or planar-reflection VS override).
      // Bind declaration-based sh12_VS (builtinShaders[0x25]) + sh12_PS (builtinShaders[0xF9]) and clear decl+0x1C
      // so DOA2U's 32-byte vertex stream uses its vertex declaration rather than sh12's fixed 40-byte variant.
      if(!REX_LOAD_U32(shaders+0x940u) && REX_LOAD_U32(shaders+0x9d4u) && REX_LOAD_U32(shaders+0x9d8u)) {
        const uint32_t sh12_vs=REX_LOAD_U32(shaders+0x94u);
        const uint32_t sh12_ps=REX_LOAD_U32(shaders+0x3e4u);
        const uint32_t decl=REX_LOAD_U32(submesh+12u);
        const uint32_t resource=selected_instance->resource,bytes=selected_instance->package->bytes;
        if(sh12_vs && sh12_ps && decl>=resource && uint64_t(decl-resource)+32u<=bytes) {
          ctx.r3.u64=shaders;ctx.r4.u64=sh12_vs;sub_82768738(ctx,base);
          REX_STORE_U32(decl+28u,0u);
          ctx.r3.u64=shaders;ctx.r4.u64=sh12_ps;sub_827687A8(ctx,base);
          std::lock_guard lock(registry_mutex);
          ++ayane_c20_visor_shader_bindings;
        }
      }
      return;
    }
    if(REX_LOAD_U32(shaders+0x940) || !REX_LOAD_U32(shaders+0x9d8))return;
    if(!kind)return;
    require(REX_LOAD_U32(submesh+48)==2 && REX_LOAD_U32(submesh+24)==(kind==3?2u:kind==4?3u:1u),"source material resource layout differs");
    uint32_t shader;
    {std::lock_guard lock(material_mutex);auto& selected=material_shaders[kind];if(!selected)selected=d2::CreateMaterialPixelShader(ctx,base,kind);shader=selected;}
    if(shader==d2::kShaderRefused)return;  // DOA4 Online: refused (logged once by name); the native shader stays
    ctx.r3.u64=shaders;ctx.r4.u64=shader;sub_827687A8(ctx,base);
    {std::lock_guard lock(registry_mutex);++material_bindings;}
  }catch(const std::exception& e){std::lock_guard lock(registry_mutex);++material_failures;if(material_failures<=3)REXLOG_ERROR("DOA2U material rejected: {}",e.what());}
}
uint32_t reflect_shader(PPCContext& ctx,uint8_t* base,uint32_t submesh){
  const uint32_t saved_r1=ctx.r1.u32;
  try{
    if(!submesh)return 0;
    bool owned=false;
    {std::lock_guard lock(registry_mutex);for(const auto& [model,instance]:registry){
      if(!instance->ready || REX_LOAD_U32(model)!=instance->resource || submesh<instance->resource || submesh-instance->resource>=instance->package->bytes)continue;
      owned=true;break;
    }}
    if(!owned || REX_LOAD_U32(submesh+48)!=2u)return 0;
    const uint32_t new_r1=saved_r1-0x80u;
    ctx.r1.u64=new_r1;
    DOA4_RB_ANNOUNCE(REX_RAW_ADDR(new_r1),0x80u);
    REX_STORE_U32(new_r1,saved_r1);
    const uint32_t proxy=new_r1+0x40u;
    std::memset(REX_RAW_ADDR(proxy),0,64);
    REX_STORE_U32(proxy+48,1u);
    std::lock_guard lock(registry_mutex);
    if(++reflect_shader_bindings==1)REXLOG_INFO("DOA2U reflection VS maps shader type 2 -> reflection VS mode 1 (0x821C9C60)");
    return proxy;
  }catch(...){ctx.r1.u64=saved_r1;return 0;}
}
uint8_t classify_sec4_stream(uint8_t* base,uint32_t model,const Instance& instance,uint32_t sec4_ptr){
  if(!sec4_ptr)return 3;
  // Find the first 0x90 [bone, obj] bind in Section 4 before any section marker or terminator.
  uint32_t cursor=sec4_ptr,obj=UINT32_MAX;
  for(uint32_t step=0;step<128;++step){
    const uint8_t op=REX_LOAD_U8(cursor);
    if(op==0 || op<=4)break;
    const uint32_t len=(op>>6)+1u;
    if(op==0x90){obj=REX_LOAD_U8(cursor+2);break;}
    cursor+=len;
  }
  if(obj==UINT32_MAX)return 3;
  const uint32_t resource=instance.resource,bytes=instance.package->bytes;
  if(REX_LOAD_U32(model)!=resource || bytes<64)return 1;
  const uint32_t user_off=REX_LOAD_U32(resource+36);
  if(user_off>=bytes || bytes-user_off<48)return 1;
  const uint32_t user=resource+user_off;
  if(obj>=REX_LOAD_U32(user+32))return 1;
  const uint32_t geo_tbl=REX_LOAD_U32(user+44);
  if(geo_tbl<resource || uint64_t(geo_tbl)-resource+uint64_t(obj+1)*4>bytes)return 1;
  const uint32_t geo=REX_LOAD_U32(geo_tbl+obj*4);
  if(geo<resource || uint64_t(geo)-resource+44>bytes)return 1;
  const uint32_t decls=REX_LOAD_U32(geo+40);
  if(decls<resource || uint64_t(decls)-resource+36>bytes || REX_LOAD_U32(decls+20)==0)return 1;
  const uint32_t decl_tbl=REX_LOAD_U32(decls+32);
  if(decl_tbl<resource || uint64_t(decl_tbl)-resource+4>bytes)return 1;
  const uint32_t decl=REX_LOAD_U32(decl_tbl);
  if(decl<resource || uint64_t(decl)-resource+24>bytes)return 1;
  const uint32_t stream=REX_LOAD_U32(decl),vcount=REX_LOAD_U32(decl+20);
  if(stream<resource || uint64_t(stream)-resource+12>bytes || vcount==0 || vcount>65536)return 1;
  if(REX_LOAD_U32(stream+4)!=32u)return 1;
  const uint32_t vbuf=REX_LOAD_U32(stream+8);
  if(vbuf<resource || uint64_t(vbuf)-resource+20>bytes)return 1;
  const uint32_t ptr=REX_LOAD_U32(vbuf+12)&~3u;
  const uint32_t extent=REX_LOAD_U32(vbuf+16)&0x3fffffcu;
  if(!ptr || extent<vcount*32u)return 1;
  float min_x=1e9f,max_x=-1e9f,min_y=1e9f,max_y=-1e9f,min_z=1e9f,max_z=-1e9f,max_uv=0.0f;
  for(uint32_t i=0;i<vcount;++i){
    const float x=std::bit_cast<float>(REX_LOAD_U32(ptr+i*32u+0));
    const float y=std::bit_cast<float>(REX_LOAD_U32(ptr+i*32u+4));
    const float z=std::bit_cast<float>(REX_LOAD_U32(ptr+i*32u+8));
    const float u=std::bit_cast<float>(REX_LOAD_U32(ptr+i*32u+24));
    const float v=std::bit_cast<float>(REX_LOAD_U32(ptr+i*32u+28));
    if(x<min_x)min_x=x; if(x>max_x)max_x=x;
    if(y<min_y)min_y=y; if(y>max_y)max_y=y;
    if(z<min_z)min_z=z; if(z>max_z)max_z=z;
    const float au=std::fabs(u),av=std::fabs(v);
    if(au>max_uv)max_uv=au; if(av>max_uv)max_uv=av;
  }
  const float max_ext=std::max({max_x-min_x,max_y-min_y,max_z-min_z});
  // Legacy DOA3 op1[4] OG Xbox stencil shadow-volume prisms have UV=(0,0) and >=1.0m extrusion along one axis.
  // Verified 99/99 on legacy DOA3 .cats, 0/192 false positives on DOA2U Sec 4, 0/91 on DOA3 buf[7].
  return (max_uv<1e-4f && max_ext>=0.95f)?2:1;
}
bool sec0_has_bind(uint8_t* base,uint32_t sec0_ptr){
  if(!sec0_ptr)return false;
  uint32_t cursor=sec0_ptr;
  for(uint32_t step=0;step<128;++step){
    const uint8_t op=REX_LOAD_U8(cursor);
    if(op==0 || op<=4)break;
    if(op==0x90)return true;
    cursor+=(op>>6)+1u;
  }
  return false;
}
SourcePassStreamState pass_stream_begin(PPCContext& ctx,uint8_t* base,uint32_t slot,uint32_t pass_set){
  SourcePassStreamState state{};
  if(slot>=4 || (pass_set!=2 && pass_set!=3 && pass_set!=4))return state;
  try{
    constexpr uint32_t kRecBase=0x8302B940u,kRecStride=0x3Cu;
    constexpr uint32_t kHolders[2]={0x830B5340u,0x830B5350u};
    for(uint32_t half=0;half<2;++half){
      const uint32_t holder=REX_LOAD_U32(kHolders[half]+slot*4u);
      if(!holder)continue;
      const uint32_t model=REX_LOAD_U32(holder);
      std::shared_ptr<Instance> instance;
      {std::lock_guard lock(registry_mutex);
        const auto found=registry.find(model);
        if(found==registry.end() || !found->second->ready || REX_LOAD_U32(model)!=found->second->resource)continue;
        instance=found->second;
      }
      const uint32_t rec=kRecBase+(slot*2u+half)*kRecStride;
      const uint32_t sec0_ptr=REX_LOAD_U32(rec+0x18u);
      const uint32_t cur_ptr=REX_LOAD_U32(rec+0x18u+pass_set*4u);
      const uint32_t sec4_ptr=REX_LOAD_U32(rec+0x28u);
      uint8_t kind=0;
      {std::lock_guard lock(registry_mutex);
        if(instance->sec4_kind!=0 && instance->sec4_checked_ptr==sec4_ptr)kind=instance->sec4_kind;
      }
      if(kind==0){
        kind=classify_sec4_stream(base,model,*instance,sec4_ptr);
        std::lock_guard lock(registry_mutex);
        instance->sec4_checked_ptr=sec4_ptr;
        instance->sec4_kind=kind;
      }
      uint32_t replacement=0;
      if(pass_set==2 || pass_set==3){
        // Already has a native Section 2/3 stream (e.g. re-imported DOA3 with buf[7] Sec 2): keep it.
        if(cur_ptr)continue;
        if(kind==1 && sec4_ptr){
          replacement=sec4_ptr;  // DOA2U (and any Sec4-only valid proxy): reflect clean 15-bone textured Sec 4.
        }else if(sec0_has_bind(base,sec0_ptr)){
          replacement=sec0_ptr;  // Legacy DOA3 (buf[4] prisms) or missing Sec 4 (bas01/kas10/hel09/tin11): reflect Sec 0.
        }
      }else{  // pass_set == 4 (shadow map)
        if(kind==1)continue;  // Valid Sec 4 proxy (DOA2U or re-imported DOA3 buf[7]): keep native Sec 4.
        if(!sec0_has_bind(base,sec0_ptr))continue;
        if(kind==3){
          replacement=sec0_ptr;  // Missing Sec 4 (bas01/kas10/hel09/tin11): shadow from Sec 0 (no 0x04 marker to fall through).
        }else{
          // Legacy DOA3 buf[4] extruded prisms: sub_823540E0 treats byte 0x04 as CONTINUE, so copy only Section 0's
          // 0x90 binds onto a guest stack scratch buffer terminated with 0x00 to guarantee buf[4] prisms never draw.
          if(!state.pushed_stack){
            state.saved_r1=ctx.r1.u32;
            ctx.r1.u64=uint64_t(state.saved_r1-0x280u);
            DOA4_RB_ANNOUNCE(REX_RAW_ADDR(ctx.r1.u32),0x280u);
            REX_STORE_U32(ctx.r1.u32,state.saved_r1);
            state.pushed_stack=true;
          }
          const uint32_t dst_base=ctx.r1.u32+(half==0?0x40u:0x160u);
          uint32_t src=sec0_ptr,dst=dst_base;
          constexpr uint32_t kMaxBytes=0x118u;
          while(dst-dst_base+4u<kMaxBytes){
            const uint8_t op=REX_LOAD_U8(src);
            if(op==0 || op<=4)break;
            const uint32_t len=(op>>6)+1u;
            if(op==0x90){
              REX_STORE_U8(dst+0,op);
              REX_STORE_U8(dst+1,REX_LOAD_U8(src+1));
              REX_STORE_U8(dst+2,REX_LOAD_U8(src+2));
              dst+=3u;
            }
            src+=len;
          }
          REX_STORE_U8(dst,0);
          replacement=dst_base;
        }
      }
      if(replacement){
        const uint32_t addr=rec+0x18u+pass_set*4u;
        state.addrs[state.count]=addr;
        state.saved_ptrs[state.count]=cur_ptr;
        ++state.count;
        REX_STORE_U32(addr,replacement);
        std::lock_guard lock(registry_mutex);
        if(++pass_stream_redirects==1)
          REXLOG_INFO("DOA2U/DOA3 pass stream redirect active (slot={} half={} pass={} sec4_kind={})",slot,half,pass_set,int(kind));
      }
    }
  }catch(...){}
  return state;
}
void pass_stream_end(PPCContext& ctx,uint8_t* base,const SourcePassStreamState& state){
  for(uint32_t i=0;i<state.count;++i)REX_STORE_U32(state.addrs[i],state.saved_ptrs[i]);
  if(state.pushed_stack)ctx.r1.u64=state.saved_r1;
}
bool effect(PPCContext& ctx,uint8_t* base,uint32_t descriptor,uint32_t kind){
 try{
  if(!descriptor || (kind!=9&&kind!=12) || REX_LOAD_U8(descriptor)!=kind)return false;
  const auto owner=REX_LOAD_U32(descriptor+72),part=REX_LOAD_U32(descriptor+76);if(!owner||part>1)return false;
  const auto holder=REX_LOAD_U32(owner+0x38708+part*4);if(!holder)return false;const auto model=REX_LOAD_U32(holder);std::shared_ptr<Instance> instance;
  {std::lock_guard lock(registry_mutex);auto found=registry.find(model);if(found==registry.end()||!found->second->ready||REX_LOAD_U32(model)!=found->second->resource)return false;instance=found->second;}
  auto signature=d2::AccessorySignature(base,descriptor,kind);const auto& rules=instance->package->accessories;
  if(std::none_of(rules.begin(),rules.end(),[&](const auto& r){return r.kind==kind&&r.signature==signature;}))return false;
  d2::EvaluateSourceEffect(ctx,base,descriptor,kind);return true;
 }catch(const std::exception& e){std::lock_guard lock(registry_mutex);++accessory_failures;if(accessory_failures<=3)REXLOG_ERROR("DOA2U source effect rejected: {}",e.what());return true;}
}
// DOA4 Online (DOA2U phase 2 Task 9, rulings Q9.3-Q9.5, Q9.9): the exit of the eye writer sub_8241D7F0(p, mode, s).
// s must be below doa2u_eyes::kEyeOwners (else one failure). The candidate is owner s only, when its byte +0x3873F is
// p; its part 0 and 1 holders count when registered and ready with their resource word unchanged (as grid_instance).
// No part with eyes: nothing (a retail model). Both parts with eyes: nothing, one failure. One part with eyes: both
// eye slots of palette p get row 3 += (p2 - p4).H3x3, p4 read live from slot s's pivot table rows 17 and 21 (p < 4
// and the table inside the image, else one failure). Writes only guest memory (no ctx register); never throws.
void eye_failure(const std::string& reason) {
  std::lock_guard lock(registry_mutex);++eye_failures;
  if(eye_failures<=3)REXLOG_ERROR("DOA2U eyes rejected: {}",reason);
}
#ifdef DOA4_DOA2U_EYE_COUNTERS
// One call of eyes() (plan P7, test builds only): `path` is the path the call leaves on, set just before each return
// (owner: the owner byte is not p; nohold: no holder passed the registry test; noeyes: one passed, neither has eyes;
// both: both have eyes; corrected); it stays `failed` for every require and for either catch. The destructor adds 1 to
// calls and 1 to that path of the player's bucket in ONE registry_mutex section, which also decides the line (the
// bucket's first call, or its calls crossing a multiple of kEyeCountersEvery) and takes its values; the line is logged
// after the section. Nothing escapes it (a throw out of a destructor would terminate).
enum class EyePath { owner, nohold, noeyes, both, corrected, failed };
struct EyeCount {
  uint32_t player;
  EyePath path=EyePath::failed;
  ~EyeCount() {
    try {
      static constexpr const char* kNames[5]={"0","1","2","3","other"};
      const size_t b=player<doa2u_eyes::kPlayers?player:4;
      bool log=false;
      EyeBucket line{};
      {
        std::lock_guard lock(registry_mutex);
        EyeBucket& k=eye_buckets[b];
        const uint64_t before=k.calls;
        ++k.calls;
        switch(path) {
          case EyePath::owner:++k.owner;break;
          case EyePath::nohold:++k.nohold;break;
          case EyePath::noeyes:++k.noeyes;break;
          case EyePath::both:++k.both;break;
          case EyePath::corrected:++k.corrected;break;
          case EyePath::failed:++k.failed;break;
        }
        log=before==0 || before/kEyeCountersEvery!=k.calls/kEyeCountersEvery;
        if(log)line=k;
      }
      if(log)
        REXLOG_INFO("DOA2U eye counters p={} calls={} owner={} nohold={} noeyes={} both={} corrected={} failed={}",
            kNames[b],line.calls,line.owner,line.nohold,line.noeyes,line.both,line.corrected,line.failed);
    }catch(...){}
  }
};
#endif
void eyes(PPCContext& ctx,uint8_t* base,uint32_t player,uint32_t slot) {
  (void)ctx;
  namespace e=doa2u_eyes;
#ifdef DOA4_DOA2U_EYE_COUNTERS
  EyeCount count{player};  // plan P7: counted when eyes() returns, by the path it leaves on
#endif
  try {
    // Fix round 1 (review M1/M2, ruling Q9.9): the only candidate owner is k = s (both callers pass the owner index
    // in r5 for p <= 1 [H], tag partners [P]); its byte +0x3873F == p is a cross-check. A stale owner from an earlier
    // fight is never read.
    require(slot<e::kEyeOwners,"eye slot outside 0..3");
    const uint32_t owner=e::kOwnerBase+slot*e::kOwnerStride;
#ifdef DOA4_DOA2U_EYE_COUNTERS
    if(REX_LOAD_U8(owner+e::kOwnerPlayer)!=player){count.path=EyePath::owner;return;}
#else
    if(REX_LOAD_U8(owner+e::kOwnerPlayer)!=player)return;
#endif
    std::shared_ptr<const Package> part[2];
    for(uint32_t k=0;k<2;++k){
      const auto holder=REX_LOAD_U32(owner+e::kOwnerHolders+k*4);
      if(!holder)continue;
      const auto model=REX_LOAD_U32(holder);
      std::lock_guard lock(registry_mutex);const auto found=registry.find(model);
      if(found==registry.end() || !found->second->ready || REX_LOAD_U32(model)!=found->second->resource)continue;
      part[k]=found->second->package;
    }
    const bool eyes0=part[0] && part[0]->eyes, eyes1=part[1] && part[1]->eyes;
#ifdef DOA4_DOA2U_EYE_COUNTERS
    if(!eyes0 && !eyes1){count.path=part[0] || part[1]?EyePath::noeyes:EyePath::nohold;return;}
    if(eyes0 && eyes1 && *part[0]->eyes!=*part[1]->eyes){eye_failure("both parts of player "+std::to_string(player)+" have eyes");count.path=EyePath::both;return;}
#else
    if(!eyes0 && !eyes1)return;
    if(eyes0 && eyes1 && *part[0]->eyes!=*part[1]->eyes){eye_failure("both parts of player "+std::to_string(player)+" have eyes");return;}
#endif
    const e::Pivots& pivots=*(eyes0?part[0]:part[1])->eyes;
    require(player<e::kPlayers,"eye player outside 0..3");
    const uint32_t table=REX_LOAD_U32(e::kPivotPointers+slot*4);
    require(table>=e::kImageBegin && table<=e::kImageEnd-e::kPivotTableBytes,"eye pivot table outside the game image");
    const uint32_t palette=e::kPalettes+player*e::kPaletteStride;
    auto load=[&](uint32_t address){e::Matrix m;for(uint32_t i=0;i<16;++i)m[i]=std::bit_cast<float>(REX_LOAD_U32(address+i*4));return m;};
    const e::Matrix head=load(palette+e::kHeadSlot);
    std::array<e::Matrix,2> slots;std::array<e::Vec3,2> native;
    for(size_t b=0;b<2;++b){
      slots[b]=load(palette+e::kEyeSlots[b]);
      for(uint32_t j=0;j<3;++j)native[b][j]=std::bit_cast<float>(REX_LOAD_U32(table+e::kPivotRows[b]+j*4));
    }
    e::Correct(slots,head,native,pivots);
    for(size_t b=0;b<2;++b)for(uint32_t j=0;j<3;++j)REX_STORE_U32(palette+e::kEyeSlots[b]+(12+j)*4,std::bit_cast<uint32_t>(slots[b][12+j]));
    std::lock_guard lock(registry_mutex);++eye_corrections;
#ifdef DOA4_DOA2U_EYE_COUNTERS
    count.path=EyePath::corrected;
#endif
  }catch(const std::exception& ex){eye_failure(ex.what());}
  catch(...){eye_failure("unknown error");}
}
// DOA4 Online (DOA2U/DOA3 eye morph fix): runs at the exit of model_InitFighterModelFromLoadedSlot(slot) after both
// APA[1] (sub_82355340) and MPV channel 2 (sub_823745A8/sub_82374708) are relocated and bound. Inspects only
// registered DOA2U/DOA3 head models (identified via the head holder stored in the eye binding record at +8); retail
// models are untouched. Any APA[1] entry with req >= 100 whose pose closes either upper eyelid by >= 45% of the blink
// pose (req == 1) is rewritten in guest memory to neutral pose 0.
void model_init(PPCContext& ctx,uint8_t* base,uint32_t slot) {
  (void)ctx;
  namespace e=doa2u_eyes;
  try {
    // sub_823550C8 invokes sub_823710B8 -> sub_82370D90 -> sub_823712B8, which applies any CAT 0x01000400 material
    // override table (including kas15-body.cat's blue-tinted white dress material) back onto the bound .tpr after
    // sub_8277E158. Re-neutralize every active registered DOA2U model right here before any eye-morph early returns.
    {
      std::lock_guard lock(registry_mutex);
      for(const auto& [reg_model,inst]:registry) {
        if(!inst || !inst->ready || !inst->package || !inst->resource) continue;
        if(REX_LOAD_U32(reg_model)!=inst->resource) continue;
        const uint32_t fixed=fix_kasumi_c14_white_dress_material(base,inst->resource,inst->package->bytes);
        if(fixed) {
          kasumi_c14_dress_material_fixes+=fixed;
          REXLOG_INFO("DOA2U Kasumi C14 white-dress material re-neutralized after CAT init: model={:08X} submeshes={}",
                      reg_model,fixed);
        }
        const uint32_t visor_fixed=fix_ayane_c20_visor_material(base,inst->resource,inst->package->bytes);
        if(visor_fixed) {
          ayane_c20_visor_material_fixes+=visor_fixed;
          REXLOG_INFO("DOA2U Ayane C20 visor material re-neutralized after CAT init: model={:08X} submeshes={}",
                      reg_model,visor_fixed);
        }
      }
    }
    if(slot>=e::kEyeOwners)return;
    const uint32_t binding=e::kEyeMorphBindingBase+slot*e::kEyeMorphSlotStride;
    const uint32_t mpp=REX_LOAD_U32(binding);
    const uint32_t holder=REX_LOAD_U32(binding+8);
    if(mpp<0x10000u || holder<0x10000u)return;
    const uint32_t model=REX_LOAD_U32(holder);
    {
      std::lock_guard lock(registry_mutex);
      const auto found=registry.find(model);
      if(found==registry.end() || !found->second->ready || REX_LOAD_U32(model)!=found->second->resource)return;
    }
    if(REX_LOAD_U32(mpp)!=e::kMppMagic || REX_LOAD_U32(mpp+8)!=1u)return;
    const uint32_t kind=REX_LOAD_U32(mpp+16);
    if(kind!=0u && kind!=2u)return;
    const uint32_t stride=(kind==2u)?24u:12u;
    const uint32_t nposes=REX_LOAD_U32(mpp+20);
    const uint32_t map_ptr=REX_LOAD_U32(mpp+24);
    if(nposes<2u || nposes>e::kMaxEyeMorphPoses || map_ptr<0x10000u)return;
    const uint32_t apa_base=e::kEyeMorphApaPtrBase+slot*e::kEyeMorphSlotStride;
    const uint32_t apa_ptr=REX_LOAD_U32(apa_base);
    const uint32_t apa_count=REX_LOAD_U32(apa_base+4);
    if(apa_ptr<0x10000u || apa_count<2u || apa_count>e::kMaxEyeMorphApaEntries)return;
    std::vector<e::EyeMorphEntry> apa(apa_count);
    bool has_blink=false,has_candidate=false;
    for(uint32_t j=0;j<apa_count;++j) {
      apa[j].req=int8_t(REX_LOAD_U8(apa_ptr+j*2u));
      apa[j].pose=int8_t(REX_LOAD_U8(apa_ptr+j*2u+1u));
      if(apa[j].req==1 && apa[j].pose>0 && uint32_t(apa[j].pose)<nposes)has_blink=true;
      if(apa[j].req>=100 && apa[j].pose>0 && uint32_t(apa[j].pose)<nposes)has_candidate=true;
    }
    if(!has_blink || !has_candidate)return;
    uint32_t src=0,entries=0;
    bool terminated=false;
    for(uint32_t i=0;i<=e::kMaxEyeMorphRecords;++i) {
      const uint32_t w=REX_LOAD_U32(map_ptr+i*4u);
      if(w==0xFFFFFFFFu){terminated=true;break;}
      if(w&0x80000000u)++src;
      ++entries;
    }
    if(!terminated || entries==0u)return;
    const uint32_t nrec=src+1u;
    if(nrec>e::kMaxEyeMorphRecords)return;
    std::vector<e::Vec3> poses(size_t(nposes)*nrec);
    for(uint32_t p=0;p<nposes;++p) {
      const uint32_t pose_ptr=REX_LOAD_U32(mpp+28u+p*4u);
      if(pose_ptr<0x10000u)return;
      for(uint32_t r=0;r<nrec;++r) {
        const uint32_t at=pose_ptr+r*stride;
        e::Vec3 v;
        for(uint32_t k=0;k<3;++k)v[k]=std::bit_cast<float>(REX_LOAD_U32(at+k*4u));
        if(!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2]))return;
        poses[size_t(p)*nrec+r]=v;
      }
    }
    std::vector<int8_t> before(apa_count);
    for(uint32_t j=0;j<apa_count;++j)before[j]=apa[j].pose;
    const auto res=e::SanitizeEyeMorphApa(apa,nposes,nrec,poses);
    if (res.sanitized == 0u) return;
    for (uint32_t j = 0; j < apa_count; ++j) {
      if (apa[j].pose == before[j]) continue;
      REX_STORE_U8(apa_ptr + j * 2u + 1u, uint8_t(apa[j].pose));
      uint64_t total = 0;
      {
        std::lock_guard lock(registry_mutex);
        total = ++eye_morph_sanitizations;
      }
      if (total <= 16)
        REXLOG_INFO("DOA2U/DOA3 eye morph sanitized: slot={} req={} pose={} -> {} (max_lid_ratio={:.2f})", slot,
                    int(apa[j].req), int(before[j]), int(apa[j].pose), res.max_lid_ratio);
    }
  } catch (...) {
  }
}
// DOA4 Online (DOA2U/DOA3 Story Mode prop sidecar): helpers for recognizing when kSlotHolders[1][slot]
// (0x830B5350 + slot*4) holds a bound virtual prop sidecar (ryu_nunchuck / jan_nunchuck) rather than a retail/DOA2U
// head model. Used by sub_823745A8 (hide part 1 during body MPV bind), sub_82354F80 (still reset face morph state on
// mode == 1), and sub_82374858 (still bind APA[1]/APA[2] from part 0 when mode == 1 leaves the prop cached).
uint32_t prop_part_holder(uint8_t* base,uint32_t slot) {
  if(slot>=doa2u_eyes::kEyeOwners)return 0u;
  const uint32_t addr=doa2u_neck::kSlotHolders[1]+slot*4u;
  const uint32_t holder=REX_LOAD_U32(addr);
  if(!holder)return 0u;
  const uint32_t model=REX_LOAD_U32(holder);
  if(!model)return 0u;
  std::lock_guard lock(registry_mutex);
  const auto found=prop_sidecars_bound.find(model);
  if(found==prop_sidecars_bound.end() || !found->second.ready || REX_LOAD_U32(model)!=found->second.resource) {
    return 0u;
  }
  return holder;
}
bool prop_part_active(uint8_t* base,uint32_t slot) {
  return prop_part_holder(base,slot)!=0u;
}
uint32_t prop_part_hide(uint8_t* base,uint32_t slot) {
  const uint32_t holder=prop_part_holder(base,slot);
  if(!holder)return 0u;
  REX_STORE_U32(doa2u_neck::kSlotHolders[1]+slot*4u,0u);
  return holder;
}
void prop_part_restore(uint8_t* base,uint32_t slot,uint32_t saved) {
  if(slot>=doa2u_eyes::kEyeOwners || !saved)return;
  REX_STORE_U32(doa2u_neck::kSlotHolders[1]+slot*4u,saved);
}
// DOA2U fix 4 (plan P3-P6, shape B; Task 4 rulings R4-R7): the neck draw window. neck_apply runs before the generated
// body of sub_82354DB0 (once per frame, main thread): for each slot s 0..3 whose owner names a player p 0..3 and whose
// non-null holders all pass the eye hook's test (registered, ready, resource word unchanged) with at least one carrying a
// `neck` role, palette p's row 3 of bones 1, 17 and 21 moves by t = (h2 - h4) . C (doa4_doa2u_neck.h) and player p's
// Window keeps the words it replaced; neck_restore runs after the generated body of sub_824F4878 and puts them back.
// Fix 4b A3: in a fight the game copied palette p into the model entries before this point, so each move is followed by
// one call of the game's own copy, the fill sub_823538E0(p, s) (neck_fill; main thread, no mutex held), and a move needs
// that fill: the game's own gate must name slot s for p at this frame (neck_fill_slot; else the slot is `idle`, before
// any other test), and the slot's two holder words must be the owner's (else `holder`, the last test). Both are counted,
// never logged as a rejection: loading frames, stale owners and model swaps are normal. There is no fill without a move.
// Rejections, each ending its slot: mix (a holder fails the test beside a neck one), twoslot (two candidate slots name
// one p: neither moves, counted once per p), tworow (the two neck rows differ bit-wise), character (the row's character
// is not the slot's), table (the slot's pivot table outside the image), model (the palette-model guard fails). Steps
// run under the four neck mutexes taken together, registry_mutex inside them only around a lookup; the fills run after
// they are released, the counters are bumped under registry_mutex alone after that, and every line is written after every
// mutex is released. Writes only guest memory: the palette rows and, through the fill, the moved fighter's model entries
// (the draw-state globals and the context are put back); never throws (a throw: at most one "error" line within the
// rejection-line budget).
struct NeckRejection { const char* kind=""; uint32_t player=0,slot=0; };
doa2u_neck::Words9 neck_words(uint8_t* base,uint32_t palette) {
  doa2u_neck::Words9 w{};
  for(uint32_t b=0;b<3;++b)for(uint32_t j=0;j<3;++j)w[b*3+j]=REX_LOAD_U32(palette+doa2u_neck::kMovedSlots[b]+doa2u_neck::kRow3+j*4);
  return w;
}
void neck_store(uint8_t* base,uint32_t palette,const doa2u_neck::Words9& w) {
  for(uint32_t b=0;b<3;++b)for(uint32_t j=0;j<3;++j)REX_STORE_U32(palette+doa2u_neck::kMovedSlots[b]+doa2u_neck::kRow3+j*4,w[b*3+j]);
}
doa2u_arms::BoneWords arm_bone_words(uint8_t* base,uint32_t palette,uint32_t bone) {
  doa2u_arms::BoneWords w{};
  const uint32_t at=palette+bone*64u;
  for(uint32_t k=0;k<16;++k)w[k]=REX_LOAD_U32(at+k*4u);
  return w;
}
doa2u_arms::BankWords arm_words(uint8_t* base,uint32_t palette) {
  doa2u_arms::BankWords bank{};
  for(size_t b=0;b<doa2u_arms::kBoneCount;++b)bank[b]=arm_bone_words(base,palette,doa2u_arms::kMovedBones[b]);
  return bank;
}
void arm_store(uint8_t* base,uint32_t palette,const doa2u_arms::BankWords& bank,uint16_t mask) {
  for(size_t b=0;b<doa2u_arms::kBoneCount;++b) {
    if((mask&(uint16_t(1u)<<b))==0u)continue;
    const uint32_t at=palette+doa2u_arms::kMovedBones[b]*64u;
    for(uint32_t k=0;k<16;++k)REX_STORE_U32(at+k*4u,bank[b][k]);
  }
}
// Bit-wise, never Row == (which calls +0.0 and -0.0 equal; ledger S16).
bool neck_same_row(const doa2u_neck::Row& a,const doa2u_neck::Row& b) {
  if(a.character!=b.character)return false;
  for(size_t j=0;j<3;++j)if(std::bit_cast<uint32_t>(a.v[j])!=std::bit_cast<uint32_t>(b.v[j]))return false;
  return true;
}
// The slot the game would fill player p (< 4) at this frame (its own gate), or nullopt. A slot byte >= 4 is nullopt.
std::optional<uint32_t> neck_fill_slot(uint8_t* base,uint32_t p) {
  namespace n=doa2u_neck;
  uint32_t slot=0;
  if(p<2) {
    const uint32_t panel=n::kPanels+p*n::kPanelStride;
    if(!REX_LOAD_U8(panel+n::kPanelOn))return std::nullopt;
    slot=REX_LOAD_U8(panel+n::kPanelSlot);
  } else {
    const uint32_t partner=n::kPartners[p&1];
    if(!REX_LOAD_U8(partner+n::kPartnerOn) || REX_LOAD_U8(partner+n::kPartnerHidden))return std::nullopt;
    slot=REX_LOAD_U8(partner+n::kPartnerSlot);
  }
  if(slot>=4)return std::nullopt;
  if(!REX_LOAD_U32(n::kSlotHolders[0]+slot*4))return std::nullopt;
  return slot;
}
// The draw-state globals the game's fill writes (sub_823527A8, recomp.3): the words 0x8302B8B0 - 0x8302B93C and
// 0x8302B280 - 0x8302B28C and the byte 0x82FCC7FB, read at construction and put back at destruction.
struct NeckFillGlobals {
  uint8_t* base;
  std::array<uint32_t,36> draw;
  std::array<uint32_t,4> state;
  uint8_t flag;
  explicit NeckFillGlobals(uint8_t* b):base(b) {
    for(uint32_t i=0;i<draw.size();++i)draw[i]=REX_LOAD_U32(0x8302B8B0+i*4);
    for(uint32_t i=0;i<state.size();++i)state[i]=REX_LOAD_U32(0x8302B280+i*4);
    flag=REX_LOAD_U8(0x82FCC7FB);
  }
  ~NeckFillGlobals() {
    for(uint32_t i=0;i<draw.size();++i)REX_STORE_U32(0x8302B8B0+i*4,draw[i]);
    for(uint32_t i=0;i<state.size();++i)REX_STORE_U32(0x8302B280+i*4,state[i]);
    REX_STORE_U8(0x82FCC7FB,flag);
  }
  NeckFillGlobals(const NeckFillGlobals&)=delete;
  NeckFillGlobals& operator=(const NeckFillGlobals&)=delete;
};
// The game's fill sub_823538E0(p, s); the draw-state globals and the context are as before on return. The cats of an
// installed package must hold no 0xA1 op (its table 0x83029080 is shared by the players; 0 of 197 installed cats hold
// one, checked 2026-12-02).
void neck_fill(PPCContext& ctx,uint8_t* base,uint32_t p,uint32_t s) {
  ContextGuard guard(ctx);
  NeckFillGlobals globals(base);
  ctx.r3.u64=p;ctx.r4.u64=s;
  sub_823538E0(ctx,base);
}
void neck_error() {
  try {
    bool log=false;
    {std::lock_guard lock(registry_mutex);if(neck_rejections_logged<3){++neck_rejections_logged;log=true;}}
    if(log)REXLOG_ERROR("DOA2U neck rejected: error");
  }catch(...){}
}
#ifdef DOA4_DOA2U_EYE_COUNTERS
// DOA2U fix 4 (plan Task 5 Step 4 (A1r), ruling R4; test builds only): the owner log. neck_apply calls it once per frame
// (main thread, before the frame's draws, on the select screen and in fights) before it takes the neck mutexes. It
// reads the four owners' bytes (+0x3873F) and holder words (+0x38708, +0x3870C), each non-null holder's standing in the
// eye hook's registry test (d: registered, ready, resource word unchanged; x: fails it; -: null), and the select box's
// slot byte of each panel p (design G5, reader F4: the box calls the eye writer with s = the byte at doa2u_neck::kPanels +
// p * kPanelStride + kPanelSlot). [holder] is read for every owner, also one whose byte is >= 4 (which neck_apply
// skips): deliberate, the owner block is static memory holding 0 or a pointer the game wrote. Worker threads can be
// live around this point, so the tuple is a diagnostic read, possibly mid-update. One INFO line when the tuple differs
// from the last one logged (the first call always logs), at most kEyeOwnerLines lines per process; after the last one
// nothing more is logged (no "suppressed" line). The comparison and the count are under registry_mutex; the line is
// logged after it is released.
constexpr uint64_t kEyeOwnerLines=64;
struct EyeOwners {
  std::array<uint32_t,4> player{};
  std::array<uint32_t,8> holder{};  // [s * 2 + part]
  std::array<char,8> status{};      // 'd', 'x' or '-', [s * 2 + part]
  std::array<uint32_t,4> box{};
  bool operator==(const EyeOwners&) const=default;
};
std::optional<EyeOwners> eye_owners_logged;  // the last tuple logged (under registry_mutex)
uint64_t eye_owner_lines=0;                  // owner lines logged so far (under registry_mutex)
void eye_owner_log(uint8_t* base) {
  namespace e=doa2u_eyes;
  EyeOwners t;
  for(uint32_t s=0;s<e::kEyeOwners;++s) {
    const uint32_t owner=e::kOwnerBase+s*e::kOwnerStride;
    t.player[s]=REX_LOAD_U8(owner+e::kOwnerPlayer);
    for(uint32_t k=0;k<2;++k) {
      const uint32_t holder=REX_LOAD_U32(owner+e::kOwnerHolders+k*4);
      t.holder[s*2+k]=holder;
      if(!holder){t.status[s*2+k]='-';continue;}
      const uint32_t model=REX_LOAD_U32(holder);
      std::lock_guard lock(registry_mutex);const auto found=registry.find(model);
      t.status[s*2+k]=found==registry.end() || !found->second->ready || REX_LOAD_U32(model)!=found->second->resource?'x':'d';
    }
  }
  for(uint32_t p=0;p<e::kPlayers;++p)t.box[p]=REX_LOAD_U8(doa2u_neck::kPanels+p*doa2u_neck::kPanelStride+doa2u_neck::kPanelSlot);
  {
    std::lock_guard lock(registry_mutex);
    if(eye_owner_lines>=kEyeOwnerLines || eye_owners_logged==t)return;
    eye_owners_logged=t;++eye_owner_lines;
  }
  REXLOG_INFO("DOA2U eye owners: s0 p={} h=0x{:08x}/0x{:08x} r={}{} s1 p={} h=0x{:08x}/0x{:08x} r={}{} "
      "s2 p={} h=0x{:08x}/0x{:08x} r={}{} s3 p={} h=0x{:08x}/0x{:08x} r={}{} box={},{},{},{}",
      t.player[0],t.holder[0],t.holder[1],t.status[0],t.status[1],t.player[1],t.holder[2],t.holder[3],t.status[2],t.status[3],
      t.player[2],t.holder[4],t.holder[5],t.status[4],t.status[5],t.player[3],t.holder[6],t.holder[7],t.status[6],t.status[7],
      t.box[0],t.box[1],t.box[2],t.box[3]);
}
#endif
// DOA2U fix 5 (select-box portraits, Task 2; rulings R1, P4, P6, P7, P9, P12, P13): APPLY hands the box draw one
// decision per player p 0..3 (portraits[p], under neck_mutexes[p]), stamped with APPLY's frame (0x831013E4, written once
// per main-loop pass by sub_824F4398 after sub_824F4878, so APPLY and the box draw inside sub_824F4878 read the same
// value). The box draw's wrapper (portrait_before / portrait_after) copies them out and moves only a decision of its own
// frame. The counters are under registry_mutex; their line rides on the neck progress line's cadence.
namespace portrait=doa2u_portrait;
struct Portrait { uint32_t frame=0; float r=0.0f; uint8_t d2u=0; uint8_t character=0xFF; int32_t key=-1; bool decided=false; };
std::array<Portrait,4> portraits;
struct PortraitCounts { uint64_t raised=0,skipped_unkeyed=0,skipped_fight=0,zero_row=0,stale=0,shared_c=0,bad_c=0,key_conflict=0,late_restore=0; };
PortraitCounts portrait_counts;
#ifdef DOA4_DOA2U_PORTRAIT_TEST
// The test build's override (env DOA4_DOA2U_PORTRAIT_TEST, read once in InstallPackages before the hooks are set): the
// accepted rows replace the compiled table entirely.
std::optional<std::vector<portrait::Row>> portrait_override;
#endif
std::span<const portrait::Row> portrait_rows() {
#ifdef DOA4_DOA2U_PORTRAIT_TEST
  if(portrait_override)return *portrait_override;
#endif
  return portrait::kRows;
}
std::span<const portrait::Row> portrait_doa3_rows() {
#ifdef DOA4_DOA2U_PORTRAIT_TEST
  if(portrait_override)return *portrait_override;
#endif
  return portrait::kDoa3Rows;
}
// The guest layout (np_runs/d2u2lk/fix5/T0 RECON, T0b, T0c; ruling P4): the frame counter; the box's panel records
// (rec_p = kBoxRecords + 36 p: camera index u32 at +12, character byte at +25, viewport floats x, y, w, h at +28) whose
// first word is the box gate's first term; the panel enable bytes (sub_8252AE70); the camera records R_c (eye Vec3 +168,
// aim Vec3 +184, view +400, view*proj +528). sub_8231C348 allocates records 0..4 (its scan of +3836 ends at base + 25516
// = 5 records, recomp.1:28048-28062) and sub_8231D750 reads R_c only for c <= 4 (recomp.1:31039-31052).
constexpr uint32_t kFrameCounter=0x831013E4;
constexpr uint32_t kBoxRecords=0x82E762B0,kBoxRecordStride=36,kBoxEnable=0x831035F4;
constexpr uint32_t kCameraRecords=0x8320D110,kCameraStride=4336,kCameraCount=5;
constexpr std::array<uint32_t,4> kCameraGroups={168,184,400,528},kCameraGroupWords={3,3,16,16};  // 38 words
// in_box(p) (ruling P4, provisional): the box gate's two terms.
bool portrait_in_box(uint8_t* base,uint32_t p) { return REX_LOAD_U32(kBoxRecords)!=0 && REX_LOAD_U8(kBoxEnable+p)!=0; }
void neck_apply(PPCContext& ctx,uint8_t* base) {
  if(neck_off && arms_off)return;
#ifdef DOA4_DOA2U_EYE_COUNTERS
  // the owner log (test builds only) in its own try: a throw there writes nothing, never escapes the hook and never
  // skips the apply below
  if(!neck_off){try{eye_owner_log(base);}catch(...){}}
#endif
  namespace e=doa2u_eyes;namespace n=doa2u_neck;namespace a=doa2u_arms;
  try {
    uint64_t calls=0,corrections=0,model=0,mix=0,tworow=0,table=0,character=0,twoslot=0,rewritten=0,unpaired=0,stale=0,idle=0,holder_count=0;
    uint64_t a_calls=0,a_corrections=0,a_model=0,a_skipped_match=0,a_table=0,a_mix=0,a_holder=0,a_idle=0;
    uint64_t a_rewritten=0,a_unpaired=0,a_stale=0;
    PortraitCounts pc;  // DOA2U fix 5: this call's portrait counts (raised, skipped_unkeyed, skipped_fight, zero_row, key_conflict)
    std::array<NeckRejection,4> rejections{};  // at most one per slot
    size_t rejected=0;
    struct Fill { uint32_t player=0,slot=0; };
    std::array<Fill,4> fills{};  // the slots moved, in slot order: one fill each
    size_t filled=0;
    auto queue_fill=[&](uint32_t p,uint32_t s) {
      for(size_t i=0;i<filled;++i)if(fills[i].player==p && fills[i].slot==s)return;
      if(filled<fills.size())fills[filled++]={p,s};
    };
    {
      std::scoped_lock neck_lock(neck_mutexes[0],neck_mutexes[1],neck_mutexes[2],neck_mutexes[3]);
      struct Candidate { bool on=false; uint32_t player=0; uint8_t character=0xFF; int32_t key=-1; std::optional<n::Row> row[2]; bool doa2u_portrait=false; bool doa3_portrait=false; };
      struct ArmCandidate { bool on=false; uint32_t player=0; std::optional<a::ArmPivots> pivots[2]; };
      std::array<Candidate,4> slots{};
      std::array<ArmCandidate,4> arm_slots{};
      // DOA2U fix 5: every player's decision is stamped with this call's frame and cleared (no raise)
      const uint32_t frame=REX_LOAD_U32(kFrameCounter);
      if(!neck_off)for(auto& d:portraits)d=Portrait{frame};
      // (c) classify the slots
      for(uint32_t s=0;s<e::kEyeOwners;++s) {
        const uint32_t owner=e::kOwnerBase+s*e::kOwnerStride;
        const uint32_t p=REX_LOAD_U8(owner+e::kOwnerPlayer);
        if(p>=e::kPlayers)continue;
        bool all_pass=true,any_neck=false,any_arms=false,all_doa2u=true,all_doa3=true;
        std::optional<n::Row> row[2];
        std::optional<a::ArmPivots> arm_pivots[2];
        const Package* first=nullptr;  // fix 5: the first holder's package that passes the test (packages are never freed)
        bool held=false;               // fix 5: a non-null holder (an owner without one names no model: it decides nothing)
        for(uint32_t k=0;k<2;++k) {
          const uint32_t holder=REX_LOAD_U32(owner+e::kOwnerHolders+k*4);
          if(!holder)continue;
          const uint32_t model_object=REX_LOAD_U32(holder);
          std::lock_guard lock(registry_mutex);
          const auto pfound=prop_sidecars_bound.find(model_object);
          if(pfound!=prop_sidecars_bound.end() && pfound->second.ready && REX_LOAD_U32(model_object)==pfound->second.resource)continue;
          held=true;
          const auto found=registry.find(model_object);
          if(found==registry.end() || !found->second->ready || REX_LOAD_U32(model_object)!=found->second->resource){all_pass=false;continue;}
          if(!first)first=found->second->package.get();
          if(!portrait::IsDoa2uNames(found->second->package->names))all_doa2u=false;
          if(!portrait::IsDoa3Names(found->second->package->names))all_doa3=false;
          if(found->second->package->neck){row[k]=found->second->package->neck;any_neck=true;}
          if(found->second->package->arms){arm_pivots[k]=found->second->package->arms;any_arms=true;}
        }
        const bool active=neck_fill_slot(base,p)==s;
        if(!arms_off && any_arms) {
          ++a_calls;
          if(!active)++a_idle;
          else if(!all_pass)++a_mix;
          else {
            arm_slots[s].on=true;arm_slots[s].player=p;
            arm_slots[s].pivots[0]=arm_pivots[0];arm_slots[s].pivots[1]=arm_pivots[1];
          }
        }
        if(neck_off)continue;
        uint8_t slot_chr=0xFF;
        int32_t slot_key=-1;
        // fix 5 (P7): d2u, the key NN from the package's names, the slot's character byte; only the active slot
        // filling player p writes portraits[p] so a stale/idle higher slot sharing p (e.g. slot 2/3 after Tag) never
        // clobbers the live slot's character or key.
        if(held && active) {
          Portrait& decision=portraits[p];
          decision.d2u=first?1:0;
          slot_chr=REX_LOAD_U8(n::kSlotCharacters+s*n::kSlotCharacterStride+n::kSlotCharacterByte);
          decision.character=slot_chr;
          decision.key=-1;
          if(first){bool conflict=false;slot_key=portrait::KeyFromNames(first->names,&conflict);decision.key=slot_key;if(conflict)++pc.key_conflict;}
        }
        if(!any_neck) {
          if(first && active) {
            // Allow neck-less DOA2U/DOA3 costumes that carry an explicit table row (e.g. DOA3 Lei Fang) to apply
            // their select-box camera raise when all holders are registered and match the slot's live holders.
            if(all_pass) {
              const float r=all_doa2u
                  ? portrait::RaiseFor(portrait_rows(),slot_chr,slot_key)
                  : (all_doa3 ? portrait::RaiseFor(portrait_doa3_rows(),slot_chr,slot_key) : 0.0f);
              if(r!=0.0f) {
                bool holders_match=true;
                for(uint32_t k=0;k<2;++k)holders_match=holders_match && REX_LOAD_U32(n::kSlotHolders[k]+s*4)==REX_LOAD_U32(owner+e::kOwnerHolders+k*4);
                if(holders_match) {
                  Portrait& decision=portraits[p];
                  const bool in_box=portrait_in_box(base,p);
                  decision.r=portrait::RaiseApplies(true,in_box,r)?r:0.0f;
                  decision.decided=true;
                  if(decision.r!=0.0f)++pc.raised;else ++pc.skipped_fight;
                }
                continue;
              }
            }
            ++pc.skipped_unkeyed;
          }
          continue;  // retail, or a DOA2U/DOA3 costume without a neck role: not a neck call
        }
        ++calls;
        if(!active){++idle;continue;}  // the game fills p from another slot or not at all: no rejection
        if(!all_pass){++mix;++pc.skipped_unkeyed;rejections[rejected++]={"mix",p,s};continue;}
        slots[s].on=true;slots[s].player=p;slots[s].character=slot_chr;slots[s].key=slot_key;
        slots[s].row[0]=row[0];slots[s].row[1]=row[1];
        slots[s].doa2u_portrait=first && all_doa2u;slots[s].doa3_portrait=first && all_doa3;
      }
      // (d) two or more candidate slots naming one player: none of them moves; counted once for that player (it can not
      // fire while the gate above holds: the game names one slot per player)
      for(uint32_t p=0;p<e::kPlayers;++p) {
        uint32_t named=0,lowest=0;
        for(uint32_t s=0;s<4;++s)if(slots[s].on && slots[s].player==p){if(!named)lowest=s;++named;}
        if(named>=2) {
          ++twoslot;rejections[rejected++]={"twoslot",p,lowest};
          for(auto& c:slots)if(c.on && c.player==p)c.on=false;
        }
        uint32_t arm_named=0;
        for(uint32_t s=0;s<4;++s)if(arm_slots[s].on && arm_slots[s].player==p)++arm_named;
        if(arm_named>=2)for(auto& ac:arm_slots)if(ac.on && ac.player==p)ac.on=false;
      }
      // (e) the checks, first failing one ends the slot; (f) the move
      for(uint32_t s=0;s<4;++s) {
        const Candidate& c=slots[s];
        if(!c.on)continue;
        const uint32_t p=c.player;
        if(c.row[0] && c.row[1] && !neck_same_row(*c.row[0],*c.row[1])){++tworow;rejections[rejected++]={"tworow",p,s};continue;}
        const n::Row& row=c.row[0]?*c.row[0]:*c.row[1];
        if(row.character!=REX_LOAD_U8(n::kSlotCharacters+s*n::kSlotCharacterStride+n::kSlotCharacterByte)){++character;rejections[rejected++]={"character",p,s};continue;}
        const uint32_t pivots=REX_LOAD_U32(e::kPivotPointers+s*4);
        if(pivots<e::kImageBegin || pivots>e::kImageEnd-e::kPivotTableBytes){++table;rejections[rejected++]={"table",p,s};continue;}
        const uint32_t palette=e::kPalettes+p*e::kPaletteStride;
        n::Window& window=neck_windows[p];
        const n::Words9 source=window.Source(neck_words(base,palette));
        auto load=[&](uint32_t address){e::Matrix m;for(uint32_t i=0;i<16;++i)m[i]=std::bit_cast<float>(REX_LOAD_U32(address+i*4));return m;};
        const e::Matrix chest=load(palette+n::kChestSlot);
        e::Matrix head=load(palette+e::kHeadSlot);
        for(uint32_t j=0;j<3;++j)head[12+j]=std::bit_cast<float>(source[j]);
        n::Vec3 h4;
        for(uint32_t j=0;j<3;++j)h4[j]=std::bit_cast<float>(REX_LOAD_U32(pivots+n::kNeckPivotRow+j*4));
        if(!n::ModelHolds(chest,head,h4)){++model;rejections[rejected++]={"model",p,s};continue;}
        // the fill reads the slot's holder words; the owner's are last frame's copy of them (a model swap: no rejection)
        const uint32_t owner=e::kOwnerBase+s*e::kOwnerStride;
        bool held=true;
        for(uint32_t k=0;k<2;++k)held=held && REX_LOAD_U32(n::kSlotHolders[k]+s*4)==REX_LOAD_U32(owner+e::kOwnerHolders+k*4);
        if(!held){++holder_count;continue;}
        const n::Words9 moved=n::Moved(source,chest,row.v,h4);  // the same chest and h4 as the guard
        neck_store(base,palette,window.Begin(source,moved));
        ++corrections;
        {  // fix 5: the raise is keyed on this head move (design; user decision LK90); DOA2U and DOA3 use separate tables
          Portrait& decision=portraits[p];
          const float r=c.doa2u_portrait
              ? portrait::RaiseFor(portrait_rows(),c.character,c.key)
              : (c.doa3_portrait ? portrait::RaiseFor(portrait_doa3_rows(),c.character,c.key) : 0.0f);
          const bool in_box=portrait_in_box(base,p);
          decision.r=portrait::RaiseApplies(true,in_box,r)?r:0.0f;
          decision.decided=true;
          if(decision.r!=0.0f)++pc.raised;else if(!in_box)++pc.skipped_fight;else ++pc.zero_row;
        }
        queue_fill(p,s);
      }
      // (f2) draw-time 2-bone arm proportion solve (DOA2U/DOA3 Ein, Bass, Gen Fu, Bayman, Leon, Hayate, etc.)
      for(uint32_t s=0;s<4;++s) {
        const ArmCandidate& ac=arm_slots[s];
        if(!ac.on)continue;
        const uint32_t p=ac.player;
        if(ac.pivots[0] && ac.pivots[1] && !(*ac.pivots[0]==*ac.pivots[1]))continue;
        const a::ArmPivots& src_piv=ac.pivots[0]?*ac.pivots[0]:*ac.pivots[1];
        const uint32_t pivots=REX_LOAD_U32(e::kPivotPointers+s*4);
        if(pivots<e::kImageBegin || pivots>e::kImageEnd-e::kPivotTableBytes){++a_table;continue;}
        const uint32_t owner=e::kOwnerBase+s*e::kOwnerStride;
        bool held=true;
        for(uint32_t k=0;k<2;++k)held=held && REX_LOAD_U32(n::kSlotHolders[k]+s*4)==REX_LOAD_U32(owner+e::kOwnerHolders+k*4);
        if(!held){++a_holder;continue;}
        const uint32_t palette=e::kPalettes+p*e::kPaletteStride;
        a::Window& awin=arm_windows[p];
        const a::BankWords source_bank=awin.Source(arm_words(base,palette));
        a::BankWords moved_bank=source_bank;
        auto load=[&](uint32_t address){e::Matrix m;for(uint32_t i=0;i<16;++i)m[i]=std::bit_cast<float>(REX_LOAD_U32(address+i*4));return m;};
        auto load_vec3=[&](uint32_t address){a::Vec3 v;for(uint32_t j=0;j<3;++j)v[j]=std::bit_cast<float>(REX_LOAD_U32(address+j*4));return v;};
        const e::Matrix chest=load(palette+n::kChestSlot);
        uint16_t moved_mask=0;
        bool any_model_fail=false;
        for(size_t side=0;side<2;++side) {
          if(!src_piv.sides[side].Any())continue;
          const auto& spec=a::kSides[side];
          const auto& idx=a::kSideWindowIndices[side];
          a::SideMatrices live{};
          for(size_t k=0;k<a::kSideBoneCount;++k)live[k]=a::WordsToMatrix(source_bank[idx[k]]);
          const a::SideNativePivots d4{load_vec3(pivots+spec.pivot_shoulder),load_vec3(pivots+spec.pivot_elbow),load_vec3(pivots+spec.pivot_wrist)};
          if(!a::ModelHoldsSide(chest,live,d4)){any_model_fail=true;continue;}
          a::SideMatrices solved{};
          if(a::SolveSide(side,chest,live,d4,src_piv.sides[side],solved)) {
            for(size_t k=0;k<a::kSideBoneCount;++k) {
              moved_bank[idx[k]]=a::MatrixToWords(solved[k]);
              moved_mask|=uint16_t(1u<<idx[k]);
            }
          }
        }
        if(moved_mask!=0u) {
          arm_store(base,palette,moved_bank,moved_mask);
          awin.Begin(source_bank,moved_bank,moved_mask);
          ++a_corrections;
          queue_fill(p,s);
        } else if(any_model_fail) {
          ++a_model;
        } else {
          ++a_skipped_match;
        }
      }
      for(const auto& w:neck_windows){rewritten+=w.rewritten;unpaired+=w.unpaired;stale+=w.stale;}
      for(const auto& w:arm_windows){a_rewritten+=w.rewritten;a_unpaired+=w.unpaired;a_stale+=w.stale;}
    }
    // the game's fill of every moved slot, no mutex held (A3): the model entries copied before APPLY follow the move
    for(size_t i=0;i<filled;++i)neck_fill(ctx,base,fills[i].player,fills[i].slot);
    // (g) counters under registry_mutex alone; the lines after it is released
    bool progress=false,arm_progress=false;
    std::array<uint64_t,10> total{};
    std::array<uint64_t,8> arm_total{};
    PortraitCounts portrait_total;
    std::array<NeckRejection,4> lines{};
    size_t logged=0;
    {
      std::lock_guard lock(registry_mutex);
      PortraitCounts& t=portrait_counts;
      t.raised+=pc.raised;t.skipped_unkeyed+=pc.skipped_unkeyed;t.skipped_fight+=pc.skipped_fight;t.zero_row+=pc.zero_row;
      t.key_conflict+=pc.key_conflict;
      portrait_total=t;
      const uint64_t before=neck_calls;
      neck_calls+=calls;neck_corrections+=corrections;neck_model+=model;neck_mix+=mix;
      neck_tworow+=tworow;neck_table+=table;neck_character+=character;neck_twoslot+=twoslot;
      neck_idle+=idle;neck_holder+=holder_count;
      progress=before/kNeckProgressEvery!=neck_calls/kNeckProgressEvery;
      total={neck_calls,neck_corrections,neck_model,neck_mix,neck_tworow,neck_table,neck_character,neck_twoslot,neck_idle,neck_holder};
      const uint64_t a_before=arm_calls,a_corr_before=arm_corrections;
      arm_calls+=a_calls;arm_corrections+=a_corrections;arm_model+=a_model;arm_skipped_match+=a_skipped_match;
      arm_table+=a_table;arm_mix+=a_mix;arm_holder+=a_holder;arm_idle+=a_idle;
      arm_progress=(a_corr_before==0 && arm_corrections>0) || (a_before/kNeckProgressEvery!=arm_calls/kNeckProgressEvery);
      arm_total={arm_calls,arm_corrections,arm_model,arm_skipped_match,arm_table,arm_mix,arm_holder,arm_idle};
      for(size_t i=0;i<rejected && neck_rejections_logged<3;++i){++neck_rejections_logged;lines[logged++]=rejections[i];}
    }
    for(size_t i=0;i<logged;++i)REXLOG_ERROR("DOA2U neck rejected: {} player={} slot={}",lines[i].kind,lines[i].player,lines[i].slot);
    if(progress)
      REXLOG_INFO("DOA2U neck progress: calls={} corrections={} model={} mix={} tworow={} table={} character={} twoslot={} rewritten={} unpaired={} stale={} idle={} holder={}",
          total[0],total[1],total[2],total[3],total[4],total[5],total[6],total[7],rewritten,unpaired,stale,total[8],total[9]);
    if(progress) {
      const PortraitCounts& t=portrait_total;
      REXLOG_INFO("DOA2U portrait progress: raised={} skipped_unkeyed={} skipped_fight={} zero_row={} stale={} shared_c={} bad_c={} key_conflict={} late_restore={}",
          t.raised,t.skipped_unkeyed,t.skipped_fight,t.zero_row,t.stale,t.shared_c,t.bad_c,t.key_conflict,t.late_restore);
    }
    if(arm_progress)
      REXLOG_INFO("DOA2U arms progress: calls={} corrections={} model={} match={} table={} mix={} holder={} idle={} rewritten={} unpaired={} stale={}",
          arm_total[0],arm_total[1],arm_total[2],arm_total[3],arm_total[4],arm_total[5],arm_total[6],arm_total[7],a_rewritten,a_unpaired,a_stale);
  }catch(...){neck_error();}
}
void neck_restore(PPCContext& ctx,uint8_t* base) {
  (void)ctx;
  if(neck_off && arms_off)return;
  namespace e=doa2u_eyes;
  try {
    std::scoped_lock neck_lock(neck_mutexes[0],neck_mutexes[1],neck_mutexes[2],neck_mutexes[3]);
    for(uint32_t p=0;p<e::kPlayers;++p) {
      const uint32_t palette=e::kPalettes+p*e::kPaletteStride;
      if(!neck_off) {
        doa2u_neck::Window& window=neck_windows[p];
        if(window.open) {  // never End on a closed window: `unpaired` stays 0 (P6)
          if(const auto words=window.End(neck_words(base,palette)))neck_store(base,palette,*words);
        }
      }
      if(!arms_off) {
        doa2u_arms::Window& awin=arm_windows[p];
        if(awin.open) {
          doa2u_arms::BankWords restored{};
          if(const uint16_t restored_mask=awin.End(arm_words(base,palette),restored))
            arm_store(base,palette,restored,restored_mask);
        }
      }
    }
  }catch(...){neck_error();}
}
// DOA2U fix 5 (ruling P9): the box draw sub_8252B020's wrapper. BEFORE copies each player's decision out under its neck
// mutex alone and releases it at once (never held across the body: the draw hook takes neck_mutexes[actor] inside it, on
// this thread); for each enabled panel p (the box draws panels 0..3 in order, each enabled one calling sub_8231D750(c)
// and sub_8231DCD8 before its model draw, recomp.19:49595-49706) with a raise of this frame, a camera index c in 0..4 that
// no other enabled panel uses, it saves R_c's 38 words (eye, aim, view, view*proj) and lowers the camera (LowerCamera).
// At the end of the box's panel loop (portrait_loop_end, ruling P15) every saved word goes back bit-exact and, when a
// camera moved, sub_8231D750 (r3 = the last enabled panel's c, as the box passes it at recomp.19:49608/49637) and
// sub_8231DCD8 (no argument, 19:49640) run again, so the globals and the device words they derive are as the box left
// them before its effect draw and its final 2D step; the context is put back. AFTER (portrait_after) is the fallback.
// Never throws (one error line at most).
// words = R_c's 38 words as saved before the move; lowered = the same words read back after LowerCamera's stores (review
// N-3: the late put-back compares with them).
struct BoxMove { uint32_t c=0; std::array<uint32_t,38> words{},lowered{}; };
struct BoxState { std::array<BoxMove,4> moved{}; size_t count=0; uint32_t last_c=0; };
thread_local BoxState box_state;  // written by BEFORE, read and cleared by AFTER, on the thread that draws the box
std::atomic<bool> portrait_error_logged{false};
void portrait_put_back(uint8_t* base,BoxState& state);  // below, beside the loop end
void portrait_put_back_late(uint8_t* base,BoxState& state);
void portrait_error() {
  try{if(!portrait_error_logged.exchange(true))REXLOG_ERROR("DOA2U portrait: error");}catch(...){}
}
#ifdef DOA4_DOA2U_PORTRAIT_TEST
std::string portrait_number(std::optional<float> v) {
  if(!v)return "-";
  char text[32];
  const auto end=std::to_chars(text,text+sizeof text,*v);
  return end.ec==std::errc()?std::string(text,end.ptr):std::string("-");
}
// The instrument line (test build only), for every enabled panel of every box frame, after its camera moved.
void portrait_instrument(uint8_t* base,uint32_t frame,uint32_t p,const Portrait& d,float applied,uint32_t c,bool gate) {
  namespace e=doa2u_eyes;
  const uint32_t rec=kBoxRecords+p*kBoxRecordStride,palette=e::kPalettes+p*e::kPaletteStride;
  const float box_y=std::bit_cast<float>(REX_LOAD_U32(rec+32)),box_h=std::bit_cast<float>(REX_LOAD_U32(rec+40));
  portrait::EyeRow row;
  if(int32_t(c)>=0 && c<kCameraCount) {
    portrait::Vec3 mid;
    for(uint32_t j=0;j<3;++j)
      mid[j]=(std::bit_cast<float>(REX_LOAD_U32(palette+e::kEyeSlots[0]+(12+j)*4))+std::bit_cast<float>(REX_LOAD_U32(palette+e::kEyeSlots[1]+(12+j)*4)))/2.0f;
    const uint32_t cam=kCameraRecords+c*kCameraStride;
    portrait::Matrix view,view_proj;
    for(uint32_t i=0;i<16;++i){view[i]=std::bit_cast<float>(REX_LOAD_U32(cam+400+i*4));view_proj[i]=std::bit_cast<float>(REX_LOAD_U32(cam+528+i*4));}
    row=portrait::BoxEyeRow(mid,view,view_proj,box_y,box_h);
  }
  const bool own=d.frame==frame;
  REXLOG_INFO("DOA2U box eyes: f={} p={} chr={} key={} d2u={} r={} gate={}{} c={} eye_px={} ndc_y={} depth={} px_per_m={} box_y={} box_h={}",
      frame,p,int(REX_LOAD_U8(rec+25)),own?std::to_string(d.key):std::string("-"),own?std::to_string(int(d.d2u)):std::string("-"),
      portrait_number(applied),gate?1:0,1,int32_t(c),portrait_number(row.eye_px),portrait_number(row.ndc_y),
      portrait_number(row.depth),portrait_number(row.px_per_m),portrait_number(box_y),portrait_number(box_h));
}
#endif
void portrait_before(PPCContext& ctx,uint8_t* base) {
  (void)ctx;
  BoxState& state=box_state;
  // Review M-1: words a body left moved without AFTER (a throw out of the generated body: under /EHsc the compiler may
  // treat the extern "C" body as not throwing and skip the wrapper's scope guard) go back before they could be saved
  // again as the baseline; counted `late_restore` (once per BEFORE that found words left moved, whether or not every
  // word went back), as the fallback does. Review N-3: only the words that still hold the lowered value go back.
  if(state.count) {
    try {
      portrait_put_back_late(base,state);
      std::lock_guard lock(registry_mutex);
      ++portrait_counts.late_restore;
    }catch(...){portrait_error();}
  }
  state=BoxState{};
  try {
    const uint32_t frame=REX_LOAD_U32(kFrameCounter);
    std::array<Portrait,4> decided;
    for(uint32_t p=0;p<4;++p){std::lock_guard lock(neck_mutexes[p]);decided[p]=portraits[p];}  // copied; released here
    std::array<bool,4> on{};
    std::array<uint32_t,4> camera{};
    for(uint32_t p=0;p<4;++p) {
      on[p]=REX_LOAD_U8(kBoxEnable+p)!=0;
      if(!on[p])continue;
      camera[p]=REX_LOAD_U32(kBoxRecords+p*kBoxRecordStride+12);
      state.last_c=camera[p];  // the box's last sub_8231D750 call is the highest enabled panel's
    }
    uint64_t stale=0,shared_c=0,bad_c=0;
    for(uint32_t p=0;p<4;++p) {
      if(!on[p])continue;
      const Portrait& d=decided[p];
      const uint32_t c=camera[p];
      float applied=0.0f;
      if(d.r!=0.0f) {
        bool shared=false;
        for(uint32_t q=0;q<4;++q)shared=shared || (q!=p && on[q] && camera[q]==c);
        if(d.frame!=frame)++stale;
        else if(int32_t(c)<0 || c>=kCameraCount)++bad_c;
        else if(shared)++shared_c;
        else {
          const uint32_t cam=kCameraRecords+c*kCameraStride;
          BoxMove move;
          move.c=c;
          size_t i=0;
          for(size_t g=0;g<4;++g)for(uint32_t w=0;w<kCameraGroupWords[g];++w)move.words[i++]=REX_LOAD_U32(cam+kCameraGroups[g]+w*4);
          portrait::Vec3 eye,aim;
          portrait::Matrix view,view_proj;
          for(size_t j=0;j<3;++j){eye[j]=std::bit_cast<float>(move.words[j]);aim[j]=std::bit_cast<float>(move.words[3+j]);}
          for(size_t j=0;j<16;++j){view[j]=std::bit_cast<float>(move.words[6+j]);view_proj[j]=std::bit_cast<float>(move.words[22+j]);}
          state.moved[state.count++]=move;  // saved before the first store
          portrait::LowerCamera(d.r,eye,aim,view,view_proj);
          for(uint32_t j=0;j<3;++j){REX_STORE_U32(cam+168+j*4,std::bit_cast<uint32_t>(eye[j]));REX_STORE_U32(cam+184+j*4,std::bit_cast<uint32_t>(aim[j]));}
          for(uint32_t j=0;j<16;++j){REX_STORE_U32(cam+400+j*4,std::bit_cast<uint32_t>(view[j]));REX_STORE_U32(cam+528+j*4,std::bit_cast<uint32_t>(view_proj[j]));}
          {  // review N-3: all 38 words as lowered, read back (a word LowerCamera left as it was is saved too)
            BoxMove& saved=state.moved[state.count-1];
            size_t k=0;
            for(size_t g=0;g<4;++g)for(uint32_t w=0;w<kCameraGroupWords[g];++w)saved.lowered[k++]=REX_LOAD_U32(cam+kCameraGroups[g]+w*4);
          }
          applied=d.r;
        }
      }
#ifdef DOA4_DOA2U_PORTRAIT_TEST
      try{portrait_instrument(base,frame,p,d,applied,c,REX_LOAD_U32(kBoxRecords)!=0);}catch(...){}
#else
      (void)applied;
#endif
    }
    if(stale || shared_c || bad_c) {
      std::lock_guard lock(registry_mutex);
      portrait_counts.stale+=stale;portrait_counts.shared_c+=shared_c;portrait_counts.bad_c+=bad_c;
    }
  }catch(...){portrait_error();}
}
// Every saved camera word back, bit-exact; the moves are then forgotten (count 0; last_c kept for the re-copy).
void portrait_put_back(uint8_t* base,BoxState& state) {
  for(size_t m=state.count;m-->0;) {
    const BoxMove& move=state.moved[m];
    const uint32_t cam=kCameraRecords+move.c*kCameraStride;
    size_t i=0;
    for(size_t g=0;g<4;++g)for(uint32_t w=0;w<kCameraGroupWords[g];++w)REX_STORE_U32(cam+kCameraGroups[g]+w*4,move.words[i++]);
  }
  state.count=0;
}
// Review N-3: BEFORE's late put-back (words a body left moved, AFTER skipped) restores a saved word only where the record
// still holds the value lowering wrote; a word the game rewrote since keeps the game's value (and the next BEFORE saves
// it as the baseline). A game write equal to the lowered value cannot be told apart and is put back. Only the late path
// compares: the loop end and AFTER keep portrait_put_back.
void portrait_put_back_late(uint8_t* base,BoxState& state) {
  for(size_t m=state.count;m-->0;) {
    const BoxMove& move=state.moved[m];
    const uint32_t cam=kCameraRecords+move.c*kCameraStride;
    size_t i=0;
    for(size_t g=0;g<4;++g)for(uint32_t w=0;w<kCameraGroupWords[g];++w,++i) {
      const uint32_t at=cam+kCameraGroups[g]+w*4;
      if(REX_LOAD_U32(at)==move.lowered[i])REX_STORE_U32(at,move.words[i]);
    }
  }
  state.count=0;
}
// Ruling P15 (review C-1): the put-back and the re-copy run at the END OF THE BOX'S PANEL LOOP, at the entry of
// sub_82733A90 when it is the box's call right after the loop (lr kPortraitLoopEndReturn = 0x8252B17C,
// recomp.19:49707-49709), reached through source_portrait_loop_end_hook from the one hook on sub_82733A90
// (src/doa4_alpha_select_hooks.cpp). So the effect draw, sub_82758800 and the box's final step sub_8276F078 (its 2D
// matrices and shader constants c21-c28, 19:49761-49765) all come after it and see what the box would have left. Every
// path through a panel iteration reaches that call: the iteration's branches (49601, 49612, 49616, 49626, 49648, 49656,
// 49675) all land inside the loop at 0x8252B0F0..0x8252B164, and the loop's only exit is the fall-through at 49706 into
// 49707. Any other caller (another lr): nothing.
void portrait_loop_end(PPCContext& ctx,uint8_t* base) {
  if(uint32_t(ctx.lr)!=kPortraitLoopEndReturn)return;
  BoxState& state=box_state;
  try {
    if(!state.count)return;
    portrait_put_back(base,state);
    ContextGuard guard(ctx);
    ctx.r3.u64=state.last_c;  // lwz r3,-13(r30): the u32 zero-extended
    ctx.lr=0x8252B100;
    sub_8231D750(ctx,base);
    ctx.lr=0x8252B104;
    sub_8231DCD8(ctx,base);
  }catch(...){portrait_error();}
}
// The fallback (the wrapper's scope guard, on a normal exit of sub_8252B020; a throw out of the body may skip it, review
// M-1, N-2, and BEFORE's late path then takes over): words still unrestored (the loop end was not reached) are put back
// WITHOUT the re-copy and counted `late_restore`.
void portrait_after(PPCContext& ctx,uint8_t* base) {
  (void)ctx;
  BoxState& state=box_state;
  try {
    if(state.count) {
      portrait_put_back(base,state);
      std::lock_guard lock(registry_mutex);
      ++portrait_counts.late_restore;
    }
  }catch(...){portrait_error();}
  state=BoxState{};
}
uint64_t grid_select(uint8_t* base,uint32_t descriptor) {
  try {
    const auto instance=grid_instance(base,descriptor);
    if(!instance || instance->package->grids.records.empty())return 0;
    if(REX_LOAD_U32(descriptor+100) && (REX_LOAD_U8(descriptor+9) || REX_LOAD_U8(descriptor+10)))return 0;
    const auto* rule=d2::MatchGrid(instance->package->grids,{REX_RAW_ADDR(descriptor),56},REX_RAW_ADDR(REX_LOAD_U32(descriptor+84)),REX_RAW_ADDR(REX_LOAD_U32(descriptor+104)));
    return rule?(uint64_t(instance->generation)<<32)|rule->source:0;
  } catch(const std::exception& e) {
    std::lock_guard lock(registry_mutex);++grid_failures;
    if(grid_failures<=3)REXLOG_ERROR("DOA2U grid selection rejected: {}",e.what());return 0;
  }
}
void grid_complete(PPCContext& ctx,uint8_t* base,uint32_t descriptor,uint32_t selector,uint64_t ticket) {
  ContextGuard guard(ctx);
  try {
    const auto instance=grid_instance(base,descriptor);
    require(instance && instance->generation==uint32_t(ticket>>32),"grid instance changed during emission");
    const auto* rule=d2::MatchGrid(instance->package->grids,{REX_RAW_ADDR(descriptor),56},REX_RAW_ADDR(REX_LOAD_U32(descriptor+84)),REX_RAW_ADDR(REX_LOAD_U32(descriptor+104)));
    require(rule && rule->source==uint32_t(ticket),"grid descriptor changed during emission");
    uint64_t calls;
    {std::lock_guard lock(registry_mutex);calls=++instance->grid_calls[descriptor];++grid_writes;
      if(calls==1 || grid_writes%600==0)REXLOG_INFO("DOA2U grid terminal progress: generation={} source={:X} columns={} rows={} writes={} failures={}",
        instance->generation,rule->source,uint32_t(REX_LOAD_U8(descriptor+6)),uint32_t(REX_LOAD_U8(descriptor+7)),grid_writes,grid_failures);}
    if(!capture_enabled || (calls!=1 && calls!=120 && calls!=360 && calls!=1200))return;
    const auto owner=REX_LOAD_U32(descriptor+124),part=REX_LOAD_U32(descriptor+128);
    const auto model=REX_LOAD_U32(REX_LOAD_U32(owner+0x38708+part*4));
    const uint32_t target=REX_LOAD_U16(descriptor+4),columns=REX_LOAD_U8(descriptor+6),rows=REX_LOAD_U8(descriptor+7),bone=REX_LOAD_U8(descriptor+2);
    const auto decl=declaration(base,model,target),stream=REX_LOAD_U32(decl),count=REX_LOAD_U32(decl+20);
    const auto stride=REX_LOAD_U32(stream+4),buffer=REX_LOAD_U32(stream+8);
    require(buffer && count>0 && count<20000 && stride==32,"grid diagnostic stream layout");
    const auto pointer=REX_LOAD_U32(buffer+12)&~3u,extent=count*stride;
    require(pointer && (REX_LOAD_U32(buffer+16)&0x3fffffcu)>=extent,"grid diagnostic stream extent");
    const auto bank=REX_LOAD_U32(owner+0x38704),table=REX_LOAD_U32(descriptor+72);
    require(bank && table && (bone<32 || bone==128),"grid diagnostic physical banks");
    const auto file=capture_root/("grid-"+std::to_string(instance->generation)+"-"+std::to_string(rule->source)+"-"+std::to_string(calls)+".bin");
    std::ofstream f(file,std::ios::binary);require(bool(f),"cannot open grid capture");
    f.write("D2GCAP1\0",8);
    for(uint32_t v:{instance->generation,rule->source,uint32_t(target),REX_LOAD_U32(0x831013E4),selector,
        uint32_t(columns),uint32_t(rows),uint32_t(bone),count,stride,model,instance->resource,descriptor,owner,pointer,extent})write_u32(f,v);
    f.write(reinterpret_cast<const char*>(instance->package->hash.data()),32);write_matrix(f,matrix(base,bone==128?owner+0x38430:bank+bone*64));
    for(unsigned col=0;col<columns;++col){
      const auto nodes=REX_LOAD_U32(table+col*32+20);require(nodes,"grid node array missing");
      for(unsigned row=0;row<=rows;++row)for(unsigned axis=0;axis<3;++axis)write_u32(f,REX_LOAD_U32(nodes+row*64+axis*4));
    }
    f.write(reinterpret_cast<const char*>(REX_RAW_ADDR(pointer)),extent);require(bool(f),"cannot write grid capture");
  } catch(const std::exception& e) {
    std::lock_guard lock(registry_mutex);++grid_failures;
    if(grid_failures<=3)REXLOG_ERROR("DOA2U grid completion rejected: {}",e.what());
  }
}
bool head_chain(PPCContext& ctx,uint8_t* base,uint32_t descriptor,bool reset) {
  const auto bone=REX_LOAD_U8(descriptor+1);
  if(bone>1 || REX_LOAD_U8(descriptor+2)!=1) return false;
  const auto owner=REX_LOAD_U32(descriptor+0x68),index=REX_LOAD_U32(descriptor+0x6c);
  if(!owner || index>1) return false;
  const auto holder=REX_LOAD_U32(owner+0x38708+index*4);
  if(!holder) return false;
  const auto model=REX_LOAD_U32(holder);
  std::shared_ptr<Instance> instance;
  {
    std::lock_guard lock(registry_mutex);const auto found=registry.find(model);
    if(found==registry.end() || !found->second->ready || REX_LOAD_U32(model)!=found->second->resource) return false;
    instance=found->second;
  }
  const auto& head_chains=instance->package->head_chains;
  const bool hashed_body_lists=instance->package->hashed_body_lists;
  if(head_chains.empty() || (!hashed_body_lists && bone!=1)) return false;
  ContextGuard guard(ctx);
  try {
    const auto body=REX_LOAD_U32(descriptor+0x4c);if(!body)return false;
    std::vector<uint8_t> signature(hashed_body_lists?104:100);
    std::memcpy(signature.data(),REX_RAW_ADDR(descriptor),72);
    std::fill_n(signature.begin()+32,4,0);std::fill_n(signature.begin()+48,4,0);
    if(hashed_body_lists) {
      unsigned count=0;while(count<32 && REX_LOAD_U8(body+count*28+1)!=255)++count;
      if(count==0 || count>=32)return false;
      const auto body_hash=Sha256(std::span<const uint8_t>(REX_RAW_ADDR(body),size_t(count)*28+4));
      std::copy(body_hash.begin(),body_hash.end(),signature.begin()+72);
    } else std::memcpy(signature.data()+72,REX_RAW_ADDR(body),28);
    const auto found=std::find_if(head_chains.begin(),head_chains.end(),[&](const auto& rule){return signature==rule.signature;});
    if(found==head_chains.end()) return false; // Declared native fallback for unsupported variants.
    // Ein's DOA2U/DOA3 outer hair chains (`ch[0]`/`ch[3]` front bangs on mat[18], `ch[6]`/`ch[7]`
    // outer side hair on mat[17]) use looser dynamics (disp/ret = 0.55/0.60) and inward rest bias
    // than the inner side-hair layer directly underneath them (`ch[4]`/`ch[5]` on mat[15], 0.40/0.50).
    // During stance and idle sway, mat[18] swings 5-11 mm behind mat[15]'s static brow-row ridge and
    // mat[17] swings inward through mat[15] on the side of the head. Matching mat[15]'s 0.40/0.50
    // dynamics and giving mat[18] `rest.z = -0.005` and mat[17] `rest.x = +-0.014` keeps both outer
    // layers cleanly outside mat[15] across all poses without distorting Ein's silhouette.
    d2::HeadChainTuning ein_hair_tuning{};
    const d2::HeadChainTuning* tuning = nullptr;
    const bool is_ein = (instance->package->neck && instance->package->neck->character == 3u) ||
                        (instance->package->eyes && instance->package->eyes->character == 3u);
    if (is_ein && bone == 1u) {
      const uint32_t cnt = REX_LOAD_U8(descriptor);
      const float disp = std::bit_cast<float>(REX_LOAD_U32(descriptor + 12u));
      const float ret = std::bit_cast<float>(REX_LOAD_U32(descriptor + 16u));
      const float rest_x = std::bit_cast<float>(REX_LOAD_U32(descriptor + 36u));
      const float rest_z = std::bit_cast<float>(REX_LOAD_U32(descriptor + 44u));
      if (disp > 0.50f && ret > 0.55f && rest_z < -0.010f) {
        if ((cnt == 5u || cnt == 6u) && std::fabs(rest_x) > 0.008f) {
          ein_hair_tuning = {false, 0.0f, true, -0.005f, true, 0.40f, 0.50f};
          tuning = &ein_hair_tuning;
        } else if (cnt == 3u && std::fabs(rest_x) > 0.005f) {
          ein_hair_tuning = {true, rest_x < 0.0f ? -0.014f : 0.014f, false, 0.0f, true, 0.40f, 0.50f};
          tuning = &ein_hair_tuning;
        }
      }
    }
    // Kasumi's DOA2U h0 (HAIR_DOWN) outer back-hair chains (ch[8] left, ch[9] right) share 18 bridge triangles with
    // inner back-hair chains ch[10]/ch[11] inside one connected back-hair curtain, but their anchors sit 4 cm farther
    // forward (anc_z=-0.0086 vs -0.0483) with 2.5x weaker backward rest bias (rest_z=-0.004 vs -0.010). During her DOA4
    // stance head turn, ch[8]/ch[9] cross the chest rounded-box z_mid plane (+0.0095) and snap forward over her
    // shoulder while ch[10]/ch[11] remain behind her back, splitting a vertical strand off the back curtain. Raising
    // local rest.z to -0.016 aligns ch[8]/ch[9]'s flip threshold with ch[10]/ch[11] (0 splits across fighting stances,
    // <3 mm change to neutral hanging silhouette). Matches exclusively kas00-part-h0 and kas12-part-own13 ch[8]/ch[9].
    if (!tuning && bone == 1u) {
      const uint32_t cnt = REX_LOAD_U8(descriptor);
      const float length = std::bit_cast<float>(REX_LOAD_U32(descriptor + 4u));
      const float anc_x = std::bit_cast<float>(REX_LOAD_U32(descriptor + 20u));
      const float anc_y = std::bit_cast<float>(REX_LOAD_U32(descriptor + 24u));
      const float anc_z = std::bit_cast<float>(REX_LOAD_U32(descriptor + 28u));
      const float rest_x = std::bit_cast<float>(REX_LOAD_U32(descriptor + 36u));
      const float rest_y = std::bit_cast<float>(REX_LOAD_U32(descriptor + 40u));
      const float rest_z = std::bit_cast<float>(REX_LOAD_U32(descriptor + 44u));
      if (cnt == 10u &&
          std::fabs(length - 0.047f) < 0.002f &&
          std::fabs(std::fabs(anc_x) - 0.0669f) < 0.002f &&
          std::fabs(anc_y - 0.1359f) < 0.002f &&
          std::fabs(anc_z - (-0.0086f)) < 0.002f &&
          std::fabs(rest_x) < 0.001f &&
          std::fabs(rest_y - (-0.010f)) < 0.002f &&
          std::fabs(rest_z - (-0.004f)) < 0.001f) {
        ein_hair_tuning = {false, 0.0f, true, -0.016f, false, 0.0f, 0.0f};
        tuning = &ein_hair_tuning;
      }
    }
    auto sample=d2::EvaluateNativeHeadChain(ctx,base,descriptor,reset,tuning);
    const auto frame=REX_LOAD_U32(0x831013E4);
    uint64_t calls;
    {
      std::lock_guard lock(registry_mutex);calls=++instance->chain_calls[descriptor];
      if(reset)++head_resets;
      else {
        ++head_steps;
        const auto last=instance->chain_frames.find(descriptor);
        if(last!=instance->chain_frames.end() && last->second==frame)++head_same_frame_steps;
        instance->chain_frames[descriptor]=frame;
      }
    }
    if(capture_enabled && (reset || calls==2 || calls==120 || calls==360 || calls==1200)) {
      const auto name="chain-"+std::to_string(found->source)+"-"+std::to_string(instance->generation)+"-"+
          std::to_string(descriptor)+"-"+std::to_string(calls)+".bin";
      d2::WriteNativeHeadChainSample(capture_root/name,sample,frame,uint32_t(calls));
    }
    d2::CommitNativeHeadChain(base,sample);
    {
      std::lock_guard lock(registry_mutex);
      if(reset || head_steps%600==0)REXLOG_INFO("DOA2U source-chain progress: resets={} steps={} failures={} same_frame_steps={} dt={:.6g}",
          head_resets,head_steps,head_failures,head_same_frame_steps,sample.timestep);
    }
    return true;
  } catch(const std::exception& e) {
    std::lock_guard lock(registry_mutex);++head_failures;
    if(head_failures<=3)REXLOG_ERROR("DOA2U source-chain rejected: {}",e.what());
    return false;
  }
}
void draw(PPCContext& ctx,uint8_t* base,uint32_t target,uint32_t composed) {
  if (doa4::rpo::rollback::GpuDiscardActive() || doa4::np::RollbackResimActive()) return;  // a re-simulated frame
  const uint32_t holder=REX_LOAD_U32(0x8302B908);
  if(!holder) return;
  const uint32_t model=REX_LOAD_U32(holder);
  std::shared_ptr<Instance> instance;
  {
    std::lock_guard lock(registry_mutex);
    const auto entry=registry.find(model);
    if(entry==registry.end() || !entry->second->ready || REX_LOAD_U32(model)!=entry->second->resource) return;
    instance=entry->second;
  }
  const auto& package=*instance->package;
  const auto found=std::find_if(package.mapping.begin(),package.mapping.end(),[&](const auto& row){return row.target==target;});
  if(found==package.mapping.end()) return;
  ContextGuard context_guard(ctx);
  uint32_t table=0; bool acquired=false;
  try {
    const uint32_t actor=REX_LOAD_U32(0x8302B8E8), slot=REX_LOAD_U32(0x8302B8DC);
    const uint32_t bank_address=REX_LOAD_U32(0x8302B8D4), root_address=REX_LOAD_U32(0x8302B8D0);
    const uint32_t selected=REX_LOAD_U32(0x83301930), frame=REX_LOAD_U32(0x831013E4);
    require(actor<4 && slot<4 && selected<2 && bank_address && root_address && composed,"invalid live draw context");
    const auto root=matrix(base,root_address), actual_draw=matrix(base,composed);
    d2::BoneBank local,physical;
    for(size_t i=0;i<32;++i) {
      local[i]=matrix(base,bank_address+uint32_t(i)*64);
      physical[i]=d2::Multiply(root,local[i]);
    }
    // DOA2U fix 4b: APPLY moves row 3 of bones 1, 17 and 21 in palette `actor`, so an object on one of them has two
    // right frames. Its matrix is refilled after APPLY, in a fight by APPLY's own fill (neck_fill, A3) and in the select box
    // by the game (sub_82411948 -> sub_8234EDD8 -> sub_823538E0): the live, moved frame, the usual one. A draw the fill did
    // not reach carries the matrix the game composed before APPLY: `reference` takes row 3 from that player's window
    // (GuardRow: the pristine words, or the live ones when the window is closed or the game rewrote the bone). The guard
    // accepts either whole frame; that cannot misplace the piece, since Evaluate lands it at physical[bone1] either way.
    // Every other object has only the live frame.
    auto reference=physical[found->draw_bone];
    const auto moved=std::find(doa2u_neck::kMovedBones.begin(),doa2u_neck::kMovedBones.end(),found->draw_bone);
    const auto arm_idx=doa2u_arms::WindowIndexForBone(found->draw_bone);
    if(!neck_off && moved!=doa2u_neck::kMovedBones.end() && bank_address==doa2u_eyes::kPalettes+actor*doa2u_eyes::kPaletteStride) {
      const auto b=size_t(moved-doa2u_neck::kMovedBones.begin());
      std::array<uint32_t,3> row;
      {
        std::lock_guard lock(neck_mutexes[actor]);
        row=neck_windows[actor].GuardRow(b,neck_words(base,bank_address));
      }
      auto bone=local[found->draw_bone];
      for(size_t j=0;j<3;++j) bone[12+j]=std::bit_cast<float>(row[j]);
      reference=d2::Multiply(root,bone);
    } else if(!arms_off && arm_idx && bank_address==doa2u_eyes::kPalettes+actor*doa2u_eyes::kPaletteStride) {
      doa2u_arms::BoneWords bw{};
      {
        std::lock_guard lock(neck_mutexes[actor]);
        bw=arm_windows[actor].GuardBone(*arm_idx,arm_bone_words(base,bank_address,found->draw_bone));
      }
      d2::Matrix bone{};
      for(size_t j=0;j<16;++j) bone[j]=std::bit_cast<float>(bw[j]);
      reference=d2::Multiply(root,bone);
    }
    double difference=0,live_difference=0;
    for(size_t i=0;i<16;++i) {
      difference=std::max(difference,std::abs(actual_draw[i]-reference[i]));
      live_difference=std::max(live_difference,std::abs(actual_draw[i]-physical[found->draw_bone][i]));
    }
    difference=std::min(difference,live_difference);
    require(difference<3e-5,"actual object attachment differs from declared source draw frame");
    // Source frame construction belongs to the model bank before actor/world
    // placement. Native physical forearms already contain their first blend.
    const auto source_local=d2::AdaptPhysicalFrames(package.surface,local);
    for(size_t i=0;i<32;++i) physical[i]=d2::Multiply(root,source_local[i]);
    const auto index=size_t(found-package.mapping.begin());
    const auto& object=package.surface.objects[index];
    const auto arm_physical=physical; // Wing helpers occupy a separate source namespace.
    if(object.bone1>=26 && object.bone2>=26 && std::any_of(package.accessories.begin(),package.accessories.end(),[](const auto& r){return r.kind==7;})){
      std::lock_guard lock(registry_mutex);require(instance->wings_ready,"wing controller has not published its frames");for(unsigned k=0;k<6;++k)physical[k+26]=instance->wing_frames[k];
    }
    std::vector<d2::Vertex> native_arm_input;
    std::vector<d2::Vertex> values;
    if(package.arm_roll.arms.empty())values=d2::Evaluate(object,physical,actual_draw);
    else {
      for(const auto& rule:package.arm_roll.arms)if(rule.native_inputs.contains(object.source_object)){
        const auto native_target=rule.native_inputs.at(object.source_object);
        require(native_target!=target,"Arm render output overlaps physics input");
        const auto decl=declaration(base,model,native_target),stream=REX_LOAD_U32(decl),buffer=REX_LOAD_U32(stream+8);
        require(buffer&&REX_LOAD_U32(stream+4)==32&&REX_LOAD_U32(decl+20)==found->vertices,"Native arm input layout differs");
        const auto pointer=REX_LOAD_U32(buffer+12)&~3u;
        require(pointer&&(REX_LOAD_U32(buffer+16)&0x3fffffcu)>=found->vertices*32,"Native arm input extent");
        for(uint32_t k=0;k<found->vertices;++k){d2::Vertex v;for(unsigned j=0;j<3;++j){v.position[j]=std::bit_cast<float>(REX_LOAD_U32(pointer+k*32+j*4));v.normal[j]=std::bit_cast<float>(REX_LOAD_U32(pointer+k*32+12+j*4));}native_arm_input.push_back(v);}
      }
      std::lock_guard lock(registry_mutex);
      if(instance->arm_roll_frame_number!=frame || instance->arm_roll_source!=arm_physical){
        instance->arm_roll_frame=d2::PrepareArmRoll(package.arm_roll,package.surface,arm_physical);
        instance->arm_roll_source=arm_physical;
        instance->arm_roll_frame_number=frame;
      }
      values=d2::EvaluateArmRoll(package.arm_roll,instance->arm_roll_frame,object,physical,actual_draw,native_arm_input);
    }
    // Weighted output and source approximate forearm rotations can change
    // normal length. The rigid shader assumes unit inputs. Keep raw arithmetic
    // in the source evaluator and normalize only at the render boundary.
    if(object.kind==2 || package.surface.forearm_frames || !package.arm_roll.arms.empty()) for(auto& value:values) {
      double length=0;for(auto component:value.normal) length+=component*component;
      require(std::isfinite(length) && length>1e-24,"degenerate source draw normal");
      length=std::sqrt(length);for(auto& component:value.normal) component/=length;
    }
    // This private guest stack frame survives all nested acquire/complete calls.
    ctx.r1.u64-=0x800; table=ctx.r1.u32+0x100;
    DOA4_RB_ANNOUNCE(REX_RAW_ADDR(table),0x100);
    std::memset(REX_RAW_ADDR(table),0,0x100);
    ctx.r3.u64=table; ctx.r4.u64=holder; ctx.r5.u64=target;ctx.r6.u64=0x83301930;ctx.r7.u64=1;
    sub_82377B18(ctx,base); acquired=ctx.r3.u32>0;
    require(ctx.r3.u32==1,"source object requires exactly one dynamic stream");
    const auto pointer=REX_LOAD_U32(table+4),extent=REX_LOAD_U32(table+8),stride=REX_LOAD_U32(table+12);
    require(pointer && stride==32 && extent==found->vertices*32 && REX_LOAD_U32(table+16)==0,
            "live stream violates source output contract");
    DOA4_RB_ANNOUNCE(REX_RAW_ADDR(pointer),extent);
    d2::WriteVertices({REX_RAW_ADDR(pointer),extent},stride,0,12,values);
    uint64_t calls;
    {
      std::lock_guard lock(registry_mutex);
      calls=++instance->object_calls[target]; ++instance->writes; ++total_writes;
      if(total_writes%600==0)
        REXLOG_INFO("DOA2U surface progress: bindings={} writes={} failures={}",total_bindings,total_writes,total_failures);
    }
    if(capture_enabled && (calls==1 || calls==120 || calls==360 || calls==1200 || calls==2400 || calls==3000 || calls==3600)) {
      const auto file=capture_root/("surface-"+std::to_string(instance->generation)+"-"+
          std::to_string(actor)+"-"+std::to_string(target)+"-"+std::to_string(calls)+".bin");
      std::ofstream f(file,std::ios::binary);
      require(bool(f),"cannot open live surface capture");
      f.write("D2CAP4\0",8);
      for(auto v:{found->vertices,found->source,target,actor,slot,frame,selected,stride,uint32_t(calls)}) write_u32(f,v);
      for(const auto& m:physical) write_matrix(f,m);
      write_matrix(f,actual_draw);
      f.write(reinterpret_cast<const char*>(REX_RAW_ADDR(pointer)),extent);
      const auto& neighbors=found->neighbors;
      write_u32(f,uint32_t(neighbors.size()));
      for(auto neighbor:neighbors) capture_neighbor(f,ctx,base,model,neighbor);
      for(auto address:{model,instance->resource,pointer,extent,root_address,bank_address,composed}) write_u32(f,address);
      write_matrix(f,root);
      for(const auto& m:local) write_matrix(f,m);
      f.write(reinterpret_cast<const char*>(package.hash.data()),package.hash.size());
      require(bool(f),"cannot write live surface capture");
      if(!package.arm_roll.arms.empty()){
        const auto roll_file=capture_root/("roll-"+std::to_string(instance->generation)+"-"+std::to_string(actor)+"-"+std::to_string(target)+"-"+std::to_string(calls)+".bin");
        std::ofstream rf(roll_file,std::ios::binary);require(bool(rf),"cannot open roll capture");rf.write("D2RCAP1\0",8);
        for(auto angle:instance->arm_roll_frame.angles)write_u32(rf,std::bit_cast<uint32_t>(float(angle)));
        write_u32(rf,uint32_t(native_arm_input.size()));for(const auto& v:native_arm_input)for(const auto& vec:{v.position,v.normal})for(auto x:vec)write_u32(rf,std::bit_cast<uint32_t>(float(x)));
        require(bool(rf),"cannot write roll capture");
      }
      {
        std::lock_guard lock(registry_mutex);
        submission_samples.insert_or_assign(declaration(base,model,target),SubmissionSample{
            model,instance->resource,instance->generation,target,frame,uint32_t(calls),found->vertices,stride,pointer,actual_draw});
      }
      // attachment_error is the guard's `difference`: on a moved frame the smaller of the two gaps (live frame, saved
      // frame), so the line does not say which of them the draw carried; nothing reads the line's value as a test. The
      // capture above holds actual_draw beside the live bank only, so a draw of the saved frame differs there by the move.
      REXLOG_INFO("DOA2U surface write: actor={} slot={} object={} generation={} calls={} buffer={} frame={} attachment_error={:.8g} capture={}",
                  actor,slot,target,instance->generation,calls,selected,frame,difference,file.string());
    }
    ctx.r3.u64=table;ctx.r4.u64=1;sub_82377EE0(ctx,base);acquired=false;
  } catch(const std::exception& e) {
    if(acquired) { ctx.r3.u64=table;ctx.r4.u64=1;sub_82377EE0(ctx,base); }
    std::lock_guard lock(registry_mutex); ++instance->failures; ++total_failures;
    if(instance->failures<=3) REXLOG_ERROR("DOA2U surface draw rejected: model={:08X} object={} {}",model,target,e.what());
  }
}
}  // namespace

namespace {
// DOA4 Online: the package files come by role from the start-up check (doa2u::PackageFiles); the patch's folder scan
// (<root>/doa2u-surface.bin, <root>/doa2u-packages/*) is gone. Each file's bytes are kept beside the package so
// entries naming one model can be compared role by role.
struct RoleBytes {
  std::vector<uint8_t> surface;
  std::optional<std::vector<uint8_t>> arm_roll,chains,head_chains,grids,accessories,materials,eyes,neck;
  bool operator==(const RoleBytes&) const = default;
};
long long process_id() {
#if defined(_WIN32)
  return _getpid();
#else
  return getpid();
#endif
}
std::vector<uint8_t> read_role(const std::filesystem::path& path,uint64_t limit,const char* role,const char* oversized) {
  if(!std::filesystem::is_regular_file(path)) throw std::runtime_error(std::string(role)+" file missing");
  require(std::filesystem::file_size(path)<=limit,oversized);
  std::ifstream f(path,std::ios::binary);require(bool(f),"cannot open DOA2U package file");
  return std::vector<uint8_t>{std::istreambuf_iterator<char>(f),{}};
}
std::shared_ptr<Package> ReadPackage(const doa2u::PackageFiles& files,RoleBytes& roles) {
  require(!files.chains || !files.head_chains,"choose one source-chain allowlist");
  auto result=std::make_shared<Package>();auto& package=*result;
  auto& head_chains=package.head_chains;auto& hashed_body_lists=package.hashed_body_lists;
  const auto& data=roles.surface=read_role(files.surface,64*1024*1024,"source surface package","oversized live surface package");
  require(data.size()>=52 && (std::memcmp(data.data(),"D2LIVE1\0",8)==0 || std::memcmp(data.data(),"D2LIVE2\0",8)==0),"invalid live surface package");
  const bool version2=data[6]=='2';
  package.bytes=le32(data,8);std::copy_n(data.begin()+12,32,package.hash.begin());
  const auto count=le32(data,44),size=le32(data,48);
  require(package.bytes>=4096 && package.bytes<64*1024*1024 && count>0 && count<=256 &&
          size<=data.size()-52 && data.size()>=52+count*16+size,"invalid live surface extent");
  std::set<uint32_t> targets;
  size_t cursor=52;
  for(size_t i=0;i<count;++i) {
    const size_t at=cursor;cursor+=16; Mapping row{le32(data,at),le32(data,at+4),le32(data,at+8),le32(data,at+12),{}};
    require(row.target<256 && row.draw_bone<32 && row.vertices>0 && row.vertices<=100000 &&
            targets.insert(row.target).second,"invalid live object map");
    if(version2) {
      const auto neighbors=le32(data,cursor);cursor+=4;require(neighbors<=32,"too many live neighbors");
      std::set<uint32_t> unique;
      for(size_t j=0;j<neighbors;++j) {
        const auto neighbor=le32(data,cursor);cursor+=4;
        require(neighbor<256 && neighbor!=row.target && unique.insert(neighbor).second,"invalid native neighbor");
        row.neighbors.push_back(neighbor);
      }
    } else {
      if(row.source==3 || row.source==17) row.neighbors={0};
      if(row.source==15) row.neighbors={0,30};
      if(row.source==4) row.neighbors={6};
      if(row.source==18) row.neighbors={20};
    }
    package.mapping.push_back(std::move(row));
  }
  require(cursor<=data.size() && size==data.size()-cursor,"invalid live source payload extent");
  for(const auto& row:package.mapping) for(auto neighbor:row.neighbors)
    require(!targets.contains(neighbor),"native neighbor is owned by source writer");
  package.surface=d2::ReadSurface(std::span(data).subspan(cursor));
  require(package.surface.objects.size()==count,"source/live object count differs");
  for(size_t i=0;i<count;++i) require(package.surface.objects[i].source_object==package.mapping[i].source &&
      package.surface.objects[i].rest.size()==package.mapping[i].vertices,"source/live mapping differs");
  package.arms=doa2u_arms::DerivePivots(package.surface);
  if(files.arm_roll){
    const auto& rules=*(roles.arm_roll=read_role(*files.arm_roll,4095,"arm roll","oversized arm roll package"));
    package.arm_roll=d2::ReadArmRoll(rules,package.hash,package.surface);
    for(const auto& r:package.arm_roll.arms)for(const auto& [source,target]:r.native_inputs)require(!targets.contains(target),"Physics input also owned by source writer");
  }
  if(files.chains || files.head_chains) {
    auto& slot=files.chains?roles.chains:roles.head_chains;
    const auto& rules=*(slot=read_role(files.chains?*files.chains:*files.head_chains,44+32*108,"source chain allowlist","oversized source chain allowlist"));
    require(rules.size()>=44 && (std::memcmp(rules.data(),"D2HEAD1\0",8)==0 || std::memcmp(rules.data(),"D2PHYS1\0",8)==0) &&
        std::equal(package.hash.begin(),package.hash.end(),rules.begin()+8),"head-chain package/resource mismatch");
    hashed_body_lists=std::memcmp(rules.data(),"D2PHYS1\0",8)==0;
    const unsigned stride=hashed_body_lists?108:104;
    const auto n=le32(rules,40);require(n>0 && n<=32 && rules.size()==44+n*stride,"chain allowlist extent");
    std::set<uint32_t> identifiers;
    for(unsigned i=0;i<n;++i) {
      HeadChainRule rule;rule.source=le32(rules,44+i*stride);
      rule.signature.assign(rules.begin()+48+i*stride,rules.begin()+44+(i+1)*stride);
      require(identifiers.insert(rule.source).second,"duplicate source head-chain identifier");head_chains.push_back(rule);
    }
  }
  if(files.grids) {
    const auto& rules=*(roles.grids=read_role(*files.grids,4*1024*1024,"source grid rules","oversized source grid rules"));
    package.grids=d2::ReadGridRules(rules);
    require(package.grids.resource_hash==package.hash,"grid package/resource mismatch");
  }
  if(files.accessories) {
    const auto& rules=*(roles.accessories=read_role(*files.accessories,44+32*8192,"source accessory rules","oversized source accessory rules"));
    require(rules.size()>=44 && std::memcmp(rules.data(),"D2ACC1\0\0",8)==0 && std::equal(package.hash.begin(),package.hash.end(),rules.begin()+8),"accessory package/resource mismatch");
    const auto n=le32(rules,40);require(n>0 && n<=32,"invalid accessory rule count");size_t p=44;
    for(size_t i=0;i<n;++i){
      auto kind=le32(rules,p),source=le32(rules,p+4),size=le32(rules,p+8);p+=12;
      require(((kind==7&&size>=1172&&size<=4682)||(kind==8 && size==64)||(kind==0 && size==52)||(kind==9 && size==8)||(kind==12&&size>=94&&size<=602&&size%2==0)) && p<=rules.size() && rules.size()-p>=size,"unsupported source accessory rule extent");
      AccessoryRule rule{source,kind,{rules.begin()+p,rules.begin()+p+size}};p+=size;
      require(rule.source && (kind==0 || rule.signature[0]<32) && (kind!=12||size==92+2*rule.signature[2]),"unsupported source accessory rule");
      if(kind==7)require(size==74+18*(unsigned(rule.signature[0])*256+rule.signature[1]),"wing rule extent differs");
      require(std::none_of(package.accessories.begin(),package.accessories.end(),[&](const auto& old){return old.source==rule.source || old.signature==rule.signature;}),"duplicate source accessory rule");
      package.accessories.push_back(std::move(rule));
    }
    require(p==rules.size(),"unexpected accessory rule tail");
  }
  if(files.materials){
    const auto& rules=*(roles.materials=read_role(*files.materials,44+4096*8,"source material rules","oversized source material rules"));
    require(rules.size()>=44 && std::memcmp(rules.data(),"D2MAT1\0\0",8)==0 && std::equal(package.hash.begin(),package.hash.end(),rules.begin()+8),"material package/resource mismatch");
    const auto n=le32(rules,40);require(n>0 && n<=4096 && rules.size()==44+n*8,"invalid material rule extent");std::set<uint32_t> offsets;
    for(size_t p=44;p<rules.size();p+=8){MaterialRule rule{le32(rules,p),le32(rules,p+4)};require(rule.offset<package.bytes && package.bytes-rule.offset>=256 && rule.kind>0 && rule.kind<=4 && offsets.insert(rule.offset).second,"invalid material rule");package.materials.push_back(rule);}
  }
  if(files.eyes){  // DOA4 Online, Task 9 (ruling Q9.1): D2EYE1, 31 bytes, no model hash
    const auto& bytes=*(roles.eyes=read_role(*files.eyes,doa2u_eyes::kFileBytes,"eyes","oversized eyes file"));
    std::string reason;
    package.eyes=doa2u_eyes::ParseFile(bytes,&reason);
    if(!package.eyes) throw std::runtime_error(reason);
  }
  if(files.neck){  // DOA2U fix 4 (Task 3): D2NECK1, 20 bytes, no model hash
    const auto& bytes=*(roles.neck=read_role(*files.neck,doa2u_neck::kFileBytes,"neck","oversized neck file"));
    std::string reason;
    package.neck=doa2u_neck::ParseFile(bytes,&reason);
    if(!package.neck) throw std::runtime_error(reason);
  }
  return result;
}
std::string joined(const std::vector<std::string>& names) {
  std::string out;
  for(const auto& name:names) out+=(out.empty()?"":", ")+name;
  return out;
}
}  // namespace

namespace doa2u {
void SetPropSidecars(std::vector<PropSidecar> sidecars) {
  if(installed) return;
  prop_sidecars=std::move(sidecars);
}
void SetAyaneC20VisorHashesForTest(const std::array<uint8_t, 32>& base_hash,
                                   const std::array<uint8_t, 32>& env_hash) {
  ayane_c20_visor_base_hash=base_hash;
  ayane_c20_visor_env_hash=env_hash;
}
void SetCaptureLogsFolder(const std::filesystem::path& logs) { capture_logs=logs; }
bool Active() { return active.load(std::memory_order_acquire); }

InstallResult InstallPackages(const std::vector<PackageFiles>& entries) {
  InstallResult result;
  if(installed) {
    for(const auto& entry:entries) result.refused.emplace_back(entry.name,"already installed");
    return result;
  }
  installed=true;
  try {
    // Read and check each entry alone: a file that fails a check refuses that entry (the patch let `require` throws
    // abort start-up).
    struct Entry { const PackageFiles* files; std::shared_ptr<Package> package; RoleBytes roles; };
    std::vector<Entry> read;
    for(const auto& files:entries) {
      Entry entry{&files,{},{}};
      try {
        entry.package=ReadPackage(files,entry.roles);
        read.push_back(std::move(entry));
      } catch(const std::exception& e) {
        result.refused.emplace_back(files.name,e.what());
      } catch(...) {
        result.refused.emplace_back(files.name,"unknown error");
      }
    }
    // Key by model hash (byte count + SHA-256 of the converted .tpr). One model named by several entries with equal
    // role-file bytes is one package under every name; with different role files, every entry of it is refused.
    std::vector<std::shared_ptr<Package>> accepted;
    std::vector<bool> grouped(read.size(),false);
    for(size_t i=0;i<read.size();++i) {
      if(grouped[i]) continue;
      std::vector<size_t> same;
      for(size_t j=i;j<read.size();++j)
        if(!grouped[j] && read[j].package->bytes==read[i].package->bytes && read[j].package->hash==read[i].package->hash) {
          same.push_back(j);grouped[j]=true;
        }
      std::vector<std::string> names;
      for(auto j:same) names.push_back(read[j].files->name);
      if(!std::all_of(same.begin(),same.end(),[&](size_t j){return read[j].roles==read[i].roles;})) {
        for(auto j:same) result.refused.emplace_back(read[j].files->name,"same model as "+joined(names)+" with different role files");
        continue;
      }
      if(accepted.size()>=1024) {
        for(auto j:same) result.refused.emplace_back(read[j].files->name,"too many source packages");
        continue;
      }
      read[i].package->names=names;
      accepted.push_back(read[i].package);
    }
    if(accepted.empty()) {
      REXLOG_INFO("[doa4][DOA2U] no packages, native rendering active");
      return result;
    }
    {
      std::vector<doa2u_arms::PackagePivotEntry> pivot_entries;
      pivot_entries.reserve(accepted.size());
      for(const auto& package:accepted) {
        uint8_t chr=0xFF;
        if(package->neck && package->eyes) {
          if(package->neck->character==package->eyes->character) chr=package->neck->character;
        } else if(package->neck) {
          chr=package->neck->character;
        } else if(package->eyes) {
          chr=package->eyes->character;
        }
        pivot_entries.push_back({doa2u_arms::PackPrefix(package->names),chr,&package->arms});
      }
      if(const size_t completed=doa2u_arms::CompletePackagePivots(pivot_entries); completed>0) {
        REXLOG_INFO("DOA2U arms: completed missing pivots on {} package(s)",completed);
      }
    }
    for(const auto& package:accepted) {
      REXLOG_INFO("DOA2U package loaded: {} objects={} source_chains={} source_grid_terminals={} source_accessories={} source_materials={}",
          joined(package->names),package->mapping.size(),package->head_chains.size(),package->grids.records.size(),package->accessories.size(),package->materials.size());
      if(package->eyes) REXLOG_INFO("DOA2U eyes: {} character={}",joined(package->names),int(package->eyes->character));
      if(package->neck) REXLOG_INFO("DOA2U neck: {} character={}",joined(package->names),int(package->neck->character));
    }
    // Captures (diagnostic .bin files written during play) only on request: the file doa2u-capture.enabled in the
    // user data logs folder (the patch turned them on by default).
    bool captures=false;
    std::filesystem::path root;
    if(!capture_logs.empty()) {
      std::error_code ec;
      root=capture_logs/("doa2u-surface-"+std::to_string(process_id()));
      captures=std::filesystem::exists(capture_logs/"doa2u-capture.enabled",ec) && !ec;
      if(captures) { std::filesystem::create_directories(root,ec); captures=!ec; }
    }
    REXLOG_INFO("DOA2U import runtime enabled: packages={} captures={}",accepted.size(),captures);
    // Nothing below throws: the hooks are set only once every package is in place.
    capture_enabled=captures;capture_root=std::move(root);
    packages.assign(accepted.begin(),accepted.end());
    // DOA2U fix 4 (P8, R7): DOA4_DOA2U_NECK_OFF=1 (exactly "1") leaves the neck window inert; the hooks are set either way.
    {const char* off=std::getenv("DOA4_DOA2U_NECK_OFF");neck_off=off && std::string_view(off)=="1";}
    {const char* off=std::getenv("DOA4_DOA2U_ARMS_OFF");arms_off=off && std::string_view(off)=="1";}
#ifdef DOA4_DOA2U_PORTRAIT_TEST
    // DOA2U fix 5 (test build only): the override, read once (InstallPackages runs once per process), before the hooks.
    try {
      if(const char* text=std::getenv("DOA4_DOA2U_PORTRAIT_TEST")) {
        std::string reason;
        if(auto rows=portrait::ParseOverride(text,&reason)) {
          REXLOG_INFO("DOA2U portrait override: {} rows",rows->size());
          portrait_override=std::move(*rows);
        } else {
          REXLOG_WARN("DOA2U portrait override refused: {}",reason);
        }
      }
    }catch(...){}
#endif
    surface_bind_hook=binding;surface_draw_hook=draw;surface_destroy_hook=destroy;
    surface_submit_hook=capture_enabled?submit:nullptr;
    source_chain_hook=head_chain;
    source_grid_select_hook=grid_select;source_grid_complete_hook=grid_complete;
    source_accessory_draw_hook=accessory_draw;
    source_material_hook=material;
    source_effect_hook=effect;
    source_eyes_hook=eyes;  // DOA4 Online, Task 9: set with the others, before `active`
    source_model_init_hook=model_init;  // DOA4 Online: DOA2U/DOA3 eye morph APA[1] sanitization, before `active`
    source_prop_part_active_hook=prop_part_active;
    source_prop_part_hide_hook=prop_part_hide;source_prop_part_restore_hook=prop_part_restore;
    source_neck_apply_hook=neck_apply;source_neck_restore_hook=neck_restore;  // DOA2U fix 4 (R7), before `active`
    source_portrait_before_hook=portrait_before;source_portrait_after_hook=portrait_after;  // DOA2U fix 5 (P9)
    source_portrait_loop_end_hook=portrait_loop_end;  // DOA2U fix 5 (P15)
    source_reflect_shader_hook=reflect_shader;
    source_pass_stream_begin_hook=pass_stream_begin;source_pass_stream_end_hook=pass_stream_end;
    active.store(true,std::memory_order_release);  // after every hook: a wrapper that sees it sees them
    result.loaded=int(accepted.size());
  } catch(const std::exception& e) {
    // Only before any hook was set (see above): nothing is installed; every entry not refused yet is refused.
    REXLOG_ERROR("[doa4][DOA2U] install failed: {}",e.what());
    for(const auto& files:entries)
      if(std::none_of(result.refused.begin(),result.refused.end(),[&](const auto& r){return r.first==files.name;}))
        result.refused.emplace_back(files.name,std::string("install failed: ")+e.what());
    result.loaded=0;
  } catch(...) {
    for(const auto& files:entries)
      if(std::none_of(result.refused.begin(),result.refused.end(),[&](const auto& r){return r.first==files.name;}))
        result.refused.emplace_back(files.name,"install failed");
    result.loaded=0;
  }
  return result;
}

// The app's one start-up call (DOA2U Task 6, ruling Q6.4; 1b Minor 5): the capture folder first, since InstallPackages
// decides captures from it. tests/tools/test_doa2u_copies.py pins this as InstallPackages' one call site in src/.
InstallResult InstallAtStartUp(const std::filesystem::path& logs, const std::vector<PackageFiles>& packages) {
  SetCaptureLogsFolder(logs);
  return doa4::doa2u::InstallPackages(packages);
}
void AdjustPass8SortKeys(const uint8_t* base, std::vector<std::pair<float, uint32_t>>& items) {
  if(!base || items.size()<2u) return;
  Pass8SortState snap;
  {
    std::lock_guard slock(pass8_sort_mutex);
    if(pass8_sort_state.paired_hair_infos.empty() || pass8_sort_state.ranges.empty()) return;
    snap=pass8_sort_state;
  }
  const auto load_be32=[base](uint32_t addr)->uint32_t {
    const uint8_t* p=base+addr;
    return (uint32_t(p[0])<<24)|(uint32_t(p[1])<<16)|(uint32_t(p[2])<<8)|uint32_t(p[3]);
  };
  const auto bswap32=[](uint32_t v)->uint32_t {
    return ((v&0x000000FFu)<<24)|((v&0x0000FF00u)<<8)|((v&0x00FF0000u)>>8)|((v&0xFF000000u)>>24);
  };
  const auto in_doa2u=[&](uint32_t obj_info)->bool {
    for(const auto& [lo,hi]:snap.ranges) if(obj_info>=lo && obj_info<hi) return true;
    return false;
  };
  constexpr uint32_t kPass8ObjCallback=0x82783050u;
  constexpr uint32_t kPass8NodeVtable=0x822BB100u;
  constexpr uint32_t kFighterNodeVtable=0x821FF770u;
  constexpr float kMaxTorsoHeadDepthGap=0.35f;

  struct HairItem { size_t index; uint32_t fighter_key; float z; };
  struct BodyItem { uint32_t fighter_key; float z; };
  thread_local std::vector<HairItem> hairs;
  thread_local std::vector<BodyItem> bodies;
  hairs.clear();
  bodies.clear();

  for(size_t i=0;i<items.size();++i) {
    const uint32_t ptr=bswap32(items[i].second);
    if(!ptr) continue;
    if(load_be32(ptr+4u)!=kPass8ObjCallback) continue;
    const uint32_t node=load_be32(ptr+8u);
    if(!node || load_be32(node)!=kPass8NodeVtable || load_be32(node+12u)!=8u) continue;
    const uint32_t obj_info=load_be32(node+8u);
    if(!in_doa2u(obj_info)) continue;
    uint32_t fighter_key=0u;
    uint32_t cur=load_be32(node+4u);
    for(int hop=0;hop<4 && cur;++hop) {
      if(load_be32(cur)==kFighterNodeVtable) {
        fighter_key=load_be32(cur+16u);
        break;
      }
      cur=load_be32(cur+4u);
    }
    if(!fighter_key) continue;
    if(std::binary_search(snap.paired_hair_infos.begin(),snap.paired_hair_infos.end(),obj_info)) {
      hairs.push_back({i,fighter_key,items[i].first});
    } else {
      bodies.push_back({fighter_key,items[i].first});
    }
  }
  if(hairs.empty() || bodies.empty()) return;

  for(const auto& h:hairs) {
    bool found=false;
    float z_min_body=0.0f;
    for(const auto& b:bodies) {
      if(b.fighter_key!=h.fighter_key) continue;
      if(b.z<=h.z && (h.z-b.z)<=kMaxTorsoHeadDepthGap) {
        if(!found || b.z<z_min_body) { z_min_body=b.z; found=true; }
      }
    }
    if(found) {
      items[h.index].first=std::nextafter(z_min_body,-std::numeric_limits<float>::infinity());
    }
  }
}
}  // namespace doa2u

void ReportDoa2uSurface() {
  std::lock_guard lock(registry_mutex);
  REXLOG_INFO("DOA2U surface summary: bindings={} retirements={} writes={} failures={}",total_bindings,total_retirements,total_writes,total_failures);
  REXLOG_INFO("DOA2U source-chain summary: resets={} steps={} failures={} same_frame_steps={}",head_resets,head_steps,head_failures,head_same_frame_steps);
  REXLOG_INFO("DOA2U grid terminal summary: writes={} failures={}",grid_writes,grid_failures);
  REXLOG_INFO("DOA2U accessory summary: draws={} failures={}",accessory_draws,accessory_failures);
  REXLOG_INFO("DOA2U material summary: bindings={} failures={}",material_bindings,material_failures);
  REXLOG_INFO("DOA2U shadow declaration summary: bindings={}",shadow_declaration_bindings);
  REXLOG_INFO("DOA2U reflection/pass summary: reflect_vs_bindings={} pass_stream_redirects={}",reflect_shader_bindings,pass_stream_redirects);
  REXLOG_INFO("DOA2U eye morph summary: sanitized={}",eye_morph_sanitizations);
  REXLOG_INFO("DOA2U eyelash blend summary: submeshes={}",eyelash_blend_fixes);
  REXLOG_INFO("DOA2U Kasumi C14 dress material summary: submeshes={}",kasumi_c14_dress_material_fixes);
  REXLOG_INFO("DOA2U paired hair ALPHAREF summary: submeshes={}",paired_hair_alpharef_fixes);
  REXLOG_INFO("DOA2U Ayane C20 visor summary: submeshes={} material_submeshes={} shader_binds={}",
              ayane_c20_visor_fixes,ayane_c20_visor_material_fixes,ayane_c20_visor_shader_bindings);
}
}  // namespace doa4

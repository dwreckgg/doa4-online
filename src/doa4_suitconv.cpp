// Suit converter (Plan 2): ConvertSuit, convert.main's order of calls. See doa4_suitconv.h. Line numbers are
// convert.py's (SHA-1 05cb00536712a89d9cd4cb8f79cebe529e6db2fa).
#include "doa4_suitconv_fp.h"

#include "doa4_suitconv.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <map>
#include <cstring>
#include <new>
#include <set>
#include <span>
#include <stdexcept>

#include "doa4_suitconv_ayanesheet.h"
#include "doa4_suitconv_bust.h"
#include "doa4_suitconv_bustcover.h"
#include "doa4_suitconv_catx.h"
#include "doa4_suitconv_chains.h"
#include "doa4_suitconv_cloth.h"
#include "doa4_suitconv_core.h"
#include "doa4_suitconv_gencloth.h"
#include "doa4_suitconv_hair.h"
#include "doa4_suitconv_hands.h"
#include "doa4_suitconv_inputs.h"
#include "doa4_suitconv_leisheet.h"
#include "doa4_suitconv_neck.h"
#include "doa4_suitconv_num.h"
#include "doa4_suitconv_sarong.h"
#include "doa4_suitconv_sheet.h"
#include "doa4_suitconv_skirt.h"
#include "doa4_suitconv_slim.h"
#include "doa4_suitconv_waist.h"
#include "doa4_suitconv_wrist.h"

namespace doa4::suitconv {

namespace {

namespace c = core;

struct Cancelled {};

struct SuitMatOverride {
  uint32_t key = 0;
  std::array<uint32_t, 13> words{};  // big-endian float words f[0..12]
};

// Reads tag-4 (0x01000400) type-3 material override entries from a DOAX2 suit's own .cat file.
// DOAX2 applies these at package parse (0x8248DA58 -> 0x824B0010): f[4..7] -> mat+0x00,
// f[0..3] -> mat+0x10, f[8..11] -> mat+0x20, f[12] -> mat+0x30.
std::vector<SuitMatOverride> ReadSuitTag4Overrides(const std::shared_ptr<const tpr::Bytes>& cat) {
  std::vector<SuitMatOverride> out;
  if (!cat || cat->size() < 8u || std::memcmp(cat->data(), "CAT\0", 4) != 0) return out;
  const std::span<const uint8_t> sp(*cat);
  for (const auto& [ty, val] : tpr::CatDir(sp)) {
    if (ty != 4u || val == 0u || val >= sp.size()) continue;
    for (const tpr::Bytes& rec : tpr::T4Records(sp, val)) {
      if (rec.size() < 0x40u) continue;
      const be::Reader rd(rec);
      const int16_t etype = static_cast<int16_t>(rd.U16(0));
      if (etype != 3) continue;
      SuitMatOverride ov;
      ov.key = rd.U32(4);
      for (size_t i = 0; i < 13u; ++i) ov.words[i] = rd.U32(12 + static_cast<int64_t>(i) * 4);
      out.push_back(ov);
    }
  }
  return out;
}

uint32_t PackMaterialColorKey(const be::Reader& rd, int64_t mat_off) {
  auto ch = [&](int64_t off) -> uint32_t {
    const double v = static_cast<double>(rd.F32(off));
    const int64_t q = static_cast<int64_t>(v * 255.0 + 0.5);
    return static_cast<uint32_t>(q) & 0xFFu;
  };
  return ch(mat_off + 0x20) | (ch(mat_off + 0x24) << 8) | (ch(mat_off + 0x28) << 16) | (ch(mat_off + 0x2C) << 24);
}

// X045: on DOAX2 suit meshes only (never DOA4/DOAX2 body/head meshes), apply any matching entry from
// the suit's own DOAX2 .cat tag-4 override list, then stamp mat+0x34 = 0xFE501701u (when originally 0)
// so DOA4's body material-override pass (0x82370C30 / 0x82370E78 / 0x82371010) does not overwrite
// suit material colours/specular power via body .cat tag 0x01000400 (e.g. Kasumi's key=0x00FFFFFF ->
// spec_power=0.0 turning vks_cm_b's back lacing flat white). Sentinel 0xFE501701u is absent from
// global list 0x821F0C48 (whose 6 high keys are 0xFFxxxxxx), per-char lists 0x821F3108, all 367
// suit .cat 0x01000400 tables, and distinct from accessory sentinel 0xFFACC001u.
void ApplySuitMaterialsAndStampSentinel(std::span<c::Part* const> ps, std::span<const SuitMatOverride> overrides) {
  for (c::Part* p : ps) {
    if (!p) continue;
    for (tpr::Bytes& m : p->meshes) {
      if (m.size() < 0x24u) continue;
      const be::Reader rd(m);
      const uint32_t mat_off = rd.U32(0x20);
      if (mat_off == 0u || uint64_t(mat_off) + 0x38u > m.size()) continue;
      const uint32_t existing_key = rd.U32(static_cast<int64_t>(mat_off) + 0x34);
      const uint32_t key =
          (existing_key != 0u) ? existing_key : PackMaterialColorKey(rd, static_cast<int64_t>(mat_off));
      for (const SuitMatOverride& ov : overrides) {
        if (ov.key != key) continue;
        for (size_t i = 0; i < 4u; ++i) {
          be::PackIntoU32(m, static_cast<size_t>(mat_off) + 0x00u + i * 4u, ov.words[4u + i]);
          be::PackIntoU32(m, static_cast<size_t>(mat_off) + 0x10u + i * 4u, ov.words[i]);
          be::PackIntoU32(m, static_cast<size_t>(mat_off) + 0x20u + i * 4u, ov.words[8u + i]);
        }
        be::PackIntoU32(m, static_cast<size_t>(mat_off) + 0x30u, ov.words[12u]);
      }
      if (existing_key == 0u) {
        be::PackIntoU32(m, static_cast<size_t>(mat_off) + 0x34u, kSuitMaterialSentinel);
      }
    }
  }
}

}  // namespace

void ApplySuitTag4AndStampSentinel(std::span<core::Part* const> parts,
                                   const std::shared_ptr<const std::vector<uint8_t>>& suit_cat) {
  const std::vector<SuitMatOverride> overrides = ReadSuitTag4Overrides(suit_cat);
  ApplySuitMaterialsAndStampSentinel(parts, overrides);
}

std::map<int64_t, std::array<double, 3>> SpecularMapMeans(const core::Model& suit) {
  struct Acc {
    std::optional<sheet::RgbImage> img;
    double area = 0.0;
    c::Vec3 sum{};
  };
  std::map<int64_t, Acc> acc;
  const std::span<const uint8_t> data(suit.x.data);
  const be::Reader rd(data);
  for (const tpr::ObjGeo& g : suit.geo) {
    for (const tpr::Bytes& m : g.meshes) {
      const auto w = tpr::MeshWords(m);
      if (w.size() < 13 || w[6] != 4 || w[12] != 0x3B) continue;
      const auto stages = tpr::MeshTextures(m);
      if (stages[3].kind != 7 || stages[3].texture == 0xFFFFFFFFu || w[2] >= g.decls.size()) continue;
      const tpr::Decl& dc = g.decls[w[2]];
      const tpr::DeclElem* pos = nullptr;
      const tpr::DeclElem* uv = nullptr;  // stage 3 reads TEXCOORD3; a mesh without it reads TEXCOORD0
      for (size_t i = 0; i + 1 < dc.elems.size(); ++i) {
        const tpr::DeclElem& e = dc.elems[i];
        if (e.a != 0) continue;
        if (e.e == 0 && e.f == 0) pos = &e;
        if (e.e == 5 && (e.f == 3 || (e.f == 0 && !uv))) uv = &e;
      }
      if (!pos || !uv || dc.Vb() >= suit.vbs.size() || dc.head[2] >= suit.ibs.size()) continue;
      auto [it, fresh] = acc.try_emplace(static_cast<int64_t>(stages[3].texture));
      if (fresh) {
        try {
          it->second.img = sheet::DecodeXenosRgb(suit.x, static_cast<int>(stages[3].texture));
        } catch (const ConvertError&) {  // a format it does not read: the material keeps its specular colour
        }
      }
      Acc& a = it->second;
      if (!a.img) continue;
      const int64_t vb = tpr::BufSpan(suit.vbs[dc.Vb()]).first, ib = tpr::BufSpan(suit.ibs[dc.head[2]]).first;
      std::vector<uint16_t> idx(w[5]);
      for (uint32_t k = 0; k < w[5]; ++k) idx[k] = rd.U16(ib + 2 * (int64_t(w[4]) + k));
      auto at = [&](uint16_t j, const tpr::DeclElem& e) {
        return tpr::DecodeElem(data, vb + int64_t(j) * dc.Stride() + e.b, e.c).v;
      };
      for (const auto& t : c::StripTris(idx)) {
        const auto p0 = at(t[0], *pos), p1 = at(t[1], *pos), p2 = at(t[2], *pos);
        const double e1[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
        const double e2[3] = {p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]};
        const double n[3] = {e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
        const double area = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (!(area > 0.0) || !std::isfinite(area)) continue;
        const auto u0 = at(t[0], *uv), u1 = at(t[1], *uv), u2 = at(t[2], *uv);
        const auto rgb = sheet::SampleNearestTexel(*a.img, (u0[0] + u1[0] + u2[0]) / 3.0, (u0[1] + u1[1] + u2[1]) / 3.0);
        a.area += area;
        for (int q = 0; q < 3; ++q) a.sum[q] += area * static_cast<double>(rgb[q]);
      }
    }
  }
  std::map<int64_t, std::array<double, 3>> out;
  for (const auto& [t, a] : acc)
    if (a.area > 0.0)
      out[t] = {a.sum[0] / a.area / 255.0, a.sum[1] / a.area / 255.0, a.sum[2] / a.area / 255.0};
  return out;
}

void ScaleSpecularByMapMeans(std::span<core::Part* const> parts, const std::map<int64_t, std::array<double, 3>>& means) {
  for (c::Part* p : parts) {
    if (!p) continue;
    for (size_t i = 0; i < p->meshes.size() && i < p->spec_maps.size(); ++i) {
      const auto it = means.find(p->spec_maps[i]);
      if (it == means.end()) continue;
      tpr::Bytes& m = p->meshes[i];
      if (m.size() < 0x24u) continue;
      const be::Reader rd(m);
      const uint32_t mat_off = rd.U32(0x20);
      if (mat_off == 0u || uint64_t(mat_off) + 0x38u > m.size()) continue;
      for (size_t q = 0; q < 3u; ++q) {
        const size_t at = static_cast<size_t>(mat_off) + 0x20u + q * 4u;
        const double v = static_cast<double>(rd.F32(static_cast<int64_t>(at))) * it->second[q];
        be::PackIntoU32(m, at, std::bit_cast<uint32_t>(num::PackF32(v)));
      }
    }
  }
}

EffectiveRows EffectiveRowsAt(const SuitRecipe& suit, Level level) {
  EffectiveRows e{suit, FixFor(suit)};
  const ClothFix* cf = level >= Level::kX046 && suit.design ? ClothFixFor(suit.design) : nullptr;
  if (!cf) return e;
  if (cf->authored_sheet) {
    // Only the colours that have a skirt: the others of vay_sk_d carry no cloth and keep their rows.
    if (!e.recipe.gen_cloth && !e.fix.retail_sheet_ayane) return e;
    e.recipe.gen_cloth = false;
    e.fix.soft_hem = false;
    e.fix.skirt_k1 = false;
    e.fix.retail_sheet_ayane = false;
    e.fix.port_sheets = true;
    e.hang_sheet = true;
  }
  if (cf->port_chains) e.fix.port_chains = cf->port_chains;
  e.thigh_margin = cf->thigh_margin;
  return e;
}

namespace {

std::string Fmt5(uint32_t v) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%05u", v);
  return buf;
}

std::string Join(const std::vector<int64_t>& v) {
  std::string s;
  for (size_t i = 0; i < v.size(); ++i) s += (i ? "," : "") + std::to_string(v[i]);
  return s.empty() ? "-" : s;
}

std::span<const uint8_t> Need(const Bytes& b, const char* what) {
  if (!b) throw ConvertError(std::string("input missing: ") + what);
  return std::span<const uint8_t>(b->data(), b->size());
}

struct Job {
  const SuitRecipe* suit;
  const GirlRecipe* girl;
  const SuitInputs* in;
  const CancelToken* cancel;
  Trace* trace;
  Level level;
  std::string stage;
  std::optional<SuitOutput> out;
};

// The run of convert.main (lines 1315-1563) with the level's arguments: --neck-weights owner --expand-formats
// --mesh-passes, --leg-midline (Lei Fang), --carry-head (Tina), --cat 2,4,ref4,6, and at L1 and above --bust-down /
// --bust-up (the suit's strengths) and --strap-fade (when non-zero), at L2 and above --waist-fit, at L3 and above
// --hands (the girl's hand donor), and at M1 the girl's --hair-spares and --head-physics (Tina) and the suit's
// --port-cloth, --gen-cloth, --fit-leg-colliders, --unstick-cloth, --back-margin and --sink-hamstrings.
void RunConvert(Job& job) {
  const EffectiveRows eff = EffectiveRowsAt(*job.suit, job.level);
  const SuitRecipe& sr = eff.recipe;
  const SuitFix& sfix = eff.fix;
  const bool x046 = job.level >= Level::kX046;
  const GirlRecipe& gr = *job.girl;
  SuitInputs inputs = *job.in;  // shared pointers: the hook below swaps some of them
  const SuitInputs& in = inputs;
  const bool bust_on = job.level >= Level::kL1 && sr.bust_down != 0.0;  // `if a.bust_down` (a float: 0.0 is false)
  trace::Tracer tr(job.trace);
  auto step = [&](const char* name) {
    if (job.cancel && job.cancel->cancelled()) throw Cancelled{};
    job.stage = name;
  };
  auto stage = [&](const char* name) {  // a traced stage: the S line goes out before the call
    step(name);
    tr.S(name);
  };

  step("load");
  c::Context ctx;
  ctx.expand = true;     // EXPAND[0] = a.expand_formats
  ctx.neck_mode = true;  // --neck-weights owner
  auto cat_of = [](const Bytes& b, const char* what) {
    Need(b, what);
    return std::shared_ptr<const c::Bytes>(b);
  };
  if (x046) {
    // The two bodies the parts are measured and stored against, with the joints the games use. The hand donor, the retail
    // sheets and the suit file need no such step: none of the 367 outputs reads an off-grid joint of theirs.
    step("bone_joints");
    inputs.ref_tpr = c::SnapBoneJoints(Need(in.ref_tpr, "reference .tpr"), cat_of(in.ref_cat, "reference .cat"));
    inputs.body_tpr = c::SnapDoaxBody(Need(in.body_tpr, "body .tpr"));
    step("load");
  }
  const c::Model body = c::LoadModel(Fmt5(gr.body_index) + "_" + gr.girl + "1.tpr", Need(in.body_tpr, "body .tpr"),
                                     cat_of(in.body_cat, "body .cat"));
  const c::Model ref = c::LoadModel("ref", Need(in.ref_tpr, "reference .tpr"), cat_of(in.ref_cat, "reference .cat"));
  const c::Model suit = c::LoadModel(Fmt5(sr.tpr_index) + "_" + sr.design + "_m", Need(in.suit_tpr, "suit .tpr"),
                                     cat_of(in.suit_cat, "suit .cat"));

  step("main_chain");
  const c::MainChain mc = c::MainChainOf(ref);

  stage("channels");
  const c::ChannelMap cm = c::ChannelMapOf(ref);
  const auto& chan2id = cm.out;
  if (tr.on()) {
    std::vector<int64_t> codes;
    for (const auto& [code, id] : chan2id.items()) codes.push_back(code);
    std::sort(codes.begin(), codes.end());
    for (int64_t code : codes) {
      char name[24];
      std::snprintf(name, sizeof name, "chan.%04llx", static_cast<unsigned long long>(code));
      tr.K(name, std::to_string(chan2id.At(code)));
    }
    tr.K("main_n", std::to_string(cm.main.size()));
    std::vector<uint8_t> m;
    // trace_m1's struct.pack('>HB', c, i): a 24-bit 0xDX code would raise there; no reference's main group holds one
    for (const auto& [code, id] : cm.main) {
      m.push_back(uint8_t(code >> 8));
      m.push_back(uint8_t(code));
      m.push_back(id);
    }
    tr.B("main", m);
  }
  // NECK_ID[0] = chan2id.get(0x9101) (an assignment: None when the reference has no neck)
  const int64_t* neck = chan2id.Find(0x9101);
  ctx.neck_id = neck ? std::optional<int64_t>(*neck) : std::nullopt;
  ctx.allow_owner_slot = false;  // ALLOW_OWNER_SLOT[0] = a.no_rigid_ankle

  const int64_t lower_root = chan2id.At(0x9002);
  stage("skeleton");
  const std::vector<tpr::Node> nodes = c::BuildSkeleton(ref, mc.main_max, mc.orphans, lower_root);
  if (tr.on()) {
    tr.K("main_max", std::to_string(mc.main_max));
    tr.K("orphans", Join(mc.orphans));
    tr.K("lower_root", std::to_string(lower_root));
    tr.K("nodes", std::to_string(nodes.size()));
    tr.B("hie", tpr::BuildHie(nodes));
  }
  step("roles");
  for (int64_t code : c::RoleCodesSorted()) {
    char hex[16];
    std::snprintf(hex, sizeof hex, "0x%llx", static_cast<unsigned long long>(code));
    c::Assert(chan2id.Contains(code), std::string("('reference has no node for channel', '") + hex + "')");
  }
  std::set<int64_t> ref_codes;
  for (const auto& [code, id] : cm.main) ref_codes.insert(code);
  for (const auto& [code, obj] : {std::pair<int64_t, int64_t>{0x9103, 3}, {0x9109, 22}})
    if (!ref_codes.count(code)) ctx.twist_rigid_body.insert(obj);  // rule A2

  stage("maps");
  const c::Maps maps = c::FitMaps(body, ref, chan2id, gr.leg_midline, job.level >= Level::kX044);
  if (tr.on()) {
    tr.K("torso_y_scale", trace::Hx(maps.info.torso_y_scale));
    tr.K("torso_x_scale_hips", trace::Hx(maps.info.torso_x_scale_hips));
    tr.K("torso_x_scale_shoulders", trace::Hx(maps.info.torso_x_scale_shoulders));
    tr.K("hips_y", trace::Hx(maps.info.hips_y.first) + " " + trace::Hx(maps.info.hips_y.second));
    tr.K("shoulders_y", trace::Hx(maps.info.shoulders_y.first) + " " + trace::Hx(maps.info.shoulders_y.second));
    const c::Vec3 probes[2] = {{0.1, 0.2, 0.3}, {-0.4, 1.1, 0.05}};
    for (const auto& [bid, f] : maps.maps.items())
      for (int pi = 0; pi < 2; ++pi) {
        const c::Vec3 v = f(probes[pi]);
        tr.K("map." + std::to_string(bid) + "." + std::to_string(pi),
             trace::Hx(v[0]) + " " + trace::Hx(v[1]) + " " + trace::Hx(v[2]));
      }
  }

  step("dummy_mesh");
  {
    const c::Bytes* loc = nullptr;
    for (const auto& g : body.geo) {
      for (const auto& m : g.meshes)
        if (c::U32(m, 0x18) == 1 && c::U32(m, 0x30) == 7) {
          loc = &m;
          break;
        }
      if (loc) break;
    }
    if (!loc) throw ConvertError("IndexError: list index out of range (no 1-vertex locator mesh in the body)");
    ctx.dummy_mesh = tpr::MeshPatch(*loc, 0, 0, 0, 3);
  }
  c::IdMap body_ids;
  for (const auto& [i, j] : body.joint.items()) body_ids.Set(i, i);
  c::PartArena arena;

  stage("parts_body");
  std::vector<c::Part*> parts =
      c::CollectParts(ctx, arena, body, body_ids, maps, 0, chan2id, c::DropObjectsBody());
  if (tr.on()) {
    tr.K("nparts", std::to_string(parts.size()));
    for (const c::Part* p : parts) tr.PartFull(*p);
  }
  std::vector<c::TexSpan> textures = c::TexSpans(body);

  stage("select_copy");
  const std::optional<std::set<int64_t>> keep = c::SelectCopy(suit, body);
  if (tr.on()) {
    if (!keep) {
      tr.K("keep", "none");
    } else {
      tr.K("keep_n", std::to_string(keep->size()));
      std::vector<uint8_t> b;
      for (int64_t i : *keep)
        for (int k = 0; k < 4; ++k) b.push_back(uint8_t(static_cast<uint32_t>(static_cast<int32_t>(i)) >> (8 * k)));
      tr.B("keep", b);
    }
  }
  stage("accessories");
  std::vector<int64_t> acc = c::AccessoryIds(suit, body, keep);
  // Standalone root chain accessories shared across all body copies in a 5-copy DOAX2 suit (e.g. vht_hn_e obj 74):
  // SelectCopy keeps only the matched body copy's 37-node tree, so include any small standalone root subtree (< 10
  // nodes) targeted by an enabled kind-1 chain in the selected tdpack sub-pack.
  if (job.level >= Level::kX044 && keep && sfix.port_chains != nullptr && suit.cat && suit.cat->size() >= 12 &&
      c::U32(*suit.cat, 8) != 0) {
    const char* only_s = sfix.port_chains;
    std::optional<std::set<int64_t>> only_objs;
    if (only_s[0] != '\0') {
      only_objs.emplace();
      std::string cur;
      for (size_t i = 0;; ++i) {
        if (only_s[i] == '\0' || only_s[i] == ',') {
          if (!cur.empty()) only_objs->insert(std::stoll(cur));
          cur.clear();
          if (only_s[i] == '\0') break;
        } else {
          cur += only_s[i];
        }
      }
    }
    bool added = false;
    for (const chains::Chain& ch : chains::ReadDoax2(*suit.cat, keep)) {
      if (only_objs && !only_objs->count(ch.obj)) continue;
      if (keep->count(ch.obj) || !suit.joint.Contains(ch.obj) || suit.ParentId(ch.obj) >= 0) continue;
      std::vector<int64_t> stack{ch.obj};
      std::set<int64_t> sub;
      while (!stack.empty()) {
        const int64_t nid = stack.back();
        stack.pop_back();
        if (!sub.insert(nid).second) continue;
        for (const tpr::Node& nd : suit.hie) {
          if (nd.id == nid) {
            for (int16_t ci : nd.children) {
              if (ci >= 0 && static_cast<size_t>(ci) < suit.hie.size()) stack.push_back(suit.hie[ci].id);
            }
            break;
          }
        }
      }
      if (sub.size() < 10) {
        for (int64_t nid : sub) {
          if (std::find(acc.begin(), acc.end(), nid) == acc.end()) {
            acc.push_back(nid);
            added = true;
          }
        }
      }
    }
    if (added) std::sort(acc.begin(), acc.end());
  }
  if (tr.on()) tr.K("acc", Join(acc));
  const std::set<int64_t> accset(acc.begin(), acc.end());
  stage("smap");
  const c::IdMap smap = c::SuitToBodyIds(suit, body, keep, accset);
  if (tr.on()) {
    std::string s;
    for (const auto& [a, b] : smap.items()) s += (s.empty() ? "" : ",") + std::to_string(a) + ":" + std::to_string(b);
    tr.K("smap", s.empty() ? "-" : s);
  }
  // kX046: cloth that hangs from the pelvis follows the legs' scales below the hips (core::HangMaps): every authored
  // MULTI_CLOTH sheet with the pelvis as its root bone, and the skirt sheets this level newly ports.
  std::optional<c::Maps> hang_maps;
  if (x046) {
    if (sr.port_cloth) {
      const be::Reader rd(*suit.cat);
      for (const cloth::Found& f : cloth::FindCloth(suit, keep))
        for (const cloth::ClothEntry& ce : f.cloths)
          if (rd.U32(ce.off + rd.U32(ce.off + 0x20) + 0x30) == 2) ctx.hang_objs.insert(ce.obj);
    }
    if (eff.hang_sheet && suit.cat && suit.cat->size() >= 12 && c::U32(*suit.cat, 8) != 0)
      for (const sheet::Kind2Sheet& s : chains::ReadDoax2Sheets(*suit.cat, keep))
        if (s.bone == 2) ctx.hang_objs.insert(s.obj);
    if (!ctx.hang_objs.empty()) {
      hang_maps.emplace(c::HangMaps(maps, body, ref, chan2id));
      ctx.hang_maps = &*hang_maps;
      ctx.hang_model = &suit;
    }
  }
  const c::Maps& cloth_maps = hang_maps ? *hang_maps : maps;  // the authored cloth's grids, pins and sheet vertices
  stage("parts_suit");
  const std::vector<c::Part*> suit_parts = c::CollectParts(ctx, arena, suit, smap, maps,
                                                           static_cast<int64_t>(body.tex.size()), chan2id, {}, accset);
  const std::vector<SuitMatOverride> suit_mat_overrides =
      (job.level >= Level::kX045) ? ReadSuitTag4Overrides(suit.cat) : std::vector<SuitMatOverride>{};
  if (job.level >= Level::kX045) ApplySuitMaterialsAndStampSentinel(suit_parts, suit_mat_overrides);
  const std::map<int64_t, std::array<double, 3>> spec_means =
      x046 ? SpecularMapMeans(suit) : std::map<int64_t, std::array<double, 3>>{};
  ScaleSpecularByMapMeans(suit_parts, spec_means);
  if (tr.on()) {
    tr.K("nparts", std::to_string(suit_parts.size()));
    for (const c::Part* p : suit_parts) tr.PartFull(*p);
  }
  std::set<int64_t> rigid_owners;
  for (const auto& nd : nodes)
    if (nd.parent < 0) rigid_owners.insert(nd.id);
  stage("snap_s1");
  auto snapped = c::SnapSuitWeights(parts, suit_parts, 0.0005, rigid_owners);
  if (tr.on()) {
    tr.K("snapped", std::to_string(snapped.size()));
    for (const auto& [p, j] : snapped) tr.V(*p, j);
  }
  parts.insert(parts.end(), suit_parts.begin(), suit_parts.end());
  {
    auto st = c::TexSpans(suit);
    textures.insert(textures.end(), st.begin(), st.end());
  }

  // X040 Task 6, rule N3 part 1 (convert.py:1616-1626, right after the suit parts and before carry_head, the N2 ring and
  // the accessories): the reference's copy of the DOA4 head part's neck piece, cut to the piece's footprint, carried as a
  // verbatim part. At kX040 and above on a fix-table neck suit; part 2 (neck::Cover) runs after BuildObjects.
  const bool neck_on = job.level >= Level::kX040 && sfix.neck != NeckHead::kNone;
  std::optional<c::Model> neck_head;
  if (neck_on) {
    stage("neck_copy");
    if (!in.neck_head_tpr) throw ConvertError("input missing: the neck cover's DOA4 head part (kasAA / ayaAA .tpr)");
    neck_head.emplace(c::LoadModel("neck_head", Need(in.neck_head_tpr, "neck head .tpr"), nullptr));
    const auto [no, nk] = neck::FindNeckCopy(ref, *neck_head, mc.main_max);
    auto [np_, used] = c::CarryRefDecl(arena, ref, no, nk, static_cast<int64_t>(textures.size()));
    neck::KeepHeadFootprint(*np_, *neck_head, ref.joint.At(no));
    parts.push_back(np_);
    const auto rtex = c::TexSpans(ref);
    for (uint32_t t : used) {
      if (t >= rtex.size()) throw ConvertError("IndexError: list index out of range");
      textures.push_back(rtex[t]);
    }
    if (tr.on()) {
      tr.K("neck_copy", std::to_string(no) + "." + std::to_string(nk) + " icount " + std::to_string(np_->icount));
      tr.PartFull(*np_);
    }
  }

  if (gr.carry_head) {  // rule H1 (lines 1431-1451)
    step("carry_head");
    std::vector<int64_t> head_ids;
    for (int64_t code : {0x9001, 0x9011, 0x9015})
      if (const int64_t* id = chan2id.Find(code)) head_ids.push_back(*id);
    c::Assert(!head_ids.empty() && chan2id.Contains(0x9001), "--carry-head: the reference has no head node");
    std::vector<int64_t> carry;
    for (int64_t h : head_ids)
      if (std::find(carry.begin(), carry.end(), h) == carry.end()) carry.push_back(h);
    for (int64_t oid : carry) {
      std::vector<c::Part*> kept;
      for (c::Part* p : parts)
        if (p->owner != oid) kept.push_back(p);
      parts = std::move(kept);
      if (oid < 0 || oid >= static_cast<int64_t>(ref.geo.size()))
        throw ConvertError("IndexError: list index out of range");
      const auto& decls = ref.geo[static_cast<size_t>(oid)].decls;
      for (size_t k = 0; k < decls.size(); ++k) {
        if (decls[k].head[5] <= 1) continue;
        auto [rp, used] = c::CarryRefDecl(arena, ref, oid, static_cast<int64_t>(k), static_cast<int64_t>(textures.size()));
        parts.push_back(rp);
        const auto rtex = c::TexSpans(ref);
        for (uint32_t t : used) {
          if (t >= rtex.size()) throw ConvertError("IndexError: list index out of range");
          textures.push_back(rtex[t]);
        }
      }
    }
  }

  if (ctx.neck_mode) {  // rule N2 seam ring (line 1465)
    const int64_t nid = chan2id.At(0x9101);
    std::vector<c::Part*> others, neck;
    for (c::Part* p : parts)
      if (p->owner != nid) others.push_back(p);
    for (c::Part* p : parts)
      if (p->owner == nid && !p->native) neck.push_back(p);
    stage("snap_n2");
    auto ring = c::SnapSuitWeights(others, neck);
    if (tr.on()) {
      tr.K("snapped", std::to_string(ring.size()));
      for (const auto& [p, j] : ring) tr.V(*p, j);
    }
  }
  if (!acc.empty()) {
    stage("accessory_parts");
    const auto ap = c::AttachAccessories(ctx, arena, suit, acc, parts, maps, static_cast<int64_t>(body.tex.size()),
                                         chan2id);
    if (job.level >= Level::kX045) ApplySuitMaterialsAndStampSentinel(ap, suit_mat_overrides);
    ScaleSpecularByMapMeans(ap, spec_means);
    if (tr.on()) {
      tr.K("nparts", std::to_string(ap.size()));
      for (const c::Part* p : ap) tr.PartFull(*p);
    }
    parts.insert(parts.end(), ap.begin(), ap.end());
  }
  // X040 Task 7b, rule H2 (convert.py:1672-1704, `if a.head_fit:`): after rule A1, so head accessories (Kasumi COS. 9's
  // ears, Kokoro's vco_cs_i ears) move too, and before build_objects. At kX040 and above on the fix table's head_fit suits
  // (vks_cs_a, vcr_cs_g, vco_cs_i). An untraced step: the moved positions show in the state lines after "S objects".
  if (job.level >= Level::kX040 && sfix.head_fit != HeadFit::kNone) {
    step("head_fit");
    if (!in.head_fit_doax2_tpr) throw ConvertError("input missing: the head fit's DOAX2 head .tpr");
    if (!in.head_fit_doa4_tpr) throw ConvertError("input missing: the head fit's DOA4 head .tpr");
    const c::Model h2m = c::LoadModel("head_fit_doax2", Need(in.head_fit_doax2_tpr, "head fit DOAX2 head .tpr"), nullptr);
    const c::Model h4m = c::LoadModel("head_fit_doa4", Need(in.head_fit_doa4_tpr, "head fit DOA4 head .tpr"), nullptr);
    // vcoAA.tpr stores left/right eyes in geo[0..1] and the head/face mesh in geo[2].
    const size_t h2_obj = sfix.head_fit == HeadFit::kVco ? size_t{2} : size_t{0};
    const auto box2 = chains::HeadBox(h2m, body.joint.At(1), h2_obj);
    const auto box4 = chains::HeadBox(h4m, ref.joint.At(chan2id.At(0x9101)));
    chains::ApplyHeadFit(parts, suit, chains::HeadTranslation(box2, box4));
  }

  if (x046) {
    step("neck_weld");
    c::WeldToRetailNeck(parts, ref, chan2id.At(0x9101));
  }

  stage("objects");
  // rule E1 (--holder-palette-ref) on the fix table's E1 suits at kX040 and above; kM1 and every other suit pass false
  const bool holder_palette_ref = job.level >= Level::kX040 && sfix.holder_palette_ref;
  c::BuiltObjects bo = c::BuildObjects(ctx, parts, nodes, ref, holder_palette_ref);
  if (tr.on()) {
    tr.K("nparts_total", std::to_string(parts.size()));
    tr.K("owner_slot", Join(std::vector<int64_t>(ctx.owner_slot.begin(), ctx.owner_slot.end())));
    tr.State(bo.objects);
    trace::Ser s;
    s.L(bo.bind4.size());
    for (const auto& [id, v] : bo.bind4.items()) {
      s.L(2);
      s.I(id);
      s.L(3);
      for (double x : v) s.D(x);
    }
    tr.B("bind4", s.bytes());
  }
  if (neck_on) {  // X040 Task 6, rules N4 + N3 part 2 (convert.py:1712-1715): before weld / bust / cloth / waist / hands
    stage("neck_cover");
    neck::Cover(bo.objects, bo.bind4, chan2id.At(0x9101), *neck_head, &suit, true);  // --neck-top-snap
    if (tr.on()) tr.State(bo.objects);
  }

  // line 1483: cloth_objs = {obj for _mc, _cl, obj in find_cloth(suit, keep)} if a.port_cloth else set() (a set used for
  // membership only: weld_chest_cloth and prep_bust's is_cloth test `obj_id in cloth_objs`)
  const bool m1 = job.level >= Level::kM1;  // kX040 and above run every m1 stage
  const bool port_cloth = m1 && sr.port_cloth;
  std::set<int64_t> cloth_objs;
  if (port_cloth) {
    step("cloth_objs");
    for (const cloth::Found& f : cloth::FindCloth(suit, keep))
      for (int64_t o : f.objs) cloth_objs.insert(o);
  }
  // A chest cloth's top edge meets the sleeves as well as the chest piece: under the arms its neighbour is a shoulder
  // object's part, whose vertices the retarget moves by another amount. The weld takes those parts in, and the band's bust
  // motion leaves their seam still. From kX040 only for the sailor uniforms (port_sheets, the suits it was found on); from
  // kX046 for every authored chest cloth (the tees vtn_sh_c and vhe_sh_a had a 2 mm split under the arm).
  const bool cloth_meets_sleeves = job.level >= Level::kX040 && (x046 || sfix.port_sheets);
  if (!cloth_objs.empty()) {  // line 1485
    const int64_t chest_id = chan2id.At(0x9000);
    stage("weld");
    cloth::WeldChestCloth(bo.objects, chest_id, suit, cloth_objs, cloth_meets_sleeves);
    if (tr.on()) tr.State(bo.objects);
  }

  int64_t chest = -1;
  if (bust_on) {  // line 1486; cloth_model=suit
    stage("bust");
    chest = bust::PrepBust(bo.objects, parts, chan2id, sr.bust_down, sr.bust_up, cloth_objs, &suit, sr.strap_fade);
    if (tr.on()) {
      tr.K("chest", std::to_string(chest));
      for (const c::Part* p : bo.objects[static_cast<size_t>(chest)]->ps) {
        if (!p->bust) continue;
        for (size_t j = 0; j < p->bust->first.size(); ++j) {
          std::string l = "D " + std::to_string(p->index) + " " + std::to_string(j);
          for (const auto* side : {&p->bust->first, &p->bust->second})
            for (double x : (*side)[j]) l += " " + trace::Hx(x);
          tr.Line(l);
        }
      }
      tr.State(bo.objects);
    }
  }

  std::vector<cloth::Spec> cloth_specs;  // line 1487: prep_cloth(suit, keep, objects, report) if a.port_cloth else []
  if (port_cloth) {
    stage("cloth_prep");
    cloth_specs = cloth::PrepCloth(suit, keep, bo.objects);
    if (tr.on()) {
      tr.K("nspecs", std::to_string(cloth_specs.size()));
      for (const cloth::Spec& sp : cloth_specs) {
        std::string cl;
        std::vector<int64_t> objs;
        for (const cloth::SheetSpec& sh : sp.sheets) {
          cl += (cl.empty() ? "" : ",") + std::to_string(sh.off);
          if (std::find(objs.begin(), objs.end(), sh.obj) == objs.end()) objs.push_back(sh.obj);
        }
        std::string obj_s;
        for (int64_t o : objs) obj_s += (obj_s.empty() ? "" : ",") + std::to_string(o);
        tr.K("spec", "mc=" + std::to_string(sp.mc) + " cloths=" + cl + " obj=" + obj_s +
                         " owner=" + std::to_string(sp.owner));
        if (objs.size() == 1 && !sp.sheets.empty()) {
          std::string w;
          for (const auto& [decl, e] : sp.sheets[0].where.items())
            w += (w.empty() ? "" : ",") + std::to_string(decl) + ":" + std::to_string(e.oid) + ":" +
                 std::to_string(e.k) + ":" + std::to_string(e.part->index);
          tr.K("where", w);
        } else {
          std::string w;
          std::set<std::pair<int64_t, int64_t>> seen;
          for (const cloth::SheetSpec& sh : sp.sheets)
            for (const auto& [decl, e] : sh.where.items())
              if (seen.insert({sh.obj, decl}).second)
                w += (w.empty() ? "" : ",") + std::to_string(sh.obj) + "/" + std::to_string(decl) + ":" +
                     std::to_string(e.oid) + ":" + std::to_string(e.k) + ":" + std::to_string(e.part->index);
          tr.K("where", w);
        }
      }
      tr.State(bo.objects);
    }
  }
  if (bust_on) {  // lines 1488-1490
    const bool lock_band_border = job.level >= Level::kX044 && cloth_meets_sleeves;
    for (const cloth::Spec& sp : cloth_specs) {
      stage("band");
      cloth::BandMotion(sp, bo.objects, chest, 0.04, 0.006, lock_band_border);
      if (tr.on()) tr.State(bo.objects);
    }
  }
  if (bust_on && job.level >= Level::kX041 && sfix.bust_cover) {  // X041 Task 5, rules B2/B3 (convert.py:1725-1727)
    step("bust_cover");
    bustcover::FollowTop(bo.objects, chest, suit);
    if (tr.on()) tr.State(bo.objects);
  }
  if (m1 && sr.sink_hamstrings != 0.0) {  // line 1491
    stage("sink");
    cloth::SinkHamstrings(bo.objects, suit, sr.sink_hamstrings);
    if (tr.on()) tr.State(bo.objects);
  }

  if (job.level >= Level::kL2) {  // line 1495: `if a.waist_fit`, the shared template hel05's bare waist (bones chest 2, pelvis 3)
    stage("waist");
    const c::Model tmpl = c::LoadModel("00020_hel05", Need(in.waist_tpr, "waist template .tpr"),
                                       cat_of(in.waist_cat, "waist template .cat"));
    const std::optional<int64_t> target = waist::PrepWaistFit(tmpl, 2, 3, bo.objects, parts, nodes, chan2id);
    if (tr.on()) {
      trace::Ser s;
      if (target) {
        s.I(*target);
      } else {
        s.N();
      }
      tr.B("waist_target", s.bytes());
      tr.State(bo.objects);
    }
  }

  step("cloth_specs");
  c::Assert(cloth_specs.size() <= 1, "one MULTI_CLOTH per body type in the spike");  // line 1499

  const bool gen_cloth = m1 && (sr.gen_cloth || (job.level >= Level::kX042 && sfix.retail_sheet_ayane));
  std::optional<gencloth::Spec> gen_spec;  // lines 1500-1504: cloth_gen.prep(a.gen_cloth, ...) when --gen-cloth
  if (gen_cloth) {
    c::Assert(cloth_specs.empty(), "authored and generated cloth on one suit");
    stage("gen_prep");
    gen_spec = gencloth::Prep(sr.design, suit, bo.objects, chan2id);
    if (tr.on()) {
      std::string meshes;
      for (int64_t m : gen_spec->meshes) meshes += (meshes.empty() ? "" : ",") + std::to_string(m);
      tr.K("gen", "design=" + gen_spec->design + " oid=" + std::to_string(gen_spec->oid) + " k=" +
                      std::to_string(gen_spec->k) + " part=" + std::to_string(gen_spec->part->index) + " meshes=" + meshes);
      tr.State(bo.objects);
    }
  }

  // line 1527: face_channels, head_physics = prep_head_physics(...) when `a.carry_head and a.head_physics` (Tina, at m1)
  std::optional<catx::HeadPhysics> head_physics;
  if (job.level >= Level::kM1 && gr.carry_head && gr.head_physics) {
    std::vector<int64_t> head_ids;
    for (int64_t code : {0x9001, 0x9011, 0x9015})
      if (const int64_t* id = chan2id.Find(code)) head_ids.push_back(*id);
    stage("head_physics");
    head_physics = catx::PrepHeadPhysics(Need(in.ref_cat, "reference .cat"), head_ids, bo.objects);
    if (tr.on()) {
      for (const auto& [index, blob] : head_physics->channels) tr.B("chan" + std::to_string(index), blob);
      tr.B("section", head_physics->section);
      tr.State(bo.objects);
    }
  }

  ctx.mesh_passes = true;  // MESH_PASSES = bool(a.mesh_passes) (line 1510)
  // line 1511: hand_donor = Model(*a.hands) (the girl's donor costume: her reference, Hitomi's kor02, Tina's tin01)
  std::optional<c::Model> hand_donor;
  std::vector<std::pair<int64_t, int64_t>> hand_objects;
  // X040 W3 / W4 (--hand-tuck 0 0 0 0 --hand-pose-fade 20 45) and W2 (--wrist-sleeve 3 4 1 1) on the wrist_w suits only;
  // the options are chosen once and passed to both PrepHands (the tuck) and BuildHands (the fade).
  const bool wrist_w = job.level >= Level::kX040 && sfix.wrist_w;
  const hands::HandOptions& hand_opt = wrist_w ? hands::kWristW : hands::kM1;
  if (job.level >= Level::kL3) {
    step("hands_model");
    hand_donor.emplace(c::LoadModel("hand_donor", Need(in.hand_tpr, "hand donor .tpr"),
                                    cat_of(in.hand_cat, "hand donor .cat")));
    stage("hands_prep");  // line 1512
    hand_objects = hands::PrepHands(chan2id, bo.objects, bo.bind4, hand_opt);
    if (tr.on()) {
      std::string s;
      for (const auto& [index, oid] : hand_objects) s += (s.empty() ? "" : ",") + std::to_string(index) + ":" + std::to_string(oid);
      tr.K("hands", s.empty() ? "-" : s);
      tr.State(bo.objects);
    }
  }
  if (wrist_w) {
    // X040 W2 (rule W2, convert.py:1770-1777): the wrist sleeve, after prep_hands and before encode_objects. An untraced
    // step (a stage would add an S line); with a trace on, the sleeve's bone sets go out as one B line (the text
    // oracle_040_wref/tools/w2_run.py dumps for the Python, so a trace can be judged against oracle_040_wref/dump).
    step("w2");
    std::string dump;
    wrist::SleeveWrists(bo.objects, chan2id, bo.bind4, wrist::kWristSleeve, tr.on() ? &dump : nullptr);
    if (tr.on()) tr.B("w2_bones", std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(dump.data()), dump.size()));
  }
  // X040 Task 7a, rule T1 (convert.py:1779-1784, `if a.port_chains:`): the suit's kind-1 chains, prep before encode_objects
  // (after prep_head_physics and W2, as in convert.main). An untraced step: a refusal fails the suit at stage "chains";
  // with a trace on, one K chain_prep line and the state follow (no S line, so the m1 lines stay a prefix up to here).
  std::optional<chains::Plan> chain_plan;
  std::optional<chains::SheetPlan> sheet_plan;
  const SuitFix* xfix = job.level >= Level::kX040 ? &sfix : nullptr;
  if (xfix && xfix->port_chains != nullptr) {  // X040 Task 7b: the head_fit gate (X040-R39) is gone
    step("chains");
    chain_plan =
        chains::Prep(suit, bo.objects, xfix->port_chains, maps, chan2id, body, xfix->chain_head_on_neck, keep);
    if (tr.on()) {
      tr.K("chain_prep", chain_plan ? std::to_string(chain_plan->size()) : std::string("none"));
      tr.State(bo.objects);
    }
  }
  if (xfix && xfix->port_sheets) {
    step("sheets");
    sheet_plan = chains::PrepSheets(suit, bo.objects, chan2id, &body, &cloth_maps, &bo.bind4, keep);
  }
  if (xfix && xfix->cull_sleeve_skin) {
    step("cull_sleeve");
    chains::CullCoveredSleeveSkin(bo.objects, chan2id, body, suit);
  }
  if (xfix && xfix->tuck_pelvis_back && chan2id.Contains(0x9002)) {
    step("tuck_pelvis");
    cloth::TuckPelvisBack(bo.objects, chan2id.At(0x9002), suit, cloth_specs);
  }
  stage("encode");
  c::Encoded enc = c::EncodeObjects(ctx, bo.objects, bo.bind4);
  if (tr.on()) {
    tr.K("counts", "geos=" + std::to_string(enc.geos.size()) + " vbs=" + std::to_string(enc.vbs.size()) +
                       " ibs=" + std::to_string(enc.ibs.size()));
    tr.Geos(enc.geos, &enc.infos);
    for (size_t i = 0; i < enc.vbs.size(); ++i) tr.B("vb" + std::to_string(i), enc.vbs[i]);
    for (size_t i = 0; i < enc.ibs.size(); ++i) tr.B("ib" + std::to_string(i), enc.ibs[i]);
  }

  std::map<int64_t, std::vector<uint8_t>> hand_channels;  // hand_channels = build_hands(...) if hand_donor else None
  if (hand_donor) {
    stage("hands_build");  // line 1514
    auto built = hands::BuildHands(*hand_donor, hand_objects, bo.objects, enc.geos, bo.bind4, hand_opt);
    if (tr.on()) {
      for (const auto& [index, blob] : built) tr.B("hand" + std::to_string(index), blob);
      tr.Geos(enc.geos, nullptr);
    }
    for (auto& [index, blob] : built) hand_channels[index] = std::move(blob);
  }
  if (head_physics && !head_physics->channels.empty())  // line 1515: hand_channels = {**(hand_channels or {}), **face_channels}
    catx::MergeChannels(hand_channels, head_physics->channels);

  std::vector<cloth::Pin> cloth_pins;  // line 1517
  std::optional<std::array<double, 2>> peak;
  if (bust_on) {
    stage("peak");  // line 1518
    peak = bust::BustPeak(bo.objects, chest, bo.bind4);
    if (tr.on()) tr.K("peak", peak ? trace::Hx((*peak)[0]) + " " + trace::Hx((*peak)[1]) : "none");
  }
  std::optional<std::vector<uint8_t>> cloth;  // cloth_blob (None without a cloth); with_spares may make one
  if (!cloth_specs.empty()) {  // line 1519
    stage("cloth");
    const c::Vec3* chest_j2 = (xfix && xfix->retarget_chest_colliders) ? &body.joint.At(0) : nullptr;
    const bool extend_back = xfix && xfix->port_sheets;
    std::optional<cloth::WaistOrigin> waist_origin;
    if (x046) waist_origin = cloth::WaistOrigin{body.joint.At(40), bo.bind4.At(chan2id.At(0x9000))};
    cloth = cloth::BuildCloth(suit, cloth_specs[0], enc.geos, bo.bind4, cloth_maps, &cloth_pins, peak, chest_j2,
                              extend_back, waist_origin ? &*waist_origin : nullptr);
    if (tr.on()) {
      tr.B("cloth", *cloth);
      trace::Ser s;
      s.L(cloth_pins.size());
      for (const cloth::Pin& p : cloth_pins) {
        s.L(2);
        s.I(p.at);
        s.L(3);
        for (double x : p.nv) s.D(x);
      }
      tr.B("cloth_pins", s.bytes());
      tr.Geos(enc.geos, nullptr);
    }
  }
  if (gen_spec) {  // line 1521: cloth_blob = cloth_gen.build(gen_spec, geos, bind4, strip_tris, report)
    stage("gen_cloth");
    const bool soft_hem =
        job.level >= Level::kX041 && (sfix.soft_hem || (job.level >= Level::kX042 && sfix.retail_sheet_ayane));
    cloth = gencloth::Build(*gen_spec, enc.geos, bo.bind4, Need(in.gen_donor_cat, "generated cloth donor (DOAX2 werone 283)"),
                            Need(in.gen_bend_cat, "bend limit donor (DOA4 chrthree 91)"), soft_hem);
    if (tr.on()) {
      tr.B("gen_cloth", *cloth);
      tr.Geos(enc.geos, nullptr);
    }
  }
  struct ClothFitInputs {
    c::PyDict<int64_t, c::Vec3> bones;
    c::Vec3 own{};
    std::map<int64_t, std::vector<c::Vec3>> legs;
    std::vector<c::Vec3> hips;
  };
  std::optional<ClothFitInputs> fit_inputs;
  auto ensure_fit_inputs = [&]() -> const ClothFitInputs& {
    if (!fit_inputs) {
      step("fit_inputs");
      ClothFitInputs fi;
      // cloth_owner = cloth_specs[0][3] if cloth_specs else gen_spec['oid']
      const int64_t cloth_owner = !cloth_specs.empty() ? cloth_specs.at(0).owner : gen_spec->oid;
      for (int64_t n = 0; n < 15; ++n)
        if (const int64_t* id = chan2id.Find(0x9000 + n)) fi.bones.Set(n, bo.bind4.At(*id));
      auto limb = [&](int64_t oid) {
        std::vector<c::Vec3> pts;
        for (size_t i = 0; i < bo.objects.size(); ++i) {
          const auto& ob = bo.objects[i];
          if (!ob || !(static_cast<int64_t>(i) == oid || std::find(ob->pal.begin(), ob->pal.end(), oid) != ob->pal.end()))
            continue;
          for (const c::Part* p : ob->ps)
            for (const c::Vert& v : p->verts) pts.push_back(v.pos);
        }
        return pts;
      };
      for (int64_t b : {6, 12}) fi.legs[b] = limb(chan2id.At(0x9000 + b));
      fi.hips = limb(chan2id.At(0x9002));
      fi.own = bo.bind4.At(cloth_owner);
      fit_inputs = std::move(fi);
    }
    return *fit_inputs;
  };
  const bool skirt_k1 =
      job.level >= Level::kX041 && (sfix.skirt_k1 || (job.level >= Level::kX042 && sfix.retail_sheet_ayane));
  if (skirt_k1 && cloth && !cloth->empty()) {  // X041 Task 4, rule K1 (before start-outside; untraced at kM1/kX040)
    const ClothFitInputs& fi = ensure_fit_inputs();
    step("skirt_k1");
    cloth = skirt::FitChunk(*cloth, fi.bones, fi.own, fi.legs, fi.hips);
    tr.B("skirt_k1", *cloth);
  }
  // S2F runs only at kX041; at kX042 Kokoro's sarong uses the Helena-style collider + pre-slim bikini tuck instead.
  const bool sarong_s2f = job.level == Level::kX041 && sfix.sarong_s2f;
  const bool fit_pelvis_back = job.level >= Level::kX044 && xfix && xfix->fit_pelvis_back;
  const bool fit_leg_colliders = sr.fit_leg_colliders && !sarong_s2f;
  const bool unstick_cloth = sr.unstick_cloth || skirt_k1 || sarong_s2f || fit_pelvis_back;
  if (sarong_s2f && cloth && !cloth->empty()) {  // X041 Task 6, S2F (convert.py:1865-1868; untraced at kM1/kX040)
    const int64_t cloth_owner = !cloth_specs.empty() ? cloth_specs.at(0).owner : gen_spec->oid;
    step("sarong_s2f");
    cloth = sarong::ApplyChunk(*cloth, bo.objects, suit, bo.bind4, chan2id, cloth_owner, unstick_cloth);
    tr.B("sarong_s2f", *cloth);
  }
  if (m1 && (fit_leg_colliders || unstick_cloth || fit_pelvis_back) && cloth && !cloth->empty()) {  // lines 1522-1528
    const ClothFitInputs& fi = ensure_fit_inputs();
    stage("fit");
    std::optional<std::vector<c::Vec3>> hip_skin;
    if (x046 && xfix->fit_hip_balls) hip_skin = cloth::PelvisSkin(bo.objects, chan2id.At(0x9002), suit, cloth_specs);
    cloth = cloth::FitClothChunk(*cloth, fi.bones, fi.own, fi.legs, fi.hips, unstick_cloth, fit_leg_colliders,
                                 sr.back_margin, fit_pelvis_back, hip_skin ? &*hip_skin : nullptr);
    tr.B("fit", *cloth);
  }
  if (sarong_s2f && cloth && !cloth->empty()) {  // X041 Task 6, S2F relax free (convert.py:1887-1890)
    step("sarong_relax");
    cloth = sarong::RelaxFree(*cloth);
    tr.B("sarong_relax", *cloth);
  }
  std::vector<bust::PinRow> pin_table;  // line 1529: pin_rows(...) when the cloth is on the chest object
  if (!cloth_specs.empty() && bust_on && cloth_specs[0].owner == chest) {
    stage("pins");
    pin_table = cloth::PinRows(cloth_pins, bo.objects, chest, bo.bind4, suit);
    if (tr.on()) {
      tr.K("nrows", std::to_string(pin_table.size()));
      trace::Ser s;
      s.L(pin_table.size());
      for (const bust::PinRow& r : pin_table) {
        s.L(4);
        s.I(r.rel);
        for (const auto* a : {&r.rest, &r.down, &r.up}) {
          s.L(3);
          for (double x : *a) s.D(x);
        }
      }
      tr.B("rows", s.bytes());
    }
  }
  std::optional<std::vector<uint8_t>> mpv;
  if (bust_on) {
    stage("mpv");  // line 1532: full_down = 1.0 / a.bust_down, full_up = 1.0 / a.bust_up; extra = the hand channels
    mpv = bust::BuildMpv(bo.objects, enc.geos, bo.bind4, chest, 0.0005, c::PyDiv(1.0, sr.bust_down),
                         c::PyDiv(1.0, sr.bust_up), &hand_channels, &pin_table);
    tr.B("mpv", *mpv);
  }
  if (job.level >= Level::kM1 && gr.hair_spares) {
    stage("spares");  // line 1535: cloth_blob = with_spares(cloth_blob, ref.cat, report)
    // X040 Task 8, rule H3 (convert.py:1905-1925, `if a.port_hair_shapes:` inside `if a.hair_spares:`): at kX040 and
    // above on the fix table's hair_shapes suits (the 4 Lei suits). node_of and its chest-node assert come first, as in Python
    // (before with_spares, so they hold even when the reference has no spares); then hair::RebuildSpares runs as
    // with_spares' transform on the reference's SPARE_CHUNK, before the cloth is attached. A refusal fails the suit here,
    // at stage "spares". With a trace on, "B spares" stays the untransformed result (so m1's lines are a prefix through
    // it) and one "B hair_spares" line carries the cloth after H3, when the transform ran.
    catx::SpareTransform h3;
    int h3_calls = 0;
    const bool collar = xfix && xfix->port_sheets && sheet_plan && chains::HasCollarSheet(*sheet_plan);
    if (xfix && xfix->hair_shapes) {
      hair::Context hctx;
      hctx.node_of = hair::NodeOf(c::RoleTable());
      hctx.map_of = [&maps](int64_t did) {
        const c::RetargetMap& m = maps.At(did);
        return hair::RetargetFn([&m](const c::Vec3& p) { return m(p); });
      };
      hctx.joint = [&body](int64_t did) { return body.joint.At(did); };
      hctx.o4_of = [&](int64_t bone) { return bo.bind4.At(hair::O4Channel(chan2id, bone)); };
      const std::span<const uint8_t> x2 = Need(in.hair_x2_cat, "hair shapes DOAX2 head .cat");
      const bool expand_front = job.level >= Level::kX044 && xfix->fit_pelvis_back;
      h3 = [x2, hctx = std::move(hctx), expand_front, collar, &h3_calls](std::span<const uint8_t> spare) {
        ++h3_calls;
        std::vector<uint8_t> out = hair::RebuildSpares(spare, x2, hair::kVleAAPrefix, hctx);
        if (expand_front) out = hair::ExpandFrontChestSpares(out);
        if (collar) out = hair::ExpandSailorBackSpares(out);
        return out;
      };
    } else if (collar) {
      h3 = [&h3_calls](std::span<const uint8_t> spare) {
        ++h3_calls;
        return hair::ExpandSailorBackSpares(spare);
      };
    }
    std::optional<std::vector<uint8_t>> raw;  // the trace's "B spares" bytes when H3 is on
    if (h3 && tr.on()) raw = catx::WithSpares(cloth ? &*cloth : nullptr, Need(in.ref_cat, "reference .cat"));
    cloth = catx::WithSpares(cloth ? &*cloth : nullptr, Need(in.ref_cat, "reference .cat"), h3 ? &h3 : nullptr);
    if (tr.on()) {
      const std::optional<std::vector<uint8_t>>& shown = h3 ? raw : cloth;
      if (!shown) {
        tr.K("spares", "none");
      } else {
        tr.B("spares", *shown);
      }
      if (h3_calls && cloth) tr.B("hair_spares", *cloth);
    }
  }

  stage("tpr");
  if (xfix && xfix->prune_unused_textures) c::PruneUnusedTextures(enc.geos, textures);
  if (x046 && xfix && xfix->pack_large_rgba) sheet::PackLargeRgba(textures);
  SuitOutput out;
  out.tpr = c::BuildTpr(nodes, enc.geos, enc.infos, enc.vbs, enc.ibs, textures);
  if (tr.on()) {
    tr.K("counts", "nodes=" + std::to_string(nodes.size()) + " geos=" + std::to_string(enc.geos.size()) +
                       " vbs=" + std::to_string(enc.vbs.size()) + " ibs=" + std::to_string(enc.ibs.size()) +
                       " textures=" + std::to_string(textures.size()));
    tr.B("mdlgeo", tpr::BuildMdlGeo(enc.geos));
    tr.B("mdlinfo", tpr::BuildMdlInfo(enc.infos));
    tr.B("tpr", out.tpr);
  }
  std::vector<int64_t> kept_ids;
  {
    const std::set<int64_t> orph(mc.orphans.begin(), mc.orphans.end());
    for (const auto& nd : nodes)
      if (!orph.count(nd.id)) kept_ids.push_back(nd.id);
  }
  stage("cat");
  const c::Bytes base = c::BuildCat(ref, body, {2, 4, 6}, kept_ids, {"ref4"});
  tr.B("cat_base", base);
  // X040 Task 7a (convert.py:2017-2030): the chain section after build_cat; Tina's chains join rule H1's head physics
  // (merge, when that section is non-empty: Python's truthiness), every other suit passes the chain section alone.
  std::optional<std::vector<uint8_t>> chain_head;
  if (chain_plan || sheet_plan) {
    step(chain_plan ? "chains" : "sheets");
    std::vector<uint8_t> sec =
        chains::BuildSection(chain_plan ? &*chain_plan : nullptr, sheet_plan ? &*sheet_plan : nullptr, bo.objects,
                             enc.geos, bo.bind4, chan2id, body, maps, xfix->chain_rest_pull,
                             chains::SheetTuning{x046, eff.thigh_margin});
    tr.B("chain_sec", sec);
    if (head_physics && !head_physics->section.empty())
      sec = chains::MergeHead(head_physics->section, sec, Need(in.ref_cat, "reference .cat"));
    chain_head = std::move(sec);
  }
  step("cat");  // back from "chains": an Attach failure on a chain suit is a "cat" failure (final review B m1 / C M2)
  const std::vector<uint8_t>* head_sec = chain_head ? &*chain_head : (head_physics ? &head_physics->section : nullptr);
  out.cat = catx::Attach(base, mpv ? &*mpv : nullptr, cloth ? &*cloth : nullptr, hand_donor ? &hand_donor->Cat() : nullptr,
                          head_sec);
  tr.B("cat", out.cat);
  if (job.level >= Level::kX040) {  // the 0.4.0 fixes, per the suit's row: every other pass runs mid-pipeline above (the
    const SuitFix& fix = sfix;  // W sleeve, tuck and fade at w2 / hands_prep / hands_build, Task 4; the neck cover at
    // neck_copy / neck_cover, Task 6; the chains at chains, Tasks 7a / 7b; rule H2 at head_fit, Task 7b; rule H3 (hair
    // shapes) inside stage "spares", Task 8)
    // T1 wrist twist, every suit, after all 0.4.0/Stage-1 pre-attach passes (at >= Level::kX041, slim::AddCopies
    // follows T1 below): the oracle applies fixes_w/wrist_twist_w.patch after every other pre-slim flag
    // (oracle_040/REPORT.md:9, "<flags> + T1"). An untraced step: a refusal fails the suit at stage "t1" (the job skips
    // it). The two B lines after the passes let a trace see them (m1's lines are a prefix of kX040's).
    step("t1");
    wrist::TwistPass(fix, out.tpr, out.cat);
    tr.B("t1_tpr", out.tpr);
    tr.B("t1_cat", out.cat);
    if (job.level >= Level::kX042 && fix.sarong_helena) {
      step("sarong_helena");
      sarong::ApplyHelenaStyle(&out.tpr, &out.cat);
      tr.B("sarong_helena_tpr", out.tpr);
      tr.B("sarong_helena_cat", out.cat);
    }
    if (job.level >= Level::kX041 && fix.slim) {
      step("slim");
      const std::string stem = std::string(sr.design) + "_" + std::to_string(sr.colour);
      const slim::CopyMode copy_mode = job.level >= Level::kX043 ? slim::CopyMode::kSlimV2 : slim::CopyMode::kSlim;
      slim::Result sr_out = slim::AddCopies(stem, out.tpr, out.cat, Need(in.ref_tpr, "reference .tpr"),
                                            Need(in.ref_cat, "reference .cat"), copy_mode);
      out.tpr = std::move(sr_out.tpr);
      out.cat = std::move(sr_out.cat);
      tr.B("slim_tpr", out.tpr);
      tr.B("slim_cat", out.cat);
    }
    if (job.level >= Level::kX042 && fix.retail_sheet_lei) {
      step("retail_sheet_lei");
      leisheet::Apply(&out.tpr, &out.cat, Need(in.sheet_ref_tpr, "lei sheet reference .tpr"),
                      Need(in.sheet_ref_cat, "lei sheet reference .cat"),
                      Need(in.sheet_coeff_cat, "lei sheet coefficient .cat"));
      tr.B("retail_sheet_lei_tpr", out.tpr);
      tr.B("retail_sheet_lei_cat", out.cat);
    }
    if (job.level >= Level::kX042 && fix.retail_sheet_ayane) {
      step("retail_sheet_ayane");
      ayanesheet::Apply(out.tpr, &out.cat, Need(in.sheet_ref_tpr, "ayane sheet reference .tpr"),
                        Need(in.sheet_ref_cat, "ayane sheet reference .cat"));
      tr.B("retail_sheet_ayane_cat", out.cat);
    }
  }
  job.out = std::move(out);
}

void RunJob(void* p) { RunConvert(*static_cast<Job*>(p)); }

std::optional<SuitOutput> Failed(ConvertFailure* failure, std::string stage, std::string what) {
  if (failure) *failure = ConvertFailure{std::move(stage), std::move(what)};
  return std::nullopt;
}

}  // namespace

std::optional<SuitOutput> ConvertSuit(const SuitRecipe& suit, const GirlRecipe& girl, const SuitInputs& in, Level level,
                                      const CancelToken* cancel, Trace* trace, ConvertFailure* failure) {
  Job job{&suit, &girl, &in, cancel, trace, level, "start", std::nullopt};
  try {
    num::RunUnderConvertEnv(&RunJob, &job);
  } catch (const Cancelled&) {
    return Failed(failure, "cancelled", "cancelled at " + job.stage);
  } catch (const std::bad_alloc&) {
    return Failed(failure, job.stage, "out of memory");
  } catch (const ConvertError& e) {
    return Failed(failure, job.stage, e.what());
  } catch (const InputChanged& e) {
    return Failed(failure, job.stage, std::string("input changed: ") + e.what());
  } catch (const std::exception& e) {
    return Failed(failure, job.stage, e.what());
  } catch (...) {
    return Failed(failure, job.stage, "unknown exception");
  }
  if (!job.out) return Failed(failure, job.stage, "no output");
  return std::move(job.out);
}

const GirlRecipe* FindGirl(std::string_view girl) {
  for (const GirlRecipe& g : Girls())
    if (girl == g.girl) return &g;
  return nullptr;
}

namespace {
EntryRef FindDisc(ArcId arc, uint32_t index) {
  for (const EntryRef& e : DiscEntries())
    if (e.arc == arc && e.index == index) return e;
  throw ConvertError("the recipe tables have no disc entry " + std::string(ArcName(arc)) + " " +
                           std::to_string(index));
}
}  // namespace

SuitInputs ReadSuitInputs(InputSet& set, const SuitRecipe& suit, const GirlRecipe& girl) {
  SuitInputs in;
  in.body_tpr = set.Read(FindDisc(ArcId::kChr, girl.body_index));
  in.body_cat = set.Read(FindDisc(ArcId::kChr, girl.body_index + 1));
  in.suit_tpr = set.Read(FindDisc(suit.arc, suit.tpr_index));
  in.suit_cat = set.Read(FindDisc(suit.arc, suit.tpr_index + 1));
  in.ref_tpr = set.Read(girl.ref_tpr);
  in.ref_cat = set.Read(girl.ref_cat);
  in.hand_tpr = set.Read(girl.hand_tpr);
  in.hand_cat = set.Read(girl.hand_cat);
  in.waist_tpr = set.Read(WaistTemplate(true));
  in.waist_cat = set.Read(WaistTemplate(false));
  const SuitFix& fix = FixFor(suit);
  if (suit.gen_cloth || fix.retail_sheet_ayane) {
    in.gen_donor_cat = set.Read(GenDonor());
    in.gen_bend_cat = set.Read(GenBend());
  }
  // X040 Task 6: the neck cover's DOA4 head (kasAA = FixGameEntries()[0], ayaAA = [1]), only for a fix-table neck suit
  const NeckHead nh = fix.neck;
  if (nh != NeckHead::kNone) {
    const auto fe = FixGameEntries();
    const EntryRef& e = fe[nh == NeckHead::kKasAA ? 0 : 1];
    if (e.arc != ArcId::kChrthree || e.index != (nh == NeckHead::kKasAA ? 104u : 138u))
      throw ConvertError("FixGameEntries(): the neck head entry is not chrthree 104 / 138");
    in.neck_head_tpr = set.Read(e);
  }
  // X040 Task 7b: rule H2's heads (kVks: chr 22 vksAA + chrthree 104 kasAA; kVcr: chr 72 vcrAA + chrthree 152 criAA;
  // kVco: chr 46 vcoAA + chrthree 164 hakAA)
  const HeadFit hf = fix.head_fit;
  if (hf != HeadFit::kNone) {
    const auto de = FixDiscEntries();
    const auto ge = FixGameEntries();
    const size_t di = hf == HeadFit::kVks ? 0u : hf == HeadFit::kVcr ? 1u : 3u;
    const size_t gi = hf == HeadFit::kVks ? 0u : hf == HeadFit::kVcr ? 2u : 8u;
    const uint32_t want_d = hf == HeadFit::kVks ? 22u : hf == HeadFit::kVcr ? 72u : 46u;
    const uint32_t want_g = hf == HeadFit::kVks ? 104u : hf == HeadFit::kVcr ? 152u : 164u;
    const EntryRef& d = de[di];
    const EntryRef& g = ge[gi];
    if (d.arc != ArcId::kChr || d.index != want_d)
      throw ConvertError("FixDiscEntries(): the head fit's DOAX2 head entry is not chr 22 / 72 / 46");
    if (g.arc != ArcId::kChrthree || g.index != want_g)
      throw ConvertError("FixGameEntries(): the head fit's DOA4 head entry is not chrthree 104 / 152 / 164");
    in.head_fit_doax2_tpr = set.Read(d);
    in.head_fit_doa4_tpr = set.Read(g);
  }
  // X040 Task 8: rule H3's DOAX2 head .cat (--port-hair-shapes unpacked/chr/00053_vleAA.cat), only for a hair_shapes suit
  if (fix.hair_shapes) {
    const auto de = FixDiscEntries();
    const EntryRef& d = de[2];
    if (d.arc != ArcId::kChr || d.index != 53u)
      throw ConvertError("FixDiscEntries(): the hair shapes' DOAX2 cat entry is not chr 53");
    in.hair_x2_cat = set.Read(d);
  }
  // X042 Stage 2: retail-sheet references from chrtwo.afs (Lei uses lei02 + aya04 coeff; Ayane uses aya03)
  if (fix.retail_sheet_lei) {
    in.sheet_ref_tpr = set.Read(LeiRefTpr());
    in.sheet_ref_cat = set.Read(LeiRefCat());
    in.sheet_coeff_cat = set.Read(AyaCoeffCat());
  } else if (fix.retail_sheet_ayane) {
    in.sheet_ref_tpr = set.Read(AyaRefTpr());
    in.sheet_ref_cat = set.Read(AyaRefCat());
  }
  return in;
}

}  // namespace doa4::suitconv

// Host unit test for DOAX2 accessory dynamic AFS overlay slots and runtime splicer/cache
// (doa4_afs_overlay DynamicMemorySource + doa4_acc_runtime).

#include "doa4_acc_manifest.h"
#include "doa4_acc_recipe.h"
#include "doa4_acc_runtime.h"
#include "doa4_acc_splice.h"
#include "doa4_accconv.h"
#include "doa4_accconv_job.h"
#include "doa4_afs_overlay.h"
#include "doa4_costumes.h"
#include "doa4_gamefiles.h"
#include "doa4_suitconv_be.h"
#include "doa4_suitconv_num.h"
#include "doa4_suitconv_recipe.h"
#include "doa4_suitconv_tpr.h"
#include "doa4_suits_extra.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

namespace acc = doa4::acc;
namespace afs = doa4::afs;
namespace be = doa4::suitconv::be;
namespace gf = doa4::gamefiles;
namespace sc = doa4::suitconv;
namespace tp = doa4::suitconv::tpr;
namespace fs = std::filesystem;

int g_checks = 0;
int g_failures = 0;
int g_printed = 0;
constexpr int kPrintCap = 40;

void Check(bool cond, const char* file, int line, const char* msg) {
  ++g_checks;
  if (!cond) {
    ++g_failures;
    if (g_printed++ < kPrintCap) {
      std::fprintf(stderr, "FAIL %s:%d: %s\n", file, line, msg);
    }
  }
}

#define CK(cond) Check(static_cast<bool>(cond), __FILE__, __LINE__, #cond)

struct TempDir {
  fs::path path;
  explicit TempDir(const std::string& tag) {
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    path = fs::temp_directory_path() / ("doa4_acc_rt_" + tag + "_" + std::to_string(now));
    std::error_code ec;
    fs::remove_all(path, ec);
    fs::create_directories(path, ec);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

void WriteBytes(const fs::path& p, std::span<const uint8_t> data) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  CK(static_cast<bool>(f));
  if (!data.empty()) {
    f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  }
  f.flush();
  CK(static_cast<bool>(f));
}

void WriteText(const fs::path& p, const std::string& text) {
  WriteBytes(p, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

void Put32Le(std::vector<uint8_t>& b, size_t at, uint32_t v) {
  for (int i = 0; i < 4; ++i) b[at + i] = static_cast<uint8_t>(v >> (8 * i));
}

std::vector<uint8_t> ThreeEntryArchive() {
  std::vector<uint8_t> a(0x3000, 0);
  std::memcpy(a.data(), "AFS\0", 4);
  Put32Le(a, 4, 3);
  Put32Le(a, 8, 0x800);
  Put32Le(a, 12, 100);
  Put32Le(a, 16, 0x1000);
  Put32Le(a, 20, 3000);
  Put32Le(a, 24, 0x2000);
  Put32Le(a, 28, 10);
  Put32Le(a, 32, 0x2800);
  Put32Le(a, 36, 144);
  for (size_t i = 0; i < 100; ++i) a[0x800 + i] = static_cast<uint8_t>(0x10 + i);
  for (size_t i = 0; i < 3000; ++i) a[0x1000 + i] = static_cast<uint8_t>(0x20 + i);
  for (size_t i = 0; i < 10; ++i) a[0x2000 + i] = static_cast<uint8_t>(0x30 + i);
  for (int i = 0; i < 3; ++i) {
    const std::string name = "e" + std::to_string(i) + ".bin";
    std::memcpy(&a[0x2800 + 48 * static_cast<size_t>(i)], name.data(), name.size());
  }
  Put32Le(a, 0x2800 + 44, 3);
  Put32Le(a, 0x2800 + 48 + 44, 0x800);
  Put32Le(a, 0x2800 + 96 + 44, 100);
  return a;
}

std::vector<uint8_t> MakeDoa4TexDesc(uint32_t w, uint32_t h, uint32_t fmt, uint32_t base, uint32_t mip) {
  be::Writer wr;
  wr.Zeros(16);
  wr.U32(0x80000002u | (((((w + 127u) & ~127u) / 32u) & 0x1FFu) << 22));
  wr.U32((base & 0xFFFFF000u) | (1u << 6) | (fmt & 0x3Fu));
  wr.U32(((h - 1u) << 13) | (w - 1u));
  wr.U32(0x00000D10u);
  wr.U32(mip ? (1u << 6) : 0u);
  wr.U32((mip & 0xFFFFF000u) | 0x200u);
  return wr.Take();
}

std::vector<uint8_t> MakeBufDesc(bool is_vb, uint32_t off, uint32_t sz) {
  be::Writer b;
  b.U32(is_vb ? 0x00000001u : 0x20000002u);
  b.U32(0x00000001u);
  b.U32(0);
  b.U32(off | (is_vb ? 3u : 0u));
  b.U32(sz | (is_vb ? 2u : 0u));
  return b.Take();
}

tp::Decl MakeDecl(uint32_t vb_idx, uint32_t ib_idx, uint32_t nverts, uint32_t icount) {
  tp::Decl d;
  d.head = {0, 1, ib_idx, icount, 3, nverts, 1, 0, 0, 0, 0, 0};
  d.elems = {{0, 0, 0x2A23B9u, 0, 0, 0, 0},
             {0, 12, 0x2A2190u, 0, 3, 0, 0},
             {0xFF, 0, 0xFFFFFFFFu, 0, 0, 0, 0}};
  be::Writer tw;
  tw.U32(vb_idx);
  tw.U32(16u);
  tw.U32(0);
  tw.U32(0);
  d.tails = {tw.Take()};
  return d;
}

tp::Bytes MakeMesh(uint32_t t0, uint32_t t1) {
  be::Writer mw;
  for (int i = 0; i < 5; ++i) mw.U32(0);
  mw.U32(3);
  mw.U32(2);
  mw.U32(0);
  const uint32_t txs[2] = {t0, t1};
  for (uint32_t s = 0; s < 2; ++s) {
    mw.U32(s);
    mw.U32(1u);
    mw.U32(txs[s]);
    mw.Zeros(0x34);
  }
  return mw.Take();
}

tp::ObjGeo MakeObjGeo(uint32_t oid, uint32_t vb_idx, uint32_t ib_idx, uint32_t nverts, uint32_t icount,
                      uint32_t t0, uint32_t t1) {
  tp::ObjGeo og;
  be::Writer pw;
  pw.U32(0x00020000u);
  pw.U32(oid);
  pw.U32(0);
  pw.U32(0);
  og.pre = pw.Take();
  og.decls = {MakeDecl(vb_idx, ib_idx, nverts, icount)};
  og.meshes = {MakeMesh(t0, t1)};
  return og;
}

tp::ObjInfo MakeObjInfo(uint32_t oid) {
  tp::ObjInfo oi;
  oi.words = {0x00010001u, oid, 0, 0, 1, 0, 0, 2, 0, 0, 0, 0};
  oi.bounds.assign(48, 0);
  be::Writer rw;
  rw.U32(0);
  rw.U32(1);
  rw.U32(2);
  rw.Zeros(20);
  rw.Zeros(48);
  oi.infos = {rw.Take()};
  return oi;
}

struct SynthSuit {
  std::vector<uint8_t> tpr;
  std::vector<uint8_t> cat;
};

SynthSuit MakeSynthBaseSuit(uint8_t fill_byte) {
  std::vector<uint8_t> data(0x3000u, fill_byte);
  be::Writer u0;
  for (uint32_t v : {7u, 4u, 1u, 4u, 1u, 5u, 1u, 6u, 1u, 2u, 3u, 16u}) u0.U32(v);
  std::vector<tp::ObjGeo> geos{
      MakeObjGeo(0, 0, 0, 3, 3, 0, 0xFFFFFFFFu),
      MakeObjGeo(1, 0, 0, 3, 3, 0, 0xFFFFFFFFu),
  };
  std::vector<tp::ObjInfo> infos{MakeObjInfo(0), MakeObjInfo(1)};
  std::vector<double> ident{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  std::vector<tp::Node> nodes{
      tp::Node::FromFloats(ident, 0, -1, {1}),
      tp::Node::FromFloats(ident, 1, 0, {}),
  };
  tp::Xpr x;
  x.res.push_back({tp::MakeFourcc("USER"), u0.Take()});
  x.res.push_back({tp::MakeFourcc("USER"), tp::BuildMdlGeo(geos)});
  x.res.push_back({tp::MakeFourcc("USER"), tp::BuildMdlInfo(infos)});
  x.res.push_back({tp::MakeFourcc("USER"), tp::BuildHie(nodes)});
  x.res.push_back({tp::MakeFourcc("TX2D"), MakeDoa4TexDesc(64, 64, 20, 0x0000u, 0)});
  x.res.push_back({tp::MakeFourcc("VBUF"), MakeBufDesc(true, 0x1000u, 48u)});
  x.res.push_back({tp::MakeFourcc("IBUF"), MakeBufDesc(false, 0x2000u, 6u)});
  x.data = std::move(data);

  tp::T2Group g0;
  g0.kind = tp::T2Group::Kind::kMain;
  g0.items.push_back({0x9000u, 0});
  g0.items.push_back({0x9002u, 1});
  tp::Bytes t2 = tp::T2Bytes(g0);
  t2.push_back(0u);

  be::Writer cw;
  cw.Bytes(std::array<uint8_t, 4>{'C', 'A', 'T', 0});
  cw.Zeros(20);
  const uint32_t t2_off = static_cast<uint32_t>(cw.size());
  cw.Bytes(t2);
  while (cw.size() % 16 != 0) cw.U8(0);
  const uint32_t d4_off = static_cast<uint32_t>(cw.size());
  cw.U8(1); cw.U8(0); cw.U8(2); cw.U8(0); cw.U32(t2_off);
  cw.Zeros(8);
  while (cw.size() % 16 != 0) cw.U8(0);
  std::vector<uint8_t> cat = cw.Take();
  be::PackIntoU32(cat, 4u, d4_off);
  be::PackIntoU32(cat, 16u, static_cast<uint32_t>(cat.size()));
  return {x.Build(), std::move(cat)};
}

std::vector<uint8_t> MakeSynthD4acBlob(const acc::AccessoryRecipe& r) {
  acc::AccChunkData d;
  d.category = r.category;
  d.knockoff_eligible = r.knockoff_eligible;
  d.tex_data.resize(0x1000u, static_cast<uint8_t>((r.id * 17u) & 0xFFu));
  d.textures.push_back(tp::Res{tp::MakeFourcc("TX2D"), MakeDoa4TexDesc(64, 64, 20, 0u, 0)});

  be::Writer geo;
  for (int i = 0; i < 3; ++i) {
    const float fx = 0.01f * static_cast<float>(r.id) + 0.1f * static_cast<float>(i);
    const float fy = 0.02f * static_cast<float>(r.id) + 0.05f * static_cast<float>(i);
    const float fz = 0.03f * static_cast<float>(static_cast<uint8_t>(r.category) + 1u);
    geo.U32(std::bit_cast<uint32_t>(fx));
    geo.U32(std::bit_cast<uint32_t>(fy));
    geo.U32(std::bit_cast<uint32_t>(fz));
    geo.U32(0x3F800000u);
  }
  const uint32_t ib_off = 48u;
  geo.U16(0); geo.U16(1); geo.U16(2);
  while (geo.size() < 64u) geo.U8(0);
  d.geo_data = geo.Take();
  d.vbufs.push_back(tp::Res{tp::MakeFourcc("VBUF"), MakeBufDesc(true, 0u, 48u)});
  d.ibufs.push_back(tp::Res{tp::MakeFourcc("IBUF"), MakeBufDesc(false, ib_off, 16u)});
  d.geos.push_back(MakeObjGeo(0, 0, 0, 3, 3, 0, 0xFFFFFFFFu));
  d.infos.push_back(MakeObjInfo(0));
  d.attach_bones.push_back(r.category == acc::Category::kFeet ? 0x9003u : 0x9001u);

  std::vector<double> ident{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  d.hie_nodes.push_back(tp::Node::FromFloats(ident, 0, -1, {}));
  for (uint8_t gs = 0; gs < 9u; ++gs) {
    acc::AccGirlAttach ga;
    ga.girl_slot = gs;
    ga.obj_index = 0u;
    ga.bone_id = d.attach_bones[0];
    ga.matrix = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
                 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    d.girl_attaches.push_back(ga);
  }

  const tp::Bytes mdlgeo_blob = tp::BuildMdlGeo(d.geos);
  const tp::Bytes mdlinfo_blob = tp::BuildMdlInfo(d.infos);
  const tp::Bytes hie_blob = tp::BuildHie(d.hie_nodes);

  be::Writer wr;
  wr.Bytes(std::array<uint8_t, 4>{'D', '4', 'A', 'C'});
  wr.U32(1u);
  wr.U8(static_cast<uint8_t>(d.category));
  wr.U8(d.knockoff_eligible ? 1u : 0u);
  wr.U16(0u);
  wr.U32(static_cast<uint32_t>(d.geos.size()));
  wr.U32(static_cast<uint32_t>(d.textures.size()));
  wr.U32(static_cast<uint32_t>(d.vbufs.size()));
  wr.U32(static_cast<uint32_t>(d.ibufs.size()));
  wr.U32(static_cast<uint32_t>(d.girl_attaches.size()));
  wr.U32(static_cast<uint32_t>(d.tex_data.size()));
  wr.U32(static_cast<uint32_t>(d.geo_data.size()));
  for (uint32_t bone : d.attach_bones) wr.U32(bone);
  for (const acc::AccGirlAttach& ga : d.girl_attaches) {
    wr.U8(ga.girl_slot);
    wr.U8(0u);
    wr.U16(0u);
    wr.U32(ga.obj_index);
    wr.U32(ga.bone_id);
    for (float f : ga.matrix) wr.U32(std::bit_cast<uint32_t>(f));
  }
  wr.U32(static_cast<uint32_t>(mdlgeo_blob.size()));
  wr.Bytes(mdlgeo_blob);
  wr.U32(static_cast<uint32_t>(mdlinfo_blob.size()));
  wr.Bytes(mdlinfo_blob);
  wr.U32(static_cast<uint32_t>(hie_blob.size()));
  wr.Bytes(hie_blob);
  auto write_res = [&](const std::vector<tp::Res>& vec) {
    for (const auto& res : vec) {
      wr.U32(static_cast<uint32_t>(res.blob.size()));
      wr.Bytes(res.blob);
    }
  };
  write_res(d.textures);
  write_res(d.vbufs);
  write_res(d.ibufs);
  wr.Bytes(d.tex_data);
  wr.Bytes(d.geo_data);
  return wr.Take();
}

acc::AccManifest WriteVerifiedAccFolder(const fs::path& ud) {
  const fs::path folder = ud / "doax2_accessories";
  acc::AccManifest m;
  m.converter = sc::kConverterWord;
  for (const acc::AccessoryRecipe& r : acc::AllAccessories()) {
    const std::vector<uint8_t> blob = MakeSynthD4acBlob(r);
    const std::string fname = acc::AccChunkFileName(r.category, r.id);
    WriteBytes(folder / fname, blob);
    acc::AccManifestEntry ent;
    ent.category = r.category;
    ent.local_id = r.id;
    ent.design_id = r.design_id;
    ent.color_id = r.color_id;
    ent.knockoff_eligible = r.knockoff_eligible;
    ent.chunk_file = fname;
    ent.size = blob.size();
    ent.sha1 = gf::Sha1Hex(blob.data(), blob.size());
    m.items.push_back(std::move(ent));
  }
  WriteText(folder / "manifest.txt", acc::FormatAccManifest(m));
  return m;
}

void TestDynamicMemorySource() {
  std::printf("TestDynamicMemorySource...\n");
  afs::DynamicMemorySource src(std::vector<uint8_t>{1, 2, 3, 4});
  CK(src.size() == 4);

  uint8_t buf[32]{};
  CK(src.Read(0, buf, 4));
  CK(buf[0] == 1 && buf[1] == 2 && buf[2] == 3 && buf[3] == 4);
  CK(src.Read(2, buf, 2));
  CK(buf[0] == 3 && buf[1] == 4);
  CK(src.Read(4, buf, 0));
  CK(!src.Read(3, buf, 2));
  CK(!src.Read(5, buf, 0));
  CK(!src.Read(0, buf, 8));

  // Swap to larger payload
  std::vector<uint8_t> big(20);
  for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<uint8_t>(10 + i);
  src.Swap(std::move(big));
  CK(src.size() == 20);
  CK(src.Read(0, buf, 20));
  CK(buf[0] == 10 && buf[19] == 29);
  CK(!src.Read(19, buf, 2));

  // Swap to smaller payload; reads beyond current size fail
  src.Swap(std::vector<uint8_t>{99, 98});
  CK(src.size() == 2);
  CK(!src.Read(0, buf, 3));
  CK(src.Read(0, buf, 2));
  CK(buf[0] == 99 && buf[1] == 98);

  // Padded read within virtual window zero-pads cleanly
  std::memset(buf, 0x55, 8);
  CK(src.ReadPadded(0, buf, 8, 8));
  CK(buf[0] == 99 && buf[1] == 98 && buf[2] == 0 && buf[7] == 0);
  CK(!src.ReadPadded(1, buf, 8, 8));

  // Concurrent readers + writer must never observe torn bytes
  auto dyn = std::make_shared<afs::DynamicMemorySource>(std::vector<uint8_t>(4096, 0xAAu));
  std::atomic<bool> stop{false};
  std::atomic<uint64_t> bad{0};
  auto reader_fn = [&]() {
    std::vector<uint8_t> local(12288);
    while (!stop.load(std::memory_order_relaxed)) {
      const uint64_t sz = dyn->size();
      if (sz == 4096 || sz == 12288) {
        if (dyn->Read(0, local.data(), static_cast<size_t>(sz))) {
          const uint8_t first = local[0];
          if (first != 0xAAu && first != 0xBBu) {
            bad.fetch_add(1, std::memory_order_relaxed);
            continue;
          }
          for (size_t i = 1; i < sz; ++i) {
            if (local[i] != first) {
              bad.fetch_add(1, std::memory_order_relaxed);
              break;
            }
          }
        }
      }
    }
  };
  std::thread r0(reader_fn), r1(reader_fn);
  for (int iter = 0; iter < 500; ++iter) {
    if (iter % 2 == 0) {
      dyn->Swap(std::vector<uint8_t>(12288, 0xBBu));
    } else {
      dyn->Swap(std::vector<uint8_t>(4096, 0xAAu));
    }
  }
  stop.store(true, std::memory_order_relaxed);
  r0.join();
  r1.join();
  CK(bad.load() == 0);

  // Overlay with reserved_size virtual window keeps TOC valid and serves swapped bytes
  auto orig = std::make_shared<afs::MemorySource>(ThreeEntryArchive());
  auto slot_src = std::make_shared<afs::DynamicMemorySource>(std::vector<uint8_t>(16, 0x77u));
  std::string err;
  std::vector<afs::Appended> app;
  app.push_back(afs::Appended{slot_src, 0x4000u});
  auto ov = afs::Overlay::Build(orig, {}, std::move(app), &err);
  CK(ov != nullptr);
  if (ov) {
    struct OverlayAdapter final : afs::Source {
      const afs::Overlay& o;
      explicit OverlayAdapter(const afs::Overlay& ov_ref) : o(ov_ref) {}
      uint64_t size() const override { return o.size(); }
      bool Read(uint64_t off, void* dst, size_t n) const override { return o.Read(off, dst, n); }
    } adapter(*ov);
    CK(afs::ReadToc(adapter, &err).has_value());
    uint64_t off = 0, live_sz = 0;
    CK(ov->DynamicEntryInfo(3, &off, &live_sz));
    CK(live_sz == 16);
    std::vector<uint8_t> win(0x4000u, 0xFFu);
    CK(ov->Read(off, win.data(), win.size()));
    CK(win[0] == 0x77u && win[15] == 0x77u && win[16] == 0 && win[0x3FFF] == 0);

    std::vector<uint8_t> swapped(5000);
    for (size_t i = 0; i < swapped.size(); ++i) swapped[i] = static_cast<uint8_t>((i * 7 + 3) & 0xFFu);
    slot_src->Swap(swapped);
    uint64_t off2 = 0, live_sz2 = 0;
    CK(ov->DynamicEntryInfo(3, &off2, &live_sz2));
    CK(off2 == off);
    CK(live_sz2 == 5000);
    std::vector<uint8_t> got(5000);
    CK(ov->Read(off2, got.data(), got.size()));
    CK(got == swapped);
    // Static entry 0 untouched
    uint8_t e0[100]{};
    CK(ov->Read(ov->entry_offset(0), e0, 100));
    CK(e0[0] == 0x10 && e0[99] == 0x10 + 99);
  }
}

void TestMissingAndInvalidFolder() {
  std::printf("TestMissingAndInvalidFolder...\n");
  acc::ClearRuntime();
  TempDir td("missing");
  std::string note;
  CK(acc::InitializeRuntime(td.path, &note));
  CK(!acc::RuntimeActive());
  CK(acc::RuntimeChecksum().empty());
  CK(!note.empty());

  acc::SetMatchSelection(0, 10, 1640, 1641, acc::AccessorySelection{1, 0, 0});
  CK(!acc::ResolveDynamicPair(0, false, 1640, 1641).has_value());

  // Corrupt folder fails cleanly and leaves RuntimeActive() == false
  TempDir bad_td("bad");
  WriteText(bad_td.path / "doax2_accessories" / "manifest.txt", "garbage\n");
  note.clear();
  CK(!acc::InitializeRuntime(bad_td.path, &note));
  CK(!acc::RuntimeActive());
  CK(acc::RuntimeChecksum().empty());
  CK(!note.empty());
}

void TestRuntimeSlotsAndLru() {
  std::printf("TestRuntimeSlotsAndLru...\n");
  acc::ClearRuntime();
  TempDir td("valid");
  const acc::AccManifest manifest = WriteVerifiedAccFolder(td.path);

  std::string note;
  CK(acc::InitializeRuntime(td.path, &note));
  CK(acc::RuntimeActive());
  CK(!acc::RuntimeChecksum().empty());
  CK(acc::RuntimeChecksum() == acc::AccessoriesChecksum(manifest));

  const SynthSuit suitA = MakeSynthBaseSuit(0x11u);
  const SynthSuit suitB = MakeSynthBaseSuit(0x22u);
  acc::SetBaseFileResolver([&](uint16_t tpr_file, uint16_t cat_file, std::vector<uint8_t>* out_tpr,
                               std::vector<uint8_t>* out_cat) -> bool {
    if (tpr_file == 1640 && cat_file == 1641) {
      *out_tpr = suitA.tpr;
      *out_cat = suitA.cat;
      return true;
    }
    if (tpr_file == 1642 && cat_file == 1643) {
      *out_tpr = suitB.tpr;
      *out_cat = suitB.cat;
      return true;
    }
    return false;
  });

  // Build AFS overlay containing 8 dynamic (tpr, cat) pairs (16 entries past entry 2)
  auto orig = std::make_shared<afs::MemorySource>(ThreeEntryArchive());
  auto dyn_sources = acc::DynamicSources();
  CK(dyn_sources.size() == 16);
  std::vector<afs::Appended> appended;
  appended.reserve(16);
  for (size_t i = 0; i < dyn_sources.size(); ++i) {
    const uint64_t rsv = (i % 2 == 0) ? acc::kDynamicSlotMaxTpr : acc::kDynamicSlotMaxCat;
    appended.push_back(afs::Appended{dyn_sources[i], rsv});
  }
  std::string ov_err;
  auto overlay = afs::Overlay::Build(orig, {}, std::move(appended), &ov_err);
  CK(overlay != nullptr);
  acc::ConfigureDynamicBase(doa4::suits::extra::kDynamicDefaultFirst, 3, doa4::suits::extra::kArchiveId);
  acc::SetChroneOverlay(overlay);

  // 1) Zero-overhead passthrough when AccessorySelection is (0, 0, 0)
  acc::SetMatchSelection(0, 10, 1640, 1641, acc::AccessorySelection{0, 0, 0});
  CK(!acc::ResolveDynamicPair(0, false, 1640, 1641).has_value());
  CK(acc::GetRuntimeStats().splice_runs == 0);

  // 2) Concurrent slots 0 & 1 with SAME base (1640, 1641) & DIFFERENT selections
  const acc::AccessorySelection sel0{1, 0, 0};
  const acc::AccessorySelection sel1{0, 1, 1};
  acc::SetMatchSelection(0, 10, 1640, 1641, sel0);
  acc::SetMatchSelection(1, 10, 1640, 1641, sel1);

  const auto p0 = acc::ResolveDynamicPair(0, false, 1640, 1641);
  const auto p1 = acc::ResolveDynamicPair(1, false, 1640, 1641);
  CK(p0.has_value() && p1.has_value());
  if (p0 && p1) {
    CK(*p0 != *p1);
    CK(p0->first != p1->first && p0->second != p1->second);
    CK(p0->second == p0->first + 1);
    CK(p1->second == p1->first + 1);
    CK(!doa4::suits::extra::IsExtraFile(p0->first));
    CK(!doa4::suits::extra::IsExtraFile(p1->first));

    // Read spliced bytes independently from overlay
    auto read_dyn = [&](uint16_t file_num) -> std::vector<uint8_t> {
      const uint32_t entry = 3u + static_cast<uint32_t>(file_num - doa4::suits::extra::kDynamicDefaultFirst);
      uint64_t off = 0, sz = 0;
      CK(acc::TryGetDynamicEntryInfo(doa4::suits::extra::kArchiveId, entry, &off, &sz));
      CK(overlay && off == overlay->entry_offset(entry));
      std::vector<uint8_t> buf(static_cast<size_t>(sz));
      CK(overlay && overlay->Read(off, buf.data(), buf.size()));
      return buf;
    };
    const std::vector<uint8_t> tpr0 = read_dyn(p0->first);
    const std::vector<uint8_t> cat0 = read_dyn(p0->second);
    const std::vector<uint8_t> tpr1 = read_dyn(p1->first);
    const std::vector<uint8_t> cat1 = read_dyn(p1->second);
    CK(tpr0 != tpr1);
    CK(cat0 != cat1);
    CK(tpr0.size() > suitA.tpr.size());
    CK(tpr1.size() > suitA.tpr.size());
    // Preview slot 0 with the same base suit gets a distinct pair and preserves match slot 0
    acc::SetPreviewSelection(0, 10, 1640, 1641, sel1);
    const auto pp0 = acc::ResolveDynamicPair(0, true, 1640, 1641);
    CK(pp0.has_value());
    if (pp0) {
      CK(*pp0 != *p0 && *pp0 != *p1);
      CK(read_dyn(pp0->first) == tpr1);
      CK(read_dyn(p0->first) == tpr0);
    }
  }

  // 3) LRU cache hit when re-selecting same (suit, sel) without re-running SpliceCostume
  const acc::RuntimeStats before_lru = acc::GetRuntimeStats();
  acc::SetMatchSelection(0, 10, 1640, 1641, acc::AccessorySelection{2, 0, 0});
  CK(acc::ResolveDynamicPair(0, false, 1640, 1641).has_value());
  CK(acc::GetRuntimeStats().splice_runs == before_lru.splice_runs + 1);

  acc::SetMatchSelection(0, 10, 1642, 1643, sel0);
  CK(acc::ResolveDynamicPair(0, false, 1642, 1643).has_value());
  CK(acc::GetRuntimeStats().splice_runs == before_lru.splice_runs + 2);

  acc::SetMatchSelection(0, 10, 1640, 1641, sel0);
  const auto p0_again = acc::ResolveDynamicPair(0, false, 1640, 1641);
  CK(p0_again.has_value() && p0_again == p0);
  const acc::RuntimeStats after_lru = acc::GetRuntimeStats();
  CK(after_lru.splice_runs == before_lru.splice_runs + 2);
  CK(after_lru.cache_hits > before_lru.cache_hits);

  // Returning slot 0 to (0,0,0) restores zero-overhead passthrough
  acc::SetMatchSelection(0, 10, 1640, 1641, acc::AccessorySelection{0, 0, 0});
  CK(!acc::ResolveDynamicPair(0, false, 1640, 1641).has_value());

  // 4) Extra-block + guest ceiling constants check
  CK(doa4::suits::extra::kFiles == 680u);
  CK(doa4::suits::extra::kDynamicPairs == 8u);
  CK(doa4::suits::extra::kDynamicFiles == 16u);
  CK(acc::kDynamicSlotMaxTpr >= doa4::costumes::kWholeTpr + 0x280000ull);
  for (const sc::GirlRecipe& g : sc::Girls()) {
    CK(g.budget_tpr <= acc::kDynamicSlotMaxTpr);
    CK(g.budget_cat <= acc::kDynamicSlotMaxCat);
  }

  acc::ClearRuntime();
}

void TestChosenLoadSlotAndFighterBindings() {
  namespace afs = doa4::afs;
  namespace sc = doa4::suitconv;

  // 1) DetectChosenLoadSlot: explicit req_slot < 4 vs req_slot == 255 free/idle slot transitions
  {
    const std::array<acc::LoadSlotSnap, 4> pre{{
        {10, 1, 10, 1},   // locked
        {10, 0, 12, 2},   // unlocked loaded slot (first free)
        {255, 0, 255, 255},
        {10, 1, 15, 3},
    }};
    CK(acc::DetectChosenLoadSlot(2, pre, pre) == 2u);
    CK(acc::DetectChosenLoadSlot(0, pre, pre) == 0u);

    auto post_slot2 = pre;
    post_slot2[2] = {0, 1, 10, 5};
    CK(acc::DetectChosenLoadSlot(255, pre, post_slot2) == 2u);

    auto post_slot1 = pre;
    post_slot1[1] = {0, 1, 12, 2};
    CK(acc::DetectChosenLoadSlot(255, pre, post_slot1) == 1u);

    // Unchanged snapshots fall back to loc_823FE8A4 rule on pre (slot 1 used == 0)
    CK(acc::DetectChosenLoadSlot(255, pre, pre) == 1u);

    const std::array<acc::LoadSlotSnap, 4> all_locked{{
        {10, 1, 10, 1},
        {10, 1, 12, 2},
        {10, 1, 14, 3},
        {10, 1, 15, 4},
    }};
    CK(acc::DetectChosenLoadSlot(255, all_locked, all_locked) == 0u);
  }

  // 2) Fighter-slot vs kLoadSlots mismatch & 4-fighter Tag / free-slot resolution
  std::printf("TestChosenLoadSlotAndFighterBindings...\n");
  acc::ClearRuntime();
  TempDir td("bind");
  WriteVerifiedAccFolder(td.path);

  std::string note;
  CK(acc::InitializeRuntime(td.path, &note));
  CK(acc::RuntimeActive());

  const SynthSuit suitA = MakeSynthBaseSuit(0x11u);
  const SynthSuit suitB = MakeSynthBaseSuit(0x22u);
  acc::SetBaseFileResolver([&](uint16_t tf, uint16_t cf, std::vector<uint8_t>* ot,
                               std::vector<uint8_t>* oc) -> bool {
    if (tf == 1640 && cf == 1641) {
      *ot = suitA.tpr;
      *oc = suitA.cat;
      return true;
    }
    if (tf == 1642 && cf == 1643) {
      *ot = suitB.tpr;
      *oc = suitB.cat;
      return true;
    }
    return false;
  });

  auto orig = std::make_shared<afs::MemorySource>(ThreeEntryArchive());
  auto dyn_sources = acc::DynamicSources();
  std::vector<afs::Appended> appended;
  appended.reserve(16);
  for (size_t i = 0; i < dyn_sources.size(); ++i) {
    const uint64_t rsv = (i % 2 == 0) ? acc::kDynamicSlotMaxTpr : acc::kDynamicSlotMaxCat;
    appended.push_back(afs::Appended{dyn_sources[i], rsv});
  }
  std::string ov_err;
  auto overlay = afs::Overlay::Build(orig, {}, std::move(appended), &ov_err);
  CK(overlay != nullptr);
  acc::ConfigureDynamicBase(doa4::suits::extra::kDynamicDefaultFirst, 3, doa4::suits::extra::kArchiveId);
  acc::SetChroneOverlay(overlay);

  const auto read_dyn = [&](uint16_t file_id) -> std::vector<uint8_t> {
    const size_t idx = file_id - acc::DynamicPairForSlot(0, true)->first;
    auto srcs = acc::DynamicSources();
    const uint64_t sz = srcs[idx]->size();
    std::vector<uint8_t> out(static_cast<size_t>(sz));
    if (sz > 0) srcs[idx]->Read(0, out.data(), sz);
    return out;
  };

  const acc::AccessorySelection selA{1, 0, 0};
  const acc::AccessorySelection selB{0, 1, 1};

  // A) Explicit fighter_hint != load_slot (e.g., sub_823E485C / req_slot == 255 free-slot routing):
  // fighter 2 gets load_slot 0, fighter 0 gets load_slot 2 on the SAME base suit (1640, 1641).
  acc::SetMatchSelection(0, 10, 1640, 1641, selA);
  acc::SetMatchSelection(2, 10, 1640, 1641, selB);
  acc::BindMatchLoadSlot(0, 2, 10, acc::MatchFallbackMode::kNone);
  acc::BindMatchLoadSlot(2, 0, 10, acc::MatchFallbackMode::kNone);

  const auto p_load0 = acc::ResolveDynamicPair(0, false, 1640, 1641);
  const auto p_load2 = acc::ResolveDynamicPair(2, false, 1640, 1641);
  CK(p_load0.has_value() && p_load2.has_value());
  std::vector<uint8_t> bytes_suitA_selA;
  std::vector<uint8_t> bytes_suitA_selB;
  if (p_load0 && p_load2) {
    CK(p_load0 == acc::DynamicPairForSlot(0, false));
    CK(p_load2 == acc::DynamicPairForSlot(2, false));
    bytes_suitA_selB = read_dyn(p_load0->first);
    bytes_suitA_selA = read_dyn(p_load2->first);
    CK(bytes_suitA_selB != bytes_suitA_selA);

    // Verify load_slot 0 specifically received fighter 2's selB (matching an unbound direct slot with selB).
    acc::SetMatchSelection(1, 10, 1640, 1641, selB);
    const auto p_ref = acc::ResolveDynamicPair(1, false, 1640, 1641);
    CK(p_ref.has_value());
    if (p_ref) {
      CK(bytes_suitA_selB == read_dyn(p_ref->first));
    }
  }

  // Rebinding load_slot 0 back to fighter 0 must swap output buffer and increment SlotGeneration(0, false).
  const uint64_t gen_before_rebind = acc::SlotGeneration(0, false);
  acc::BindMatchLoadSlot(0, 0, 10, acc::MatchFallbackMode::kNone);
  const auto p_load0_f0 = acc::ResolveDynamicPair(0, false, 1640, 1641);
  CK(p_load0_f0.has_value() && p_load0_f0 == p_load0);
  CK(acc::SlotGeneration(0, false) > gen_before_rebind);
  if (p_load0_f0 && p_load2) {
    CK(read_dyn(p_load0_f0->first) == read_dyn(p_load2->first));
  }

  // B) Clearing fighter 2 to (0,0,0) while load_slot 0 is explicitly bound to fighter 2 must pass
  // through (nullopt) and increment generation rather than borrowing fighter 0's selA on the same suit.
  acc::BindMatchLoadSlot(0, 2, 10, acc::MatchFallbackMode::kNone);
  CK(acc::ResolveDynamicPair(0, false, 1640, 1641).has_value());
  const uint64_t gen_before_clear = acc::SlotGeneration(0, false);
  acc::SetMatchSelection(2, 10, 1640, 1641, acc::AccessorySelection{0, 0, 0});
  CK(!acc::ResolveDynamicPair(0, false, 1640, 1641).has_value());
  CK(acc::SlotGeneration(0, false) > gen_before_clear);

  // C) 4-fighter Tag / Survival preload (sub_823EEA34, slot = r5 ^ 2):
  // Fighter 1 has selB on character 15 / suitB (1642, 1643); load_slot 3 (1 ^ 2) has no fighter 3 set,
  // while Team 0 fighter 0 wears selA. kTeamParity on load_slot 3 finds fighter 1 (3 ^ 2 == 1), and must
  // NOT cross teams to Team 0 fighter 0 when character/suit differ or match Team 0.
  acc::SetMatchSelection(1, 15, 1642, 1643, selB);
  acc::BindMatchLoadSlot(3, -1, 15, acc::MatchFallbackMode::kTeamParity);
  const auto p_tag3 = acc::ResolveDynamicPair(3, false, 1642, 1643);
  CK(p_tag3.has_value());
  std::vector<uint8_t> bytes_suitB_selB;
  if (p_tag3) {
    CK(p_tag3 == acc::DynamicPairForSlot(3, false));
    bytes_suitB_selB = read_dyn(p_tag3->first);
  }
  // Cross-team guard: load_slot 3 (Team 1) asks for Team 0's character 10 / suitA -> must stay passthrough.
  acc::BindMatchLoadSlot(3, -1, 10, acc::MatchFallbackMode::kTeamParity);
  CK(!acc::ResolveDynamicPair(3, false, 1640, 1641).has_value());

  // When Team 1 fighter 1 also wears (10, 1640, 1641, selB) alongside Team 0 fighter 0 (10, 1640, 1641, selA),
  // kTeamParity on load_slot 3 picks Team 1's fighter 1 (3 ^ 2 == 1), never Team 0's fighter 0; and once
  // fighter 3 is explicitly set to selA on that suit, load_slot 3 prefers exact ls==3 over ls^2==1.
  acc::SetMatchSelection(1, 10, 1640, 1641, selB);
  const auto p_tag3_twin = acc::ResolveDynamicPair(3, false, 1640, 1641);
  CK(p_tag3_twin.has_value());
  if (p_tag3_twin) {
    CK(read_dyn(p_tag3_twin->first) == bytes_suitA_selB);
  }
  acc::SetMatchSelection(3, 10, 1640, 1641, selA);
  const auto p_tag3_exact = acc::ResolveDynamicPair(3, false, 1640, 1641);
  CK(p_tag3_exact.has_value());
  if (p_tag3_exact) {
    CK(read_dyn(p_tag3_exact->first) == bytes_suitA_selA);
  }
  // Restore fighter 1 & clear fighter 3 before test D
  acc::SetMatchSelection(1, 15, 1642, 1643, selB);
  acc::SetMatchSelection(3, 10, 1640, 1641, acc::AccessorySelection{0, 0, 0});

  // D) Unmapped free-slot callers (sub_823FEF10 / kAnyFreeSlot / kNone with fighter_hint = -1) must NEVER
  // borrow another fighter/team's AccessorySelection onto CPU/unowned slots:
  // fighter 0 (Team 0) still wears (10, 1640, 1641, selA), fighter 1 (Team 1) wears (15, 1642, 1643, selB),
  // and fighters 2 & 3 have no accessories.
  acc::BindMatchLoadSlot(2, -1, 15, acc::MatchFallbackMode::kAnyFreeSlot);
  CK(!acc::ResolveDynamicPair(2, false, 1642, 1643).has_value());
  acc::BindMatchLoadSlot(2, -1, 10, acc::MatchFallbackMode::kAnyFreeSlot);
  CK(!acc::ResolveDynamicPair(2, false, 1640, 1641).has_value());
  acc::BindMatchLoadSlot(1, -1, 10, acc::MatchFallbackMode::kAnyFreeSlot);
  CK(!acc::ResolveDynamicPair(1, false, 1640, 1641).has_value());
  acc::BindMatchLoadSlot(1, -1, 10, acc::MatchFallbackMode::kNone);
  CK(!acc::ResolveDynamicPair(1, false, 1640, 1641).has_value());
  // Only own-slot (fighter 2 itself) resolves when kAnyFreeSlot is used on load_slot 2:
  acc::SetMatchSelection(2, 10, 1640, 1641, selB);
  acc::BindMatchLoadSlot(2, -1, 10, acc::MatchFallbackMode::kAnyFreeSlot);
  const auto p_own2 = acc::ResolveDynamicPair(2, false, 1640, 1641);
  CK(p_own2.has_value());
  if (p_own2) {
    CK(p_own2 == acc::DynamicPairForSlot(2, false));
    CK(read_dyn(p_own2->first) == bytes_suitA_selB);
  }

  // E) ClearAllSelections clears both preview & match slots and advances SlotGeneration while keeping runtime active:
  const uint64_t pre_clear_gen = acc::SlotGeneration(2, false);
  acc::SetPreviewSelection(0, 10, 1640, 1641, selA);
  CK(acc::ResolveDynamicPair(0, true, 1640, 1641).has_value());
  const uint64_t pre_clear_preview_gen = acc::SlotGeneration(0, true);
  acc::ClearAllSelections();
  CK(acc::RuntimeActive());
  CK(acc::SlotGeneration(2, false) != pre_clear_gen);
  CK(acc::SlotGeneration(0, true) != pre_clear_preview_gen);
  CK(!acc::ResolveDynamicPair(0, true, 1640, 1641).has_value());
  CK(!acc::ResolveDynamicPair(2, false, 1640, 1641).has_value());

  acc::ClearRuntime();
}

void TestPostUnlockRaceInResolveDynamicPair() {
  std::printf("TestPostUnlockRaceInResolveDynamicPair...\n");
  namespace afs = doa4::afs;
  acc::ClearRuntime();
  TempDir td("race");
  WriteVerifiedAccFolder(td.path);

  std::string note;
  CK(acc::InitializeRuntime(td.path, &note));
  CK(acc::RuntimeActive());

  const SynthSuit suitA = MakeSynthBaseSuit(0x31u);
  const acc::AccessorySelection selA{1, 0, 0};
  const acc::AccessorySelection selB{2, 0, 0};

  const auto read_dyn = [&](uint16_t file_id) -> std::vector<uint8_t> {
    const auto base_pair = acc::DynamicPairForSlot(0, true);
    if (!base_pair || file_id < base_pair->first) return {};
    const size_t idx = file_id - base_pair->first;
    const auto ov = acc::DynamicSources();
    if (idx >= ov.size() || !ov[idx]) return {};
    const uint64_t sz = ov[idx]->size();
    std::vector<uint8_t> out(static_cast<size_t>(sz));
    if (sz > 0 && !ov[idx]->Read(0, out.data(), out.size())) return {};
    return out;
  };

  // Subcase 1: concurrent B back / reset clears preview selection while s.mu is unlocked inside BaseFileResolver.
  std::atomic<int> resolver_calls{0};
  std::mutex gate_mu;
  std::condition_variable gate_cv;
  bool block_first = true;
  bool entered_resolver = false;
  bool release_resolver = false;

  acc::SetBaseFileResolver([&](uint16_t tf, uint16_t cf, std::vector<uint8_t>* ot, std::vector<uint8_t>* oc) -> bool {
    resolver_calls.fetch_add(1, std::memory_order_relaxed);
    if (tf != 1640 || cf != 1641) return false;
    {
      std::unique_lock<std::mutex> lk(gate_mu);
      if (block_first) {
        block_first = false;
        entered_resolver = true;
        gate_cv.notify_all();
        gate_cv.wait(lk, [&] { return release_resolver; });
      }
    }
    *ot = suitA.tpr;
    *oc = suitA.cat;
    return true;
  });

  // Prime slot 0 dynamic output with selB first so we can verify concurrent reset reverts slot 0 cleanly.
  {
    std::lock_guard<std::mutex> lk(gate_mu);
    block_first = false;
    release_resolver = true;
  }
  acc::SetPreviewSelection(0, 10, 1640, 1641, selB);
  const auto p_initial = acc::ResolveDynamicPair(0, true, 1640, 1641);
  CK(p_initial.has_value());
  const std::vector<uint8_t> bytes_selB = p_initial ? read_dyn(p_initial->first) : std::vector<uint8_t>{};
  CK(!bytes_selB.empty());

  // Now start resolving selA; pause inside unlocked BaseFileResolver while another thread clears slot 0 (B back).
  {
    std::lock_guard<std::mutex> lk(gate_mu);
    block_first = true;
    entered_resolver = false;
    release_resolver = false;
  }
  acc::SetPreviewSelection(0, 10, 1640, 1641, selA);
  std::optional<std::pair<uint16_t, uint16_t>> race1_res;
  std::thread worker1([&] { race1_res = acc::ResolveDynamicPair(0, true, 1640, 1641); });
  {
    std::unique_lock<std::mutex> lk(gate_mu);
    gate_cv.wait(lk, [&] { return entered_resolver; });
  }
  acc::SetPreviewSelection(0, 0, 0, 0, acc::AccessorySelection{0, 0, 0});
  {
    std::lock_guard<std::mutex> lk(gate_mu);
    release_resolver = true;
  }
  gate_cv.notify_all();
  worker1.join();

  CK(!race1_res.has_value());
  // dyn_sources[0] must NOT have been overwritten with selA's stale bytes.
  CK(p_initial && read_dyn(p_initial->first) == bytes_selB);

  // Subcase 2: prime selB so last_active_was_dynamic == true, then concurrent SetPreviewSelection switches selC -> selB mid-splice!
  {
    std::lock_guard<std::mutex> lk(gate_mu);
    block_first = false;
    release_resolver = true;
  }
  acc::SetPreviewSelection(0, 10, 1640, 1641, selB);
  CK(acc::ResolveDynamicPair(0, true, 1640, 1641).has_value());
  const uint64_t gen_before_race2 = acc::SlotGeneration(0, true);
  const acc::AccessorySelection selC{3, 0, 0};
  {
    std::lock_guard<std::mutex> lk(gate_mu);
    block_first = true;
    entered_resolver = false;
    release_resolver = false;
  }
  acc::SetPreviewSelection(0, 10, 1640, 1641, selC);
  std::optional<std::pair<uint16_t, uint16_t>> race2_res;
  std::thread worker2([&] { race2_res = acc::ResolveDynamicPair(0, true, 1640, 1641); });
  {
    std::unique_lock<std::mutex> lk(gate_mu);
    gate_cv.wait(lk, [&] { return entered_resolver; });
  }
  // Concurrent UI navigation changes slot 0 to selB before worker2 finishes splicing selC.
  acc::SetPreviewSelection(0, 10, 1640, 1641, selB);
  {
    std::lock_guard<std::mutex> lk(gate_mu);
    release_resolver = true;
  }
  gate_cv.notify_all();
  worker2.join();

  CK(!race2_res.has_value());
  CK(acc::SlotGeneration(0, true) != gen_before_race2);
  CK(p_initial && read_dyn(p_initial->first) == bytes_selB);

  // Resolving the current live selection (selB) now succeeds and binds selB.
  const auto p_live_after = acc::ResolveDynamicPair(0, true, 1640, 1641);
  CK(p_live_after.has_value());
  CK(p_live_after && read_dyn(p_live_after->first) == bytes_selB);

  // Also verify selC's valid splice WAS preserved in LRU cache cleanly (switching to selC is an instant cache hit).
  const uint64_t hits_before = acc::GetRuntimeStats().cache_hits;
  const int calls_before = resolver_calls.load(std::memory_order_relaxed);
  acc::SetPreviewSelection(0, 10, 1640, 1641, selC);
  const auto p_selC = acc::ResolveDynamicPair(0, true, 1640, 1641);
  CK(p_selC.has_value());
  CK(acc::GetRuntimeStats().cache_hits == hits_before + 1);
  CK(resolver_calls.load(std::memory_order_relaxed) == calls_before);

  acc::ClearRuntime();
}

void TestGuestLoadedSlotReloadChecks() {
  std::printf("TestGuestLoadedSlotReloadChecks...\n");
  acc::ClearRuntime();
  TempDir td("guest_loaded");
  WriteVerifiedAccFolder(td.path);
  std::string note;
  CK(acc::InitializeRuntime(td.path, &note));
  CK(acc::RuntimeActive());

  const SynthSuit suitA = MakeSynthBaseSuit(0x41u);
  acc::SetBaseFileResolver([&](uint16_t tf, uint16_t cf, std::vector<uint8_t>* ot, std::vector<uint8_t>* oc) {
    if (tf != 1640 || cf != 1641) return false;
    *ot = suitA.tpr;
    *oc = suitA.cat;
    return true;
  });

  // 1. PredictChosenLoadSlot mirrors loc_823FE8A4 for req_slot == 255 and returns req_slot when < 4.
  std::array<acc::LoadSlotSnap, 4> snaps{};
  snaps[0] = {0xFFu, 1u, 10u, 20u};
  snaps[1] = {0xFFu, 0u, 11u, 21u};
  snaps[2] = {0xFFu, 1u, 0xFFu, 0xFFu};
  snaps[3] = {0xFFu, 0u, 0xFFu, 0xFFu};
  CK(acc::PredictChosenLoadSlot(2u, snaps) == 2u);
  CK(acc::PredictChosenLoadSlot(255u, snaps) == 1u);

  // 2. Preview bare -> accessory forces reload; after ResolveDynamicPair, same accessory does NOT reload.
  acc::RecordGuestSlotBare(0, 10, 1640, 1641);
  CK(!acc::GuestSlotHasAccessories(0));
  CK(!acc::SlotNeedsReloadFor(0, true, -1, 10, acc::MatchFallbackMode::kNone, 1640, 1641));

  const acc::AccessorySelection selH1{1, 0, 0};
  const acc::AccessorySelection selH2{2, 0, 0};
  acc::SetPreviewSelection(0, 10, 1640, 1641, selH1);
  CK(acc::SlotNeedsReloadFor(0, true, -1, 10, acc::MatchFallbackMode::kNone, 1640, 1641));

  // Simulate sub_823FE870 forcing reload + recording pending, then sub_823FE150 resolving selH1.
  acc::InvalidateGuestLoadedSlot(0);
  acc::RecordGuestSlotPending(0, true, -1, 10, acc::MatchFallbackMode::kNone, 1640, 1641);
  CK(acc::GuestSlotHasAccessories(0));
  CK(!acc::SlotNeedsReloadFor(0, true, -1, 10, acc::MatchFallbackMode::kNone, 1640, 1641));
  CK(acc::ResolveDynamicPair(0, true, 1640, 1641).has_value());
  CK(acc::LastResolveError().empty());
  CK(acc::GuestSlotHasAccessories(0));
  CK(!acc::SlotNeedsReloadFor(0, true, -1, 10, acc::MatchFallbackMode::kNone, 1640, 1641));

  // 3. Changing preview accessory selH1 -> selH2 forces reload.
  acc::SetPreviewSelection(0, 10, 1640, 1641, selH2);
  CK(acc::SlotNeedsReloadFor(0, true, -1, 10, acc::MatchFallbackMode::kNone, 1640, 1641));

  // 4. Match reuse check (sub_823FE9D0 Pass 1):
  //    Slot 0 still holds selH1 in guest RAM.
  //    - Fighter 0 wanting selH1 can reuse slot 0 (SlotNeedsReloadFor == false).
  //    - Fighter 0 wanting selH2 (e.g. pressed A before preview reloaded) MUST NOT reuse slot 0 (== true).
  //    - Fighter 1 (CPU, no accessories) MUST NOT reuse slot 0 (== true).
  acc::SetMatchSelection(0, 10, 1640, 1641, selH1);
  CK(!acc::SlotNeedsReloadFor(0, false, 0, 10, acc::MatchFallbackMode::kNone, 1640, 1641));
  acc::SetMatchSelection(0, 10, 1640, 1641, selH2);
  CK(acc::SlotNeedsReloadFor(0, false, 0, 10, acc::MatchFallbackMode::kNone, 1640, 1641));
  CK(acc::SlotNeedsReloadFor(0, false, 1, 10, acc::MatchFallbackMode::kNone, 1640, 1641));

  // 5. Clearing selections (e.g., entering DOA ONLINE room) retains GuestSlotHasAccessories == true
  //    so an accessorized offline slot is rejected and reloaded bare.
  acc::ClearAllSelections();
  CK(acc::GuestSlotHasAccessories(0));
  CK(acc::SlotNeedsReloadFor(0, false, 0, 10, acc::MatchFallbackMode::kNone, 1640, 1641));
  acc::RecordGuestSlotBare(0, 10, 1640, 1641);
  CK(!acc::GuestSlotHasAccessories(0));
  CK(!acc::SlotNeedsReloadFor(0, false, 0, 10, acc::MatchFallbackMode::kNone, 1640, 1641));

  // 6. BaseFileResolver failure records a non-empty LastResolveError and marks slot bare.
  acc::SetPreviewSelection(0, 10, 9998, 9999, selH1);
  CK(!acc::ResolveDynamicPair(0, true, 9998, 9999).has_value());
  CK(!acc::LastResolveError().empty());
  CK(!acc::GuestSlotHasAccessories(0));

  // 7. Esc -> Extras toggle (SetAccessoriesEnabled): disabling keeps RuntimeLoaded() == true
  //    while RuntimeActive() == false, clears active selections, suppresses dynamic splicing,
  //    retains GuestSlotHasAccessories until bare reload, and re-enables cleanly live.
  CK(acc::RuntimeLoaded() && acc::AccessoriesEnabled() && acc::RuntimeActive());
  acc::SetPreviewSelection(0, 10, 1640, 1641, selH1);
  CK(acc::ResolveDynamicPair(0, true, 1640, 1641).has_value());
  CK(acc::GuestSlotHasAccessories(0));

  acc::SetAccessoriesEnabled(false);
  CK(acc::RuntimeLoaded() && !acc::AccessoriesEnabled() && !acc::RuntimeActive());
  CK(acc::GuestSlotHasAccessories(0));
  CK(acc::SlotNeedsReloadFor(0, true, -1, 10, acc::MatchFallbackMode::kNone, 1640, 1641));
  acc::SetPreviewSelection(0, 10, 1640, 1641, selH2);
  CK(!acc::ResolveDynamicPair(0, true, 1640, 1641).has_value());
  acc::RecordGuestSlotBare(0, 10, 1640, 1641);
  CK(!acc::GuestSlotHasAccessories(0));

  acc::SetAccessoriesEnabled(true);
  CK(acc::RuntimeLoaded() && acc::AccessoriesEnabled() && acc::RuntimeActive());
  acc::SetPreviewSelection(0, 10, 1640, 1641, selH2);
  CK(acc::ResolveDynamicPair(0, true, 1640, 1641).has_value());

  acc::ClearRuntime();
}

}  // namespace

// The loader's tick chooses a slot's file pair when a load starts and keeps it until the load is finished; nothing the player
// switches in between is an argument. (The game waits in states 5, 6 and 9 for the files it asked for in state 4.)
void TestPairStepFor() {
  for (int s = 0; s < 256; ++s) {
    const acc::PairStep want = s == 0 ? acc::PairStep::kDecide : s <= 10 ? acc::PairStep::kKeep : acc::PairStep::kDrop;
    CK(acc::PairStepFor(static_cast<uint8_t>(s)) == want);
  }
}

int main() {
  TestDynamicMemorySource();
  TestMissingAndInvalidFolder();
  TestRuntimeSlotsAndLru();
  TestChosenLoadSlotAndFighterBindings();
  TestPostUnlockRaceInResolveDynamicPair();
  TestGuestLoadedSlotReloadChecks();
  TestPairStepFor();
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}

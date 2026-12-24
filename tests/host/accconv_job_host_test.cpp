// Host unit test for optional itm.afs input support, parallel doa4_accconv_job,
// atomic stage/swap, mid-job cancel recovery, Review Focus #1 (stripped 3-archive
// folder without itm.afs), Review Focus #2 (accessories-only fast path when
// doax2_suits is already verified at proto-4a), and optional real itm.afs import.

#include "doa4_accconv.h"
#include "doa4_accconv_job.h"
#include "doa4_acc_manifest.h"
#include "doa4_acc_recipe.h"
#include "doa4_afs_overlay.h"
#include "doa4_gamefiles.h"
#include "doa4_suitconv_be.h"
#include "doa4_suitconv_inputs.h"
#include "doa4_suitconv_job.h"
#include "doa4_suitconv_num.h"
#include "doa4_suitconv_recipe.h"
#include "doa4_suitconv_tpr.h"
#include "doa4_suits_import_flow.h"
#include "doa4_suits_import_runner.h"
#include "doa4_suits_manifest.h"
#include "doa4_suits_picks.h"
#include "xdvdfs_fixtures.h"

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
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace acc = doa4::acc;
namespace sc = doa4::suitconv;
namespace tp = doa4::suitconv::tpr;
namespace be = doa4::suitconv::be;
namespace dsuits = doa4::suits;
namespace simp = doa4::suits_import;
namespace fs = std::filesystem;

int g_checks = 0;
int g_failures = 0;
int g_skipped = 0;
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

// ---- Helpers (zero Windows headers) ---------------------------------------------------------------------------------

std::vector<uint8_t> Seeded(uint32_t seed, size_t n) {
  std::vector<uint8_t> v(n);
  uint32_t x = seed * 2654435761u + 12345u;
  for (size_t i = 0; i < n; ++i) {
    x = x * 1664525u + 1013904223u;
    v[i] = static_cast<uint8_t>(x >> 24);
  }
  return v;
}

void WriteBytes(const fs::path& p, std::span<const uint8_t> data) {
  fs::create_directories(p.parent_path());
  std::ofstream f(p, std::ios::binary | std::ios::trunc);
  CK(static_cast<bool>(f));
  if (!data.empty()) f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  f.flush();
  CK(static_cast<bool>(f));
}

void WriteText(const fs::path& p, const std::string& text) {
  WriteBytes(p, std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

std::string ReadText(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return {};
  return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

std::vector<uint8_t> BuildAfs(const std::vector<std::vector<uint8_t>>& entries) {
  const size_t n = entries.size();
  std::vector<uint32_t> off(n);
  uint32_t at = 0x800;
  for (size_t i = 0; i < n; ++i) {
    off[i] = at;
    at += static_cast<uint32_t>((entries[i].size() + 2047u) / 2048u * 2048u);
  }
  const uint32_t names = at;
  const uint32_t total = (names + 48u * static_cast<uint32_t>(n) + 2047u) / 2048u * 2048u;
  std::vector<uint8_t> a(total, 0);
  std::memcpy(a.data(), "AFS\0", 4);
  auto put32 = [&](size_t pos, uint32_t v) { std::memcpy(&a[pos], &v, 4); };
  put32(4, static_cast<uint32_t>(n));
  for (size_t i = 0; i < n; ++i) {
    put32(8 + 8 * i, off[i]);
    put32(12 + 8 * i, static_cast<uint32_t>(entries[i].size()));
    if (!entries[i].empty()) std::memcpy(&a[off[i]], entries[i].data(), entries[i].size());
  }
  put32(8 + 8 * n, names);
  put32(12 + 8 * n, static_cast<uint32_t>(48 * n));
  for (size_t i = 0; i < n; ++i) {
    const std::string nm = "e" + std::to_string(i) + ".bin";
    std::memcpy(&a[names + 48 * i], nm.data(), nm.size());
  }
  return a;
}

struct SynthArchive {
  sc::ArcId arc;
  std::vector<std::vector<uint8_t>> entries;
  std::vector<uint8_t> file;
};

SynthArchive MakeArchive(sc::ArcId arc, const std::vector<size_t>& sizes, uint32_t seed) {
  SynthArchive a{arc, {}, {}};
  for (size_t i = 0; i < sizes.size(); ++i) a.entries.push_back(Seeded(seed * 100u + static_cast<uint32_t>(i), sizes[i]));
  a.file = BuildAfs(a.entries);
  return a;
}

struct SynthTable {
  std::deque<std::string> shas;
  std::vector<sc::EntryRef> refs;
  void Add(const SynthArchive& a, uint32_t index) {
    shas.push_back(doa4::gamefiles::Sha1Hex(a.entries[index].data(), a.entries[index].size()));
    refs.push_back(sc::EntryRef{a.arc, index, a.entries[index].size(), shas.back().c_str()});
  }
};

using Snap = std::map<std::string, std::string>;

Snap SnapTree(const fs::path& root) {
  Snap s;
  std::error_code ec;
  if (!fs::exists(root, ec)) return s;
  for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string rel = fs::relative(it->path(), root).generic_string();
    std::error_code e2;
    if (it->is_directory(e2)) {
      s[rel] = "<dir>";
    } else {
      s[rel] = ReadText(it->path());
    }
  }
  return s;
}

std::vector<uint8_t> MakeDoax2TexDesc64(uint32_t base, uint32_t fmt) {
  static constexpr uint8_t kHead[28] = {0, 0, 0, 3, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0,
                                        0, 0, 0, 0, 0, 0, 0xff, 0xff, 0, 0, 0xff, 0xff, 0, 0};
  const uint32_t w = 64, h = 64;
  const uint32_t pitch = 128u / 32u;
  const uint32_t w0 = 0x80000002u | ((pitch & 0x1FFu) << 22);
  const uint32_t w1 = (base & 0xFFFFF000u) | (1u << 6) | (fmt & 0x3Fu);
  const uint32_t w2 = ((h - 1u) << 13) | (w - 1u);
  be::Writer wr;
  wr.Bytes(kHead);
  wr.U32(w0);
  wr.U32(w1);
  wr.U32(w2);
  wr.U32(0x00000D10u);
  wr.U32(0u);
  wr.U32(0x200u);
  return wr.Take();
}

std::vector<uint8_t> MakeBufDesc(bool is_vb, uint32_t off, uint32_t sz) {
  be::Writer w;
  w.U32(is_vb ? 0x00000001u : 0x20000002u);
  w.U32(0x00000001u);
  w.U32(0);
  w.U32(0);
  w.U32(0);
  w.U32(0xFFFF0000u);
  w.U32(off | (is_vb ? 3u : 0u));
  w.U32(sz | (is_vb ? 2u : 0u));
  return w.Take();
}

std::pair<std::vector<uint8_t>, std::vector<uint8_t>> MakeSyntheticAccPair(uint32_t seed, uint32_t bone_id) {
  const auto tx_bytes = Seeded(seed, 32u * 32u * 16u);
  be::Writer vbw;
  for (int v = 0; v < 3; ++v) {
    vbw.F32(0.05 * (v + 1));
    vbw.F32(0.2);
    vbw.F32(0.01 * seed);
    vbw.U32(0x11223344u);
    vbw.U32(0x3C003C00u);
  }
  const auto vb = vbw.Take();
  be::Writer ibw;
  ibw.U16(0);
  ibw.U16(1);
  ibw.U16(2);
  const auto ib = ibw.Take();

  tp::Bytes data;
  auto append_4k = [&](std::span<const uint8_t> b) -> uint32_t {
    const uint32_t pos = static_cast<uint32_t>(tp::Al(data.size(), 0x1000));
    data.resize(pos, 0);
    data.insert(data.end(), b.begin(), b.end());
    return pos;
  };
  const uint32_t tx_off = append_4k(tx_bytes);
  const uint32_t vb_off = append_4k(vb);
  const uint32_t ib_off = append_4k(ib);
  data.resize(static_cast<size_t>(tp::Al(data.size(), 0x1000)), 0);

  tp::Decl d;
  d.head = {0, 1, 0, 3, 4, 3, 1, 0, 0, 0, 0, 0};
  d.elems = {{0, 0, 0x2A23B9, 0, 0, 0, 0},
             {0, 12, 0x2A2190, 0, 3, 0, 0},
             {0, 16, 0x2C235F, 0, 5, 0, 0},
             {0xFF, 0, 0xFFFFFFFFu, 0, 0, 0, 0}};
  be::Writer tw;
  tw.U32(0);
  tw.U32(20);
  tw.U32(0);
  tw.U32(0);
  d.tails = {tw.Take()};

  be::Writer mw;
  mw.U32(0); mw.U32(0); mw.U32(0); mw.U32(0); mw.U32(0); mw.U32(3); mw.U32(4); mw.U32(0);
  for (uint32_t s = 0; s < 4; ++s) {
    mw.U32(s);
    mw.U32(1u);
    mw.U32(s == 0 ? 0u : 0xFFFFFFFFu);
    mw.Zeros(0x34);
  }
  tp::ObjGeo g;
  {
    be::Writer gw;
    gw.U32(0x00020000); gw.U32(0); gw.U32(0); gw.U32(0);
    g.pre = gw.Take();
  }
  g.decls = {d};
  g.meshes = {mw.Take()};

  tp::ObjInfo oi;
  oi.words = {0x00010001u, 0u, 0, 0, 1, 0, 0, 2, 0, 0, 0, 0};
  oi.bounds.assign(48, 0);
  {
    be::Writer rw;
    rw.U32(0); rw.U32(1); rw.U32(2); rw.Zeros(20); rw.Zeros(48);
    oi.infos = {rw.Take()};
  }

  std::vector<double> ident{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  std::vector<tp::Node> nodes{tp::Node::FromFloats(ident, 0, -1, {})};

  be::Writer u0;
  for (uint32_t v = 0; v < 12; ++v) u0.U32(v);

  tp::Xpr x;
  x.res.push_back({tp::MakeFourcc("USER"), u0.Take()});
  x.res.push_back({tp::MakeFourcc("USER"), tp::BuildMdlGeo({g})});
  x.res.push_back({tp::MakeFourcc("USER"), tp::BuildMdlInfo({oi})});
  x.res.push_back({tp::MakeFourcc("USER"), tp::BuildHie(nodes)});
  x.res.push_back({tp::MakeFourcc("TX2D"), MakeDoax2TexDesc64(tx_off, 20u)});
  x.res.push_back({tp::MakeFourcc("VBUF"), MakeBufDesc(true, vb_off, static_cast<uint32_t>(vb.size()))});
  x.res.push_back({tp::MakeFourcc("IBUF"), MakeBufDesc(false, ib_off, static_cast<uint32_t>(ib.size()))});
  x.data = std::move(data);
  auto tpr = x.Build(4);

  static constexpr std::array<float, 16> kIdentMat{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  be::Writer cw;
  cw.Bytes(std::array<uint8_t, 4>{'C', 'A', 'T', 0});
  cw.U32(0);
  cw.Zeros(16);
  std::array<uint32_t, 10> slot_offs{};
  for (size_t s = 0; s < 10; ++s) {
    slot_offs[s] = static_cast<uint32_t>(cw.size());
    cw.U32(0u);
    cw.U32(s == 9 ? 0u : bone_id);
    for (float fv : kIdentMat) cw.U32(std::bit_cast<uint32_t>(fv));
    cw.U32(0xFFFFFFFFu);
  }
  const uint32_t t11_off = static_cast<uint32_t>(cw.size());
  for (uint32_t so : slot_offs) cw.U32(so);
  const uint32_t t2_off = static_cast<uint32_t>(cw.size());
  cw.U8(0);
  while (cw.size() % 8 != 0) cw.U8(0);
  const uint32_t dir_off = static_cast<uint32_t>(cw.size());
  cw.U8(1); cw.U8(0); cw.U8(2); cw.U8(0); cw.U32(t2_off);
  cw.U8(1); cw.U8(0); cw.U8(11); cw.U8(0); cw.U32(t11_off);
  cw.Zeros(8);
  auto cat = cw.Take();
  be::PackIntoU32(cat, 4, dir_off);
  return {std::move(tpr), std::move(cat)};
}

struct SynthAccWorld {
  std::vector<std::vector<uint8_t>> entries;
  std::vector<uint8_t> itm_afs;
  std::deque<std::string> shas;
  std::vector<acc::AccessoryRecipe> recipes;

  explicit SynthAccWorld(size_t count = 6) {
    for (size_t i = 0; i < count; ++i) {
      const acc::Category cat = static_cast<acc::Category>(i % 3);
      const uint8_t local_id = static_cast<uint8_t>(i / 3 + 1);
      const uint32_t bone = (cat == acc::Category::kFeet) ? 20u : 1u;
      auto [tpr, cat_b] = MakeSyntheticAccPair(100u + static_cast<uint32_t>(i), bone);
      const uint32_t tpr_idx = static_cast<uint32_t>(entries.size());
      const uint32_t cat_idx = tpr_idx + 1;
      shas.push_back(doa4::gamefiles::Sha1Hex(tpr.data(), tpr.size()));
      const char* tpr_sha = shas.back().c_str();
      shas.push_back(doa4::gamefiles::Sha1Hex(cat_b.data(), cat_b.size()));
      const char* cat_sha = shas.back().c_str();

      acc::AccessoryRecipe rec{};
      rec.id = local_id;
      rec.category = cat;
      rec.design_id = local_id;
      rec.color_id = 1;
      rec.color_count = 1;
      rec.knockoff_eligible = (cat != acc::Category::kFeet);
      rec.tpr = sc::EntryRef{sc::ArcId::kItm, tpr_idx, tpr.size(), tpr_sha};
      rec.cat = sc::EntryRef{sc::ArcId::kItm, cat_idx, cat_b.size(), cat_sha};
      recipes.push_back(rec);

      entries.push_back(std::move(tpr));
      entries.push_back(std::move(cat_b));
    }
    itm_afs = BuildAfs(entries);
  }
};

struct FakeSuitsWorld {
  std::vector<sc::SuitRecipe> suits;
  std::vector<sc::GirlRecipe> girls;
  std::deque<std::string> shas;
  std::vector<sc::SuitOutput> outs;

  FakeSuitsWorld() {
    suits.assign(sc::Suits().begin(), sc::Suits().end());
    girls.assign(sc::Girls().begin(), sc::Girls().end());
    for (auto& g : girls) g.budget_tpr = g.budget_cat = (1ull << 20);
    for (size_t i = 0; i < suits.size(); ++i) {
      sc::SuitOutput o;
      o.tpr = Seeded(5000u + static_cast<uint32_t>(i), 200u + (i % 17u) * 8u);
      o.cat = Seeded(7000u + static_cast<uint32_t>(i), 100u + (i % 11u) * 4u);
      shas.push_back(doa4::gamefiles::Sha1Hex(o.tpr.data(), o.tpr.size()));
      suits[i].out_tpr_size = o.tpr.size();
      suits[i].out_tpr_sha1 = shas.back().c_str();
      shas.push_back(doa4::gamefiles::Sha1Hex(o.cat.data(), o.cat.size()));
      suits[i].out_cat_size = o.cat.size();
      suits[i].out_cat_sha1 = shas.back().c_str();
      outs.push_back(std::move(o));
    }
  }

  void WriteVerifiedSuits(const fs::path& dir, std::string_view converter_word = sc::kConverterWord) const {
    fs::create_directories(dir);
    WriteText(dir / ".doa4-suitconv", "doa4 suit importer\n");
    dsuits::Manifest m;
    m.converter = std::string(converter_word);
    const auto picks = dsuits::PickSuits();
    for (size_t i = 0; i < picks.size(); ++i) {
      dsuits::Suit s = picks[i];
      WriteBytes(dir / s.tpr.name, outs[i].tpr);
      WriteBytes(dir / s.cat.name, outs[i].cat);
      s.tpr.size = outs[i].tpr.size();
      s.tpr.sha1 = doa4::gamefiles::Sha1Hex(outs[i].tpr.data(), outs[i].tpr.size());
      s.cat.size = outs[i].cat.size();
      s.cat.sha1 = doa4::gamefiles::Sha1Hex(outs[i].cat.data(), outs[i].cat.size());
      m.suits.push_back(std::move(s));
    }
    WriteText(dir / "manifest.txt", dsuits::FormatManifest(m));
  }
};

sc::ImportResult WaitAndGetResult(std::unique_ptr<sc::ImportJob> job) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
  while (!job->done() && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  CK(job->done());
  return job->result();
}

// ---- Review Focus #1: Stripped 3-archive folder (no itm.afs) -------------------------------------------------------

void TestStrippedThreeArchiveDisc() {
  std::printf("-- review_focus_1_stripped_disc\n");
  const fs::path root = fs::temp_directory_path() / "doa4_accconv_job_test" / "rf1";
  std::error_code ec;
  fs::remove_all(root, ec);

  const SynthArchive chr = MakeArchive(sc::ArcId::kChr, {128, 256}, 1);
  const SynthArchive werone = MakeArchive(sc::ArcId::kWerone, {512}, 2);
  const SynthArchive wertwo = MakeArchive(sc::ArcId::kWertwo, {64}, 3);
  const SynthArchive chrone = MakeArchive(sc::ArcId::kChrone, {256}, 4);
  SynthTable disc_tab, game_tab;
  disc_tab.Add(chr, 0);
  disc_tab.Add(chr, 1);
  disc_tab.Add(werone, 0);
  disc_tab.Add(wertwo, 0);
  game_tab.Add(chrone, 0);

  const fs::path disc_dir = root / "disc_3arc";
  const fs::path game_dir = root / "game";
  WriteBytes(disc_dir / "CHR.AFS", chr.file);
  WriteBytes(disc_dir / "WERONE.AFS", werone.file);
  WriteBytes(disc_dir / "WERTWO.AFS", wertwo.file);
  WriteBytes(game_dir / "CHRONE.AFS", chrone.file);

  // Also test XDVDFS ISO without itm.afs.
  const fs::path iso_path = root / "disc_3arc.iso";
  const auto built = doa4::xdvdfs::fixtures::BuildImage(
      {{"chr.afs", std::string(chr.file.begin(), chr.file.end())},
       {"werone.afs", std::string(werone.file.begin(), werone.file.end())},
       {"wertwo.afs", std::string(wertwo.file.begin(), wertwo.file.end())}},
      0);
  WriteBytes(iso_path, built.bytes);

  const FakeSuitsWorld suits_world;
  const fs::path ud = root / "ud";
  suits_world.WriteVerifiedSuits(ud / "doax2_suits");
  const Snap suits_before = SnapTree(ud / "doax2_suits");

  for (const fs::path& src : {disc_dir, iso_path}) {
    std::string err;
    auto inputs = sc::InputSet::Open(src, game_dir, disc_tab.refs, game_tab.refs, &err);
    CK(inputs != nullptr);
    if (!inputs) continue;

    CK(inputs->HasArchive(sc::ArcId::kChr));
    CK(inputs->HasArchive(sc::ArcId::kWerone));
    CK(inputs->HasArchive(sc::ArcId::kWertwo));
    CK(!inputs->HasArchive(sc::ArcId::kItm));

    sc::CancelToken cancel;
    const sc::InputCheck dc = inputs->CheckDisc(cancel, {});
    CK(dc.status == sc::InputStatus::kOk);
    const sc::InputCheck gc = inputs->CheckGame(cancel, {});
    CK(gc.status == sc::InputStatus::kOk);

    std::vector<sc::EntryRef> itm_probe{sc::EntryRef{sc::ArcId::kItm, 0, 10, "0123456789abcdef0123456789abcdef01234567"}};
    const sc::InputCheck ic = inputs->CheckOptionalArchive(sc::ArcId::kItm, itm_probe, cancel, {});
    CK(ic.status == sc::InputStatus::kNoArchives);

    const acc::AccJobResult jr = acc::RunAccImportJob(*inputs, ud, cancel, {});
    CK(jr.status == acc::AccJobStatus::kSkippedNoItm);
    CK(jr.converted == 0);
    CK(!jr.detail.empty());
    CK(!fs::exists(ud / "doax2_accessories"));
    CK(!fs::exists(ud / "doax2_accessories.staging"));
    CK(SnapTree(ud / "doax2_suits") == suits_before);
  }

  // Full ImportJob over a 3-archive source imports all 367 swimsuits cleanly and reports kSkippedNoItm.
  {
    const fs::path ud2 = root / "ud_full";
    sc::ImportRequest req;
    req.doax2 = disc_dir;
    req.game_root = game_dir;
    req.user_data = ud2;
    req.workers = 2;

    sc::Hooks h;
    h.suits = suits_world.suits;
    h.girls = suits_world.girls;
    h.disc = disc_tab.refs;
    h.game = game_tab.refs;
    h.free_bytes = [](const fs::path&) { return 1ull << 40; };
    h.read_inputs = [&](sc::InputSet& s, const sc::SuitRecipe&, const sc::GirlRecipe&) {
      sc::SuitInputs in;
      in.body_tpr = s.Read(disc_tab.refs[0]);
      return in;
    };
    h.convert = [&](const sc::SuitRecipe& s, const sc::GirlRecipe&, const sc::SuitInputs&,
                    const sc::CancelToken&, sc::ConvertFailure*) -> std::optional<sc::SuitOutput> {
      const size_t idx = static_cast<size_t>(&s - suits_world.suits.data());
      return suits_world.outs[idx];
    };

    const sc::ImportResult r = WaitAndGetResult(sc::ImportJob::StartForTest(req, std::move(h)));
    CK(r.outcome == sc::Outcome::kImported);
    CK(r.suits_reconverted == true);
    CK(r.accessories.has_value() && r.accessories->status == acc::AccJobStatus::kSkippedNoItm);
    CK(r.accessories.has_value() && !r.accessories->detail.empty());
    CK(sc::VerifyImportFolder(ud2 / "doax2_suits").empty());
    CK(!fs::exists(ud2 / "doax2_accessories"));
  }

  fs::remove_all(root, ec);
}

// ---- Optional itm.afs probing + mismatch isolation ------------------------------------------------------------------

void TestOptionalItmPresentAndMismatch() {
  std::printf("-- optional_itm_present_and_mismatch\n");
  const fs::path root = fs::temp_directory_path() / "doa4_accconv_job_test" / "opt_itm";
  std::error_code ec;
  fs::remove_all(root, ec);

  const SynthAccWorld acc_world(4);
  const SynthArchive chr = MakeArchive(sc::ArcId::kChr, {128}, 11);
  const SynthArchive werone = MakeArchive(sc::ArcId::kWerone, {128}, 12);
  const SynthArchive wertwo = MakeArchive(sc::ArcId::kWertwo, {128}, 13);
  const SynthArchive chrone = MakeArchive(sc::ArcId::kChrone, {128}, 14);
  SynthTable disc_tab, game_tab;
  disc_tab.Add(chr, 0);
  disc_tab.Add(werone, 0);
  disc_tab.Add(wertwo, 0);
  game_tab.Add(chrone, 0);

  std::vector<sc::EntryRef> itm_refs;
  uint64_t expected_itm_bytes = 0;
  for (const auto& rec : acc_world.recipes) {
    itm_refs.push_back(rec.tpr);
    itm_refs.push_back(rec.cat);
    expected_itm_bytes += rec.tpr.size + rec.cat.size;
  }

  // Folder + ISO with itm.afs present
  const fs::path disc_dir = root / "disc_4arc";
  const fs::path game_dir = root / "game";
  WriteBytes(disc_dir / "CHR.AFS", chr.file);
  WriteBytes(disc_dir / "WERONE.AFS", werone.file);
  WriteBytes(disc_dir / "WERTWO.AFS", wertwo.file);
  WriteBytes(disc_dir / "ITM.AFS", acc_world.itm_afs);
  WriteBytes(game_dir / "CHRONE.AFS", chrone.file);

  const fs::path iso_path = root / "disc_4arc.iso";
  const auto built = doa4::xdvdfs::fixtures::BuildImage(
      {{"chr.afs", std::string(chr.file.begin(), chr.file.end())},
       {"werone.afs", std::string(werone.file.begin(), werone.file.end())},
       {"wertwo.afs", std::string(wertwo.file.begin(), wertwo.file.end())},
       {"itm.afs", std::string(acc_world.itm_afs.begin(), acc_world.itm_afs.end())}},
      0);
  WriteBytes(iso_path, built.bytes);

  for (const fs::path& src : {disc_dir, iso_path}) {
    std::string err;
    auto inputs = sc::InputSet::Open(src, game_dir, disc_tab.refs, game_tab.refs, &err);
    CK(inputs != nullptr);
    if (!inputs) continue;
    CK(inputs->HasArchive(sc::ArcId::kItm));
    sc::CancelToken cancel;
    CK(inputs->CheckDisc(cancel, {}).status == sc::InputStatus::kOk);
    uint64_t last_done = 0;
    const sc::InputCheck ic = inputs->CheckOptionalArchive(sc::ArcId::kItm, itm_refs, cancel, [&](uint64_t b) {
      CK(b >= last_done);
      last_done = b;
    });
    CK(ic.status == sc::InputStatus::kOk);
    CK(ic.bytes_checked == expected_itm_bytes);
    CK(last_done == expected_itm_bytes);
  }

  // Corrupt itm.afs does NOT break CheckDisc for the 367 suits, and CheckOptionalArchive catches it
  const fs::path bad_dir = root / "disc_bad_itm";
  WriteBytes(bad_dir / "chr.afs", chr.file);
  WriteBytes(bad_dir / "werone.afs", werone.file);
  WriteBytes(bad_dir / "wertwo.afs", wertwo.file);
  std::vector<uint8_t> bad_itm = acc_world.itm_afs;
  bad_itm[0x800 + 25] ^= 0x55u;
  WriteBytes(bad_dir / "itm.afs", bad_itm);

  std::string err;
  auto inputs = sc::InputSet::Open(bad_dir, game_dir, disc_tab.refs, game_tab.refs, &err);
  CK(inputs != nullptr);
  if (inputs) {
    CK(inputs->HasArchive(sc::ArcId::kItm));
    sc::CancelToken cancel;
    CK(inputs->CheckDisc(cancel, {}).status == sc::InputStatus::kOk);
    const sc::InputCheck ic = inputs->CheckOptionalArchive(sc::ArcId::kItm, itm_refs, cancel, {});
    CK(ic.status == sc::InputStatus::kMismatch);
    CK(!ic.mismatched.empty());

    acc::AccJobOptions opts;
    opts.recipes = acc_world.recipes;
    opts.workers = 2;
    const acc::AccJobResult jr = acc::RunAccImportJobForTest(*inputs, root / "ud_bad", cancel, {}, opts);
    CK(jr.status == acc::AccJobStatus::kWrongDisc);
    CK(!jr.detail.empty());
    CK(!jr.mismatched.empty());
    CK(!fs::exists(root / "ud_bad" / "doax2_accessories"));
    CK(!fs::exists(root / "ud_bad" / "doax2_accessories.staging"));
  }

  fs::remove_all(root, ec);
}

// ---- Parallel RunAccImportJob, Atomic Stage/Swap, & Cancellation ----------------------------------------------------

void TestParallelAccJobAndCancel() {
  std::printf("-- parallel_acc_job_and_cancel\n");
  const fs::path root = fs::temp_directory_path() / "doa4_accconv_job_test" / "job";
  std::error_code ec;
  fs::remove_all(root, ec);

  const SynthAccWorld acc_world(6);
  const fs::path disc_dir = root / "disc";
  WriteBytes(disc_dir / "itm.afs", acc_world.itm_afs);

  std::vector<sc::EntryRef> itm_refs;
  for (const auto& rec : acc_world.recipes) {
    itm_refs.push_back(rec.tpr);
    itm_refs.push_back(rec.cat);
  }
  std::string err;
  auto inputs = sc::InputSet::Open(disc_dir, {}, itm_refs, {}, &err);
  CK(inputs != nullptr);
  if (!inputs) return;

  const fs::path ud = root / "ud";
  {
    sc::CancelToken cancel;
    std::vector<size_t> progress_steps;
    acc::AccJobOptions opts;
    opts.recipes = acc_world.recipes;
    opts.workers = 3;
    const acc::AccJobResult jr = acc::RunAccImportJobForTest(
        *inputs, ud, cancel,
        [&](size_t done, size_t total) {
          CK(total == 6);
          if (!progress_steps.empty()) CK(done >= progress_steps.back());
          progress_steps.push_back(done);
        },
        opts);
    CK(jr.status == acc::AccJobStatus::kOk);
    CK(jr.converted == 6);
    CK(progress_steps == (std::vector<size_t>{0, 1, 2, 3, 4, 5, 6}));
    CK(!fs::exists(ud / "doax2_accessories.staging"));
    CK(!fs::exists(ud / "doax2_accessories.old"));
    const fs::path acc_dir = ud / "doax2_accessories";
    CK(acc::VerifyAccImportFolder(acc_dir, sc::kConverterWord, acc_world.recipes).empty());

    const acc::AccParseResult parsed = acc::ParseAccManifest(ReadText(acc_dir / "manifest.txt"));
    CK(parsed.manifest.has_value());
    if (parsed.manifest) {
      CK(parsed.manifest->converter == sc::kConverterWord);
      CK(parsed.manifest->items.size() == 6);
      for (size_t i = 0; i < parsed.manifest->items.size(); ++i) {
        const auto& item = parsed.manifest->items[i];
        CK(item.category == acc_world.recipes[i].category);
        CK(item.local_id == acc_world.recipes[i].id);
        const std::string chunk_bytes = ReadText(acc_dir / item.chunk_file);
        const acc::AccChunkData chunk_data = acc::ParseAccChunk(
            std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(chunk_bytes.data()), chunk_bytes.size()));
        CK(chunk_data.category == item.category);
        CK(chunk_data.knockoff_eligible == item.knockoff_eligible);
        CK(!chunk_data.geos.empty());
      }
    }
  }

  // Cancellation mid-job cleans up staging and leaves prior doax2_accessories intact
  const Snap prior_snap = SnapTree(ud / "doax2_accessories");
  CK(!prior_snap.empty());
  {
    sc::CancelToken cancel;
    acc::AccJobOptions opts;
    opts.recipes = acc_world.recipes;
    opts.workers = 2;
    opts.on_staged_item = [&](size_t done, size_t) {
      if (done >= 2) cancel.Cancel();
    };
    const acc::AccJobResult jr = acc::RunAccImportJobForTest(*inputs, ud, cancel, {}, opts);
    CK(jr.status == acc::AccJobStatus::kCancelled);
    CK(!fs::exists(ud / "doax2_accessories.staging"));
    CK(!fs::exists(ud / "doax2_accessories.old"));
    CK(SnapTree(ud / "doax2_accessories") == prior_snap);
  }

  // Foreign staging directory without marker is refused and left untouched, prior doax2_accessories intact
  {
    const fs::path foreign = ud / "doax2_accessories.staging";
    WriteText(foreign / "foreign.txt", "do not delete");
    sc::CancelToken cancel;
    acc::AccJobOptions opts;
    opts.recipes = acc_world.recipes;
    opts.workers = 2;
    const acc::AccJobResult jr = acc::RunAccImportJobForTest(*inputs, ud, cancel, {}, opts);
    CK(jr.status == acc::AccJobStatus::kFailed);
    CK(fs::exists(foreign / "foreign.txt"));
    CK(SnapTree(ud / "doax2_accessories") == prior_snap);
    fs::remove_all(foreign, ec);
  }

  // The program ended between the swap's two renames and the staging folder is damaged: .old goes back.
  {
    const fs::path cur = ud / "doax2_accessories", stg = ud / "doax2_accessories.staging", old = ud / "doax2_accessories.old";
    fs::copy(cur, stg, fs::copy_options::recursive);
    fs::rename(cur, old);
    WriteText(stg / "manifest.txt", "damaged");
    CK(acc::CompletePendingAccSwap(ud, {}).empty());
    CK(!fs::exists(stg) && !fs::exists(old));
    CK(SnapTree(cur) == prior_snap);
    // Without a staging folder there was no swap: a lone .old is left alone.
    fs::rename(cur, old);
    CK(acc::CompletePendingAccSwap(ud, {}).empty());
    CK(!fs::exists(cur) && SnapTree(old) == prior_snap);
    fs::rename(old, cur);
  }

  // Re-running succeeds and atomically replaces prior doax2_accessories without leaving .staging or .old
  {
    sc::CancelToken cancel;
    acc::AccJobOptions opts;
    opts.recipes = acc_world.recipes;
    opts.workers = 2;
    const acc::AccJobResult jr = acc::RunAccImportJobForTest(*inputs, ud, cancel, {}, opts);
    CK(jr.status == acc::AccJobStatus::kOk);
    CK(jr.converted == 6);
    CK(!fs::exists(ud / "doax2_accessories.staging"));
    CK(!fs::exists(ud / "doax2_accessories.old"));
    CK(SnapTree(ud / "doax2_accessories") == prior_snap);

    // Tampered manifest with duplicate entry is rejected by VerifyAccImportFolder
    const fs::path man_path = ud / "doax2_accessories" / "manifest.txt";
    const auto parsed_dup = acc::ParseAccManifest(ReadText(man_path));
    CK(parsed_dup.manifest.has_value());
    if (parsed_dup.manifest && parsed_dup.manifest->items.size() >= 2) {
      acc::AccManifest dup = *parsed_dup.manifest;
      dup.items.back() = dup.items.front();
      WriteText(man_path, acc::FormatAccManifest(dup));
      CK(!acc::VerifyAccImportFolder(ud / "doax2_accessories", sc::kConverterWord, acc_world.recipes).empty());
    }
  }

  // Out-of-order worker completion must still emit strictly sequential monotonic progress 0..total
  {
    const SynthAccWorld acc_race(16);
    const fs::path race_disc = root / "race_disc";
    WriteBytes(race_disc / "itm.afs", acc_race.itm_afs);
    std::vector<sc::EntryRef> race_refs;
    for (const auto& rec : acc_race.recipes) {
      race_refs.push_back(rec.tpr);
      race_refs.push_back(rec.cat);
    }
    std::string rerr;
    auto race_inputs = sc::InputSet::Open(race_disc, {}, race_refs, {}, &rerr);
    CK(race_inputs != nullptr);
    if (race_inputs) {
      sc::CancelToken cancel;
      std::vector<size_t> steps;
      acc::AccJobOptions opts;
      opts.recipes = acc_race.recipes;
      opts.workers = 4;
      opts.convert = [&](std::span<const uint8_t>, std::span<const uint8_t>, const acc::AccessoryRecipe& rec) {
        if ((rec.id % 2u) == 1u) std::this_thread::sleep_for(std::chrono::milliseconds(15));
        acc::AccChunk ch;
        ch.bytes = Seeded(2000u + static_cast<uint32_t>(rec.id), 64);
        return ch;
      };
      const fs::path race_ud = root / "ud_race";
      const acc::AccJobResult jr = acc::RunAccImportJobForTest(
          *race_inputs, race_ud, cancel,
          [&](size_t done, size_t total) {
            CK(total == 16);
            if ((done % 2u) == 1u) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            if (!steps.empty()) CK(done == steps.back() + 1);
            steps.push_back(done);
          },
          opts);
      CK(jr.status == acc::AccJobStatus::kOk);
      CK(jr.converted == 16);
      CK(steps.size() == 17);
      for (size_t k = 0; k < steps.size(); ++k) CK(steps[k] == k);
    }
  }

  fs::remove_all(root, ec);
}

// ---- Review Focus #2: Accessories-only fast path in ImportJob & suits_import::Flow --------------------------------

void TestAccessoriesOnlyFastPath() {
  std::printf("-- review_focus_2_fast_path\n");
  const fs::path root = fs::temp_directory_path() / "doa4_accconv_job_test" / "rf2";
  std::error_code ec;
  fs::remove_all(root, ec);

  const SynthAccWorld acc_world(6);
  const FakeSuitsWorld suits_world;
  const fs::path disc_dir = root / "disc";
  WriteBytes(disc_dir / "itm.afs", acc_world.itm_afs);

  const fs::path ud = root / "ud";
  suits_world.WriteVerifiedSuits(ud / "doax2_suits");
  const fs::path suits_manifest = ud / "doax2_suits" / "manifest.txt";
  const auto mtime_before = fs::last_write_time(suits_manifest) - std::chrono::seconds(5);
  fs::last_write_time(suits_manifest, mtime_before);
  const Snap suits_before = SnapTree(ud / "doax2_suits");

  // Case A: missing doax2_accessories/ -> fast path via ImportJob::StartForTest
  {
    std::atomic<int> suit_converts{0};
    bool hashes_reported = false;
    size_t suit_hashes = 999999;
    sc::ImportRequest req;
    req.doax2 = disc_dir;
    req.user_data = ud;
    req.workers = 4;

    sc::Hooks h;
    h.suits = suits_world.suits;
    h.girls = suits_world.girls;
    h.free_bytes = [](const fs::path&) { return 256ull << 20; };  // 256 MB (< 3.6 GB suits requirement, enough for accessories)
    h.convert = [&](const sc::SuitRecipe&, const sc::GirlRecipe&, const sc::SuitInputs&,
                    const sc::CancelToken&, sc::ConvertFailure*) -> std::optional<sc::SuitOutput> {
      ++suit_converts;
      return std::nullopt;
    };
    acc::AccJobOptions acc_opts;
    acc_opts.recipes = acc_world.recipes;
    acc_opts.workers = 4;
    acc_opts.convert = [&](std::span<const uint8_t> tpr, std::span<const uint8_t> cat,
                           const acc::AccessoryRecipe& rec) {
      if ((rec.id % 2u) == 1u) std::this_thread::sleep_for(std::chrono::milliseconds(10));
      return acc::ConvertAccessory(tpr, cat, rec);
    };
    h.acc_options = acc_opts;
    h.on_fast_path_suit_hashes = [&](size_t n) {
      hashes_reported = true;
      suit_hashes = n;
    };

    auto job = sc::ImportJob::StartForTest(req, std::move(h));
    int max_acc_done = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (!job->done() && std::chrono::steady_clock::now() < deadline) {
      const sc::Progress p = job->progress();
      CK(p.acc_done >= max_acc_done);
      if (p.acc_total > 0) CK(p.acc_done <= p.acc_total);
      max_acc_done = std::max(max_acc_done, p.acc_done);
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CK(job->done());
    const sc::Progress final_p = job->progress();
    CK(final_p.acc_done >= max_acc_done);
    CK(final_p.acc_total == 6 && final_p.acc_done == 6);
    const sc::ImportResult r = job->result();
    CK(hashes_reported);
    CK(suit_hashes == suits_world.suits.size() * 2);
    CK(r.outcome == sc::Outcome::kImported);
    CK(r.suits_reconverted == false);
    CK(suit_converts.load() == 0);
    CK(r.accessories.has_value() && r.accessories->status == acc::AccJobStatus::kOk);
    CK(r.accessories.has_value() && r.accessories->converted == 6);
    CK(fs::last_write_time(suits_manifest) == mtime_before);
    CK(SnapTree(ud / "doax2_suits") == suits_before);
    CK(acc::VerifyAccImportFolder(ud / "doax2_accessories", sc::kConverterWord, acc_world.recipes).empty());
  }

  // Case B: stale converter word in doax2_accessories/manifest.txt -> fast path via suits_import::Flow
  {
    std::string stale_text = ReadText(ud / "doax2_accessories" / "manifest.txt");
    const size_t at = stale_text.find(sc::kConverterWord);
    CK(at != std::string::npos);
    if (at != std::string::npos) {
      stale_text.replace(at, sc::kConverterWord.size(), "proto-4w2");
      WriteText(ud / "doax2_accessories" / "manifest.txt", stale_text);
    }

    simp::Effects fx;
    fx.pick_folder = [&](const fs::path&) -> std::optional<fs::path> { return disc_dir; };
    fx.start = [&](sc::ImportRequest req) -> std::unique_ptr<simp::Runner> {
      sc::Hooks h;
      h.suits = suits_world.suits;
      h.girls = suits_world.girls;
      acc::AccJobOptions acc_opts;
      acc_opts.recipes = acc_world.recipes;
      h.acc_options = acc_opts;
      struct TestRunner final : simp::Runner {
        explicit TestRunner(std::unique_ptr<sc::ImportJob> j) : job(std::move(j)) {}
        sc::Progress progress() const override { return job->progress(); }
        bool done() const override { return job->done(); }
        void Cancel() override { job->Cancel(); }
        sc::ImportResult result() const override { return job->result(); }
        std::unique_ptr<sc::ImportJob> job;
      };
      return std::make_unique<TestRunner>(sc::ImportJob::StartForTest(std::move(req), std::move(h)));
    };
    fx.run_async = [](std::function<void()> work) { work(); };
    fx.post = [](std::function<void()> fn) { fn(); };
    std::vector<bool> pending;
    fx.save_pending = [&](bool v) {
      pending.push_back(v);
      return std::string();
    };

    simp::Flow flow(simp::Mode::kMenu, std::move(fx));
    flow.ChooseFolder();
    CK(flow.Start({}, ud, 2));
    CK(flow.stage() == simp::Stage::kResult);
    CK(flow.result().has_value());
    if (flow.result()) {
      CK(flow.result()->outcome == sc::Outcome::kImported);
      CK(flow.result()->suits_reconverted == false);
      CK(flow.result()->accessories.has_value() && flow.result()->accessories->status == acc::AccJobStatus::kOk);
    }
    CK(flow.restart_needed());
    CK(pending == (std::vector<bool>{true, false}));
    CK(fs::last_write_time(suits_manifest) == mtime_before);
    CK(SnapTree(ud / "doax2_suits") == suits_before);
    CK(acc::VerifyAccImportFolder(ud / "doax2_accessories", sc::kConverterWord, acc_world.recipes).empty());
    const auto lines = flow.ResultLines();
    CK(!lines.empty() && lines[0].find("6 accessories imported") != std::string::npos);
  }

  // Case C & D: older converter word ("proto-3c") and already-verified accessories skip hashing doax2_suits files
  {
    const SynthArchive chr = MakeArchive(sc::ArcId::kChr, {128}, 21);
    const SynthArchive werone = MakeArchive(sc::ArcId::kWerone, {128}, 22);
    const SynthArchive wertwo = MakeArchive(sc::ArcId::kWertwo, {128}, 23);
    const SynthArchive chrone = MakeArchive(sc::ArcId::kChrone, {128}, 24);
    SynthTable disc_tab, game_tab;
    disc_tab.Add(chr, 0);
    disc_tab.Add(werone, 0);
    disc_tab.Add(wertwo, 0);
    game_tab.Add(chrone, 0);

    const fs::path full_disc = root / "full_disc";
    const fs::path game_dir = root / "game";
    WriteBytes(full_disc / "chr.afs", chr.file);
    WriteBytes(full_disc / "werone.afs", werone.file);
    WriteBytes(full_disc / "wertwo.afs", wertwo.file);
    WriteBytes(full_disc / "itm.afs", acc_world.itm_afs);
    WriteBytes(game_dir / "chrone.afs", chrone.file);

    const fs::path ud_old = root / "ud_old_word";
    suits_world.WriteVerifiedSuits(ud_old / "doax2_suits", "proto-3c");

    const auto make_hooks = [&](std::atomic<int>& suit_converts, bool& hashes_reported, size_t& suit_hashes) {
      sc::Hooks h;
      h.suits = suits_world.suits;
      h.girls = suits_world.girls;
      h.disc = disc_tab.refs;
      h.game = game_tab.refs;
      h.free_bytes = [](const fs::path&) { return 1ull << 40; };
      h.read_inputs = [&](sc::InputSet& s, const sc::SuitRecipe&, const sc::GirlRecipe&) {
        sc::SuitInputs in;
        in.body_tpr = s.Read(disc_tab.refs[0]);
        return in;
      };
      h.convert = [&](const sc::SuitRecipe& s, const sc::GirlRecipe&, const sc::SuitInputs&,
                      const sc::CancelToken&, sc::ConvertFailure*) -> std::optional<sc::SuitOutput> {
        ++suit_converts;
        const size_t idx = static_cast<size_t>(&s - suits_world.suits.data());
        return suits_world.outs[idx];
      };
      acc::AccJobOptions acc_opts;
      acc_opts.recipes = acc_world.recipes;
      acc_opts.workers = 4;
      acc_opts.convert = [&](std::span<const uint8_t> tpr, std::span<const uint8_t> cat,
                             const acc::AccessoryRecipe& rec) {
        if ((rec.id % 2u) == 1u) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        return acc::ConvertAccessory(tpr, cat, rec);
      };
      h.acc_options = acc_opts;
      h.on_fast_path_suit_hashes = [&](size_t n) {
        hashes_reported = true;
        suit_hashes = n;
      };
      return h;
    };

    // Case C: older converter word ("proto-3c") rejects fast path before hashing any suit files
    {
      sc::ImportRequest req;
      req.doax2 = full_disc;
      req.game_root = game_dir;
      req.user_data = ud_old;
      req.workers = 4;
      std::atomic<int> suit_converts{0};
      bool hashes_reported = false;
      size_t suit_hashes = 999999;

      auto job = sc::ImportJob::StartForTest(req, make_hooks(suit_converts, hashes_reported, suit_hashes));
      int max_acc_done = 0;
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
      while (!job->done() && std::chrono::steady_clock::now() < deadline) {
        const sc::Progress p = job->progress();
        CK(p.acc_done >= max_acc_done);
        if (p.acc_total > 0) CK(p.acc_done <= p.acc_total);
        max_acc_done = std::max(max_acc_done, p.acc_done);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      CK(job->done());
      const sc::Progress final_p = job->progress();
      CK(final_p.acc_done >= max_acc_done && final_p.acc_done == 6 && final_p.acc_total == 6);
      const sc::ImportResult r = job->result();
      CK(hashes_reported);
      CK(suit_hashes == 0);
      CK(r.outcome == sc::Outcome::kImported);
      CK(r.suits_reconverted == true);
      CK(suit_converts.load() == int(suits_world.suits.size()));
      CK(r.accessories.has_value() && r.accessories->status == acc::AccJobStatus::kOk);
      CK(sc::VerifyImportFolder(ud_old / "doax2_suits").empty());
      CK(acc::VerifyAccImportFolder(ud_old / "doax2_accessories", sc::kConverterWord, acc_world.recipes).empty());
    }

    // Case D: re-import when accessories are already verified at proto-4a short-circuits without hashing suit files
    {
      sc::ImportRequest req;
      req.doax2 = full_disc;
      req.game_root = game_dir;
      req.user_data = ud_old;
      req.workers = 2;
      std::atomic<int> suit_converts{0};
      bool hashes_reported = false;
      size_t suit_hashes = 999999;

      const sc::ImportResult r =
          WaitAndGetResult(sc::ImportJob::StartForTest(req, make_hooks(suit_converts, hashes_reported, suit_hashes)));
      CK(hashes_reported);
      CK(suit_hashes == 0);
      CK(r.outcome == sc::Outcome::kImported);
      CK(r.suits_reconverted == true);
      CK(suit_converts.load() == int(suits_world.suits.size()));
      CK(r.accessories.has_value() && r.accessories->status == acc::AccJobStatus::kOk);
    }
  }

  // Case E: Finding 7 & 8 regressions
  {
    const SynthArchive chr = MakeArchive(sc::ArcId::kChr, {128}, 31);
    const SynthArchive werone = MakeArchive(sc::ArcId::kWerone, {128}, 32);
    const SynthArchive wertwo = MakeArchive(sc::ArcId::kWertwo, {128}, 33);
    const SynthArchive chrone = MakeArchive(sc::ArcId::kChrone, {128}, 34);
    SynthTable disc_tab, game_tab;
    disc_tab.Add(chr, 0);
    disc_tab.Add(werone, 0);
    disc_tab.Add(wertwo, 0);
    game_tab.Add(chrone, 0);

    const FakeSuitsWorld suits_world;
    const SynthAccWorld acc_world(6);
    const fs::path stripped_disc = root / "e_stripped_disc";
    const fs::path full_disc = root / "e_full_disc";
    const fs::path bad_itm_disc = root / "e_bad_itm_disc";
    const fs::path game_dir = root / "e_game";
    for (const fs::path& d : {stripped_disc, full_disc, bad_itm_disc}) {
      WriteBytes(d / "chr.afs", chr.file);
      WriteBytes(d / "werone.afs", werone.file);
      WriteBytes(d / "wertwo.afs", wertwo.file);
    }
    WriteBytes(full_disc / "itm.afs", acc_world.itm_afs);
    std::vector<uint8_t> corrupted_itm = acc_world.itm_afs;
    corrupted_itm[0x800 + 25] ^= 0x55u;
    WriteBytes(bad_itm_disc / "itm.afs", corrupted_itm);
    WriteBytes(game_dir / "chrone.afs", chrone.file);

    // E1: Stripped 3-archive disc + low free space reports suit BytesNeeded (not AccBytesNeeded).
    {
      const fs::path ud_low = root / "ud_e1_low";
      suits_world.WriteVerifiedSuits(ud_low / "doax2_suits");
      sc::ImportRequest req;
      req.doax2 = stripped_disc;
      req.game_root = game_dir;
      req.user_data = ud_low;
      req.workers = 2;
      sc::Hooks h;
      h.suits = suits_world.suits;
      h.girls = suits_world.girls;
      h.disc = disc_tab.refs;
      h.game = game_tab.refs;
      h.free_bytes = [](const fs::path&) { return uint64_t(1024 * 1024); };  // < AccBytesNeeded and < BytesNeeded
      acc::AccJobOptions acc_opts;
      acc_opts.recipes = acc_world.recipes;
      h.acc_options = acc_opts;
      const sc::ImportResult r = WaitAndGetResult(sc::ImportJob::StartForTest(req, std::move(h)));
      CK(r.outcome == sc::Outcome::kNoSpace);
      CK(r.bytes_needed == sc::BytesNeeded(suits_world.suits));
      CK(!r.accessories.has_value());
    }

    // E2: Fast-path wrong-disc itm.afs mismatch maps to Outcome::kWrongDisc + mismatched_inputs.
    {
      const fs::path ud_wrong = root / "ud_e2_wrong";
      suits_world.WriteVerifiedSuits(ud_wrong / "doax2_suits");
      sc::ImportRequest req;
      req.doax2 = bad_itm_disc;
      req.game_root = game_dir;
      req.user_data = ud_wrong;
      req.workers = 2;
      sc::Hooks h;
      h.suits = suits_world.suits;
      h.girls = suits_world.girls;
      h.free_bytes = [](const fs::path&) { return 1ull << 40; };
      acc::AccJobOptions acc_opts;
      acc_opts.recipes = acc_world.recipes;
      h.acc_options = acc_opts;
      const sc::ImportResult r = WaitAndGetResult(sc::ImportJob::StartForTest(req, std::move(h)));
      CK(r.outcome == sc::Outcome::kWrongDisc);
      CK(!r.mismatched_inputs.empty());
      CK(r.accessories.has_value() && r.accessories->status == acc::AccJobStatus::kWrongDisc);
      CK(!r.accessories->mismatched.empty());
    }

    // E3: Fast-path streams bytes_done during CheckDisc and emits kWriting / kSwapping accurately before completion.
    {
      const fs::path ud_fast = root / "ud_e3_fast";
      suits_world.WriteVerifiedSuits(ud_fast / "doax2_suits");
      sc::ImportRequest req;
      req.doax2 = full_disc;
      req.game_root = game_dir;
      req.user_data = ud_fast;
      req.workers = 2;
      sc::Hooks h;
      h.suits = suits_world.suits;
      h.girls = suits_world.girls;
      h.free_bytes = [](const fs::path&) { return 1ull << 40; };
      std::vector<sc::Phase> phases;
      std::atomic<bool> saw_check_bytes_cb{false};
      bool writing_before_cur = false;
      bool swapping_while_staging_exists = false;
      bool saw_progress_bytes_done = false;
      std::mutex ph_mu;
      std::mutex holder_mu;
      std::condition_variable holder_cv;
      bool holder_ready = false;
      std::unique_ptr<sc::ImportJob> holder;
      acc::AccJobOptions acc_opts;
      acc_opts.recipes = acc_world.recipes;
      acc_opts.on_check_bytes = [&](uint64_t done) {
        if (done > 0) saw_check_bytes_cb.store(true, std::memory_order_release);
      };
      h.acc_options = acc_opts;
      h.on_phase = [&](sc::Phase p) {
        std::lock_guard<std::mutex> lk(ph_mu);
        phases.push_back(p);
        if (p == sc::Phase::kConverting) {
          std::unique_lock<std::mutex> hlk(holder_mu);
          holder_cv.wait(hlk, [&] { return holder_ready; });
          if (holder && holder->progress().bytes_done > 0) {
            saw_progress_bytes_done = true;
          }
        } else if (p == sc::Phase::kWriting) {
          writing_before_cur = !fs::exists(ud_fast / "doax2_accessories");
        } else if (p == sc::Phase::kSwapping) {
          swapping_while_staging_exists = fs::exists(ud_fast / "doax2_accessories.staging") &&
                                          !fs::exists(ud_fast / "doax2_accessories");
        }
      };
      {
        std::lock_guard<std::mutex> hlk(holder_mu);
        holder = sc::ImportJob::StartForTest(req, std::move(h));
        holder_ready = true;
      }
      holder_cv.notify_all();
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
      while (!holder->done() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      CK(holder->done());
      const sc::ImportResult r = holder->result();
      CK(r.outcome == sc::Outcome::kImported);
      CK(!r.suits_reconverted);
      CK(saw_check_bytes_cb.load(std::memory_order_acquire));
      CK(saw_progress_bytes_done);
      CK(writing_before_cur);
      CK(swapping_while_staging_exists);
      CK(phases == std::vector<sc::Phase>({sc::Phase::kCheckingSpace, sc::Phase::kCheckingDisc,
                                           sc::Phase::kConverting, sc::Phase::kWriting, sc::Phase::kSwapping}));
    }

    // Hooks of a whole import (suits and accessories) in the E worlds.
    const auto whole_hooks = [&](std::atomic<int>& suit_converts) {
      sc::Hooks h;
      h.suits = suits_world.suits;
      h.girls = suits_world.girls;
      h.disc = disc_tab.refs;
      h.game = game_tab.refs;
      h.free_bytes = [](const fs::path&) { return 1ull << 40; };
      h.read_inputs = [&](sc::InputSet& s, const sc::SuitRecipe&, const sc::GirlRecipe&) {
        sc::SuitInputs in;
        in.body_tpr = s.Read(disc_tab.refs[0]);
        return in;
      };
      h.convert = [&](const sc::SuitRecipe& s, const sc::GirlRecipe&, const sc::SuitInputs&, const sc::CancelToken&,
                      sc::ConvertFailure*) -> std::optional<sc::SuitOutput> {
        ++suit_converts;
        return suits_world.outs[static_cast<size_t>(&s - suits_world.suits.data())];
      };
      acc::AccJobOptions acc_opts;
      acc_opts.recipes = acc_world.recipes;
      h.acc_options = acc_opts;
      return h;
    };
    const auto suits_in = [](const fs::path& folder) {
      const auto parsed = doa4::suits::ParseManifest(ReadText(folder / "manifest.txt"));
      return parsed.manifest ? parsed.manifest->suits.size() : size_t{0};
    };

    // E2b: an installed import that skipped a suit is not complete, so an import that finds the accessories missing converts
    // the swimsuits again instead of taking the fast path and never mentioning the skipped one.
    {
      const fs::path ud_skip = root / "ud_e2b_skip";
      sc::ImportRequest req;
      req.doax2 = full_disc;
      req.game_root = game_dir;
      req.user_data = ud_skip;
      req.workers = 2;
      std::atomic<int> first{0}, second{0};
      sc::Hooks h = whole_hooks(first);
      const auto good = h.convert;
      h.convert = [&, good](const sc::SuitRecipe& s, const sc::GirlRecipe& g, const sc::SuitInputs& in,
                            const sc::CancelToken& c, sc::ConvertFailure* f) -> std::optional<sc::SuitOutput> {
        if (&s == &suits_world.suits[3]) return std::nullopt;
        return good(s, g, in, c, f);
      };
      const sc::ImportResult r1 = WaitAndGetResult(sc::ImportJob::StartForTest(req, std::move(h)));
      CK(r1.outcome == sc::Outcome::kImportedWithSkips && r1.skipped.size() == 1u);
      CK(suits_in(ud_skip / "doax2_suits") == suits_world.suits.size() - 1u);
      fs::remove_all(ud_skip / "doax2_accessories", ec);
      const sc::ImportResult r2 = WaitAndGetResult(sc::ImportJob::StartForTest(req, whole_hooks(second)));
      CK(r2.outcome == sc::Outcome::kImported && r2.suits_reconverted);
      CK(second.load() == int(suits_world.suits.size()));
      CK(suits_in(ud_skip / "doax2_suits") == suits_world.suits.size());
      CK(acc::VerifyAccImportFolder(ud_skip / "doax2_accessories", sc::kConverterWord, acc_world.recipes).empty());
    }

    // E2c: Cancel pressed while the new accessories are being swapped in comes too late: the swimsuits go in with them. (Cancel
    // before that leaves both as they were.) Whole import and fast path.
    for (const bool fast : {false, true}) {
      for (const bool late : {true, false}) {
        const fs::path ud_c = root / ("ud_e2c_" + std::to_string(fast) + std::to_string(late));
        suits_world.WriteVerifiedSuits(ud_c / "doax2_suits", fast ? std::string(sc::kConverterWord) : "proto-3c");
        const Snap before = SnapTree(ud_c / "doax2_suits");
        sc::ImportRequest req;
        req.doax2 = full_disc;
        req.game_root = game_dir;
        req.user_data = ud_c;
        req.workers = 2;
        std::atomic<int> converts{0};
        std::mutex mu;
        std::condition_variable cv;
        std::unique_ptr<sc::ImportJob> job;
        bool ready = false;
        const auto press = [&] {
          std::unique_lock<std::mutex> lk(mu);
          cv.wait(lk, [&] { return ready; });
          job->Cancel();
        };
        sc::Hooks h = whole_hooks(converts);
        if (late) h.acc_options->after_swap = press;
        else h.acc_options->on_writing = press;
        {
          std::lock_guard<std::mutex> lk(mu);
          job = sc::ImportJob::StartForTest(req, std::move(h));
          ready = true;
        }
        cv.notify_all();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (!job->done() && std::chrono::steady_clock::now() < deadline)
          std::this_thread::sleep_for(std::chrono::milliseconds(1));
        CK(job->done());
        const sc::ImportResult r = job->result();
        const bool acc_in =
            acc::VerifyAccImportFolder(ud_c / "doax2_accessories", sc::kConverterWord, acc_world.recipes).empty();
        const bool suits_new = !(SnapTree(ud_c / "doax2_suits") == before);
        CK(r.outcome == (late ? sc::Outcome::kImported : sc::Outcome::kCancelled));
        CK(acc_in == late);
        CK(suits_new == (late && !fast));
        CK(sc::VerifyImportFolder(ud_c / "doax2_suits").empty());
        CK(!fs::exists(ud_c / "doax2_suits.new"));
      }
    }

    // E4: Normal import enters Phase::kConverting with "Building accessory ..." text during step 5b, then kWriting -> kSwapping.
    {
      const fs::path ud_norm = root / "ud_e4_norm";
      suits_world.WriteVerifiedSuits(ud_norm / "doax2_suits", "proto-3c");
      sc::ImportRequest req;
      req.doax2 = full_disc;
      req.game_root = game_dir;
      req.user_data = ud_norm;
      req.workers = 2;
      sc::Hooks h;
      h.suits = suits_world.suits;
      h.girls = suits_world.girls;
      h.disc = disc_tab.refs;
      h.game = game_tab.refs;
      h.free_bytes = [](const fs::path&) { return 1ull << 40; };
      h.read_inputs = [&](sc::InputSet& s, const sc::SuitRecipe&, const sc::GirlRecipe&) {
        sc::SuitInputs in;
        in.body_tpr = s.Read(disc_tab.refs[0]);
        return in;
      };
      h.convert = [&](const sc::SuitRecipe& s, const sc::GirlRecipe&, const sc::SuitInputs&,
                      const sc::CancelToken&, sc::ConvertFailure*) -> std::optional<sc::SuitOutput> {
        const size_t idx = static_cast<size_t>(&s - suits_world.suits.data());
        return suits_world.outs[idx];
      };
      std::vector<sc::Phase> phases;
      std::mutex ph_mu;
      h.on_phase = [&](sc::Phase p) {
        std::lock_guard<std::mutex> lk(ph_mu);
        phases.push_back(p);
      };
      acc::AccJobOptions acc_opts;
      acc_opts.recipes = acc_world.recipes;
      std::mutex holder_mu;
      std::condition_variable holder_cv;
      bool holder_ready = false;
      std::unique_ptr<sc::ImportJob> holder;
      std::string step5b_phase_text;
      acc_opts.on_staged_item = [&](size_t, size_t) {
        std::unique_lock<std::mutex> hlk(holder_mu);
        holder_cv.wait(hlk, [&] { return holder_ready; });
        std::lock_guard<std::mutex> lk(ph_mu);
        if (step5b_phase_text.empty() && holder) {
          step5b_phase_text = simp::PhaseText(holder->progress());
        }
      };
      h.acc_options = acc_opts;
      {
        std::lock_guard<std::mutex> hlk(holder_mu);
        holder = sc::ImportJob::StartForTest(req, std::move(h));
        holder_ready = true;
      }
      holder_cv.notify_all();
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
      while (!holder->done() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
      CK(holder->done());
      const sc::ImportResult r = holder->result();
      CK(r.outcome == sc::Outcome::kImported);
      CK(r.suits_reconverted);
      CK(phases == std::vector<sc::Phase>({sc::Phase::kCheckingSpace, sc::Phase::kCheckingDisc,
                                           sc::Phase::kCheckingGame, sc::Phase::kConverting, sc::Phase::kWriting,
                                           sc::Phase::kConverting, sc::Phase::kWriting, sc::Phase::kSwapping}));
      CK(step5b_phase_text.rfind("Building accessory ", 0) == 0);
    }
  }

  fs::remove_all(root, ec);
}

// ---- Optional real itm.afs end-to-end RunAccImportJob + fast-path check ---------------------------------------------

void TestRealItmJob() {
  const char* disc = std::getenv("DOA4_SUITCONV_DISC");
  if (!disc || !disc[0]) {
    ++g_skipped;
    std::printf("real_itm_job: SKIPPED (DOA4_SUITCONV_DISC unset)\n");
    return;
  }
  std::printf("-- real_itm_job\n");

  const fs::path root = fs::temp_directory_path() / "doa4_accconv_job_test" / "real";
  std::error_code ec;
  fs::remove_all(root, ec);

  const auto all = acc::AllAccessories();
  std::vector<sc::EntryRef> refs;
  refs.reserve(all.size() * 2);
  for (const auto& r : all) {
    refs.push_back(r.tpr);
    refs.push_back(r.cat);
  }

  std::string err;
  auto inputs = sc::InputSet::Open(fs::path(disc), fs::path(), refs, {}, &err);
  CK(inputs != nullptr);
  if (!inputs) return;
  CK(inputs->HasArchive(sc::ArcId::kItm));

  const fs::path ud = root / "ud";
  const auto t0 = std::chrono::steady_clock::now();
  sc::CancelToken cancel;
  size_t last_done = 0;
  const acc::AccJobResult jr = acc::RunAccImportJob(*inputs, ud, cancel, [&](size_t done, size_t total) {
    CK(total == 94);
    CK(done >= last_done);
    last_done = done;
  });
  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  CK(jr.status == acc::AccJobStatus::kOk);
  CK(jr.converted == 94);
  CK(last_done == 94);
  CK(!fs::exists(ud / "doax2_accessories.staging"));
  CK(!fs::exists(ud / "doax2_accessories.old"));
  const fs::path acc_dir = ud / "doax2_accessories";
  const std::string ver = acc::VerifyAccImportFolder(acc_dir);
  CK(ver.empty());
  const acc::AccParseResult parsed = acc::ParseAccManifest(ReadText(acc_dir / "manifest.txt"));
  CK(parsed.manifest.has_value() && parsed.manifest->items.size() == 94);
  uint64_t total_bytes = 0;
  std::string csum;
  if (parsed.manifest) {
    for (const auto& item : parsed.manifest->items) total_bytes += item.size;
    csum = acc::AccessoriesChecksum(*parsed.manifest);
  }
  CK(csum.size() == 40);
  std::printf("real_itm_job: %zu/94 imported in %.2f s | total=%llu bytes (%.2f MB) | checksum=%s\n",
              jr.converted, secs, static_cast<unsigned long long>(total_bytes),
              static_cast<double>(total_bytes) / 1048576.0, csum.c_str());

  fs::remove_all(root, ec);
}

}  // namespace

int main() {
  sc::num::FpEnvGuard fp;
  TestStrippedThreeArchiveDisc();
  TestOptionalItmPresentAndMismatch();
  TestParallelAccJobAndCancel();
  TestAccessoriesOnlyFastPath();
  TestRealItmJob();

  std::printf("skipped sections: %d\n", g_skipped);
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}

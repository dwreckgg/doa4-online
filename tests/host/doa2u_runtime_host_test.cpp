// Host test of the DOA2U runtime port (DOA2U phase 2, Task 1a): doa4::Sha256, doa4::doa2u::InstallPackages (package
// files given by role, keyed by model hash, refused one by one, never throwing, at most once per process), the capture
// switch, the "bound <name>" line, and the accessory angle store removed from doa2u::EmitAccessoryDraw. Task 1b adds
// the game hooks (src/doa4_doa2u_hooks.cpp, compiled here with the SDK's rex/hook.h): with no package every hook runs
// the generated body only; with one, the runtime is reached where the patch reached it.
//
// Built by run_doa2u_runtime_test.bat from src/doa2u_*.cpp and src/doa4_sha256.cpp, with the SDK's headers and the
// real generated/default/dead_or_alive_4_init.h (PPCContext, REX_LOAD/REX_STORE, the guest function declarations).
// Stand-ins, both in this test only:
// - tests/host/doa2u_shim/rex/logging/macros.h replaces the SDK's log macros (whose functions live in the SDK library
//   no host test links); each REXLOG_* call appends one formatted line to doa4_test_log::Lines().
// - the guest functions the runtime calls (sub_82334FE8 and nine more) are defined below as counters; the runtime
//   only calls them, so a counter shows a call was made and with which registers (the tenth, the fill sub_823538E0, can
//   also record and clobber: FillStandIn).
// Guest memory is a reserved 4 GB range with the pages the fixtures use committed, so REX_LOAD/REX_STORE address it
// exactly as the game's code does (base + guest address).
//
// InstallPackages latches once per process, so every case runs in its own child process (this program started again
// with --case <name>); the parent adds up the children's counts and prints the summary line
// "PASSED: N checks, 0 failures" or "FAILED: N checks, M failures". A child that ends without its CASE line (a crash, an
// escaped exception) is a failure of that case.

#include "generated/default/dead_or_alive_4_init.h"

#include "../../src/doa2u_arm_roll.h"
#include "../../src/doa2u_bridge.h"
#include "../../src/doa2u_guest_accessory.h"
#include "../../src/doa2u_guest_chain.h"
#include "../../src/doa2u_guest_material.h"
#include "../../src/doa2u_material_shaders.h"
#include "../../src/doa2u_runtime.h"
#include "../../src/doa2u_shader_recipe.h"
#include "../../src/doa2u_shadow_shaders.h"
#include "../../src/doa2u_surface.h"
#include "../../src/doa4_doa2u_copies.h"
#include "../../src/doa4_doa2u_eyes.h"
#include "../../src/doa4_doa2u_neck.h"
#include "../../src/doa4_doa2u_arms.h"
#include "../../src/doa4_doa2u_portrait.h"
#include "../../src/doa4_doa2u_swap_lock.h"
#include "../../src/doa4_sha256.h"
#include "../../src/doa4_gamefiles.h"
#include "../../src/doa4_library_layout.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <limits>
#include <span>
#include <stdexcept>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <xmmintrin.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <process.h>
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;
using Hash = std::array<uint8_t, 32>;

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond)                                         \
  do {                                                      \
    ++g_checks;                                             \
    if (!(cond)) {                                          \
      ++g_failures;                                         \
      std::printf("FAIL line %d: %s\n", __LINE__, #cond);   \
      std::fflush(stdout);                                  \
    }                                                       \
  } while (0)

long long ProcessId() {
#if defined(_WIN32)
  return _getpid();
#else
  return getpid();
#endif
}

// ---- guest stand-ins --------------------------------------------------------------------------------------------

struct GuestCalls {
  int accessory_draw = 0;  // sub_82334FE8
  uint32_t accessory_r4 = 0;
  uint64_t accessory_r5 = 0;
  int pixel_shader = 0;   // sub_827517E8 (creates a pixel shader from the blob at r3)
  int vertex_shader = 0;  // sub_82751AF0 (creates a vertex shader from the blob at r3)
  int bind_vs = 0;        // sub_82768738 (r3=shaders, r4=vs)
  uint32_t last_vs = 0;
  int bind_ps = 0;        // sub_827687A8 (r3=shaders, r4=ps)
  uint32_t last_ps = 0;
  int other = 0;          // every other guest function
} g_guest;

bool g_resim = false;  // a private match is playing a frame again after a rollback

}  // namespace

// The stand-in of src/net/np_session.cpp's.
namespace doa4::np {
bool RollbackResimActive() { return g_resim; }
}  // namespace doa4::np

extern "C" REX_FUNC(sub_82334FE8) {
  ++g_guest.accessory_draw;
  g_guest.accessory_r4 = ctx.r4.u32;
  g_guest.accessory_r5 = ctx.r5.u64;
}
extern "C" REX_FUNC(sub_82335418) { ++g_guest.other; }
extern "C" REX_FUNC(sub_82377B18) { ++g_guest.other; }
extern "C" REX_FUNC(sub_82377EE0) { ++g_guest.other; }
// The shader creators answer a non-zero handle (r3 keeps the blob's address), as the game's do on success.
extern "C" REX_FUNC(sub_827517E8) { ++g_guest.pixel_shader; }
extern "C" REX_FUNC(sub_82751AF0) { ++g_guest.vertex_shader; }
extern "C" REX_FUNC(sub_82768738) {
  ++g_guest.other;
  ++g_guest.bind_vs;
  g_guest.last_vs = ctx.r4.u32;
}
extern "C" REX_FUNC(sub_827687A8) {
  ++g_guest.other;
  ++g_guest.bind_ps;
  g_guest.last_ps = ctx.r4.u32;
}
extern "C" REX_FUNC(sub_8277EA38) { ++g_guest.other; }

namespace {

// Guest addresses of the fixtures (all inside committed pages).
constexpr uint32_t kResource = 0x00100000;   // the model's "XPR2" resource, kModelBytes long
constexpr uint32_t kModel = 0x00200000;      // a model object: its first word points at the resource
constexpr uint32_t kModel2 = 0x00200100;     // a second model object over the same resource
constexpr uint32_t kHolder = 0x00300000;     // holder: its first word is the model object
constexpr uint32_t kOwner = 0x00400000;      // accessory owner: +0x38708 = holder (part 0)
constexpr uint32_t kDescriptor = 0x00500000; // kind-0 accessory descriptor
constexpr uint32_t kStack = 0x00608000;      // guest stack pointer r1
constexpr uint32_t kSharedMatrix = 0x8319F2C0;  // the shared matrix EmitAccessoryDraw saves and restores
constexpr uint32_t kModelBytes = 4096;

uint8_t* Guest() {
  static uint8_t* base = [] {
#if defined(_WIN32)
    auto* b = static_cast<uint8_t*>(VirtualAlloc(nullptr, size_t(1) << 32, MEM_RESERVE, PAGE_READWRITE));
    if (b) {
      if (!VirtualAlloc(b + 0x00100000, 0x00600000, MEM_COMMIT, PAGE_READWRITE)) b = nullptr;
      // the whole image range 0x82000000..0x83600000 (zeros unless a case loads DOA4_TEST_IMAGE), which also holds
      // the shared matrix at 0x8319F2C0
      else if (!VirtualAlloc(b + 0x82000000, 0x01600000, MEM_COMMIT, PAGE_READWRITE)) b = nullptr;
    }
#else
    void* p = mmap(nullptr, size_t(1) << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    auto* b = p == MAP_FAILED ? nullptr : static_cast<uint8_t*>(p);
#endif
    if (!b) {
      std::printf("FAIL: cannot reserve guest memory\n");
      std::fflush(stdout);
      std::exit(3);
    }
    return b;
  }();
  return base;
}

void Put32(uint32_t address, uint32_t value) {
  uint8_t* base = Guest();
  REX_STORE_U32(address, value);
}

// The resource the binding hook hashes: "XPR2", then two big-endian sizes whose sum + 12 is kModelBytes, then filler.
Hash BuildResource() {
  uint8_t* base = Guest();
  for (uint32_t i = 12; i < kModelBytes; ++i) base[kResource + i] = uint8_t(i * 7 + 3);
  Put32(kResource, 0x58505232);
  Put32(kResource + 4, 2048);
  Put32(kResource + 8, kModelBytes - 12 - 2048);
  return doa4::Sha256(std::span<const uint8_t>(base + kResource, kModelBytes));
}

// Drives the bind hook the way the game's sub_8277E158 wrapper will: entry, then exit with r3 = 1.
void Bind(uint32_t model) {
  uint8_t* base = Guest();
  Put32(model, kResource);
  PPCContext ctx{};
  {
    doa4::SurfaceBindingScope scope(ctx, base, model, kResource);
    ctx.r3.u64 = 1;
  }
}

// ---- log reading ------------------------------------------------------------------------------------------------

int CountLines(const std::string& needle) {
  int n = 0;
  for (const auto& line : doa4_test_log::Lines())
    if (line.find(needle) != std::string::npos) ++n;
  return n;
}
int CountExact(const std::string& text) {
  return int(std::count(doa4_test_log::Lines().begin(), doa4_test_log::Lines().end(), text));
}
void DumpLog() {
  for (const auto& line : doa4_test_log::Lines()) std::printf("  log: %s\n", line.c_str());
  std::fflush(stdout);
}

// ---- package file builders (synthetic bytes, laid out as src/doa2u_runtime.cpp ReadPackage and its readers read) --

void Le32(Bytes& b, uint32_t v) {
  for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i)));
}
void F32(Bytes& b, float f) { Le32(b, std::bit_cast<uint32_t>(f)); }
void Append(Bytes& b, std::span<const uint8_t> s) { b.insert(b.end(), s.begin(), s.end()); }
void Magic(Bytes& b, const char (&m)[9]) { b.insert(b.end(), m, m + 8); }

constexpr uint32_t kNone = 0xFFFFFFFFu;

// doa2u_surface.cpp ReadSurface, "D2SURF1": rigid objects (kind 0, no groups), `vertices` vertices each.
Bytes SurfacePayload(const std::vector<uint32_t>& sources, uint32_t vertices) {
  Bytes b;
  Magic(b, "D2SURF1\0");
  Le32(b, uint32_t(sources.size()));
  for (uint32_t source : sources) {
    for (uint32_t w : {source, 0u, 0u, 0u, vertices, 0u}) Le32(b, w);  // source, bone1, bone2, kind, vertices, groups
    for (int i = 0; i < 30; ++i) F32(b, 0.0f);                             // 10 control vectors
    for (uint32_t v = 0; v < vertices; ++v) {
      for (float f : {float(v), 0.0f, 0.0f, 0.0f, 0.0f, 1.0f}) F32(b, f);  // position, normal
    }
  }
  return b;
}

// doa2u_runtime.cpp ReadPackage, "D2LIVE2": model byte count at 8, model SHA-256 at 12..43, object count at 44,
// payload size at 48; one 16-byte row (source, target, draw bone, vertices) and a neighbour count (0) per object.
Bytes LiveSurface(const Hash& hash, const std::vector<uint32_t>& sources = {1, 2, 3, 4}, uint32_t vertices = 3,
                  uint32_t model_bytes = kModelBytes) {
  const Bytes payload = SurfacePayload(sources, vertices);
  Bytes b;
  Magic(b, "D2LIVE2\0");
  Le32(b, model_bytes);
  Append(b, hash);
  Le32(b, uint32_t(sources.size()));
  Le32(b, uint32_t(payload.size()));
  for (uint32_t i = 0; i < sources.size(); ++i) {
    for (uint32_t w : {sources[i], i, 0u, vertices, 0u}) Le32(b, w);
  }
  Append(b, payload);
  return b;
}

// doa2u_arm_roll.cpp ReadArmRoll, "D2ROLL2": two sides (upper 8/14, forearm 4/10, raw 30/31, aligned 26/27), no
// shoulder or elbow (allowed in version 2), arm and forearm objects 1,2 and 3,4 of LiveSurface's default sources.
Bytes ArmRoll(const Hash& hash, float upper_end = 1.0f) {
  Bytes b;
  Magic(b, "D2ROLL2\0");
  Append(b, hash);
  Le32(b, 2);
  const uint32_t side[2][7] = {{8, 4, 30, 26, 1, 2, 2}, {14, 10, 31, 27, 3, 4, 4}};
  for (const auto& s : side) {
    for (uint32_t w : {s[0], s[1], s[2], s[3], kNone, kNone, s[4], s[5], s[6], kNone}) Le32(b, w);
    F32(b, 0.0f);
    F32(b, upper_end);
    F32(b, 0.0f);
    Le32(b, 1);      // one forearm piece
    Le32(b, s[5]);   // the primary forearm
    Le32(b, kNone);  // no native input
  }
  return b;
}

// "D2ACC1": one kind-0 rule (52-byte signature) for source object 1.
Bytes Accessories(const Hash& hash, const Bytes& signature) {
  Bytes b;
  Magic(b, "D2ACC1\0\0");
  Append(b, hash);
  Le32(b, 1);
  for (uint32_t w : {0u, 1u, uint32_t(signature.size())}) Le32(b, w);
  Append(b, signature);
  return b;
}

Hash FixedHash(uint8_t seed) {
  Hash h;
  for (int i = 0; i < 32; ++i) h[i] = uint8_t(seed + i * 13);
  return h;
}

struct Scratch {
  fs::path root;
  explicit Scratch(const std::string& name)
      : root(fs::temp_directory_path() / ("doa2u_rt_" + std::to_string(ProcessId()) + "_" + name)) {
    fs::create_directories(root);
  }
  ~Scratch() {
    std::error_code ec;
    fs::remove_all(root, ec);  // this case's own folder, created above
  }
  fs::path Write(const std::string& rel, const Bytes& bytes) const {
    const fs::path p = root / rel;
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    return p;
  }
};

const char* RefusalOf(const doa4::doa2u::InstallResult& r, const std::string& name) {
  for (const auto& [n, reason] : r.refused)
    if (n == name) return reason.c_str();
  return nullptr;
}
bool RefusedWith(const doa4::doa2u::InstallResult& r, const std::string& name, const std::string& reason_part) {
  const char* reason = RefusalOf(r, name);
  if (!reason) return false;
  const bool ok = std::string(reason).find(reason_part) != std::string::npos;
  if (!ok) std::printf("  %s refused with \"%s\", expected a reason containing \"%s\"\n", name.c_str(), reason, reason_part.c_str());
  return ok;
}

// Installs without letting an exception out, so a throw is a failed check and not a lost run.
doa4::doa2u::InstallResult InstallNoThrow(const std::vector<doa4::doa2u::PackageFiles>& list, bool* threw) {
  *threw = false;
  try {
    return doa4::doa2u::InstallPackages(list);
  } catch (const std::exception& e) {
    std::printf("  InstallPackages threw: %s\n", e.what());
  } catch (...) {
    std::printf("  InstallPackages threw a non-std exception\n");
  }
  *threw = true;
  return {};
}

struct HookSet {
  void* p[13];
  bool operator==(const HookSet&) const = default;
};
HookSet Hooks() {
  return {{reinterpret_cast<void*>(doa4::surface_bind_hook), reinterpret_cast<void*>(doa4::surface_draw_hook),
           reinterpret_cast<void*>(doa4::surface_destroy_hook), reinterpret_cast<void*>(doa4::surface_submit_hook),
           reinterpret_cast<void*>(doa4::source_chain_hook), reinterpret_cast<void*>(doa4::source_grid_select_hook),
           reinterpret_cast<void*>(doa4::source_grid_complete_hook),
           reinterpret_cast<void*>(doa4::source_accessory_draw_hook), reinterpret_cast<void*>(doa4::source_material_hook),
           reinterpret_cast<void*>(doa4::source_effect_hook), reinterpret_cast<void*>(doa4::source_eyes_hook),
           reinterpret_cast<void*>(doa4::source_neck_apply_hook),
           reinterpret_cast<void*>(doa4::source_neck_restore_hook)}};
}
int NullHooks() {
  const auto h = Hooks();
  return int(std::count(std::begin(h.p), std::end(h.p), nullptr));
}

std::string Hex(const Hash& h) {
  static const char* digits = "0123456789abcdef";
  std::string s;
  for (uint8_t b : h) {
    s += digits[b >> 4];
    s += digits[b & 15];
  }
  return s;
}
std::string HexOf(const std::string& text) {
  return Hex(doa4::Sha256(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size())));
}

// ---- cases ------------------------------------------------------------------------------------------------------

void CaseSha256Vectors() {
  // FIPS 180-2 appendix B vectors, and the empty string.
  CHECK(HexOf("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(HexOf("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(HexOf("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  CHECK(HexOf(std::string(1000000, 'a')) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  // Padding edges (one block holds 55 message bytes with the length; 56..63 need a second block; 64 fills one):
  // values from Python's hashlib (np_runs/d2u2/t1a/sha_vectors.out), not from the code under test.
  const std::pair<int, const char*> edges[] = {
      {55, "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318"},
      {56, "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a"},
      {57, "f13b2d724659eb3bf47f2dd6af1accc87b81f09f59f2b75e5c0bed6589dfe8c6"},
      {63, "7d3e74a05d7db15bce4ad9ec0658ea98e3f06eeecf16b4c6fff2da457ddc2f34"},
      {64, "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb"},
      {65, "635361c48bb9eab14198e76ea8ab7f1a41685d6ad62aa9146d301d4f17eb0ae0"},
      {119, "31eba51c313a5c08226adf18d4a359cfdfd8d2e816b13f4af952f7ea6584dcfb"},
      {120, "2f3d335432c70b580af0e8e1b3674a7c020d683aa5f73aaaedfdc55af904c21c"},
  };
  for (const auto& [n, hex] : edges) {
    const bool ok = HexOf(std::string(size_t(n), 'a')) == hex;
    if (!ok) std::printf("  sha256 of %d x 'a' differs\n", n);
    CHECK(ok);
  }
}

void CasePackageRolesParse() {
  Scratch s("roles");
  const Hash h = FixedHash(0x11);
  doa4::doa2u::PackageFiles a;
  a.name = "pkgA";
  a.surface = s.Write("a/doa2u-surface.bin", LiveSurface(h));
  a.arm_roll = s.Write("a/doa2u-arm-roll.bin", ArmRoll(h));
  bool threw;
  const auto r = InstallNoThrow({a}, &threw);
  CHECK(!threw);
  CHECK(r.loaded == 1);
  CHECK(r.refused.empty());
  CHECK(CountLines("DOA2U package loaded: pkgA objects=4") == 1);
  CHECK(CountLines("no packages") == 0);
  // Installed: every hook but the capture-only submit hook is set (no capture logs folder was given: captures off).
  CHECK(NullHooks() == 1);
  CHECK(doa4::surface_submit_hook == nullptr);
  CHECK(doa4::surface_bind_hook != nullptr);
  CHECK(doa4::source_accessory_draw_hook != nullptr);
  CHECK(CountLines("captures=false") == 1);
  if (g_failures) DumpLog();
}

void CaseBadPackageRefusedNotThrown() {
  Scratch s("bad");
  const Hash hg = FixedHash(0x21), h1 = FixedHash(0x31), h2 = FixedHash(0x41), h3 = FixedHash(0x51), h4 = FixedHash(0x61);
  doa4::doa2u::PackageFiles good{.name = "good", .surface = s.Write("g/s.bin", LiveSurface(hg))};
  good.arm_roll = s.Write("g/r.bin", ArmRoll(hg));
  // B1: the arm-roll file carries another model's hash.
  doa4::doa2u::PackageFiles b1{.name = "b1_hash", .surface = s.Write("b1/s.bin", LiveSurface(h1))};
  b1.arm_roll = s.Write("b1/r.bin", ArmRoll(FixedHash(0x77)));
  // B2: a surface file cut inside its 52-byte header.
  Bytes cut = LiveSurface(h2);
  cut.resize(40);
  doa4::doa2u::PackageFiles b2{.name = "b2_truncated", .surface = s.Write("b2/s.bin", cut)};
  // B3: both chain roles set (they are exclusive).
  doa4::doa2u::PackageFiles b3{.name = "b3_two_chains", .surface = s.Write("b3/s.bin", LiveSurface(h3))};
  b3.chains = s.Write("b3/c.bin", Bytes(44, 0));
  b3.head_chains = s.Write("b3/h.bin", Bytes(44, 0));
  // B4: an optional role named but its file missing.
  doa4::doa2u::PackageFiles b4{.name = "b4_missing", .surface = s.Write("b4/s.bin", LiveSurface(h4))};
  b4.arm_roll = s.root / "b4" / "no-such-file.bin";
  bool threw;
  const auto r = InstallNoThrow({b1, good, b2, b3, b4}, &threw);
  CHECK(!threw);
  CHECK(r.loaded == 1);
  CHECK(r.refused.size() == 4);
  CHECK(RefusalOf(r, "good") == nullptr);
  CHECK(RefusedWith(r, "b1_hash", "Invalid arm roll package identity"));
  CHECK(RefusedWith(r, "b2_truncated", "invalid live surface package"));
  CHECK(RefusedWith(r, "b3_two_chains", "choose one source-chain allowlist"));
  CHECK(RefusedWith(r, "b4_missing", "arm roll file missing"));
  CHECK(CountLines("DOA2U package loaded: good objects=4") == 1);
  CHECK(CountLines("DOA2U package loaded:") == 1);
  CHECK(doa4::surface_bind_hook != nullptr);
  if (g_failures) DumpLog();
}

void CaseSameModelTwoNamesOnePackage() {
  Scratch s("same");
  const Hash h = BuildResource();
  doa4::doa2u::PackageFiles a{.name = "pA", .surface = s.Write("a/s.bin", LiveSurface(h))};
  a.arm_roll = s.Write("a/r.bin", ArmRoll(h));
  doa4::doa2u::PackageFiles b{.name = "pB", .surface = s.Write("b/s.bin", LiveSurface(h))};  // same bytes, own folder
  b.arm_roll = s.Write("b/r.bin", ArmRoll(h));
  bool threw;
  const auto r = InstallNoThrow({a, b}, &threw);
  CHECK(!threw);
  CHECK(r.loaded == 1);
  CHECK(r.refused.empty());
  CHECK(CountLines("DOA2U package loaded:") == 1);
  Bind(kModel);
  CHECK(CountLines("DOA2U surface bound: model=00200000") == 1);
  CHECK(CountExact("INFO [doa4][DOA2U] bound pA, pB") == 1);  // NOT "bound pA" alone: every name maps to it
  if (g_failures) DumpLog();
}

void CaseSameModelConflictingPackagesRefused() {
  Scratch s("conflict");
  const Hash h = FixedHash(0x13), h2 = FixedHash(0x23), hd = FixedHash(0x33);
  // Group 1 (hash h): pA and pB equal (surface only), pC adds an arm-roll file -> all three refused.
  doa4::doa2u::PackageFiles a{.name = "pA", .surface = s.Write("a/s.bin", LiveSurface(h))};
  doa4::doa2u::PackageFiles b{.name = "pB", .surface = s.Write("b/s.bin", LiveSurface(h))};
  doa4::doa2u::PackageFiles c{.name = "pC", .surface = s.Write("c/s.bin", LiveSurface(h))};
  c.arm_roll = s.Write("c/r.bin", ArmRoll(h));
  // Group 2 (hash h2): pE and pF both have an arm-roll file, with different bytes -> both refused.
  doa4::doa2u::PackageFiles e{.name = "pE", .surface = s.Write("e/s.bin", LiveSurface(h2))};
  e.arm_roll = s.Write("e/r.bin", ArmRoll(h2, 1.0f));
  doa4::doa2u::PackageFiles f{.name = "pF", .surface = s.Write("f/s.bin", LiveSurface(h2))};
  f.arm_roll = s.Write("f/r.bin", ArmRoll(h2, 2.0f));
  // pD: another model, loads.
  doa4::doa2u::PackageFiles d{.name = "pD", .surface = s.Write("d/s.bin", LiveSurface(hd))};
  bool threw;
  const auto r = InstallNoThrow({a, b, c, d, e, f}, &threw);
  CHECK(!threw);
  CHECK(r.loaded == 1);
  CHECK(r.refused.size() == 5);
  CHECK(RefusalOf(r, "pD") == nullptr);
  for (const char* name : {"pA", "pB", "pC", "pE", "pF"}) {
    const bool ok = RefusedWith(r, name, "different role files");
    if (!ok) std::printf("  %s not refused as a conflict\n", name);
    CHECK(ok);
  }
  CHECK(CountLines("DOA2U package loaded:") == 1);
  CHECK(CountLines("DOA2U package loaded: pD ") == 1);
  if (g_failures) DumpLog();
}

void CaseNoPackagesInert() {
  bool threw;
  const auto r = InstallNoThrow({}, &threw);
  CHECK(!threw);
  CHECK(r.loaded == 0);
  CHECK(r.refused.empty());
  CHECK(NullHooks() == 13);
  CHECK(!doa4::doa2u::Active());
  CHECK(CountExact("INFO [doa4][DOA2U] no packages, native rendering active") == 1);
  CHECK(CountLines("import runtime enabled") == 0);
  if (g_failures) DumpLog();
}

// Task 1b, 1a minor (3): every entry refused is the empty case too: the exact "no packages" line, nothing active.
void CaseEveryEntryRefusedNoPackages() {
  Scratch s("allrefused");
  Bytes cut = LiveSurface(FixedHash(0x19));
  cut.resize(40);
  doa4::doa2u::PackageFiles a{.name = "cut", .surface = s.Write("a/s.bin", cut)};
  doa4::doa2u::PackageFiles b{.name = "gone", .surface = s.root / "b" / "no-such-surface.bin"};
  bool threw;
  const auto r = InstallNoThrow({a, b}, &threw);
  CHECK(!threw);
  CHECK(r.loaded == 0);
  CHECK(r.refused.size() == 2);
  CHECK(RefusedWith(r, "cut", "invalid live surface package"));
  CHECK(RefusedWith(r, "gone", "source surface package file missing"));
  CHECK(NullHooks() == 13);
  CHECK(!doa4::doa2u::Active());
  CHECK(CountExact("INFO [doa4][DOA2U] no packages, native rendering active") == 1);
  CHECK(CountLines("DOA2U package loaded:") == 0);
  CHECK(CountLines("import runtime enabled") == 0);
  if (g_failures) DumpLog();
}

// ---- the game hooks (Task 1b): src/doa4_doa2u_hooks.cpp's 14 REX_HOOK_RAW wrappers of the patch's functions, plus
// four of DOA4 Online's own (Task 9's eye writer exit, fix 2b's swap lock around sub_823391D0, and DOA2U fix 4's neck
// draw window: APPLY before sub_82354DB0's body, RESTORE after sub_824F4878's), driven as the game calls them.
// Every hook pointer of doa2u_bridge.h is replaced by a recorder below, so the test sees which runtime entry a wrapper
// reaches, with which arguments and in which order against the generated body (__imp__, a recorder too, which then
// clobbers r3-r5 so a value read after the body differs from the one read at entry). The copies are recorders as well
// (src/doa4_doa2u_copies.cpp needs the whole generated code; tests/tools/test_doa2u_copies.py checks their text).

struct Event {
  std::string what;  // "imp sub_X", "copy sub_X", or the hook's name
  uint64_t a = 0, b = 0, c = 0;
};
std::vector<Event> g_events;
bool g_effect_answer = false;

void Note(std::string what, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0) {
  g_events.push_back({std::move(what), a, b, c});
}

constexpr uint64_t kClobber = 0xDDDD0000;

// ---- Task 9 (DOA2U eyes): the eye writer's guest state and stand-in --------------------------------------------
// The game's layout comes from src/doa4_doa2u_eyes.h (kOwnerBase, kPalettes, ...; Step 0's lines are in
// np_runs/d2u2/t9/step0.md). The stand-in writes M = R.T(p4).H for both eyes (R a fixed non-identity look-at, the test's
// own double multiply), every slot from scratch, so a correction made before the body would be lost.

namespace eyes = doa4::doa2u_eyes;
using D4 = std::array<std::array<double, 4>, 4>;

constexpr uint32_t kPivotTable = 0x82C549F0 + 6 * 0x190;  // where Gen Fu's rows sit in the image (zeros here)
constexpr uint32_t kResource2 = 0x00110000;  // a second resource with its own bytes and hash
constexpr uint32_t kModelB = 0x00200200;     // a model object over kResource2
constexpr uint32_t kHolder2 = 0x00300100;    // holder of kModelB
bool g_eye_writer = false;
uint32_t g_eye_writer_table_override = 0;  // non-zero: the stand-in reads its rows here (a refused pointer may be unmapped)
std::array<eyes::Matrix, 2> g_eye_written{};

float GetF(uint32_t address) {
  uint8_t* base = Guest();
  return std::bit_cast<float>(REX_LOAD_U32(address));
}
void PutF(uint32_t address, float f) { Put32(address, std::bit_cast<uint32_t>(f)); }
eyes::Matrix GetM(uint32_t address) {
  eyes::Matrix m{};
  for (uint32_t k = 0; k < 16; ++k) m[k] = GetF(address + 4 * k);
  return m;
}
void PutM(uint32_t address, const eyes::Matrix& m) {
  for (uint32_t k = 0; k < 16; ++k) PutF(address + 4 * k, m[k]);
}
eyes::Vec3 GetV(uint32_t address) { return {GetF(address), GetF(address + 4), GetF(address + 8)}; }
D4 D(const eyes::Matrix& m) {
  D4 d{};
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j) d[i][j] = m[size_t(i * 4 + j)];
  return d;
}
D4 Mul4(const D4& a, const D4& b) {
  D4 m{};
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j)
      for (int k = 0; k < 4; ++k) m[i][j] += a[i][k] * b[k][j];
  return m;
}
D4 Rot(std::array<double, 3> axis, double angle, std::array<double, 3> move = {0, 0, 0}) {
  const double n = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
  for (auto& a : axis) a /= n;
  const double c = std::cos(angle), s = std::sin(angle), t = 1 - c, x = axis[0], y = axis[1], z = axis[2];
  D4 m{};
  m[0] = {t * x * x + c, t * x * y + s * z, t * x * z - s * y, 0};
  m[1] = {t * x * y - s * z, t * y * y + c, t * y * z + s * x, 0};
  m[2] = {t * x * z + s * y, t * y * z - s * x, t * z * z + c, 0};
  m[3] = {move[0], move[1], move[2], 1};
  return m;
}
eyes::Matrix F(const D4& d) {
  eyes::Matrix m{};
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j) m[size_t(i * 4 + j)] = float(d[i][j]);
  return m;
}
uint32_t Palette(uint32_t p) { return eyes::kPalettes + p * eyes::kPaletteStride; }
uint32_t OwnerAt(uint32_t k) { return eyes::kOwnerBase + k * eyes::kOwnerStride; }

// The game's sub_8241D7F0 for both eyes: slot = R.T(p4).H with R = pitch -0.3 rad after yaw 0.5 rad.
void EyeWriterStandIn(uint8_t* base, uint32_t p, uint32_t s) {
  if (!g_eye_writer) return;
  const uint32_t palette = Palette(p);
  const uint32_t table =
      g_eye_writer_table_override ? g_eye_writer_table_override : REX_LOAD_U32(eyes::kPivotPointers + s * 4);
  const D4 look = Mul4(Rot({1, 0, 0}, -0.3), Rot({0, 1, 0}, 0.5));
  for (size_t b = 0; b < 2; ++b) {
    if (table == 0) {  // no table: the slot is left as it is (eyes_exception_caught)
      g_eye_written[b] = GetM(palette + eyes::kEyeSlots[b]);
      continue;
    }
    const eyes::Vec3 p4 = GetV(table + eyes::kPivotRows[b]);
    const D4 t = Rot({1, 0, 0}, 0, {p4[0], p4[1], p4[2]});
    g_eye_written[b] = F(Mul4(Mul4(look, t), D(GetM(palette + eyes::kHeadSlot))));
    PutM(palette + eyes::kEyeSlots[b], g_eye_written[b]);
  }
}

// ---- fix 2b flicker: the per-model swap lock (src/doa4_doa2u_swap_lock.h, progress.md R12) ------------------------
// The stand-ins of sub_823391D0's body and of CopyOf_sub_82338668 probe the stripe mutexes WHILE they run, from another
// thread (a recursive mutex held by this thread refuses another thread's try_lock), only while g_probe.on is set.
// The guard is held for the body, the stuck check and the after-check probe, and released before Record/RecordReset
// (R13). That it is still held after the stuck check is pinned by the after-check probe (AfterCheckProbe, case
// swap_lock_hook_wiring). That sub_823391D0's Record runs after the release is not pinned (R16 m4: for sub_82338668,
// tests/tools/test_doa2u_copies.py's statement-order pin, LOCKED_AFTER, catches RecordReset moved under the lock).

namespace sl = doa4::doa2u_swap_lock;

struct StripeProbe {
  bool on = false;
  std::vector<int> want_held;  // another thread's try_lock must fail on these while the body runs
  std::vector<int> want_free;  // ... and succeed on these
  int calls = 0;               // bodies run while on
  bool ok = true;              // every probe agreed
} g_probe;

void ArmProbe(std::vector<int> held, std::vector<int> free) {
  g_probe = StripeProbe{};
  g_probe.on = true;
  g_probe.want_held = std::move(held);
  g_probe.want_free = std::move(free);
}

// True when another thread's try_lock on `stripe` succeeds now (it releases it at once). Never waits.
bool FreeElsewhere(int stripe) {
  bool got = false;
  std::thread t([&got, stripe] {
    auto& m = sl::StripeMutexForTest(stripe);
    if (m.try_lock()) {
      got = true;
      m.unlock();
    }
  });
  t.join();
  return got;
}

void RunProbe() {
  if (!g_probe.on) return;
  ++g_probe.calls;
  for (int s : g_probe.want_held)
    if (FreeElsewhere(s)) {
      g_probe.ok = false;
      std::printf("  probe: stripe %d free while the body ran\n", s);
    }
  for (int s : g_probe.want_free)
    if (!FreeElsewhere(s)) {
      g_probe.ok = false;
      std::printf("  probe: stripe %d held while the body ran\n", s);
    }
  std::fflush(stdout);
}

// Holds one stripe on its own thread from construction until Release() (bounded: 1 s to take it, 5 s to be released).
class StripeHolder {
 public:
  explicit StripeHolder(int stripe) : stripe_(stripe), thread_([this] { Run(); }) {
    std::unique_lock lock(mu_);
    cv_.wait_for(lock, std::chrono::seconds(5), [this] { return started_; });
  }
  ~StripeHolder() { Release(); }
  bool got() {
    std::lock_guard lock(mu_);
    return got_;
  }
  void Release() {
    {
      std::lock_guard lock(mu_);
      release_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
  }

 private:
  void Run() {
    auto& m = sl::StripeMutexForTest(stripe_);
    const bool got = m.try_lock_for(std::chrono::milliseconds(1000));
    std::unique_lock lock(mu_);
    got_ = got;
    started_ = true;
    cv_.notify_all();
    if (!got) return;
    cv_.wait_for(lock, std::chrono::seconds(5), [this] { return release_; });
    m.unlock();
  }
  int stripe_;
  std::mutex mu_;
  std::condition_variable cv_;
  bool started_ = false, got_ = false, release_ = false;
  std::thread thread_;  // last: starts after the members above exist
};

}  // namespace

#define DOA2U_TEST_IMP(name)                \
  extern "C" REX_FUNC(__imp__##name) {      \
    (void)base;                             \
    Note("imp " #name, ctx.r3.u32);         \
    ctx.r3.u64 = kClobber + 3;              \
    ctx.r4.u64 = kClobber + 4;              \
    ctx.r5.u64 = kClobber + 5;              \
  }
DOA2U_TEST_IMP(sub_8233F708)
DOA2U_TEST_IMP(sub_8233F8C8)
DOA2U_TEST_IMP(sub_823415D8)
DOA2U_TEST_IMP(sub_82342668)
DOA2U_TEST_IMP(sub_8277E158)
DOA2U_TEST_IMP(sub_8277E408)
DOA2U_TEST_IMP(sub_82783218)
DOA2U_TEST_IMP(sub_82337CB0)
DOA2U_TEST_IMP(sub_82338668)
DOA2U_TEST_IMP(sub_82338C30)
DOA2U_TEST_IMP(sub_8233B8B8)
DOA2U_TEST_IMP(sub_82342408)
DOA2U_TEST_IMP(sub_82350598)
DOA2U_TEST_IMP(sub_82783700)
// DOA2U Task 7's select-screen hooks (doa4_doa2u_hooks.cpp) link against these and the three guest functions below; no
// case here drives them (tests/host/doa2u_select_host_test.cpp tests their decisions).
DOA2U_TEST_IMP(sub_82525200)
DOA2U_TEST_IMP(sub_82525848)
extern "C" void doa4_rpo_commit_line(uint8_t*, int) {}  // doa4_suits_hooks.cpp's log line, not linked here
extern "C" bool doa4_rpo_remote_commit_slot(PPCContext&, uint8_t*, uint32_t, int, uint8_t*, uint8_t*) { return false; }
extern "C" void doa4_rpo_preserve_remote_variant(uint8_t*, int, int, int, uint8_t, uint8_t, int) {}
extern "C" bool doa4_rpo_acc_blocked() { return false; }
extern "C" bool doa4_random_costume_is_cursor(const uint8_t*, uint32_t, int, int) { return false; }
extern "C" bool doa4_random_costume_prepare_commit(PPCContext&, uint8_t*, uint32_t, int, int, int, uint32_t, int,
                                                   uint8_t*, uint8_t*, uint8_t*, uint8_t*, bool*) {
  return false;
}
extern "C" void doa4_random_costume_finish_commit(uint8_t*, uint32_t, int, uint8_t, uint8_t, uint8_t, uint8_t, bool) {}
extern "C" bool doa4_costume_filter_slot_allowed(const uint8_t*, int) { return false; }
extern "C" uint32_t doa4_costume_filter_list_count(const uint8_t*, uint32_t, int) { return 0; }
extern "C" bool doa4_costume_filter_random_enabled() { return false; }
extern "C" bool doa4_costume_filter_random_blocked(PPCContext&, uint8_t*, uint32_t, int, int) { return false; }
extern "C" bool doa4_costume_filter_costume_confirmed_by_opponent(PPCContext&, uint8_t*, uint32_t, int, int, uint8_t) {
  return false;
}
extern "C" uint32_t doa4_taken_mirror_rows(const uint8_t*, uint32_t, int, int, int, int) { return 0; }
DOA2U_TEST_IMP(sub_82526B78)
DOA2U_TEST_IMP(sub_825249A0)  // Task 8's reset hooks (no case drives them either)
DOA2U_TEST_IMP(sub_82524D78)
DOA2U_TEST_IMP(sub_8252BC40)  // DOAX2 accessory Level 3 preview skip guard (no case drives it here)
namespace doa4::acc {
struct AccessorySelection {
  uint8_t head = 0, eyes = 0, feet = 0;
};
bool RuntimeActive() { return false; }
bool RuntimeLoaded() { return false; }
void SetPreviewSelection(int, uint8_t, uint16_t, uint16_t, AccessorySelection) {}
void SetMatchSelection(int, uint8_t, uint16_t, uint16_t, AccessorySelection) {}
void ClearAllSelections() {}
}  // namespace doa4::acc
DOA2U_TEST_IMP(sub_82354DB0)  // DOA2U fix 4's draw window: APPLY runs before this body
DOA2U_TEST_IMP(sub_824F4878)  // and RESTORE after this one (cases neck_*)
DOA2U_TEST_IMP(sub_82474818)  // DOA2U/DOA3 reflection VS hook (shader type 2 -> reflection VS mode 1)
DOA2U_TEST_IMP(sub_82354160)  // DOA2U/DOA3 pass stream redirect hook (glass/water/shadow)
DOA2U_TEST_IMP(sub_823550C8)  // DOA2U/DOA3 eye morph APA[1] sanitization hook (model init)
// Body MPV channel binder stand-in (sub_823745A8): observes kSlotHolders[1][slot] as seen by the body, then clobbers
// r3-r5 so the wrapper must restore using its saved slot.
namespace {
uint32_t g_mpv_bind_seen_part1 = 0xFFFFFFFFu;
int g_mpv_bind_calls = 0;
uint32_t g_face_reset_seen_mode = 0xFFFFFFFFu;
int g_face_reset_calls = 0;
uint32_t g_apa_bind_seen_skip = 0xFFFFFFFFu;
int g_apa_bind_calls = 0;
}  // namespace
extern "C" REX_FUNC(__imp__sub_823745A8) {
  ++g_mpv_bind_calls;
  const uint32_t slot = ctx.r3.u32;
  Note("imp sub_823745A8", slot);
  g_mpv_bind_seen_part1 =
      (slot < 4u) ? REX_LOAD_U32(doa4::doa2u_neck::kSlotHolders[1] + slot * 4u) : 0xDEAD0000u;
  ctx.r3.u64 = kClobber + 3;
  ctx.r4.u64 = kClobber + 4;
  ctx.r5.u64 = kClobber + 5;
}
extern "C" REX_FUNC(__imp__sub_82354F80) {
  ++g_face_reset_calls;
  Note("imp sub_82354F80", ctx.r3.u32);
  g_face_reset_seen_mode = ctx.r4.u32;
  ctx.r3.u64 = kClobber + 3;
  ctx.r4.u64 = kClobber + 4;
}
extern "C" REX_FUNC(__imp__sub_82374858) {
  ++g_apa_bind_calls;
  Note("imp sub_82374858", ctx.r3.u32);
  g_apa_bind_seen_skip = ctx.r6.u32;
  ctx.r3.u64 = kClobber + 3;
  ctx.r6.u64 = kClobber + 6;
}
// Task 9: the eye writer's stand-in (one __imp__ symbol). It Notes and clobbers r3-r5 like the others; with
// g_eye_writer set it first writes both eye slots from scratch as the game does (EyeWriterStandIn below).
extern "C" REX_FUNC(__imp__sub_8241D7F0) {
  Note("imp sub_8241D7F0", ctx.r3.u32);
  EyeWriterStandIn(base, ctx.r3.u32, ctx.r5.u32);
  ctx.r3.u64 = kClobber + 3;
  ctx.r4.u64 = kClobber + 4;
  ctx.r5.u64 = kClobber + 5;
}
// fix 2b flicker: sub_823391D0's body (r3 = first chain, r4 = count). It Notes, probes the stripes while g_probe.on is
// set, then clobbers r3-r5, so a wrapper that re-reads r3/r4 after the body reads the wrong chains.
extern "C" REX_FUNC(__imp__sub_823391D0) {
  (void)base;
  Note("imp sub_823391D0", ctx.r3.u32);
  RunProbe();
  ctx.r3.u64 = kClobber + 3;
  ctx.r4.u64 = kClobber + 4;
  ctx.r5.u64 = kClobber + 5;
}
extern "C" REX_FUNC(sub_82526CF0) { (void)base; Note("guest sub_82526CF0", ctx.r3.u32); }
extern "C" REX_FUNC(sub_825267D0) { (void)base; Note("guest sub_825267D0", ctx.r3.u32); ctx.r3.u64 = 0; }
extern "C" REX_FUNC(sub_825261B8) { (void)base; Note("guest sub_825261B8", ctx.r3.u32); ctx.r3.u64 = 0; }
extern "C" REX_FUNC(sub_82526430) { (void)base; Note("guest sub_82526430", ctx.r3.u32); ctx.r3.u64 = 0; }
extern "C" REX_FUNC(sub_82526B78) { (void)base; Note("guest sub_82526B78", ctx.r3.u32); ctx.r3.u64 = 0; }
extern "C" REX_FUNC(sub_82521230) { (void)base; Note("guest sub_82521230", ctx.r3.u32); }
extern "C" REX_FUNC(sub_82537270) { (void)base; Note("guest sub_82537270", ctx.r3.u32); }
extern "C" REX_FUNC(sub_825372E0) { (void)base; Note("guest sub_825372E0", ctx.r3.u32); ctx.r3.u64 = 0; }
extern "C" REX_FUNC(sub_82543010) { (void)base; Note("guest sub_82543010", ctx.r3.u32); }

namespace {
// DOA2U fix 5 Task 2: the select box's guest state, at literal addresses (the brief's recon facts; never through the
// runtime's constants), and the box draw's stand-ins.
constexpr uint32_t kFrameAt = 0x831013E4;      // the frame counter (u32)
constexpr uint32_t kBoxRecords = 0x82E762B0;   // panel p's record at + 36 p; the word at + 0 = the box gate's first term
constexpr uint32_t kBoxEnableAt = 0x831035F4;  // panel p's enable byte at + p
constexpr uint32_t kCameras = 0x8320D110, kCameraStride = 4336, kCameraCount = 5;  // records 0..4 (sub_8231C348)
uint32_t RecAt(uint32_t p) { return kBoxRecords + 36 * p; }
uint32_t CamAt(uint32_t c) { return kCameras + c * kCameraStride; }
Bytes Cameras() { return Bytes(Guest() + kCameras, Guest() + kCameras + (kCameraCount + 1) * kCameraStride); }  // + one past
// The generated body of sub_8252B020 records the camera records as it sees them (and runs `during`); the game's camera
// copy sub_8231D750 (r3 = camera index) and device store sub_8231DCD8 record them as they see them and with their r3
// and lr, then clobber r3-r5, r31, f1 and lr (the wrapper must leave every register as the body left it).
// Fix round 1 (ruling P15): with `loop_end` the body then calls sub_82733A90 as the box does right after its panel loop
// (lr = loop_end_lr, 0x8252B17C for the box's call), reaching the DOA2U bridge as the one hook on sub_82733A90 does
// first (that hook's file, doa4_alpha_select_hooks.cpp, is not linked here), and records the records and the registers
// as the call left them; with `tail` it then writes the "final step" word at kTwoD (standing in for sub_8276F078's 2D
// matrix at 0x8357A970 + 1088, which sub_8231DCD8's projection case also writes: its stand-in writes kThreeD there);
// with `raise` it throws after all that.
constexpr uint32_t kTwoD = 0x8357A970 + 1088, kTwoDWord = 0x2D2D2D2D, kThreeDWord = 0x3D3D3D3D;
struct BoxStandIn {
  int calls = 0;
  std::vector<Bytes> inside, recopy, at_end;
  std::function<void()> during;
  bool loop_end = false, tail = false, raise = false;
  uint32_t loop_end_lr = 0x8252B17C;
  bool end_regs_kept = false;  // after the loop-end call: r3, r31, f1 and lr as the body set them
} g_box;
void ClobberRecopy(PPCContext& ctx) {
  ctx.r3.u64 = 0xEEEE0003;
  ctx.r4.u64 = 0xEEEE0004;
  ctx.r5.u64 = 0xEEEE0005;
  ctx.r31.u64 = 0xEEEE001F;
  ctx.f1.f64 = -7.5;
  ctx.lr = 0xEEEE00FF;
}
uint32_t Get32(uint32_t address) {
  uint8_t* base = Guest();
  return REX_LOAD_U32(address);
}
}  // namespace
extern "C" REX_FUNC(__imp__sub_8252B020) {
  (void)base;
  Note("imp sub_8252B020", ctx.r3.u32);
  ++g_box.calls;
  g_box.inside.push_back(Cameras());
  if (g_box.during) g_box.during();
  if (g_box.loop_end) {
    const uint64_t lr = ctx.lr;
    ctx.lr = g_box.loop_end_lr;
    Note("loop end", uint32_t(ctx.lr));
    if (doa4::source_portrait_loop_end_hook) doa4::source_portrait_loop_end_hook(ctx, base);
    g_box.at_end.push_back(Cameras());
    g_box.end_regs_kept = ctx.r3.u64 == 0x4303 && ctx.r31.u64 == 0x4331 && ctx.f1.f64 == 2.5 && ctx.lr == g_box.loop_end_lr;
    ctx.lr = lr;
  }
  if (g_box.tail) {
    Note("final step");
    Put32(kTwoD, kTwoDWord);
  }
  if (g_box.raise) throw std::runtime_error("box body");
  ctx.r3.u64 = kClobber + 3;
  ctx.r4.u64 = kClobber + 4;
  ctx.r5.u64 = kClobber + 5;
}
extern "C" REX_FUNC(sub_8231D750) {
  (void)base;
  Note("guest sub_8231D750", ctx.r3.u32, uint32_t(ctx.lr));
  g_box.recopy.push_back(Cameras());
  ClobberRecopy(ctx);
}
extern "C" REX_FUNC(sub_8231DCD8) {
  (void)base;
  Note("guest sub_8231DCD8", 0, uint32_t(ctx.lr));
  g_box.recopy.push_back(Cameras());
  Put32(kTwoD, kThreeDWord);  // sub_8276A6F0's projection case writes 0x8357A970 + 1088 (review C-1)
  ClobberRecopy(ctx);
}

namespace {

// DOA2U fix 4b (A3): the draw-state globals the game's fill writes, at literal addresses: the words 0x8302B8B0 -
// 0x8302B93C (36), the words 0x8302B280 - 0x8302B28C (4) and the byte 0x82FCC7FB, in this order.
using FillGlobals = std::array<uint32_t, 41>;
FillGlobals GetFillGlobals() {
  uint8_t* base = Guest();
  FillGlobals d{};
  for (uint32_t i = 0; i < 36; ++i) d[i] = REX_LOAD_U32(0x8302B8B0 + 4 * i);
  for (uint32_t i = 0; i < 4; ++i) d[36 + i] = REX_LOAD_U32(0x8302B280 + 4 * i);
  d[40] = base[0x82FCC7FB];
  return d;
}
void PutFillGlobals(const FillGlobals& d) {
  for (uint32_t i = 0; i < 36; ++i) Put32(0x8302B8B0 + 4 * i, d[i]);
  for (uint32_t i = 0; i < 4; ++i) Put32(0x8302B280 + 4 * i, d[36 + i]);
  Guest()[0x82FCC7FB] = uint8_t(d[40]);
}

// r0-r31, f0-f31 and ctr; the condition fields.
std::array<PPCRegister*, 65> ContextRegisters(PPCContext& c) {
  return {&c.r0,  &c.r1,  &c.r2,  &c.r3,  &c.r4,  &c.r5,  &c.r6,  &c.r7,  &c.r8,  &c.r9,  &c.r10, &c.r11, &c.r12,
          &c.r13, &c.r14, &c.r15, &c.r16, &c.r17, &c.r18, &c.r19, &c.r20, &c.r21, &c.r22, &c.r23, &c.r24, &c.r25,
          &c.r26, &c.r27, &c.r28, &c.r29, &c.r30, &c.r31, &c.f0,  &c.f1,  &c.f2,  &c.f3,  &c.f4,  &c.f5,  &c.f6,
          &c.f7,  &c.f8,  &c.f9,  &c.f10, &c.f11, &c.f12, &c.f13, &c.f14, &c.f15, &c.f16, &c.f17, &c.f18, &c.f19,
          &c.f20, &c.f21, &c.f22, &c.f23, &c.f24, &c.f25, &c.f26, &c.f27, &c.f28, &c.f29, &c.f30, &c.f31, &c.ctr};
}
std::array<PPCCRRegister*, 8> ContextFields(PPCContext& c) {
  return {&c.cr0, &c.cr1, &c.cr2, &c.cr3, &c.cr4, &c.cr5, &c.cr6, &c.cr7};
}

// The stand-in of the game's fill sub_823538E0(r3 = p, r4 = s). It always Notes "fill" and counts its calls; a case turns
// on the rest: `record` keeps the four palettes (the test's own byte read), the draw-state globals and r1 as they are at
// each call; `clobber` writes another value to each of those globals and changes r0-r31, f0-f31, ctr, lr, the condition
// fields, the guest csr and the host csr; `inside` runs at the end of the call.
struct FillStandIn {
  int calls = 0;
  bool record = false, clobber = false;
  std::vector<Bytes> palettes;
  std::vector<FillGlobals> states;
  std::vector<uint64_t> r1;
  std::function<void()> inside;
} g_fill;
constexpr uint32_t kFillHostCsr = 0x1F80 | 0x4000 | 0x8000;  // all exceptions masked, round up, flush to zero

}  // namespace

extern "C" REX_FUNC(sub_823538E0) {
  Note("fill", ctx.r3.u32, ctx.r4.u32);
  ++g_fill.calls;
  if (g_fill.record) {
    g_fill.palettes.emplace_back(base + Palette(0), base + Palette(0) + 4 * 2048);
    g_fill.states.push_back(GetFillGlobals());
    g_fill.r1.push_back(ctx.r1.u64);
  }
  if (g_fill.clobber) {
    FillGlobals d = GetFillGlobals();
    for (auto& w : d) w = 3 * w + 1;  // differs after one call and after two (~ twice is the value again)
    PutFillGlobals(d);
    for (auto* r : ContextRegisters(ctx)) r->u64 = ~r->u64;
    for (auto* f : ContextFields(ctx)) f->SetRaw(~f->GetRaw());
    ctx.lr = ~ctx.lr;
    ctx.fpscr.csr = ~ctx.fpscr.csr;
    _mm_setcsr(kFillHostCsr);
  }
  if (g_fill.inside) g_fill.inside();
}

#define DOA2U_TEST_COPY(name) \
  void CopyOf_##name(PPCContext& __restrict ctx, uint8_t* base) { (void)base; Note("copy " #name, ctx.r3.u32); }
namespace doa4::doa2u_copy {
DOA2U_TEST_COPY(sub_82337CB0)
// fix 2b flicker: as the macro, plus the stripe probe while g_probe.on is set (the wrapper holds the owner's stripe).
void CopyOf_sub_82338668(PPCContext& __restrict ctx, uint8_t* base) {
  (void)base;
  Note("copy sub_82338668", ctx.r3.u32);
  RunProbe();
}
DOA2U_TEST_COPY(sub_82338C30)
DOA2U_TEST_COPY(sub_8233B8B8)
DOA2U_TEST_COPY(sub_82342408)
DOA2U_TEST_COPY(sub_82350598)
DOA2U_TEST_COPY(sub_82783700)
}  // namespace doa4::doa2u_copy

namespace {

void RecordBind(PPCContext&, uint8_t*, uint32_t object, uint32_t resource, bool entry) {
  Note(entry ? "bind entry" : "bind exit", object, resource);
}
void RecordDraw(PPCContext&, uint8_t*, uint32_t a, uint32_t b) { Note("draw", a, b); }
void RecordDestroy(uint32_t object) { Note("destroy", object); }
void RecordSubmit(PPCContext&, uint8_t*, uint32_t a, uint32_t b) { Note("submit", a, b); }
bool RecordChain(PPCContext&, uint8_t*, uint32_t a, bool reset) { Note("chain", a, reset); return false; }
uint64_t RecordGridSelect(uint8_t*, uint32_t d) { Note("grid select", d); return 0; }
void RecordGridComplete(PPCContext&, uint8_t*, uint32_t d, uint32_t s, uint64_t) { Note("grid complete", d, s); }
void RecordAccessory(PPCContext&, uint8_t*, uint32_t descriptor, uint32_t kind, uint32_t stage) {
  Note("accessory", descriptor, kind, stage);
}
void RecordMaterial(PPCContext&, uint8_t*, uint32_t submesh) { Note("material", submesh); }
bool RecordEffect(PPCContext&, uint8_t*, uint32_t descriptor, uint32_t kind) {
  Note("effect", descriptor, kind);
  return g_effect_answer;
}
void RecordEyes(PPCContext&, uint8_t*, uint32_t player, uint32_t slot) { Note("eyes", player, slot); }
void RecordNeckApply(PPCContext&, uint8_t*) { Note("neck apply"); }
void RecordNeckRestore(PPCContext&, uint8_t*) { Note("neck restore"); }
void RecordPortraitBefore(PPCContext&, uint8_t*) { Note("portrait before"); }
void RecordPortraitAfter(PPCContext&, uint8_t*) { Note("portrait after"); }

void SetRecorders() {
  doa4::surface_bind_hook = RecordBind;
  doa4::surface_draw_hook = RecordDraw;
  doa4::surface_destroy_hook = RecordDestroy;
  doa4::surface_submit_hook = RecordSubmit;
  doa4::source_chain_hook = RecordChain;
  doa4::source_grid_select_hook = RecordGridSelect;
  doa4::source_grid_complete_hook = RecordGridComplete;
  doa4::source_accessory_draw_hook = RecordAccessory;
  doa4::source_material_hook = RecordMaterial;
  doa4::source_effect_hook = RecordEffect;
  doa4::source_eyes_hook = RecordEyes;
  doa4::source_neck_apply_hook = RecordNeckApply;
  doa4::source_neck_restore_hook = RecordNeckRestore;
  doa4::source_portrait_before_hook = RecordPortraitBefore;
  doa4::source_portrait_after_hook = RecordPortraitAfter;
}

using GuestFn = void (*)(PPCContext&, uint8_t*);
struct Target {
  const char* name;
  GuestFn hook;  // the REX_HOOK_RAW symbol (the game's calls land here)
  bool copied;
};
const Target kTargets[] = {
    {"sub_8233F708", sub_8233F708, false}, {"sub_8233F8C8", sub_8233F8C8, false},
    {"sub_823415D8", sub_823415D8, false}, {"sub_82342668", sub_82342668, false},
    {"sub_8277E158", sub_8277E158, false}, {"sub_8277E408", sub_8277E408, false},
    {"sub_82783218", sub_82783218, false}, {"sub_82337CB0", sub_82337CB0, true},
    {"sub_82338668", sub_82338668, true},  {"sub_82338C30", sub_82338C30, true},
    {"sub_8233B8B8", sub_8233B8B8, true},  {"sub_82342408", sub_82342408, true},
    {"sub_82350598", sub_82350598, true},  {"sub_82783700", sub_82783700, true},
    {"sub_8241D7F0", sub_8241D7F0, false},  // Task 9's eye writer exit (DOA4 Online's own)
    {"sub_823391D0", sub_823391D0, false},  // fix 2b flicker's swap lock (DOA4 Online's own; cases swap_lock_hook_*)
    {"sub_82354DB0", sub_82354DB0, false},  // DOA2U fix 4's draw window, APPLY (DOA4 Online's own; cases neck_*)
    {"sub_824F4878", sub_824F4878, false},  // DOA2U fix 4's draw window, RESTORE (DOA4 Online's own; cases neck_*)
    {"sub_8252B020", sub_8252B020, false},  // DOA2U fix 5's box draw (DOA4 Online's own; cases portrait_*)
};

// Calls one hook with r3/r4/r5 set to distinct values; returns the events it caused.
std::vector<Event> Drive(GuestFn hook, uint32_t r3, uint32_t r4, uint32_t r5) {
  g_events.clear();
  PPCContext ctx{};
  ctx.r3.u64 = r3;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
  hook(ctx, Guest());
  return g_events;
}

bool Is(const std::vector<Event>& e, std::initializer_list<Event> want) {
  if (e.size() != want.size()) return false;
  size_t i = 0;
  for (const auto& w : want) {
    if (e[i].what != w.what || e[i].a != w.a || e[i].b != w.b || e[i].c != w.c) return false;
    ++i;
  }
  return true;
}

void Print(const char* name, const std::vector<Event>& e) {
  std::printf("  %s:", name);
  for (const auto& x : e) std::printf(" [%s %llx %llx %llx]", x.what.c_str(), (unsigned long long)x.a,
                                      (unsigned long long)x.b, (unsigned long long)x.c);
  std::printf("\n");
}

// No package loaded: every hook runs the generated body once and nothing else, even with every bridge pointer set
// (the recorders stand for pointers left set by mistake; InstallPackages leaves them null in this state).
void CaseHooksInertWithoutPackages() {
  bool threw;
  const auto r = InstallNoThrow({}, &threw);
  CHECK(!threw && r.loaded == 0);
  CHECK(!doa4::doa2u::Active());
  SetRecorders();
  g_effect_answer = true;  // an effect hook reached would skip the body
  for (const auto& t : kTargets) {
    const auto e = Drive(t.hook, 0x1003, 0x1004, 0x1005);
    const bool ok = Is(e, {{std::string("imp ") + t.name, 0x1003}});
    if (!ok) Print(t.name, e);
    CHECK(ok);
  }
  CHECK(g_fill.calls == 0);
}

// One package loaded: the seven copied functions run their copy (never the generated body); the seven entry/exit
// wrappers, the eye writer's and the two neck wrappers (DOA2U fix 4: APPLY before sub_82354DB0's body, RESTORE after
// sub_824F4878's) run the generated body once, with the runtime reached at the patch's place (entry or exit) and with
// the register value the patch read at entry. The copied ones get r3 = a committed chain record (fix 2b:
// sub_82338668's wrapper reads the chain's owner at +104 before the copy); sub_823391D0 has its own cases (swap_lock_*).
constexpr uint32_t kRouteChain = 0x00580000;

void CaseHooksRouteToRuntimeWithPackage() {
  Scratch s("hooks");
  const Hash h = FixedHash(0x1B);
  doa4::doa2u::PackageFiles a{.name = "hooked", .surface = s.Write("a/s.bin", LiveSurface(h))};
  bool threw;
  const auto r = InstallNoThrow({a}, &threw);
  CHECK(!threw && r.loaded == 1);
  CHECK(doa4::doa2u::Active());
  SetRecorders();
  Put32(kRouteChain + 104, 0x8324A000);  // the chain's owner
  for (const auto& t : kTargets) {
    if (!t.copied) continue;
    const auto e = Drive(t.hook, kRouteChain, 0x2004, 0x2005);
    const bool ok = Is(e, {{std::string("copy ") + t.name, kRouteChain}});
    if (!ok) Print(t.name, e);
    CHECK(ok);
  }
  const auto check = [](const char* name, const std::vector<Event>& e, std::initializer_list<Event> want) {
    const bool ok = Is(e, want);
    if (!ok) Print(name, e);
    CHECK(ok);
  };
  // Accessory scopes: the descriptor from r3 / r5 / r4 at entry, the hook after the body.
  check("sub_8233F708", Drive(sub_8233F708, 0x3003, 0x3004, 0x3005),
        {{"imp sub_8233F708", 0x3003}, {"accessory", 0x3003, 0, 1}});
  check("sub_8233F8C8", Drive(sub_8233F8C8, 0x3103, 0x3104, 0x3105),
        {{"imp sub_8233F8C8", 0x3103}, {"accessory", 0x3105, 0, 0}});
  check("sub_823415D8", Drive(sub_823415D8, 0x3203, 0x3204, 0x3205),
        {{"imp sub_823415D8", 0x3203}, {"accessory", 0x3204, 7, 0}});
  // Effect 9: asked first with r4; "handled" skips the body, "not handled" runs it.
  g_effect_answer = true;
  check("sub_82342668 handled", Drive(sub_82342668, 0x3303, 0x3304, 0x3305), {{"effect", 0x3304, 9}});
  g_effect_answer = false;
  check("sub_82342668 not handled", Drive(sub_82342668, 0x3303, 0x3304, 0x3305),
        {{"effect", 0x3304, 9}, {"imp sub_82342668", 0x3303}});
  // Binding scope: entry before the body, exit after it, both with r3/r4 read at entry.
  check("sub_8277E158", Drive(sub_8277E158, 0x3403, 0x3404, 0x3405),
        {{"bind entry", 0x3403, 0x3404}, {"imp sub_8277E158", 0x3403}, {"bind exit", 0x3403, 0x3404}});
  // Destroy: before the body.
  check("sub_8277E408", Drive(sub_8277E408, 0x3503, 0x3504, 0x3505),
        {{"destroy", 0x3503}, {"imp sub_8277E408", 0x3503}});
  // Material scope: after the body, the submesh from r3 at entry.
  check("sub_82783218", Drive(sub_82783218, 0x3603, 0x3604, 0x3605),
        {{"imp sub_82783218", 0x3603}, {"material", 0x3603}});
  // Eyes (Task 9): after the body, with p (r3) and s (r5) read at entry (the stand-in clobbers both).
  check("sub_8241D7F0", Drive(sub_8241D7F0, 0x3703, 0x3704, 0x3705),
        {{"imp sub_8241D7F0", 0x3703}, {"eyes", 0x3703, 0x3705}});
  // DOA2U fix 4's draw window: APPLY before the body, RESTORE after it; neither reads a register.
  check("sub_82354DB0", Drive(sub_82354DB0, 0x3803, 0x3804, 0x3805), {{"neck apply"}, {"imp sub_82354DB0", 0x3803}});
  check("sub_824F4878", Drive(sub_824F4878, 0x3903, 0x3904, 0x3905), {{"imp sub_824F4878", 0x3903},
        {"neck restore"}});
  // DOA2U fix 5's box draw: BEFORE ahead of the body, AFTER behind it; neither reads a register.
  check("sub_8252B020", Drive(sub_8252B020, 0x3A03, 0x3A04, 0x3A05),
        {{"portrait before"}, {"imp sub_8252B020", 0x3A03}, {"portrait after"}});
}

void CaseSecondInstallRefused() {
  Scratch s("second");
  const Hash h = FixedHash(0x15), h2 = FixedHash(0x25);
  doa4::doa2u::PackageFiles a{.name = "first", .surface = s.Write("a/s.bin", LiveSurface(h))};
  doa4::doa2u::PackageFiles b{.name = "second", .surface = s.Write("b/s.bin", LiveSurface(h2))};
  bool threw;
  const auto r1 = InstallNoThrow({a}, &threw);
  CHECK(!threw);
  CHECK(r1.loaded == 1);
  const HookSet before = Hooks();
  const auto r2 = InstallNoThrow({b}, &threw);
  CHECK(!threw);
  CHECK(r2.loaded == 0);
  CHECK(r2.refused.size() == 1);
  CHECK(RefusedWith(r2, "second", "already installed"));
  CHECK(Hooks() == before);
  CHECK(CountLines("DOA2U package loaded:") == 1);
  CHECK(CountLines("import runtime enabled") == 1);
  // A second call with an empty list changes nothing either and does not claim "no packages".
  const auto r3 = InstallNoThrow({}, &threw);
  CHECK(!threw);
  CHECK(r3.loaded == 0 && r3.refused.empty());
  CHECK(CountLines("no packages") == 0);
  CHECK(Hooks() == before);
  if (g_failures) DumpLog();
}

// Fills the kind-0 accessory descriptor: bytes +18..+23 (the three angles the old code stored) hold a sentinel that no
// angle store of an identity matrix (all angles 0) can leave, +144 holds an identity matrix, ownership points at
// kOwner part 0, and +1 is non-zero so EmitAccessoryDraw does not return before the draw.
void BuildDescriptor() {
  uint8_t* base = Guest();
  std::memset(base + kDescriptor, 0, 256);
  base[kDescriptor + 0] = 0;
  base[kDescriptor + 1] = 1;
  base[kDescriptor + 2] = 5;
  base[kDescriptor + 10] = 0x01;
  base[kDescriptor + 11] = 0x23;  // r4 = u16 at +10 = 0x0123
  const uint8_t sentinel[6] = {0xDE, 0xAD, 0xBE, 0xEF, 0x12, 0x34};
  std::memcpy(base + kDescriptor + 18, sentinel, 6);
  for (int k = 0; k < 16; ++k) Put32(kDescriptor + 144 + 4 * k, std::bit_cast<uint32_t>(k % 5 == 0 ? 1.0f : 0.0f));
  Put32(kDescriptor + 128, kOwner);
  Put32(kDescriptor + 132, 0);
  Put32(kOwner + 0x38708, kHolder);
  Put32(kHolder, kModel);
}
bool AnglesUntouched() {
  const uint8_t sentinel[6] = {0xDE, 0xAD, 0xBE, 0xEF, 0x12, 0x34};
  return std::memcmp(Guest() + kDescriptor + 18, sentinel, 6) == 0;
}
// The 52-byte kind-0 signature, laid out from the descriptor as doa2u_guest_accessory.cpp AccessorySignature reads it:
// [1..3] = +2..+4, [4..27] = +36..+59, [28..39] = +64..+75, [44..49] = +12..+17, [50..51] = +10..+11.
Bytes Kind0Signature() {
  const uint8_t* d = Guest() + kDescriptor;
  Bytes out(52, 0);
  std::memcpy(out.data() + 1, d + 2, 3);
  std::memcpy(out.data() + 4, d + 36, 24);
  std::memcpy(out.data() + 28, d + 64, 12);
  std::memcpy(out.data() + 44, d + 12, 6);
  std::memcpy(out.data() + 50, d + 10, 2);
  return out;
}

void CaseAccessoryAnglesNotWritten() {
  uint8_t* base = Guest();
  // (a) The unit that held the store: doa2u::EmitAccessoryDraw, kind 0, stage 0.
  BuildDescriptor();
  {
    PPCContext ctx{};
    ctx.r1.u64 = kStack;
    doa4::doa2u::EmitAccessoryDraw(ctx, base, kDescriptor, 0, 0);
    CHECK(ctx.r1.u64 == kStack);  // registers restored
  }
  CHECK(g_guest.accessory_draw == 1);  // positive control: the draw was reached, past where the store sat
  CHECK(g_guest.accessory_r4 == 0x0123);
  CHECK(AnglesUntouched());
  // (b) The whole kind-0 stage-0 accessory scope: install a package with a matching kind-0 rule, bind the model, run
  // doa4::SourceAccessoryScope (the bridge the game's sub_8233F8C8 wrapper will use).
  Scratch s("accessory");
  const Hash h = BuildResource();
  BuildDescriptor();
  doa4::doa2u::PackageFiles p{.name = "acc", .surface = s.Write("p/s.bin", LiveSurface(h))};
  p.accessories = s.Write("p/a.bin", Accessories(h, Kind0Signature()));
  bool threw;
  const auto r = InstallNoThrow({p}, &threw);
  CHECK(!threw);
  CHECK(r.loaded == 1);
  Bind(kModel);
  CHECK(CountLines("DOA2U surface bound: model=00200000") == 1);
  {
    PPCContext ctx{};
    ctx.r1.u64 = kStack;
    doa4::SourceAccessoryScope scope{ctx, base, kDescriptor, 0, 0};
  }
  CHECK(g_guest.accessory_draw == 2);  // positive control: the scope reached the draw
  CHECK(AnglesUntouched());
  CHECK(CountLines("accessory draw rejected") == 0);
  if (g_failures) DumpLog();
}

void CaseBoundLoggedOncePerPackage() {
  Scratch s("bound");
  const Hash h = BuildResource();
  doa4::doa2u::PackageFiles p{.name = "pkgB", .surface = s.Write("p/s.bin", LiveSurface(h))};
  bool threw;
  const auto r = InstallNoThrow({p}, &threw);
  CHECK(!threw);
  CHECK(r.loaded == 1);
  CHECK(CountLines("[doa4][DOA2U] bound") == 0);  // nothing bound yet
  Bind(kModel);
  Bind(kModel2);
  CHECK(CountLines("DOA2U surface bound: model=") == 2);  // both binds matched (so "once" is not vacuous)
  CHECK(CountExact("INFO [doa4][DOA2U] bound pkgB") == 1);
  if (g_failures) DumpLog();
}

void CaseCapturesOffWithoutSwitch() {
  Scratch s("capoff");
  const fs::path logs = s.root / "logs";
  fs::create_directories(logs);
  doa4::doa2u::SetCaptureLogsFolder(logs);
  doa4::doa2u::PackageFiles p{.name = "cap", .surface = s.Write("p/s.bin", LiveSurface(FixedHash(0x17)))};
  bool threw;
  const auto r = InstallNoThrow({p}, &threw);
  CHECK(!threw);
  CHECK(r.loaded == 1);
  CHECK(doa4::surface_submit_hook == nullptr);
  CHECK(fs::is_empty(logs));
  CHECK(CountLines("captures=false") == 1);
  if (g_failures) DumpLog();
}

void CaseCapturesOnWithSwitch() {
  Scratch s("capon");
  const fs::path logs = s.root / "logs";
  s.Write("logs/doa2u-capture.enabled", {});
  doa4::doa2u::SetCaptureLogsFolder(logs);
  doa4::doa2u::PackageFiles p{.name = "cap", .surface = s.Write("p/s.bin", LiveSurface(FixedHash(0x19)))};
  bool threw;
  const auto r = InstallNoThrow({p}, &threw);
  CHECK(!threw);
  CHECK(r.loaded == 1);
  CHECK(doa4::surface_submit_hook != nullptr);
  CHECK(fs::is_directory(logs / ("doa2u-surface-" + std::to_string(ProcessId()))));
  CHECK(CountLines("captures=true") == 1);
  if (g_failures) DumpLog();
}

// ---- DOA2U Task 6: the start-up function and the library's packages through the runtime ---------------------------
// Each case below makes the one InstallPackages call of its process; every one holds a good LiveSurface package so the
// install accepts at least one (captures are decided only then).

namespace lib = doa4::library;
using Roles = std::vector<std::pair<std::string, lib::File>>;

std::string Sha40(uint32_t n) {
  char tail[9];
  std::snprintf(tail, sizeof tail, "%08x", n);
  return std::string(32, 'e') + tail;
}
lib::File LibFile(const std::string& name, uint32_t seed) { return lib::File{name, 32, Sha40(seed)}; }
lib::File RealFile(const std::string& name, const Bytes& b) {
  return lib::File{name, b.size(), doa4::gamefiles::Sha1Hex(b.data(), b.size())};
}

lib::PartRef SharedPart(const std::string& id, uint32_t seed) {
  lib::PartRef r;
  r.kind = lib::PartRef::Kind::kPart;
  r.id = id;
  r.files = {LibFile(id + ".tpr", seed), LibFile(id + ".cat", seed + 1)};
  r.row_name = "ROW";
  return r;
}

// A doa2u outfit of character 3 built as Load builds one (the format 2 parser's packages order: its body, then each kPart
// row), its files only named: Packages reads names, and the runtime the role files the case writes.
lib::CheckedOutfit HandOutfit(const std::string& label, uint32_t seed, const std::vector<lib::PartRef>& parts,
                              const std::vector<Roles>& roles) {
  lib::CheckedOutfit k;
  k.outfit.character = 3;
  k.outfit.label = label;
  k.outfit.source = "doa2u";
  k.outfit.underwear = 1;
  k.outfit.bodies = {{LibFile(label + "0.tpr", seed), LibFile(label + "0.cat", seed + 1)}};
  k.outfit.parts = parts.empty() ? std::vector<lib::PartRef>{lib::PartRef{}} : parts;
  size_t i = 0;
  const auto next = [&]() { return i < roles.size() ? roles[i++] : Roles{}; };
  k.outfit.packages.push_back({k.outfit.bodies[0].tpr, next()});
  for (const lib::PartRef& p : k.outfit.parts)
    if (p.kind == lib::PartRef::Kind::kPart) k.outfit.packages.push_back({p.files.tpr, next()});
  k.outfit.identity = lib::Identity(k.outfit);
  k.bodies = {lib::HeldPair{}};
  k.parts.assign(k.outfit.parts.size(), lib::HeldPair{});
  return k;
}

std::vector<lib::HeadPair> NoHeads(uint32_t) { return {}; }

// Order, the rows, the package list (the library in place, rows on), the start-up install, the refusals by key: the
// steps InstallLobbyCostumes runs.
struct StartUp {
  lib::Layout::PackageList list;
  doa4::doa2u::InstallResult result;
  std::map<std::string, std::string> refused;
};
StartUp RunStartUp(const fs::path& user, const std::vector<lib::Checked>& loaded,
                   const std::vector<lib::CheckedOutfit>& outfits, bool* threw) {
  StartUp s;
  const lib::Layout layout = lib::Order({}, loaded, outfits);
  s.list = layout.Packages(user, layout.TableRows(NoHeads), {}, true, true);
  *threw = false;
  try {
    s.result = doa4::doa2u::InstallAtStartUp(user / "logs", s.list.files);
  } catch (...) {
    *threw = true;
  }
  s.refused = lib::PackageRefusals(s.list, s.result);
  return s;
}

std::string RefusedText(const std::map<std::string, std::string>& m) {
  std::string out;
  for (const auto& [k, why] : m) out += (out.empty() ? "" : " | ") + k + ": " + why;
  return out;
}

// startup_captures_set_first (Q6.4, 1b Minor 5): the start-up function gives the runtime the logs folder before it
// installs, so with doa2u-capture.enabled present the capture folder is made and captures=true prints once. With the two
// calls the other way round the install sees no folder: captures=false, no capture folder.
void CaseStartUpCapturesSetFirst() {
  Scratch s("sucap");
  const fs::path logs = s.root / "logs";
  s.Write("logs/doa2u-capture.enabled", {});
  doa4::doa2u::PackageFiles p{.name = "cap", .surface = s.Write("p/s.bin", LiveSurface(FixedHash(0x1B)))};
  doa4::doa2u::InstallResult r;
  bool threw = false;
  try {
    r = doa4::doa2u::InstallAtStartUp(logs, {p});
  } catch (...) {
    threw = true;
  }
  CHECK(!threw);
  CHECK(r.loaded == 1);
  CHECK(fs::is_directory(logs / ("doa2u-surface-" + std::to_string(ProcessId()))));
  CHECK(CountLines("captures=true") == 1);
  CHECK(CountLines("captures=false") == 0);
  if (g_failures) DumpLog();
}

// missing_package_refuses_costume (a) + the held read (Q6.3): a format 2 library on disk, read by library::Load (each
// package file checked by size and SHA-1 and held open, on Windows shared for reading only). Outfit B's surface file
// passes Load (declared with its real bytes) but is not a live surface package: the runtime refuses its entry, and the
// refusal maps back to B by key; A's package, read by the runtime while Load holds it, is installed (loaded == 1).
void CasePackageRefusedThroughLibrary() {
  Scratch s("pkga");
  const fs::path user = s.root / "ud";
  const std::string dir = "ud/costumes/doa2u/";
  Bytes a0(32), a1(32), b0(32), b1(32);
  for (uint8_t i = 0; i < 32; ++i) a0[i] = uint8_t(i + 1), a1[i] = uint8_t(i + 50), b0[i] = uint8_t(i + 100), b1[i] = uint8_t(i + 150);
  const Bytes as = LiveSurface(FixedHash(0x2B));
  Bytes bs = LiveSurface(FixedHash(0x3B));
  bs.resize(40);  // cut inside the 52-byte header
  std::string text = "doa4-costumes 2\n";
  for (const auto& [name, bytes] : std::vector<std::pair<std::string, Bytes>>{
           {"a0.tpr", a0}, {"a0.cat", a1}, {"b0.tpr", b0}, {"b0.cat", b1}, {"as.bin", as}, {"bs.bin", bs}}) {
    s.Write(dir + name, bytes);
    const lib::File f = RealFile(name, bytes);
    text += "file " + f.name + " " + std::to_string(f.size) + " " + f.sha1 + "\n";
  }
  text += "outfit 3 A 1 none\nbody a0.tpr a0.cat\noutfit 3 B 1 none\nbody b0.tpr b0.cat\n";
  text += "package a0.tpr surface=as.bin\npackage b0.tpr surface=bs.bin\n";
  s.Write(dir + "manifest.txt", Bytes(text.begin(), text.end()));
  const lib::Loaded loaded = lib::Load(user, NoHeads);
  CHECK(loaded.skipped.empty() && loaded.outfits.size() == 2);
  for (const std::string& why : loaded.skipped) std::printf("  skipped %s\n", why.c_str());
  if (loaded.outfits.size() != 2) return;
  CHECK(loaded.outfits[0].package_files.size() == 1 && loaded.outfits[0].package_files[0] != nullptr);  // held now
#if defined(_WIN32)
  // Held: the file cannot be opened for writing (no write sharing), yet the runtime reads it below.
  {
    std::ofstream w(s.root / "ud" / "costumes" / "doa2u" / "as.bin", std::ios::binary | std::ios::app);
    CHECK(!w.is_open());
  }
#endif
  bool threw;
  const StartUp u = RunStartUp(user, loaded.costumes, loaded.outfits, &threw);
  CHECK(!threw);
  CHECK(u.list.files.size() == 2 && u.list.files[0].name == "doa2u/A a0.tpr" && u.list.files[1].name == "doa2u/B b0.tpr");
  CHECK(u.result.loaded == 1);
  CHECK(RefusedText(u.refused) == "doa2u/B: invalid live surface package");
  CHECK(CountLines("DOA2U package loaded: doa2u/A a0.tpr objects=4") == 1);
  if (g_failures) DumpLog();
}

// (b) A role file gone at install time. Load would refuse the outfit first (it opens every role file with its size and
// SHA-1), so the outfit is built by hand: its arm-roll file was never written. The runtime refuses the entry; the outfit
// is refused by key with the runtime's reason; the good one loads.
void CasePackageRoleFileMissing() {
  Scratch s("pkgb");
  const fs::path user = s.root / "ud";
  s.Write("ud/costumes/doa2u/g_s.bin", LiveSurface(FixedHash(0x4B)));
  s.Write("ud/costumes/doa2u/m_s.bin", LiveSurface(FixedHash(0x5B)));
  const lib::CheckedOutfit g = HandOutfit("G", 10, {}, {{{"surface", LibFile("g_s.bin", 11)}}});
  const lib::CheckedOutfit m =
      HandOutfit("M", 20, {}, {{{"arm-roll", LibFile("m_gone.bin", 21)}, {"surface", LibFile("m_s.bin", 22)}}});
  bool threw;
  const StartUp u = RunStartUp(user, {}, {g, m}, &threw);
  CHECK(!threw);
  CHECK(u.result.loaded == 1);
  CHECK(RefusedText(u.refused) == "doa2u/M: arm roll file missing");
  if (g_failures) DumpLog();
}

// (c) One package with both chains and head-chains (the parser takes it; the runtime refuses it): that outfit refused.
void CasePackageTwoChainRoles() {
  Scratch s("pkgc");
  const fs::path user = s.root / "ud";
  s.Write("ud/costumes/doa2u/g_s.bin", LiveSurface(FixedHash(0x6B)));
  s.Write("ud/costumes/doa2u/c_s.bin", LiveSurface(FixedHash(0x7B)));
  s.Write("ud/costumes/doa2u/c_c.bin", Bytes(44, 0));
  s.Write("ud/costumes/doa2u/c_h.bin", Bytes(44, 0));
  const lib::CheckedOutfit g = HandOutfit("G", 30, {}, {{{"surface", LibFile("g_s.bin", 31)}}});
  const lib::CheckedOutfit c = HandOutfit("C2", 40, {},
                                          {{{"chains", LibFile("c_c.bin", 41)},
                                            {"head-chains", LibFile("c_h.bin", 42)},
                                            {"surface", LibFile("c_s.bin", 43)}}});
  bool threw;
  const StartUp u = RunStartUp(user, {}, {g, c}, &threw);
  CHECK(!threw);
  CHECK(u.result.loaded == 1);
  CHECK(RefusedText(u.refused) == "doa2u/C2: choose one source-chain allowlist");
  if (g_failures) DumpLog();
}

// (d) A part shared by two outfits, its package refused by the runtime: BOTH outfits refused (each holds an entry of it).
void CasePackageSharedPartRefusesBoth() {
  Scratch s("pkgd");
  const fs::path user = s.root / "ud";
  s.Write("ud/costumes/doa2u/g_s.bin", LiveSurface(FixedHash(0x8B)));
  Bytes cut = LiveSurface(FixedHash(0x9B));
  cut.resize(40);
  s.Write("ud/costumes/doa2u/pp_s.bin", cut);
  const lib::PartRef pp = SharedPart("pp", 50);
  const Roles part = {{"surface", LibFile("pp_s.bin", 51)}};
  const lib::CheckedOutfit g = HandOutfit("G", 60, {}, {{{"surface", LibFile("g_s.bin", 61)}}});
  const lib::CheckedOutfit a = HandOutfit("PA", 70, {pp}, {Roles{}, part});
  const lib::CheckedOutfit b = HandOutfit("PB", 80, {pp}, {Roles{}, part});
  bool threw;
  const StartUp u = RunStartUp(user, {}, {g, a, b}, &threw);
  CHECK(!threw);
  CHECK(u.list.files.size() == 3);
  CHECK(u.result.loaded == 1);
  CHECK(RefusedText(u.refused) == "doa2u/PA: invalid live surface package | doa2u/PB: invalid live surface package");
  if (g_failures) DumpLog();
}

// ---- fix round 1: shaders derived from the image, and the other role files' hash checks ---------------------------

// A synthetic "image" inside committed guest memory: [kFakeImage, kFakeImageEnd), with a 64-byte source blob at
// kFakeSource. No game bytes: the values are i*37+11.
constexpr uint32_t kFakeImage = 0x00680000, kFakeImageEnd = 0x00681000, kFakeSource = 0x00680100;

void BuildFakeImage() {
  uint8_t* base = Guest();
  std::memset(base + kFakeImage, 0, kFakeImageEnd - kFakeImage);
  for (uint32_t i = 0; i < kFakeImageEnd - kFakeImage; ++i) base[kFakeImage + i] = uint8_t(i * 37 + 11);
}
Hash HashOf(std::span<const uint8_t> b) { return doa4::Sha256(b); }

// Recipe: source bytes 0..19, then 3 literal bytes (the "edit" over source bytes 20..22), then source bytes 23..63.
constexpr uint8_t kLiteral[3] = {0xA1, 0xB2, 0xC3};
constexpr doa4::doa2u::ShaderPiece kPieces[] = {{kFakeSource, 20}, {0, 3}, {kFakeSource + 23, 41}};
Bytes ExpectedBlob() {  // built from the source by applying the edit, independently of DeriveShader
  const uint8_t* s = Guest() + kFakeSource;
  Bytes b(s, s + 64);
  b[20] = 0xA1;
  b[21] = 0xB2;
  b[22] = 0xC3;
  return b;
}
doa4::doa2u::ShaderRecipe GoodRecipe() { return {"shader_good", kPieces, kLiteral, 64, HashOf(ExpectedBlob())}; }

std::vector<uint8_t> DeriveNoThrow(const doa4::doa2u::ShaderRecipe& r, std::string* reason, bool* threw,
                                   uint32_t begin = kFakeImage, uint32_t end = kFakeImageEnd) {
  *threw = false;
  try {
    return doa4::doa2u::DeriveShader(Guest(), begin, end, r, reason);
  } catch (...) {
    *threw = true;
  }
  return {};
}

void CaseShaderDerivedFromImage() {
  BuildFakeImage();
  std::string reason = "unset";
  bool threw;
  const auto blob = DeriveNoThrow(GoodRecipe(), &reason, &threw);
  CHECK(!threw);
  CHECK(blob == ExpectedBlob());
  CHECK(reason.empty());
  // NOT the unedited source: the edit landed at bytes 20..22 only.
  const uint8_t* s = Guest() + kFakeSource;
  CHECK(blob.size() == 64 && !std::equal(blob.begin(), blob.end(), s));
  CHECK(blob.size() == 64 && std::equal(blob.begin(), blob.begin() + 20, s) && std::equal(blob.begin() + 23, blob.end(), s + 23));
}

void CaseShaderHashMismatchRefused() {
  BuildFakeImage();
  auto bad = GoodRecipe();
  bad.name = "shader_bad";
  bad.sha256[5] ^= 0x01;
  std::string reason, reason_good;
  bool threw, threw_good;
  const auto before = DeriveNoThrow(GoodRecipe(), &reason_good, &threw_good);
  const auto blob = DeriveNoThrow(bad, &reason, &threw);
  CHECK(!threw);
  CHECK(blob.empty());  // never a partial blob
  CHECK(reason.find("shader_bad") != std::string::npos && reason.find("SHA-256") != std::string::npos);
  // The other recipe is unaffected, before and after the refusal.
  const auto after = DeriveNoThrow(GoodRecipe(), &reason_good, &threw_good);
  CHECK(!threw_good && before == ExpectedBlob() && after == ExpectedBlob());
  // The image changed under a recipe (one source byte): refused the same way. The recipe (its SHA-256) is taken before
  // the change.
  const auto pinned = GoodRecipe();
  Guest()[kFakeSource + 40] ^= 0xFF;
  const auto changed = DeriveNoThrow(pinned, &reason, &threw);
  CHECK(!threw && changed.empty() && reason.find("SHA-256") != std::string::npos);
  if (g_failures) std::printf("  reason: %s\n", reason.c_str());
}

void CaseShaderRangeOutsideImageRefused() {
  BuildFakeImage();
  uint8_t* base = Guest();
  // Pieces whose bytes exist in committed memory but lie outside [kFakeImage, kFakeImageEnd): each recipe's SHA-256 is
  // that of the bytes there, so only the range check can refuse it.
  struct Row {
    const char* name;
    uint32_t address, length;
    bool accept;
  } rows[] = {
      {"past_end", kFakeImageEnd - 10, 20, false},   // runs 10 bytes past the end
      {"at_end", kFakeImageEnd - 20, 20, true},      // ends exactly at the end: the last accepted range
      {"before_begin", kFakeImage - 8, 16, false},   // starts 8 bytes before the image
      {"at_begin", kFakeImage, 16, true},            // starts exactly at the beginning
  };
  for (const auto& row : rows) {
    const doa4::doa2u::ShaderPiece piece[1] = {{row.address, row.length}};
    const doa4::doa2u::ShaderRecipe r{row.name, piece, std::span<const uint8_t>(), row.length,
                                      HashOf(std::span<const uint8_t>(base + row.address, row.length))};
    std::string reason;
    bool threw;
    const auto blob = DeriveNoThrow(r, &reason, &threw);
    const bool ok = !threw && (row.accept ? blob.size() == row.length && reason.empty()
                                          : blob.empty() && reason.find(row.name) != std::string::npos &&
                                                reason.find("outside the image") != std::string::npos);
    if (!ok) std::printf("  row %s: size %zu reason \"%s\"\n", row.name, blob.size(), reason.c_str());
    CHECK(ok);
  }
}

// The real recipes on an image that is not DOA4's (zeros): each creator refuses by name, returns kShaderRefused, throws
// nothing and never calls the guest's shader creation.
void CaseShaderRefusalKeepsNative() {
  uint8_t* base = Guest();
  PPCContext ctx{};
  ctx.r1.u64 = kStack;
  bool threw = false;
  uint32_t pixel = 0, vertex = 0;
  try {
    pixel = doa4::doa2u::CreateMaterialPixelShader(ctx, base, 1);
    vertex = doa4::doa2u::CreateShadowVertexShader(ctx, base);
  } catch (const std::exception& e) {
    std::printf("  threw: %s\n", e.what());
    threw = true;
  }
  CHECK(!threw);
  CHECK(pixel == doa4::doa2u::kShaderRefused);
  CHECK(vertex == doa4::doa2u::kShaderRefused);
  CHECK(g_guest.pixel_shader == 0 && g_guest.vertex_shader == 0);
  CHECK(CountLines("[doa4][DOA2U] shader material_shader_1 refused") == 1);
  CHECK(CountLines("[doa4][DOA2U] shader shadow_vertex_0 refused") == 1);
  CHECK(ctx.r1.u64 == kStack);
  if (g_failures) DumpLog();
}

// With DOA4_TEST_IMAGE (a decrypted image of the player's own default.xex): load it at 0x82000000 and derive all five
// real recipes, which must reproduce the patch's shaders (their SHA-256 pins). Without it: SKIPPED, no check counted.
void CaseRealImageShaders() {
  std::string path;
#if defined(_WIN32)
  char* value = nullptr;
  size_t length = 0;
  if (_dupenv_s(&value, &length, "DOA4_TEST_IMAGE") == 0 && value) path = value;
  std::free(value);
#else
  if (const char* value = std::getenv("DOA4_TEST_IMAGE")) path = value;
#endif
  if (path.empty()) {
    std::printf("SKIPPED (DOA4_TEST_IMAGE unset)\n");
    return;
  }
  std::ifstream f(path, std::ios::binary);
  Bytes image{std::istreambuf_iterator<char>(f), {}};
  CHECK(image.size() == 0x01600000);
  if (image.size() != 0x01600000) return;
  uint8_t* base = Guest();
  std::memcpy(base + 0x82000000, image.data(), image.size());
  PPCContext ctx{};
  ctx.r1.u64 = kStack;
  int made = 0;
  for (unsigned kind = 1; kind <= 4; ++kind) {
    const auto* recipe = doa4::doa2u::MaterialShaderRecipe(kind);
    std::string reason;
    const auto blob = doa4::doa2u::DeriveShader(base, 0x82000000, 0x83600000, *recipe, &reason);
    const bool ok = blob.size() == recipe->size && reason.empty();
    if (!ok) std::printf("  %s: %s\n", recipe->name, reason.c_str());
    CHECK(ok);
    if (doa4::doa2u::CreateMaterialPixelShader(ctx, base, kind) != doa4::doa2u::kShaderRefused) ++made;
  }
  if (doa4::doa2u::CreateShadowVertexShader(ctx, base) != doa4::doa2u::kShaderRefused) ++made;
  CHECK(made == 5);
  CHECK(g_guest.pixel_shader == 4 && g_guest.vertex_shader == 1);
  CHECK(CountLines("refused") == 0);
  if (g_failures) DumpLog();
}

// ---- fix 3 part B: layered materials weight each layer by its own alpha (kinds 3 and 4) ---------------------------
//
// A minimal reader of the Xenos pixel-shader microcode fields the fix 3 Task 4 ruling uses
// (np_runs/d2u2lk/fix3/t4/RULING.md; field layouts as in the SDK's rex/graphics/format/ucode.h, the same fields as the
// ruling's tool ucode_dis.py). Blob: big-endian dwords; +4 = ucode start, +8 = ucode size (the ucode is the blob's
// tail). The ucode starts with control-flow clauses; their exec clauses name the instruction slots (3 dwords each) in
// execution order, each slot an ALU instruction or a fetch. An ALU instruction has a vector half and a scalar half
// that read their sources before either writes.
namespace ucode {

struct Src {
  int reg = 0;  // low 6 bits: register number; 0x40 relative; 0x80 absolute value (registers only)
  bool is_reg = false;
  int swizzle = 0;
  bool negate = false;
};
struct Instr {
  uint32_t off = 0;           // byte offset in the blob
  bool fetch = false;
  bool conditional = false;   // inside a conditional or predicated exec clause, or itself predicated
  uint32_t w0 = 0, w1 = 0, w2 = 0;
  // ALU
  int vop = 0, sop = 0, vdst = 0, sdst = 0, vmask = 0, smask = 0;
  bool exported = false, vrel = false, srel = false, vclamp = false, sclamp = false;
  Src src[3];
  // fetch
  int fop = 0, fdst = 0, fdst_swizzle = 0;
  bool fdst_rel = false;
};
constexpr int kMad = 11, kMax = 2, kAdd = 0;  // vector opcodes
constexpr int kMaxs = 5;                       // scalar opcode
constexpr int kTextureFetch = 1;               // fetch opcode
constexpr int kW = 3;

uint32_t Be32(const Bytes& b, size_t at) {
  return uint32_t(b[at]) << 24 | uint32_t(b[at + 1]) << 16 | uint32_t(b[at + 2]) << 8 | uint32_t(b[at + 3]);
}
// The component an ALU vector source reads in lane `lane`.
int VectorLane(int swizzle, int lane) { return ((swizzle >> (2 * lane)) + lane) & 3; }
// The two components a one-operand two-component scalar op (maxs) reads: a, b.
int ScalarA(int swizzle) { return (3 + ((swizzle >> 6) & 3)) & 3; }
int ScalarB(int swizzle) { return swizzle & 3; }

// The executed instructions in order, from the exec clauses up to the first exec-end. Empty with *why set on a blob
// this reader cannot follow.
std::vector<Instr> Decode(const Bytes& blob, std::string* why) {
  std::vector<Instr> out;
  if (blob.size() < 12) return *why = "blob shorter than its header", out;
  const uint32_t start = Be32(blob, 4), size = Be32(blob, 8);
  if (size == 0 || size % 12 || start > blob.size() || blob.size() - start != size)
    return *why = "ucode start/size do not end at the blob end", out;
  std::vector<uint32_t> words(size / 4);
  for (size_t i = 0; i < words.size(); ++i) words[i] = Be32(blob, start + 4 * i);
  const uint32_t slots = size / 12;
  uint32_t first_instr = slots;
  bool ended = false;
  for (uint32_t i = 0; i < first_instr && !ended; ++i) {
    const uint32_t d0 = words[3 * i], d1 = words[3 * i + 1], d2 = words[3 * i + 2];
    const uint32_t lo[2] = {d0, (d1 >> 16) | (d2 << 16)}, hi[2] = {d1 & 0xFFFF, d2 >> 16};
    for (int h = 0; h < 2 && !ended; ++h) {
      const uint32_t op = (hi[h] >> 12) & 0xF;
      if (!((op >= 1 && op <= 6) || op == 13 || op == 14)) continue;  // not an exec clause
      const uint32_t address = lo[h] & 0xFFF, count = (lo[h] >> 12) & 7, sequence = (lo[h] >> 16) & 0xFFF;
      if (count) first_instr = std::min(first_instr, address);
      for (uint32_t k = 0; k < count; ++k) {
        const uint32_t slot = address + k;
        if (slot >= slots) return *why = "an exec clause names a slot past the ucode", std::vector<Instr>{};
        Instr in;
        in.off = start + 12 * slot;
        in.fetch = (sequence >> (2 * k)) & 1;
        in.conditional = op >= 3;  // cexec, cexece, pexec, pexece, cexec_pc, cexece_pc
        in.w0 = words[3 * slot];
        in.w1 = words[3 * slot + 1];
        in.w2 = words[3 * slot + 2];
        if (in.fetch) {
          in.fop = in.w0 & 0x1F;
          in.fdst = (in.w0 >> 12) & 0x3F;
          in.fdst_rel = (in.w0 >> 18) & 1;
          in.fdst_swizzle = in.w1 & 0xFFF;
          if ((in.w1 >> 31) & 1) in.conditional = true;
        } else {
          in.vdst = in.w0 & 0x3F;
          in.vrel = (in.w0 >> 6) & 1;
          in.sdst = (in.w0 >> 8) & 0x3F;
          in.srel = (in.w0 >> 14) & 1;
          in.exported = (in.w0 >> 15) & 1;
          in.vmask = (in.w0 >> 16) & 0xF;
          in.smask = (in.w0 >> 20) & 0xF;
          in.vclamp = (in.w0 >> 24) & 1;
          in.sclamp = (in.w0 >> 25) & 1;
          in.sop = (in.w0 >> 26) & 0x3F;
          if ((in.w1 >> 28) & 1) in.conditional = true;
          in.vop = (in.w2 >> 24) & 0x1F;
          in.src[0] = {int((in.w2 >> 16) & 0xFF), bool((in.w2 >> 31) & 1), int((in.w1 >> 16) & 0xFF), bool((in.w1 >> 26) & 1)};
          in.src[1] = {int((in.w2 >> 8) & 0xFF), bool((in.w2 >> 30) & 1), int((in.w1 >> 8) & 0xFF), bool((in.w1 >> 25) & 1)};
          in.src[2] = {int(in.w2 & 0xFF), bool((in.w2 >> 29) & 1), int(in.w1 & 0xFF), bool((in.w1 >> 24) & 1)};
        }
        out.push_back(in);
      }
      if (op == 2 || op == 4 || op == 6 || op == 14) ended = true;  // exec-end
    }
  }
  if (!ended) return *why = "no exec-end clause", std::vector<Instr>{};
  return out;
}

// Does `in` write temporary register reg.comp? Relative destinations count as writing every register.
bool VectorWrites(const Instr& in, int reg, int comp) {
  if (in.fetch) {
    const int sel = (in.fdst_swizzle >> (3 * comp)) & 7;  // 7 = component not written
    return sel != 7 && (in.fdst_rel || in.fdst == reg);
  }
  return !in.exported && ((in.vmask >> comp) & 1) && (in.vrel || in.vdst == reg);
}
bool ScalarWrites(const Instr& in, int reg, int comp) {
  return !in.fetch && !in.exported && ((in.smask >> comp) & 1) && (in.srel || in.sdst == reg);
}
bool Writes(const Instr& in, int reg, int comp) { return VectorWrites(in, reg, comp) || ScalarWrites(in, reg, comp); }

// Index of the last instruction before `before` that writes reg.comp, or -1 (the value is the shader's input).
int LastWriter(const std::vector<Instr>& code, int before, int reg, int comp) {
  for (int j = before - 1; j >= 0; --j)
    if (Writes(code[size_t(j)], reg, comp)) return j;
  return -1;
}
bool PlainRegister(const Src& s) { return s.is_reg && (s.reg & 0xC0) == 0 && !s.negate; }

// If `in` copies some register's .w unchanged into reg.comp (the scalar `maxs reg.comp = src.ww`, or a vector
// `max reg = src, src` whose lane comp reads src.w), unconditionally and by exactly one half: that source register.
// Otherwise -1.
int CopiedWSource(const Instr& in, int reg, int comp) {
  if (in.fetch || in.exported || in.conditional) return -1;
  const bool v = VectorWrites(in, reg, comp), s = ScalarWrites(in, reg, comp);
  if (v == s) return -1;  // neither half, or both
  if (s) {
    const Src& a = in.src[2];
    if (in.sop != kMaxs || in.sclamp || in.srel || !PlainRegister(a)) return -1;
    if (ScalarA(a.swizzle) != kW || ScalarB(a.swizzle) != kW) return -1;
    return a.reg & 0x3F;
  }
  const Src& a = in.src[0];
  const Src& b = in.src[1];
  if (in.vop != kMax || in.vclamp || in.vrel || !PlainRegister(a) || !PlainRegister(b)) return -1;
  if (a.reg != b.reg || VectorLane(a.swizzle, comp) != kW || VectorLane(b.swizzle, comp) != kW) return -1;
  return a.reg & 0x3F;
}

}  // namespace ucode

// With DOA4_TEST_IMAGE: the image loaded at 0x82000000 (true), or SKIPPED printed (false, *skipped). A set but unusable
// image is a failure, not a skip.
bool LoadTestImage(bool* skipped) {
  *skipped = false;
  std::string path;
#if defined(_WIN32)
  char* value = nullptr;
  size_t length = 0;
  if (_dupenv_s(&value, &length, "DOA4_TEST_IMAGE") == 0 && value) path = value;
  std::free(value);
#else
  if (const char* value = std::getenv("DOA4_TEST_IMAGE")) path = value;
#endif
  if (path.empty()) {
    std::printf("SKIPPED (DOA4_TEST_IMAGE unset)\n");
    *skipped = true;
    return false;
  }
  std::ifstream f(path, std::ios::binary);
  Bytes image{std::istreambuf_iterator<char>(f), {}};
  CHECK(image.size() == 0x01600000);
  if (image.size() != 0x01600000) return false;
  std::memcpy(Guest() + 0x82000000, image.data(), image.size());
  return true;
}

std::string HexOf(std::span<const uint8_t> b) {
  std::string s;
  char two[3];
  for (const uint8_t c : b) {
    std::snprintf(two, sizeof two, "%02x", c);
    s += two;
  }
  return s;
}

// Fix 3 part B (D5, ruling F3-R10..R12): in the kind 3 and kind 4 material shaders each layer lerp
//   add L = L - B;  mad B = L * weight + B
// weights the colour lanes (x, y, z) by the alpha its own layer texture fetched into L.w, and the alpha lane (w) by
// r5.w as before (output alpha unchanged). Found by decoding, not by offset: a layer lerp MAD is a vector mad whose
// addend register is its destination B, whose first operand L was last written by `add L = L, -B`, and L before that
// by a texture fetch that puts the texel's w into L.w. For each such MAD:
//   (a) the weight's x, y and z lanes all read one component c of one register R, and R.c was last written, before
//       the MAD, by an unconditional copy of L.w (scalar `maxs R.c = L.ww` or a vector max of L with itself), and the
//       last write of L.w before that copy is the layer's fetch (a vector write co-issued with the copy is allowed:
//       both halves read before they write);
//   (b) the weight's w lane is r5.w (a pixel-shader input never written before the MAD), directly or through such a
//       copy of r5.w.
// Kinds 1 and 2 must derive the same bytes as at e195114 (their SHA-256 pinned here), and every recipe copies only
// from the image's read-only data (0x82000000..0x822F0000).
void CaseLayerWeightIsLayerAlpha() {
  bool skipped;
  if (!LoadTestImage(&skipped)) return;
  const uint8_t* base = Guest();
  constexpr int kWeightReg = 5;  // r5.w: the input weight the lerps used before fix 3 (RULING.md)
  const char* const kE195114Sha[3] = {
      "",
      "a05f79b9806e84a48cbdb536f20c0d39532c4e09778b1e5eafa7d81e47ea50da",   // material_shader_1 at e195114
      "f16129e188f0e365e721c969d603c3c747cc6901a2f3fadde3635946a493e975",   // material_shader_2 at e195114
  };
  for (unsigned kind = 1; kind <= 4; ++kind) {
    const auto* recipe = doa4::doa2u::MaterialShaderRecipe(kind);
    CHECK(recipe != nullptr);
    if (!recipe) continue;
    bool read_only = true;
    for (const auto& p : recipe->pieces)
      if (p.address != 0 && (p.address < 0x82000000u || p.address >= 0x822F0000u || 0x822F0000u - p.address < p.length))
        read_only = false;
    if (!read_only) std::printf("  %s: a piece copies from outside 0x82000000..0x822F0000\n", recipe->name);
    CHECK(read_only);
    std::string reason;
    const Bytes blob = doa4::doa2u::DeriveShader(base, 0x82000000, 0x83600000, *recipe, &reason);
    if (blob.empty()) std::printf("  %s refused: %s\n", recipe->name, reason.c_str());
    CHECK(blob.size() == recipe->size && reason.empty());
    if (blob.empty()) continue;
    if (kind <= 2) {
      const std::string sha = HexOf(doa4::Sha256(blob));
      if (sha != kE195114Sha[kind]) std::printf("  %s: sha256 %s, e195114 derived %s\n", recipe->name, sha.c_str(), kE195114Sha[kind]);
      CHECK(sha == kE195114Sha[kind]);
      continue;
    }
    std::string why;
    const std::vector<ucode::Instr> code = ucode::Decode(blob, &why);
    if (code.empty()) std::printf("  %s: not decoded: %s\n", recipe->name, why.c_str());
    CHECK(!code.empty());
    int lerps = 0;
    for (int m = 0; m < int(code.size()); ++m) {
      const ucode::Instr& mad = code[size_t(m)];
      if (mad.fetch || mad.exported || mad.vop != ucode::kMad || !ucode::PlainRegister(mad.src[2]) ||
          (mad.src[2].reg & 0x3F) != mad.vdst || mad.vrel || !ucode::PlainRegister(mad.src[0]) ||
          (mad.src[0].reg & 0x3F) == mad.vdst)
        continue;  // not B = L * weight + B
      const int b = mad.vdst, l = mad.src[0].reg & 0x3F;
      // The add before it, and the layer fetch before that.
      const int add = ucode::LastWriter(code, m, l, 0);
      const bool add_ok = add >= 0 && !code[size_t(add)].fetch && code[size_t(add)].vop == ucode::kAdd &&
                          !code[size_t(add)].exported && code[size_t(add)].vdst == l && code[size_t(add)].vmask == 0xF &&
                          ucode::PlainRegister(code[size_t(add)].src[0]) && (code[size_t(add)].src[0].reg & 0x3F) == l &&
                          code[size_t(add)].src[1].is_reg && (code[size_t(add)].src[1].reg & 0xFF) == b &&
                          code[size_t(add)].src[1].negate;
      const int fetch = add_ok ? ucode::LastWriter(code, add, l, ucode::kW) : -1;
      const bool fetch_ok = fetch >= 0 && code[size_t(fetch)].fetch && code[size_t(fetch)].fop == ucode::kTextureFetch &&
                            !code[size_t(fetch)].conditional && !code[size_t(fetch)].fdst_rel &&
                            code[size_t(fetch)].fdst == l &&
                            ((code[size_t(fetch)].fdst_swizzle >> 9) & 7) == ucode::kW;  // L.w = texel w
      if (!fetch_ok) {
        std::printf("  %s: accumulating mad at 0x%x is not a layer lerp (add %d, fetch %d)\n", recipe->name, mad.off,
                    add_ok, fetch_ok);
        CHECK(fetch_ok);
        continue;
      }
      ++lerps;
      const ucode::Src& weight = mad.src[1];
      const bool weight_plain = ucode::PlainRegister(weight);
      const int r = weight.reg & 0x3F;
      const int c = ucode::VectorLane(weight.swizzle, 0);
      std::printf("  %s: layer lerp mad at 0x%x: r%d = r%d * weight + r%d; layer fetch at 0x%x; weight r%d.%c%c%c%c\n",
                  recipe->name, mad.off, b, l, b, code[size_t(fetch)].off, r, "xyzw"[c],
                  "xyzw"[ucode::VectorLane(weight.swizzle, 1)], "xyzw"[ucode::VectorLane(weight.swizzle, 2)],
                  "xyzw"[ucode::VectorLane(weight.swizzle, 3)]);
      // (a) colour lanes: one component, last written by a copy of the layer fetch's w.
      std::string why_a;
      if (!weight_plain) why_a = "the weight is not a plain register";
      else if (ucode::VectorLane(weight.swizzle, 1) != c || ucode::VectorLane(weight.swizzle, 2) != c)
        why_a = "x, y and z read different components";
      int copy = -1;
      if (why_a.empty()) {
        copy = ucode::LastWriter(code, m, r, c);
        if (copy < 0) why_a = "the weight's colour component is never written before the mad (a shader input)";
        else if (ucode::CopiedWSource(code[size_t(copy)], r, c) != l)
          why_a = "its last writer is not a copy of the layer register's w";
        else if (ucode::LastWriter(code, copy, l, ucode::kW) != fetch)
          why_a = "the layer register's w is written between the fetch and the copy";
      }
      if (!why_a.empty()) std::printf("  %s: mad at 0x%x (a) colour weight: %s\n", recipe->name, mad.off, why_a.c_str());
      else std::printf("  %s: mad at 0x%x (a) colour weight = r%d.w copied at 0x%x\n", recipe->name, mad.off, l, code[size_t(copy)].off);
      CHECK(why_a.empty());
      // (b) alpha lane: r5.w, directly or through a copy of it.
      std::string why_b;
      const int cw = ucode::VectorLane(weight.swizzle, 3);
      if (!weight_plain) why_b = "the weight is not a plain register";
      else if (r == kWeightReg && cw == ucode::kW) {
        if (ucode::LastWriter(code, m, kWeightReg, ucode::kW) >= 0) why_b = "r5.w is written before the mad";
      } else {
        const int copy_w = ucode::LastWriter(code, m, r, cw);
        if (copy_w < 0) why_b = "the weight's alpha component is never written before the mad and is not r5.w";
        else if (ucode::CopiedWSource(code[size_t(copy_w)], r, cw) != kWeightReg)
          why_b = "its last writer is not a copy of r5.w";
        else if (ucode::LastWriter(code, copy_w, kWeightReg, ucode::kW) >= 0)
          why_b = "r5.w is written before it is copied";
      }
      if (!why_b.empty()) std::printf("  %s: mad at 0x%x (b) alpha weight: %s\n", recipe->name, mad.off, why_b.c_str());
      CHECK(why_b.empty());
    }
    const int want = kind == 3 ? 1 : 2;
    if (lerps != want) std::printf("  %s: %d layer lerps found, %d expected\n", recipe->name, lerps, want);
    CHECK(lerps == want);
  }
}

// The role files other than the arm roll, each carrying another model's hash: refused by name with that role's
// reason. "all_roles" has the four files with the right hash and loads (the builders make valid files).
Bytes HeadChains(const Hash& h) {
  Bytes b;
  Magic(b, "D2HEAD1\0");
  Append(b, h);
  Le32(b, 1);
  Le32(b, 1);                       // rule source 1
  b.insert(b.end(), 100, uint8_t(3));  // its 100-byte signature
  return b;
}
Bytes Grids(const Hash& h) {
  Bytes b;
  Magic(b, "D2GRID1\0");
  Append(b, h);
  Le32(b, 1);
  Le32(b, 1);  // rule source 1
  Bytes header(56, 0);
  header[5] = 1;   // object 1
  header[6] = 1;   // columns
  header[7] = 2;   // rows
  header[14] = 1;  // flag bit 0
  Append(b, header);
  return b;
}
Bytes Materials(const Hash& h) {
  Bytes b;
  Magic(b, "D2MAT1\0\0");
  Append(b, h);
  Le32(b, 1);
  Le32(b, 0);  // offset 0
  Le32(b, 1);  // kind 1
  return b;
}

void CaseRoleHashMismatchRefused() {
  Scratch s("rolehash");
  const Hash wrong = FixedHash(0x99);
  const Bytes signature(52, 7);
  const Hash h0 = FixedHash(0x1A);
  doa4::doa2u::PackageFiles all{.name = "all_roles", .surface = s.Write("all/s.bin", LiveSurface(h0))};
  all.head_chains = s.Write("all/h.bin", HeadChains(h0));
  all.grids = s.Write("all/g.bin", Grids(h0));
  all.accessories = s.Write("all/a.bin", Accessories(h0, signature));
  all.materials = s.Write("all/m.bin", Materials(h0));
  const Hash h1 = FixedHash(0x2A), h2 = FixedHash(0x3A), h3 = FixedHash(0x4A), h4 = FixedHash(0x5A);
  doa4::doa2u::PackageFiles c{.name = "chains_hash", .surface = s.Write("c/s.bin", LiveSurface(h1))};
  c.chains = s.Write("c/c.bin", HeadChains(wrong));
  doa4::doa2u::PackageFiles g{.name = "grids_hash", .surface = s.Write("g/s.bin", LiveSurface(h2))};
  g.grids = s.Write("g/g.bin", Grids(wrong));
  doa4::doa2u::PackageFiles a{.name = "accessories_hash", .surface = s.Write("a/s.bin", LiveSurface(h3))};
  a.accessories = s.Write("a/a.bin", Accessories(wrong, signature));
  doa4::doa2u::PackageFiles m{.name = "materials_hash", .surface = s.Write("m/s.bin", LiveSurface(h4))};
  m.materials = s.Write("m/m.bin", Materials(wrong));
  bool threw;
  const auto r = InstallNoThrow({c, g, all, a, m}, &threw);
  CHECK(!threw);
  CHECK(r.loaded == 1);
  CHECK(r.refused.size() == 4);
  CHECK(RefusalOf(r, "all_roles") == nullptr);
  CHECK(CountLines("DOA2U package loaded: all_roles objects=4 source_chains=1 source_grid_terminals=1 source_accessories=1 source_materials=1") == 1);
  CHECK(RefusedWith(r, "chains_hash", "head-chain package/resource mismatch"));
  CHECK(RefusedWith(r, "grids_hash", "grid package/resource mismatch"));
  CHECK(RefusedWith(r, "accessories_hash", "accessory package/resource mismatch"));
  CHECK(RefusedWith(r, "materials_hash", "material package/resource mismatch"));
  if (g_failures) DumpLog();
}

// ---- Task 9: DOA2U eyes through the sub_8241D7F0 wrapper (ruling Q9.3-Q9.5) -----------------------------------------
// Player p = 1 uses palette 1, slot s = 2 (p != s, so a p/s swap reads another palette and another table); the owner
// whose byte +0x3873F is p holds the model in part 0 or 1; the stand-in writes the native eye slots; the runtime's
// eyes hook (installed by InstallPackages) moves row 3 by (p2 - p4).H3x3.

constexpr uint32_t kEyeP = 1, kEyeS = 2;
const eyes::Vec3 kRow17 = {0.0302f, 0.1347f, 0.0772f}, kRow21 = {-0.0291f, 0.1352f, 0.0768f};
const std::array<float, 6> kEyesA = {0.0331f, 0.1412f, 0.0805f, -0.0297f, 0.1438f, 0.0759f};
const std::array<float, 6> kEyesB = {0.0402f, 0.1201f, 0.0905f, -0.0388f, 0.1199f, 0.0911f};

Bytes EyesFile(int character, const std::array<float, 6>& v, const char* magic = "D2EYE1") {
  Bytes b(magic, magic + 6);
  b.push_back(uint8_t(character));
  for (float f : v) F32(b, f);
  return b;
}
Hash BuildResource2() {
  uint8_t* base = Guest();
  for (uint32_t i = 12; i < kModelBytes; ++i) base[kResource2 + i] = uint8_t(i * 11 + 5);
  Put32(kResource2, 0x58505232);
  Put32(kResource2 + 4, 2048);
  Put32(kResource2 + 8, kModelBytes - 12 - 2048);
  return doa4::Sha256(std::span<const uint8_t>(base + kResource2, kModelBytes));
}
void BindTo(uint32_t model, uint32_t resource) {
  uint8_t* base = Guest();
  Put32(model, resource);
  PPCContext ctx{};
  {
    doa4::SurfaceBindingScope scope(ctx, base, model, resource);
    ctx.r3.u64 = 1;
  }
}
// The guest state the writer reads: player p's head (a 35-degree turn about a skew axis, moved), the slot's pivot
// table pointer and its rows 17 and 21 (different in all three floats), and garbage in the eye slots.
void SetEyeGuest(uint32_t p = kEyeP, uint32_t s = kEyeS) {
  PutM(Palette(p) + eyes::kHeadSlot, F(Rot({1, 2, 3}, 35 * 3.14159265358979323846 / 180, {0.1, 1.5, -0.2})));
  for (uint32_t b = 0; b < 2; ++b)
    for (uint32_t k = 0; k < 16; ++k) PutF(Palette(p) + eyes::kEyeSlots[b] + 4 * k, 7.0f + float(k));
  Put32(eyes::kPivotPointers + s * 4, kPivotTable);
  for (uint32_t j = 0; j < 3; ++j) {
    PutF(kPivotTable + eyes::kPivotRows[0] + 4 * j, kRow17[j]);
    PutF(kPivotTable + eyes::kPivotRows[1] + 4 * j, kRow21[j]);
  }
}
void SetOwner(uint32_t k, uint32_t p, uint32_t holder0, uint32_t holder1 = 0) {
  uint8_t* base = Guest();
  base[OwnerAt(k) + eyes::kOwnerPlayer] = uint8_t(p);
  Put32(OwnerAt(k) + eyes::kOwnerHolders, holder0);
  Put32(OwnerAt(k) + eyes::kOwnerHolders + 4, holder1);
  if (holder0) Put32(holder0, kModel);
  if (holder1) Put32(holder1, kModelB);
}
// Runs the wrapper as the game calls it (mode 2: a look-at mode); returns the context after it.
PPCContext RunEyeWriter(uint32_t p = kEyeP, uint32_t s = kEyeS) {
  g_events.clear();
  g_eye_writer = true;
  PPCContext ctx{};
  ctx.r3.u64 = p;
  ctx.r4.u64 = 2;
  ctx.r5.u64 = s;
  ctx.lr = 0x8241BBE4;
  sub_8241D7F0(ctx, Guest());
  return ctx;
}
bool SameBitsF(float a, float b) { return std::bit_cast<uint32_t>(a) == std::bit_cast<uint32_t>(b); }
// Both eye slots exactly as the stand-in wrote them.
bool EyesUnchanged(uint32_t p = kEyeP) {
  for (size_t b = 0; b < 2; ++b)
    if (std::memcmp(Guest() + Palette(p) + eyes::kEyeSlots[b], [&] {
          static Bytes be(64);
          for (uint32_t k = 0; k < 16; ++k) {
            const uint32_t u = std::bit_cast<uint32_t>(g_eye_written[b][k]);
            for (int i = 0; i < 4; ++i) be[4 * k + i] = uint8_t(u >> (24 - 8 * i));
          }
          return be.data();
        }(), 64) != 0)
      return false;
  return true;
}
// Both eye slots corrected by Q9.5 with the given DOA2U pivots: rows 0-2 and row 3 [3] bit-equal to the stand-in's,
// row 3 [0..2] = written + (p2 - p4).H3x3 (the test's own double sum) within 1e-5.
bool EyesCorrected(const std::array<float, 6>& pivots, uint32_t p = kEyeP) {
  const eyes::Matrix head = GetM(Palette(p) + eyes::kHeadSlot);
  const eyes::Vec3 rows[2] = {kRow17, kRow21};
  bool ok = true;
  for (size_t b = 0; b < 2; ++b) {
    const eyes::Matrix got = GetM(Palette(p) + eyes::kEyeSlots[b]);
    for (size_t k = 0; k < 16; ++k)
      if ((k < 12 || k == 15) && !SameBitsF(got[k], g_eye_written[b][k])) ok = false;
    for (size_t j = 0; j < 3; ++j) {
      double want = g_eye_written[b][12 + j];
      for (size_t i = 0; i < 3; ++i) want += (double(pivots[3 * b + i]) - double(rows[b][i])) * double(head[i * 4 + j]);
      if (!(std::fabs(double(got[12 + j]) - want) <= 1e-5)) ok = false;
      if (got[12 + j] == g_eye_written[b][12 + j]) ok = false;  // it moved
    }
  }
  if (!ok) std::printf("  eye slots not corrected as expected\n");
  return ok;
}
doa4::doa2u::PackageFiles EyePackage(const Scratch& s, const std::string& name, const Hash& h,
                                     const std::array<float, 6>* pivots, int character = 6) {
  doa4::doa2u::PackageFiles p{.name = name, .surface = s.Write(name + "/s.bin", LiveSurface(h))};
  if (pivots) p.eyes = s.Write(name + "/eyes.bin", EyesFile(character, *pivots));
  return p;
}
int Rejected() { return CountLines("DOA2U eyes rejected:"); }

void CaseModelWithoutEyesFileUnchanged() {
  Scratch s("eyes_none");
  const Hash h = BuildResource();
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "plain", h, nullptr)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Bind(kModel);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP,kHolder);
  RunEyeWriter();
  CHECK(Is(g_events, {{"imp sub_8241D7F0", kEyeP}}));
  CHECK(EyesUnchanged());
  CHECK(Rejected() == 0);
  CHECK(CountLines("DOA2U eyes:") == 0);
  CHECK(CountLines("DOA2U neck:") == 0);  // DOA2U fix 4 Task 3: no neck role, no neck line
  if (g_failures) DumpLog();
}

void CaseEyesAppliedToRegisteredInstance() {
  Scratch s("eyes_applied");
  const Hash h = BuildResource();
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", h, &kEyesA)}, &threw);
  CHECK(!threw && r.loaded == 1);
  CHECK(CountExact("INFO DOA2U eyes: eyesA character=6") == 1);
  CHECK(CountExact("INFO DOA2U package loaded: eyesA objects=4 source_chains=0 source_grid_terminals=0 "
                   "source_accessories=0 source_materials=0") == 1);
  Bind(kModel);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP,kHolder);
  // fixture: p != s, rows 17 and 21 differ in all three floats
  CHECK(kEyeP != kEyeS);
  CHECK(kRow17[0] != kRow21[0] && kRow17[1] != kRow21[1] && kRow17[2] != kRow21[2]);
  RunEyeWriter();
  CHECK(EyesCorrected(kEyesA));
  CHECK(Rejected() == 0);
  if (g_failures) DumpLog();
}

void CaseEyesOnPart1Applied() {
  Scratch s("eyes_part1");
  const Hash h = BuildResource(), h2 = BuildResource2();
  CHECK(h != h2);
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "body", h, nullptr), EyePackage(s, "head", h2, &kEyesB)}, &threw);
  CHECK(!threw && r.loaded == 2);
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  CHECK(CountLines("DOA2U surface bound:") == 2);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP,kHolder, kHolder2);
  RunEyeWriter();
  CHECK(EyesCorrected(kEyesB));
  CHECK(Rejected() == 0);
  if (g_failures) DumpLog();
}

void CaseUnregisteredModelUnchanged() {
  Scratch s("eyes_unregistered");
  const Hash h = BuildResource();
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", h, &kEyesA)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Put32(kModel, kResource);  // the model object exists but was never bound
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP,kHolder);
  RunEyeWriter();
  CHECK(EyesUnchanged());
  CHECK(Rejected() == 0);
  if (g_failures) DumpLog();
}

void CaseBothPartsWithEyesUnchangedAndCounted() {
  Scratch s("eyes_both");
  const Hash h = BuildResource(), h2 = BuildResource2();
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "partA", h, &kEyesA), EyePackage(s, "partB", h2, &kEyesB)}, &threw);
  CHECK(!threw && r.loaded == 2);
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP,kHolder, kHolder2);
  RunEyeWriter();
  CHECK(EyesUnchanged());
  CHECK(Rejected() == 1);
  if (g_failures) DumpLog();
}

// Fix round 1 (review M1, ruling Q9.9): the only candidate is owner k = s. An idle owner from an earlier fight that
// still has byte p and a registered eyes model is ignored while the live owner k = s holds a retail (unregistered)
// model. (Replaces two_owners_match_unchanged_and_counted: with one candidate owner, two owners can no longer match.)
void CaseStaleOwnerIgnored() {
  Scratch s("eyes_stale_owner");
  const Hash h = BuildResource();
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", h, &kEyesA)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Bind(kModel);
  SetEyeGuest();
  SetOwner(0, kEyeP, kHolder);  // idle: byte p, registered eyes model
  constexpr uint32_t kHolder3 = 0x00300200;
  uint8_t* base = Guest();
  base[OwnerAt(kEyeS) + eyes::kOwnerPlayer] = uint8_t(kEyeP);  // live owner k = s: byte p, retail model
  Put32(OwnerAt(kEyeS) + eyes::kOwnerHolders, kHolder3);
  Put32(kHolder3, kModel2);
  Put32(kModel2, kResource);  // never bound
  CHECK(kEyeS != 0);
  RunEyeWriter();
  CHECK(EyesUnchanged());
  CHECK(Rejected() == 0);
  if (g_failures) DumpLog();
}

// Owner k = s whose byte is not p (the cross-check): nothing, no failure (the retail case).
void CaseOwnerByteMismatchUnchanged() {
  Scratch s("eyes_byte_mismatch");
  const Hash h = BuildResource();
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", h, &kEyesA)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Bind(kModel);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP + 1, kHolder);
  RunEyeWriter();
  CHECK(EyesUnchanged());
  CHECK(Rejected() == 0);
  if (g_failures) DumpLog();
}

// Review M2 edges of s (< kEyeOwners): s = 3 (owner 3, the last) applied; s = 4 refused and counted, even with a
// registered eyes model on an owner whose byte is p. (Replaces match_on_last_owner_applied: s = 3 is the last owner.)
void CaseSlotEdges() {
  Scratch s("eyes_slot_edges");
  const Hash h = BuildResource();
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", h, &kEyesA)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Bind(kModel);
  const uint32_t last = eyes::kEyeOwners - 1;
  CHECK(last == 3);
  SetEyeGuest(kEyeP, last);
  SetOwner(last, kEyeP, kHolder);
  RunEyeWriter(kEyeP, last);
  CHECK(EyesCorrected(kEyesA));
  CHECK(Rejected() == 0);
  SetEyeGuest(kEyeP, last + 1);  // slot 4's pivot pointer set to the table: only the bound refuses it
  RunEyeWriter(kEyeP, last + 1);
  CHECK(EyesUnchanged());
  CHECK(Rejected() == 1);
  if (g_failures) DumpLog();
}

// Review M2 edges of p (< 4): p = 3 applied, p = 4 refused and counted (owner s with byte p and an eyes model).
void CasePlayerEdges() {
  Scratch s("eyes_player_edges");
  const Hash h = BuildResource();
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", h, &kEyesA)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Bind(kModel);
  SetEyeGuest(3);
  SetOwner(kEyeS, 3, kHolder);
  RunEyeWriter(3);
  CHECK(EyesCorrected(kEyesA, 3));
  CHECK(Rejected() == 0);
  SetEyeGuest(4);
  SetOwner(kEyeS, 4, kHolder);
  RunEyeWriter(4);
  CHECK(EyesUnchanged(4));
  CHECK(Rejected() == 1);
  if (g_failures) DumpLog();
}

// Review M2 edges of the pivot table pointer: inside the image [kImageBegin, kImageEnd - kPivotTableBytes] applied; one
// below the lowest and one above the highest refused and counted.
void CasePivotPointerEdges() {
  Scratch s("eyes_pointer_edges");
  const Hash h = BuildResource();
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", h, &kEyesA)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Bind(kModel);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP, kHolder);
  const uint32_t lowest = eyes::kImageBegin, highest = eyes::kImageEnd - eyes::kPivotTableBytes;
  CHECK(lowest == 0x82000000u && highest == 0x835FFE70u);
  auto run_with = [&](uint32_t table, bool write_rows) {
    Put32(eyes::kPivotPointers + kEyeS * 4, table);
    if (write_rows)
      for (uint32_t j = 0; j < 3; ++j) {
        PutF(table + eyes::kPivotRows[0] + 4 * j, kRow17[j]);
        PutF(table + eyes::kPivotRows[1] + 4 * j, kRow21[j]);
      }
    if (!write_rows) g_eye_writer_table_override = kPivotTable;  // the stand-in reads committed rows
    RunEyeWriter();
    g_eye_writer_table_override = 0;
  };
  run_with(lowest, true);
  CHECK(EyesCorrected(kEyesA));
  run_with(highest, true);
  CHECK(EyesCorrected(kEyesA));
  CHECK(Rejected() == 0);
  run_with(lowest - 1, false);
  CHECK(EyesUnchanged());
  CHECK(Rejected() == 1);
  run_with(highest + 1, false);
  CHECK(EyesUnchanged());
  CHECK(Rejected() == 2);
  if (g_failures) DumpLog();
}

// Review M3: the candidate's `ready` and resource conjuncts. Inside an open binding scope (registered, not ready):
// unchanged; after the scope ends with r3 = 1: applied (positive control). A bound model whose resource word then
// changes: unchanged.
void CaseOpenBindingUnchanged() {
  Scratch s("eyes_open_binding");
  const Hash h = BuildResource();
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", h, &kEyesA)}, &threw);
  CHECK(!threw && r.loaded == 1);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP, kHolder);
  Put32(kModel, kResource);
  {
    PPCContext ctx{};
    doa4::SurfaceBindingScope scope(ctx, Guest(), kModel, kResource);
    RunEyeWriter();
    CHECK(EyesUnchanged());
    ctx.r3.u64 = 1;
  }
  CHECK(CountLines("DOA2U surface bound: model=00200000") == 1);
  RunEyeWriter();
  CHECK(EyesCorrected(kEyesA));
  CHECK(Rejected() == 0);
  if (g_failures) DumpLog();
}

void CaseResourceWordChangedUnchanged() {
  Scratch s("eyes_resource_changed");
  const Hash h = BuildResource();
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", h, &kEyesA)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Bind(kModel);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP, kHolder);
  Put32(kModel, kResource2);  // the model object now names another resource
  RunEyeWriter();
  CHECK(EyesUnchanged());
  CHECK(Rejected() == 0);
  if (g_failures) DumpLog();
}

void CaseWrapperKeepsRegisters() {
  Scratch s("eyes_registers");
  const Hash h = BuildResource();
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", h, &kEyesA)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Bind(kModel);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP,kHolder);
  const PPCContext after = RunEyeWriter();
  CHECK(EyesCorrected(kEyesA));  // positive control: the correction ran after the body
  CHECK(after.r3.u64 == kClobber + 3 && after.r4.u64 == kClobber + 4 && after.r5.u64 == kClobber + 5);
  CHECK(after.lr == 0x8241BBE4);
  if (g_failures) DumpLog();
}

void CaseBadEyesFileRefusesPackage() {
  Scratch s("eyes_bad");
  auto entry = [&](const std::string& name, uint8_t seed, const Bytes& file) {
    doa4::doa2u::PackageFiles p{.name = name, .surface = s.Write(name + "/s.bin", LiveSurface(FixedHash(seed)))};
    p.eyes = s.Write(name + "/eyes.bin", file);
    return p;
  };
  Bytes cut = EyesFile(6, kEyesA), longer = EyesFile(6, kEyesA);
  cut.pop_back();
  longer.push_back(0);
  auto nan = kEyesA, wide = kEyesA;
  nan[4] = std::numeric_limits<float>::quiet_NaN();
  wide[2] = std::nextafter(0.5f, 1.0f);
  auto missing = EyePackage(s, "missing", FixedHash(0x47), nullptr);
  missing.eyes = s.root / "missing" / "no-such-eyes.bin";
  bool threw;
  const auto r = InstallNoThrow({entry("short", 0x41, cut), entry("long", 0x42, longer),
                                 entry("magic", 0x43, EyesFile(6, kEyesA, "D2EYE2")), entry("char", 0x44, EyesFile(25, kEyesA)),
                                 entry("nan", 0x45, EyesFile(6, nan)), entry("wide", 0x46, EyesFile(6, wide)), missing,
                                 entry("good", 0x48, EyesFile(24, kEyesA))},
                                &threw);
  CHECK(!threw);
  CHECK(r.loaded == 1);
  CHECK(r.refused.size() == 7);
  CHECK(RefusedWith(r, "short", "eyes file size is not 31 bytes"));
  CHECK(RefusedWith(r, "long", "oversized eyes file"));
  CHECK(RefusedWith(r, "magic", "eyes file magic is not D2EYE1"));
  CHECK(RefusedWith(r, "char", "eyes file character outside 0..24"));
  CHECK(RefusedWith(r, "nan", "eyes file value not finite"));
  CHECK(RefusedWith(r, "wide", "eyes file value outside -0.5..0.5"));
  CHECK(RefusedWith(r, "missing", "eyes file missing"));
  CHECK(CountExact("INFO DOA2U eyes: good character=24") == 1);
  CHECK(CountLines("DOA2U eyes:") == 1);
  if (g_failures) DumpLog();
}

void CaseSameModelDifferentEyesRefused() {
  Scratch s("eyes_conflict");
  const Hash h = FixedHash(0x51), h2 = FixedHash(0x52);
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "e1", h, &kEyesA), EyePackage(s, "e2", h, &kEyesB),
                                 EyePackage(s, "s1", h2, &kEyesA), EyePackage(s, "s2", h2, &kEyesA)},
                                &threw);
  CHECK(!threw);
  CHECK(r.loaded == 1);  // s1 and s2: one model with equal eyes files is one package
  CHECK(RefusedWith(r, "e1", "different role files"));
  CHECK(RefusedWith(r, "e2", "different role files"));
  CHECK(CountExact("INFO DOA2U eyes: s1, s2 character=6") == 1);
  if (g_failures) DumpLog();
}

void CaseEyesExceptionCaught() {
  Scratch s("eyes_throw");
  const Hash h = BuildResource();
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", h, &kEyesA)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Bind(kModel);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP,kHolder);
  Put32(eyes::kPivotPointers + kEyeS * 4, 0);  // the slot's pivot table pointer is null: the runtime's check throws
  bool escaped = false;
  try {
    RunEyeWriter();
  } catch (...) {
    escaped = true;
  }
  CHECK(!escaped);
  CHECK(EyesUnchanged());
  CHECK(Rejected() == 1);
  if (g_failures) DumpLog();
}

// ---- DOA2U fix 4 Task 3: the `neck` role (D2NECK1) read, checked, compared and logged at load ----------------------
// The file is written here byte by byte (7 magic bytes, the character, three float32 little-endian), never by the
// doa2u_neck code under test.
Bytes NeckFile(int character, float x, float y, float z, const char* magic = "D2NECK1") {
  Bytes b(magic, magic + 7);
  b.push_back(uint8_t(character));
  for (const float f : {x, y, z}) {
    uint8_t w[4];
    std::memcpy(w, &f, 4);  // the host is little-endian (x86-64)
    b.insert(b.end(), w, w + 4);
  }
  return b;
}
doa4::doa2u::PackageFiles NeckPackage(const Scratch& s, const std::string& name, const Hash& h, const Bytes* neck) {
  doa4::doa2u::PackageFiles p{.name = name, .surface = s.Write(name + "/s.bin", LiveSurface(h))};
  if (neck) p.neck = s.Write(name + "/neck.bin", *neck);
  return p;
}

void CaseNeckLoaded() {
  Scratch s("neck_loaded");
  const Hash h = BuildResource();
  const Bytes neck = NeckFile(8, 0.013f, -0.111f, 0.007f);
  CHECK(neck.size() == 20);  // fixture: exactly the D2NECK1 size
  bool threw;
  const auto r = InstallNoThrow({NeckPackage(s, "neckA", h, &neck)}, &threw);
  CHECK(!threw && r.loaded == 1);
  CHECK(r.refused.empty());
  CHECK(CountExact("INFO DOA2U neck: neckA character=8") == 1);
  CHECK(CountLines("DOA2U neck:") == 1);
  CHECK(CountExact("INFO DOA2U package loaded: neckA objects=4 source_chains=0 source_grid_terminals=0 "
                   "source_accessories=0 source_materials=0") == 1);
  if (g_failures) DumpLog();
}

void CaseBadNeckFileRefusesPackage() {
  Scratch s("neck_bad");
  auto entry = [&](const std::string& name, uint8_t seed, const Bytes& file) {
    return NeckPackage(s, name, FixedHash(seed), &file);
  };
  const float nan = std::numeric_limits<float>::quiet_NaN();
  Bytes cut = NeckFile(8, 0.013f, -0.111f, 0.007f), longer = NeckFile(8, 0.013f, -0.111f, 0.007f);
  cut.pop_back();
  longer.push_back(0);
  CHECK(cut.size() == 19 && longer.size() == 21);
  auto missing = NeckPackage(s, "missing", FixedHash(0x67), nullptr);
  missing.neck = s.root / "missing" / "no-such-neck.bin";
  bool threw;
  const auto r = InstallNoThrow({entry("short", 0x61, cut), entry("long", 0x62, longer),
                                 entry("magic", 0x63, NeckFile(8, 0.013f, -0.111f, 0.007f, "D2NECK2")),
                                 entry("char", 0x64, NeckFile(25, 0.013f, -0.111f, 0.007f)),
                                 entry("nan", 0x65, NeckFile(8, 0.013f, nan, 0.007f)),
                                 entry("wide", 0x66, NeckFile(8, 0.013f, -0.111f, std::nextafter(0.5f, 1.0f))), missing,
                                 entry("good", 0x68, NeckFile(24, 0.013f, -0.111f, 0.007f))},
                                &threw);
  CHECK(!threw);
  CHECK(r.loaded == 1);
  CHECK(r.refused.size() == 7);
  CHECK(RefusedWith(r, "short", "neck file size is not 20 bytes"));
  CHECK(RefusedWith(r, "long", "oversized neck file"));
  CHECK(RefusedWith(r, "magic", "neck file magic is not D2NECK1"));
  CHECK(RefusedWith(r, "char", "neck file character outside 0..24"));
  CHECK(RefusedWith(r, "nan", "neck file value not finite"));
  CHECK(RefusedWith(r, "wide", "neck file value outside -0.5..0.5"));
  CHECK(RefusedWith(r, "missing", "neck file missing"));
  CHECK(CountExact("INFO DOA2U neck: good character=24") == 1);
  CHECK(CountLines("DOA2U neck:") == 1);
  if (g_failures) DumpLog();
}

void CaseSameModelDifferentNeckRefused() {
  Scratch s("neck_conflict");
  const Hash h = FixedHash(0x71), h2 = FixedHash(0x72);
  const Bytes a = NeckFile(8, 0.013f, -0.111f, 0.007f), b = NeckFile(8, 0.013f, -0.112f, 0.007f);
  CHECK(a != b);  // fixture: the two rows differ (one float)
  bool threw;
  const auto r = InstallNoThrow({NeckPackage(s, "n1", h, &a), NeckPackage(s, "n2", h, &b),
                                 NeckPackage(s, "s1", h2, &a), NeckPackage(s, "s2", h2, &a)},
                                &threw);
  CHECK(!threw);
  CHECK(r.loaded == 1);  // s1 and s2: one model with equal neck files is one package
  CHECK(r.refused.size() == 2);
  CHECK(RefusedWith(r, "n1", "different role files"));
  CHECK(RefusedWith(r, "n2", "different role files"));
  CHECK(CountExact("INFO DOA2U neck: s1, s2 character=8") == 1);
  CHECK(CountLines("DOA2U neck:") == 1);
  if (g_failures) DumpLog();
}

void CaseEyesAndNeckOnOnePackage() {
  Scratch s("neck_with_eyes");
  const Hash h = BuildResource();
  const Bytes neck = NeckFile(8, 0.013f, -0.111f, 0.007f);
  auto p = EyePackage(s, "both", h, &kEyesA);
  p.neck = s.Write("both/neck.bin", neck);
  bool threw;
  const auto r = InstallNoThrow({p}, &threw);
  CHECK(!threw && r.loaded == 1);
  CHECK(r.refused.empty());
  CHECK(CountExact("INFO DOA2U eyes: both character=6") == 1);
  CHECK(CountExact("INFO DOA2U neck: both character=8") == 1);
  CHECK(CountLines("DOA2U eyes:") == 1);
  CHECK(CountLines("DOA2U neck:") == 1);
  if (g_failures) DumpLog();
}

// ---- DOA2U fix 4 Task 4: the neck draw window (plan P3-P6, rulings R4-R8) ----------------------------------------------
// APPLY = the sub_82354DB0 wrapper (neck_apply, then the generated body), RESTORE = the sub_824F4878 wrapper (the body,
// then neck_restore), both driven through the hooks, so the wrappers are in every case. A case drives its own frames
// first, then plain frames (APPLY then RESTORE) on the same fixture until neck_calls reaches 600, where neck_apply writes
// its one progress line; the counts are read from that line. Expected palettes come from the fixture's own words and
// doa2u_neck::Moved (Task 2's, tested in doa2u_neck_host_test.cpp) on the values the test wrote, never from guest memory
// read back after a call.
// Fixture: palette p = distinct non-zero floats; chest (bone 0) = a (40 + 15p) degree turn about (2, -1, 1) moved by
// (0.05 + 0.1p, 1.2, 0.1); head (bone 1) rows 0-2 a turn, row 3 = h4 . C3x3 + C3 computed here (the guard holds exactly);
// tables T0, T1, T2 inside the image with row 1 = h4 below; row A = (8; 0.013, -0.111, 0.007), row B = (3; 0.021,
// -0.104, -0.009). t = (h2 - h4) . C3x3 (np_runs/d2u2lk/fix4/T4/tmp/fixture_t.py; CheckNeckFixture asserts > 2 mm):
// A on T0, palette 0: (19.7, -12.7, -14.6) mm; B on T1, palette 1: (30.9, 12.0, -9.3) mm; A on T2, palette 1: (22.4,
// -7.1, -20.0) mm; A on T2, palette 0: (19.1, -13.7, -20.0) mm.
// fix 4b A3: a slot moves only when the game itself would fill player p from it (NeckOwner sets that state: ShowFighter),
// and each move is followed by one fill sub_823538E0(p, s), before the generated body (FillStandIn's "fill" event).
namespace neck = doa4::doa2u_neck;

constexpr uint32_t kNeckHolder3 = 0x00300200;  // a retail holder: its model kModel2 (over kResource) is never bound
constexpr uint32_t kNeckTables[3] = {0x82C549F0, 0x82C549F0 + 2 * 0x190, kPivotTable};  // T0, T1, T2
const neck::Vec3 kNeckH4[3] = {{0.0021f, -0.0870f, 0.0152f}, {-0.0034f, -0.0915f, 0.0118f}, {0.0047f, -0.0838f, 0.0189f}};
// Slot s's character byte at literal addresses (0x830ADBE8 + s * 44 + 7, plan P5), never through kSlotCharacters.
constexpr uint32_t kSlotCharacterAt[4] = {0x830ADBEF, 0x830ADC1B, 0x830ADC47, 0x830ADC73};
// The game's own fill gate (A3a) at literal addresses, never through the header's constants. Players 0 and 1: the on and
// slot bytes of their panels (0x83033B40 + p * 156 + 32, + 33). Players 2 and 3: the on, slot and hidden bytes of their
// structs (0x830BCEB0, 0x830BC6C0; + 4, + 8, + 85). The holder words of slot k's part 0 and part 1.
constexpr uint32_t kShownOnAt[4] = {0x83033B60, 0x83033BFC, 0x830BCEB4, 0x830BC6C4};
constexpr uint32_t kShownSlotAt[4] = {0x83033B61, 0x83033BFD, 0x830BCEB8, 0x830BC6C8};
constexpr uint32_t kShownHiddenAt[4] = {0, 0, 0x830BCF05, 0x830BC715};  // 0: a panel has no hidden byte
constexpr uint32_t kTableAt[2][4] = {{0x830B5340, 0x830B5344, 0x830B5348, 0x830B534C},
                                     {0x830B5350, 0x830B5354, 0x830B5358, 0x830B535C}};
// Row 3 of bones 1, 17 and 21, as byte offsets from a palette's base (64 + 48, 1088 + 48, 1344 + 48).
constexpr uint32_t kMovedAt[3] = {112, 1136, 1392};
constexpr uint32_t kPaletteBytes = 2048, kAllPaletteBytes = 4 * 2048;
struct NeckRowSpec {
  int character;
  neck::Vec3 v;
};
const NeckRowSpec kRowA = {8, {0.013f, -0.111f, 0.007f}}, kRowB = {3, {0.021f, -0.104f, -0.009f}};

struct NeckFx {
  uint32_t p = 0, s = 0, table = 0;
  neck::Vec3 h4{};
  eyes::Matrix chest{};
  neck::Words9 pristine{};  // the fixture's own row 3 words of bones 1, 17, 21 (read before any hook call)
};

neck::Words9 Words9At(uint32_t p) {
  uint8_t* base = Guest();
  neck::Words9 w{};
  for (uint32_t b = 0; b < 3; ++b)
    for (uint32_t j = 0; j < 3; ++j) w[3 * b + j] = REX_LOAD_U32(Palette(p) + kMovedAt[b] + 4 * j);
  return w;
}
Bytes Palettes() { return Bytes(Guest() + Palette(0), Guest() + Palette(0) + kAllPaletteBytes); }
// The four palettes `image` with palette p's nine moved words set to w (big-endian, as the guest stores them).
Bytes WithWords(Bytes image, uint32_t p, const neck::Words9& w) {
  for (uint32_t b = 0; b < 3; ++b)
    for (uint32_t j = 0; j < 3; ++j) {
      const uint32_t at = p * kPaletteBytes + kMovedAt[b] + 4 * j, u = w[3 * b + j];
      for (uint32_t i = 0; i < 4; ++i) image[at + i] = uint8_t(u >> (24 - 8 * i));
    }
  return image;
}
// Head row 3 = h4 . C3x3 + C3 (the test's own double sum), plus extra_x on x (case j breaks the guard by 2 mm).
void SetHeadRow3(const NeckFx& fx, float extra_x = 0.0f) {
  for (uint32_t j = 0; j < 3; ++j) {
    double v = fx.chest[12 + j];
    for (uint32_t i = 0; i < 3; ++i) v += double(fx.h4[i]) * double(fx.chest[i * 4 + j]);
    PutF(Palette(fx.p) + eyes::kHeadSlot + 48 + 4 * j, float(v) + (j == 0 ? extra_x : 0.0f));
  }
}
// Slot s: pivot table T<ti> (row 1 = its h4) and the character byte.
void SetNeckSlot(uint32_t s, uint32_t ti, int character) {
  Put32(eyes::kPivotPointers + s * 4, kNeckTables[ti]);
  for (uint32_t j = 0; j < 3; ++j) PutF(kNeckTables[ti] + 16 + 4 * j, kNeckH4[ti][j]);
  Guest()[kSlotCharacterAt[s]] = uint8_t(character);
}
NeckFx NeckGuest(uint32_t p, uint32_t s, uint32_t ti, int character) {
  NeckFx fx;
  fx.p = p;
  fx.s = s;
  fx.table = kNeckTables[ti];
  fx.h4 = kNeckH4[ti];
  const uint32_t palette = Palette(p);
  for (uint32_t k = 0; k < kPaletteBytes / 4; ++k) PutF(palette + 4 * k, 0.375f + 0.01f * float(k) + float(p));
  fx.chest = F(Rot({2, -1, 1}, (40.0 + 15.0 * p) * 3.14159265358979323846 / 180, {0.05 + 0.1 * p, 1.2, 0.1}));
  PutM(palette + neck::kChestSlot, fx.chest);
  PutM(palette + eyes::kHeadSlot, F(Rot({0, 1, 1}, 0.4 + 0.1 * p)));
  SetHeadRow3(fx);
  SetNeckSlot(s, ti, character);
  fx.pristine = Words9At(p);
  return fx;
}
// Fixture preconditions (R8): h2 and h4 differ in all three floats; |t[j]| > 2 mm for every j; the expected words
// differ from the pristine ones in all nine.
void CheckNeckFixture(const NeckFx& fx, const neck::Vec3& h2) {
  for (uint32_t j = 0; j < 3; ++j) {
    double t = 0;
    for (uint32_t i = 0; i < 3; ++i) t += (double(h2[i]) - double(fx.h4[i])) * double(fx.chest[i * 4 + j]);
    CHECK(std::fabs(t) > 0.002);
    CHECK(h2[j] != fx.h4[j]);
  }
  const neck::Words9 want = neck::Moved(fx.pristine, fx.chest, h2, fx.h4);
  for (size_t i = 0; i < 9; ++i) CHECK(want[i] != fx.pristine[i]);
}
// The game shows slot k for player p: p's panel or partner struct on, naming slot k, not hidden.
void ShowFighter(uint32_t p, uint32_t k) {
  Guest()[kShownOnAt[p]] = 1;
  Guest()[kShownSlotAt[p]] = uint8_t(k);
  if (kShownHiddenAt[p]) Guest()[kShownHiddenAt[p]] = 0;
}
// Fixture precondition: the game's gate holds for player p and slot s.
void CheckShown(uint32_t p, uint32_t s) {
  uint8_t* base = Guest();
  CHECK(base[kShownOnAt[p]] != 0);
  CHECK(base[kShownSlotAt[p]] == s);
  CHECK(!kShownHiddenAt[p] || base[kShownHiddenAt[p]] == 0);
  CHECK(REX_LOAD_U32(kTableAt[0][s]) != 0);
}
// Owner k as the game leaves it for player p's fighter in slot k: the owner's byte and holder words, the slot's holder
// words they were copied from, and (p a player, a holder non-null) the fighter shown.
void NeckOwner(uint32_t k, uint32_t p, uint32_t holder0, uint32_t model0, uint32_t holder1 = 0, uint32_t model1 = 0) {
  Guest()[OwnerAt(k) + eyes::kOwnerPlayer] = uint8_t(p);
  Put32(OwnerAt(k) + eyes::kOwnerHolders, holder0);
  Put32(OwnerAt(k) + eyes::kOwnerHolders + 4, holder1);
  Put32(kTableAt[0][k], holder0);
  Put32(kTableAt[1][k], holder1);
  if (p < 4 && (holder0 || holder1)) ShowFighter(p, k);
  if (holder0) Put32(holder0, model0);
  if (holder1) Put32(holder1, model1);
}
doa4::doa2u::PackageFiles NeckEntry(const Scratch& s, const std::string& name, const Hash& h, const NeckRowSpec* row) {
  if (!row) return NeckPackage(s, name, h, nullptr);
  const Bytes file = NeckFile(row->character, row->v[0], row->v[1], row->v[2]);
  return NeckPackage(s, name, h, &file);
}
void InstallNeck(const std::vector<doa4::doa2u::PackageFiles>& entries) {
  bool threw;
  const auto r = InstallNoThrow(entries, &threw);
  CHECK(!threw && r.loaded == int(entries.size()) && r.refused.empty());
}
std::vector<Event> NeckApply() { return Drive(sub_82354DB0, 0x4103, 0x4104, 0x4105); }
std::vector<Event> NeckRestore() { return Drive(sub_824F4878, 0x4203, 0x4204, 0x4205); }
// The fills an APPLY makes, in order.
struct Fill {
  uint32_t p, s;
};
// Exactly these fills, then the generated body, and nothing else.
bool NeckApplied(const std::vector<Event>& e, const std::vector<Fill>& fills) {
  if (e.size() != fills.size() + 1) return false;
  for (size_t i = 0; i < fills.size(); ++i)
    if (e[i].what != "fill" || e[i].a != fills[i].p || e[i].b != fills[i].s || e[i].c != 0) return false;
  return Is({e.back()}, {{"imp sub_82354DB0", 0x4103}});
}
bool NeckRestored(const std::vector<Event>& e) { return Is(e, {{"imp sub_824F4878", 0x4203}}); }
void NeckFrames(int n) {
  for (int i = 0; i < n; ++i) {
    NeckApply();
    NeckRestore();
  }
}
struct NeckCounts {
  uint64_t calls = 600, corrections = 0, model = 0, mix = 0, tworow = 0, table = 0, character = 0, twoslot = 0,
           rewritten = 0, unpaired = 0, stale = 0, idle = 0, holder = 0;
};
// Exactly one progress line, and it is this one (P6's names, in P6's order; A3's two at the end).
void CheckNeckProgress(const NeckCounts& c) {
  const auto n = [](uint64_t v) { return std::to_string(v); };
  const std::string want = "INFO DOA2U neck progress: calls=" + n(c.calls) + " corrections=" + n(c.corrections) +
                           " model=" + n(c.model) + " mix=" + n(c.mix) + " tworow=" + n(c.tworow) + " table=" +
                           n(c.table) + " character=" + n(c.character) + " twoslot=" + n(c.twoslot) + " rewritten=" +
                           n(c.rewritten) + " unpaired=" + n(c.unpaired) + " stale=" + n(c.stale) + " idle=" +
                           n(c.idle) + " holder=" + n(c.holder);
  const int lines = CountLines("DOA2U neck progress:"), exact = CountExact(want);
  if (lines != 1 || exact != 1) std::printf("  expected one line: %s\n", want.c_str());
  CHECK(lines == 1);
  CHECK(exact == 1);
}
int NeckRejected() { return CountLines("DOA2U neck rejected:"); }
void CheckNeckSilent() {
  CHECK(CountLines("DOA2U neck progress:") == 0);
  CHECK(NeckRejected() == 0);
}

// Case (a)'s fixture: package neckA (row A) on kModel, bound; owner 0 = player 0 with part 0 = kHolder; palette 0, slot
// 0's table T0 and character byte 8.
NeckFx NeckSetupA(const Scratch& s) {
  InstallNeck({NeckEntry(s, "neckA", BuildResource(), &kRowA)});
  Bind(kModel);
  const NeckFx fx = NeckGuest(0, 0, 0, kRowA.character);
  NeckOwner(0, 0, kHolder, kModel);
  CheckNeckFixture(fx, kRowA.v);
  return fx;
}
// Case (c)'s fixture: (a)'s, with part 1 = a retail (never bound) model beside the neck package.
void NeckSetupMix(const Scratch& s) {
  NeckSetupA(s);
  NeckOwner(0, 0, kHolder, kModel, kNeckHolder3, kModel2);
  Put32(kModel2, kResource);
}
// A case whose palettes must stay byte-equal through its first frame and the 599 after it, with no fill in any of them.
void CheckNeckUntouched(int frames = 600) {
  const Bytes before = Palettes();
  const int fills = g_fill.calls;
  CHECK(NeckApplied(NeckApply(), {}));
  CHECK(Palettes() == before);
  CHECK(NeckRestored(NeckRestore()));
  CHECK(Palettes() == before);
  NeckFrames(frames - 1);
  CHECK(Palettes() == before);
  CHECK(g_fill.calls == fills);
}
// A case whose palette p moves to Moved(...) on APPLY and back on RESTORE, then frames - 1 plain frames; each APPLY fills
// p's fighter, slot s, once.
void CheckNeckMoved(uint32_t p, uint32_t s, const neck::Words9& want, int frames = 600) {
  const Bytes before = Palettes(), moved = WithWords(before, p, want);
  const int fills = g_fill.calls;
  CHECK(moved != before);
  CHECK(NeckApplied(NeckApply(), {{p, s}}));
  CHECK(Palettes() == moved);
  CHECK(NeckRestored(NeckRestore()));
  CHECK(Palettes() == before);
  NeckFrames(frames - 1);
  CHECK(g_fill.calls == fills + frames);
}

// (a) Neck in slot 0, player 0: after APPLY row 3 of bones 1, 17, 21 of palette 0 == Moved(...) word for word and every
// other byte of the four palettes unchanged; after RESTORE all four byte-equal to before. 600 frames x 1 call.
void CaseNeckSlot0MovedAndRestored() {
  Scratch s("neck_a");
  const NeckFx fx = NeckSetupA(s);
  CheckNeckMoved(0, 0, neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4));
  CheckNeckProgress({.corrections = 600});
  CHECK(NeckRejected() == 0);
  if (g_failures) DumpLog();
}

// (b) Slot 0 (byte 0): part 0 = a registered, ready DOA2U package without a neck file (the v4-library shape); slot 1
// (byte 1): part 0 = an unregistered (retail) model. Nothing moves, nothing is counted, no line in 600 frames.
void CaseNeckNoRoleUntouched() {
  Scratch s("neck_b");
  InstallNeck({NeckEntry(s, "plain", BuildResource(), nullptr)});
  Bind(kModel);
  NeckGuest(0, 0, 0, kRowA.character);
  NeckGuest(1, 1, 1, kRowA.character);
  NeckOwner(0, 0, kHolder, kModel);
  NeckOwner(1, 1, kNeckHolder3, kModel2);
  Put32(kModel2, kResource);  // never bound
  CHECK(doa4::doa2u::Active());
  CHECK(CountLines("DOA2U neck:") == 0);
  CheckShown(0, 0);
  CheckShown(1, 1);
  CheckNeckUntouched();
  CheckNeckSilent();
  if (g_failures) DumpLog();
}

// (c) A retail holder (part 1) beside the neck package (part 0): `mix`, palette unchanged. 600 x 1 call, mix 600.
void CaseNeckRetailBesideIsMix() {
  Scratch s("neck_c");
  NeckSetupMix(s);
  CheckNeckUntouched();
  CheckNeckProgress({.mix = 600});
  if (g_failures) DumpLog();
}

// (d) Two holders with different neck rows (A, B): `tworow`. 600 x 1 call, tworow 600.
void CaseNeckTwoRowsIsTworow() {
  Scratch s("neck_d");
  InstallNeck({NeckEntry(s, "neckA", BuildResource(), &kRowA), NeckEntry(s, "neckB", BuildResource2(), &kRowB)});
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  NeckGuest(0, 0, 0, kRowA.character);
  NeckOwner(0, 0, kHolder, kModel, kHolder2, kModelB);
  CheckNeckUntouched();
  CheckNeckProgress({.tworow = 600});
  if (g_failures) DumpLog();
}

// (e) Ledger S16: two rows that differ only in one value's zero sign (+0.0f vs -0.0f), which Row == calls equal: the
// bit compare makes it `tworow`. 600 x 1 call, tworow 600.
void CaseNeckSignedZeroRowsIsTworow() {
  const NeckRowSpec plus = {8, {0.013f, -0.111f, 0.0f}}, minus = {8, {0.013f, -0.111f, -0.0f}};
  CHECK((neck::Row{8, plus.v} == neck::Row{8, minus.v}));  // fixture: Row == calls them equal ...
  CHECK(std::bit_cast<uint32_t>(plus.v[2]) != std::bit_cast<uint32_t>(minus.v[2]));  // ... the bits differ
  Scratch s("neck_e");
  InstallNeck({NeckEntry(s, "plus", BuildResource(), &plus), NeckEntry(s, "minus", BuildResource2(), &minus)});
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  NeckGuest(0, 0, 0, 8);
  NeckOwner(0, 0, kHolder, kModel, kHolder2, kModelB);
  CheckNeckUntouched();
  CheckNeckProgress({.tworow = 600});
  if (g_failures) DumpLog();
}

// (f) A stale second owner slot (A3a): slots 0 and 1 both name player 0 with the neck package, and player 0's panel names
// slot 0. Slot 0 moves and is filled, slot 1 is idle before it can count toward twoslot (until A3a: `twoslot`, neither
// moved). 300 frames x 2 calls = 600 calls; corrections 300, idle 300, no rejection line.
void CaseNeckStaleSecondSlotIsIdle() {
  Scratch s("neck_f");
  const NeckFx fx = NeckSetupA(s);
  SetNeckSlot(1, 1, kRowA.character);
  NeckOwner(1, 0, kHolder, kModel);
  ShowFighter(0, 0);
  CheckNeckMoved(0, 0, neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4), 300);
  CheckNeckProgress({.corrections = 300, .idle = 300});
  CHECK(NeckRejected() == 0);
  if (g_failures) DumpLog();
}

// (g) Case (a)'s fixture with owner 0's byte = 4: skipped, nothing counted, no line in 600 frames.
void CaseNeckPlayerFourSkipped() {
  Scratch s("neck_g");
  NeckSetupA(s);
  Guest()[OwnerAt(0) + eyes::kOwnerPlayer] = 4;
  CheckShown(0, 0);
  CheckNeckUntouched();
  CheckNeckSilent();
  if (g_failures) DumpLog();
}

// (h) Slot 0's character byte 9 != Row::character 8: `character`. 600 x 1 call.
void CaseNeckCharacterMismatch() {
  Scratch s("neck_h");
  NeckSetupA(s);
  Guest()[kSlotCharacterAt[0]] = 9;
  CHECK(kRowA.character != 9);
  CheckNeckUntouched();
  CheckNeckProgress({.character = 600});
  if (g_failures) DumpLog();
}

// (i) Slot 0's pivot table pointer 0x00640000: outside the image, inside the fake memory's committed low block and clear
// of every fixture address (kStack 0x00608000 and kFakeImage 0x00680000 are the nearest), so a mutant without the check
// reads zeros there (h4 = 0) instead of crashing, and the guard then fails since |h4 . C| > 1 mm for T0's row (`model`
// instead of `table`). 600 x 1 call.
void CaseNeckTableOutsideImage() {
  Scratch s("neck_i");
  const NeckFx fx = NeckSetupA(s);
  for (uint32_t j = 0; j < 3; ++j) {
    double v = 0;
    for (uint32_t i = 0; i < 3; ++i) v += double(fx.h4[i]) * double(fx.chest[i * 4 + j]);
    CHECK(std::fabs(v) > 0.001);
  }
  Put32(eyes::kPivotPointers, 0x00640000);
  CheckNeckUntouched();
  CheckNeckProgress({.table = 600});
  if (g_failures) DumpLog();
}

// (j) Head row 3 off the guard by 2 mm in x: `model`. 600 x 1 call.
void CaseNeckHeadOffGuardIsModel() {
  Scratch s("neck_j");
  const NeckFx fx = NeckSetupA(s);
  SetHeadRow3(fx, 0.002f);
  CheckNeckUntouched();
  CheckNeckProgress({.model = 600});
  if (g_failures) DumpLog();
}

// (k) Two DOA2U slots: slot 0 player 0 (row A, T0) and slot 1 player 1 (row B, T1): each palette moved by its own t,
// both restored. 300 frames x 2 calls = 600 calls, 600 corrections.
void CaseNeckTwoPlayersEachOwnT() {
  Scratch s("neck_k");
  InstallNeck({NeckEntry(s, "neckA", BuildResource(), &kRowA), NeckEntry(s, "neckB", BuildResource2(), &kRowB)});
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  const NeckFx fx0 = NeckGuest(0, 0, 0, kRowA.character), fx1 = NeckGuest(1, 1, 1, kRowB.character);
  NeckOwner(0, 0, kHolder, kModel);
  NeckOwner(1, 1, kHolder2, kModelB);
  CheckNeckFixture(fx0, kRowA.v);
  CheckNeckFixture(fx1, kRowB.v);
  const neck::Words9 w0 = neck::Moved(fx0.pristine, fx0.chest, kRowA.v, fx0.h4);
  const neck::Words9 w1 = neck::Moved(fx1.pristine, fx1.chest, kRowB.v, fx1.h4);
  CHECK(w1 != neck::Moved(fx1.pristine, fx1.chest, kRowA.v, fx0.h4));  // fixture: slot 0's row and table move it otherwise
  const Bytes before = Palettes(), moved = WithWords(WithWords(before, 0, w0), 1, w1);
  CHECK(NeckApplied(NeckApply(), {{0, 0}, {1, 1}}));
  CHECK(Palettes() == moved);
  CHECK(NeckRestored(NeckRestore()));
  CHECK(Palettes() == before);
  NeckFrames(299);
  CheckNeckProgress({.corrections = 600});
  if (g_failures) DumpLog();
}

// (l) Bone 17 rewritten by the fixture between APPLY and RESTORE: bones 1 and 21 restored, 17 keeps the fixture's words.
// 600 x 1 call; rewritten 1 (frame 1 only: later frames move and restore from the rewritten words).
void CaseNeckRewrittenBoneKept() {
  Scratch s("neck_l");
  const NeckFx fx = NeckSetupA(s);
  const Bytes before = Palettes();
  CHECK(NeckApplied(NeckApply(), {{0, 0}}));
  const neck::Vec3 game = {0.61f, -0.72f, 0.83f};
  for (uint32_t j = 0; j < 3; ++j) PutF(Palette(0) + kMovedAt[1] + 4 * j, game[j]);
  CHECK(NeckRestored(NeckRestore()));
  neck::Words9 want = fx.pristine;
  for (uint32_t j = 0; j < 3; ++j) want[3 + j] = std::bit_cast<uint32_t>(game[j]);
  CHECK(Palettes() == WithWords(before, 0, want));
  NeckFrames(599);
  CheckNeckProgress({.corrections = 600, .rewritten = 1});
  if (g_failures) DumpLog();
}

// (m) A lost restore: APPLY, APPLY, then RESTORE. The second APPLY moves from the pristine rows (Moved(pristine), not
// Moved of the moved rows) and counts stale; one RESTORE gives pristine back. 2 + 598 = 600 calls, all corrected. Each of
// the two APPLYs fills once, and both fills see the once-moved palette (A3); neither is idle.
void CaseNeckLostRestoreStale() {
  Scratch s("neck_m");
  const NeckFx fx = NeckSetupA(s);
  const neck::Words9 once = neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4);
  CHECK(neck::Moved(once, fx.chest, kRowA.v, fx.h4) != once);  // fixture: moving twice differs from moving once
  const Bytes before = Palettes(), moved = WithWords(before, 0, once);
  g_fill.record = true;
  CHECK(NeckApplied(NeckApply(), {{0, 0}}));
  CHECK(Palettes() == moved);
  CHECK(NeckApplied(NeckApply(), {{0, 0}}));
  CHECK(Palettes() == moved);
  g_fill.record = false;
  CHECK((g_fill.palettes == std::vector<Bytes>{moved, moved}));
  CHECK(NeckRestored(NeckRestore()));
  CHECK(Palettes() == before);
  NeckFrames(598);
  CheckNeckProgress({.corrections = 600, .stale = 1});
  if (g_failures) DumpLog();
}

// (n), (o): the eye helpers' p = 1, s = 2 (owner 2 byte 1, slot 2's character byte, slot 2's table = kPivotTable as
// SetEyeGuest sets it, row 1 written at kPivotTable + 16), one eyes + neck package (CaseEyesAndNeckOnOnePackage's).
NeckFx NeckEyeSetup(const Scratch& s) {
  auto entry = EyePackage(s, "both", BuildResource(), &kEyesA);
  entry.neck = s.Write("both/neck.bin", NeckFile(kRowA.character, kRowA.v[0], kRowA.v[1], kRowA.v[2]));
  InstallNeck({entry});
  Bind(kModel);
  CHECK(kNeckTables[2] == kPivotTable);
  NeckFx fx = NeckGuest(kEyeP, kEyeS, 2, kRowA.character);
  SetEyeGuest();     // the eye cases' head, eye slots, slot 2's pointer (kPivotTable) and rows 17/21
  SetHeadRow3(fx);   // the head's row 3 back on the guard for T2's row 1
  NeckOwner(kEyeS, kEyeP, kHolder, kModel);
  fx.pristine = Words9At(kEyeP);
  CheckNeckFixture(fx, kRowA.v);
  return fx;
}

// (n) The real order: the eye writer first (inside the pose build), then APPLY: the eye-fixed rows move by t; RESTORE
// gives them back bit for bit. 600 x 1 call.
void CaseNeckAfterEyeWriter() {
  Scratch s("neck_n");
  const NeckFx fx = NeckEyeSetup(s);
  RunEyeWriter();
  CHECK(EyesCorrected(kEyesA));
  const neck::Words9 now = Words9At(kEyeP);  // APPLY's input, read before APPLY
  CheckNeckMoved(kEyeP, kEyeS, neck::Moved(now, fx.chest, kRowA.v, fx.h4), 1);
  CHECK(Words9At(kEyeP) == now);
  NeckFrames(599);
  CheckNeckProgress({.corrections = 600});
  CHECK(Rejected() == 0);
  if (g_failures) DumpLog();
}

// (o) A writer inside the window: APPLY, the eye writer, RESTORE. Bone 1 restored; bones 17/21 keep the eye writer's
// words (read right after the eye call, before RESTORE): rewritten 2, the tripwire Task 7 reads. 600 x 1 call.
void CaseNeckEyeWriterInsideWindow() {
  Scratch s("neck_o");
  const NeckFx fx = NeckEyeSetup(s);
  CHECK(NeckApplied(NeckApply(), {{kEyeP, kEyeS}}));
  RunEyeWriter();
  const neck::Words9 eyed = Words9At(kEyeP);
  const Bytes after_eye = Palettes();
  for (size_t i = 3; i < 9; ++i) CHECK(eyed[i] != fx.pristine[i]);  // fixture: the writer did write both eyes
  CHECK(NeckRestored(NeckRestore()));
  neck::Words9 want = eyed;
  for (size_t i = 0; i < 3; ++i) want[i] = fx.pristine[i];
  CHECK(Palettes() == WithWords(after_eye, kEyeP, want));
  NeckFrames(599);
  CheckNeckProgress({.corrections = 600, .rewritten = 2});
  if (g_failures) DumpLog();
}

// (p) (A1r I3) Slots 2 and 3 with owner byte 0 and null holders beside the DOA2U slot 0 (player 0): slot 0 moves,
// twoslot 0. 600 x 1 call.
void CaseNeckIdleSlotsNoTwoslot() {
  Scratch s("neck_p");
  const NeckFx fx = NeckSetupA(s);
  NeckOwner(2, 0, 0, 0);
  NeckOwner(3, 0, 0, 0);
  CheckShown(0, 0);  // fixture: an owner with null holders is not shown, so the panel still names slot 0
  CheckNeckMoved(0, 0, neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4));
  CheckNeckProgress({.corrections = 600});
  if (g_failures) DumpLog();
}

// (q) (A1r I3, changed by A3a) Slot 2 with byte 0 and a registered DOA2U holder (a stale owner) beside a retail slot 0
// (byte 0), which is the slot player 0's panel names: slot 2 is idle, nothing moves, nothing is filled. 600 x 1 call.
// (Before the game's own gate joined the decision, slot 2 moved palette 0 by its own table T2: the head of a fighter the
// game was not showing.) Control: the panel names slot 2 for one more frame: palette 0 moves and slot 2 is filled.
void CaseNeckStaleOwner() {
  Scratch s("neck_q");
  InstallNeck({NeckEntry(s, "neckA", BuildResource(), &kRowA)});
  Bind(kModel);
  const NeckFx fx = NeckGuest(0, 2, 2, kRowA.character);
  NeckOwner(0, 0, kNeckHolder3, kModel2);
  Put32(kModel2, kResource);  // live slot 0: retail, never bound
  NeckOwner(2, 0, kHolder, kModel);
  CheckNeckFixture(fx, kRowA.v);
  CheckShown(0, 2);
  Guest()[kShownSlotAt[0]] = 0;  // 0x83033B61: the game shows slot 0
  CheckShown(0, 0);
  CheckNeckUntouched();
  CheckNeckProgress({.idle = 600});
  CHECK(NeckRejected() == 0);
  Guest()[kShownSlotAt[0]] = 2;
  CheckNeckMoved(0, 2, neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4), 1);
  if (g_failures) DumpLog();
}

// (r) DOA4_DOA2U_NECK_OFF=1 (set before InstallPackages in this process): case (a)'s fixture untouched, the load line
// still written, the hooks still set, no progress or rejection line.
void CaseNeckOffSwitch() {
#if defined(_WIN32)
  CHECK(_putenv_s("DOA4_DOA2U_NECK_OFF", "1") == 0);
#else
  CHECK(setenv("DOA4_DOA2U_NECK_OFF", "1", 1) == 0);
#endif
  Scratch s("neck_r");
  NeckSetupA(s);
  CHECK(CountExact("INFO DOA2U neck: neckA character=8") == 1);
  CHECK(doa4::source_neck_apply_hook != nullptr && doa4::source_neck_restore_hook != nullptr);
  CheckShown(0, 0);
  CheckNeckUntouched();
  CheckNeckSilent();
  if (g_failures) DumpLog();
}

// (s) The rejection-line budget: case (c)'s fixture over 600 frames logs exactly 3 rejection lines.
void CaseNeckRejectionBudget() {
  Scratch s("neck_s");
  NeckSetupMix(s);
  NeckFrames(600);
  CHECK(CountExact("ERROR DOA2U neck rejected: mix player=0 slot=0") == 3);
  CHECK(NeckRejected() == 3);
  if (g_failures) DumpLog();
}

// (t) Part 0 = the neck package, part 1 = a registered, ready DOA2U package without a neck file (kModelB over
// kResource2): moved exactly as (a), mix 0. 600 x 1 call.
void CaseNeckNecklessPart1NotMix() {
  Scratch s("neck_t");
  InstallNeck({NeckEntry(s, "neckA", BuildResource(), &kRowA), NeckEntry(s, "plain", BuildResource2(), nullptr)});
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  const NeckFx fx = NeckGuest(0, 0, 0, kRowA.character);
  NeckOwner(0, 0, kHolder, kModel, kHolder2, kModelB);
  CheckNeckFixture(fx, kRowA.v);
  CheckNeckMoved(0, 0, neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4));
  CheckNeckProgress({.corrections = 600});
  if (g_failures) DumpLog();
}

// (u) The last slot and the last player (TDX T1.11 / #1047: the loop bounds s < 4 and p < 4 are pinned only by a fixture
// whose last element is the one that acts): slot 3 names player 3 with the neck package (table T2, character 8): palette
// 3 moved by its own t (A on T2, palette 3: (26.3, 5.8, -14.9) mm) and restored. 600 x 1 call.
void CaseNeckLastSlotLastPlayer() {
  Scratch s("neck_u");
  InstallNeck({NeckEntry(s, "neckA", BuildResource(), &kRowA)});
  Bind(kModel);
  const NeckFx fx = NeckGuest(3, 3, 2, kRowA.character);
  NeckOwner(3, 3, kHolder, kModel);
  CheckNeckFixture(fx, kRowA.v);
  CheckNeckMoved(3, 3, neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4));
  CheckNeckProgress({.corrections = 600});
  if (g_failures) DumpLog();
}

// ---- Task 4 fix round 1 (review M1-M4) ----

// (v) Review M1: the progress line is written when neck_calls CROSSES a multiple of 600 (old / 600 != new / 600), not
// only when it lands on one. (k)'s fixture with slot 1's owner byte = 4 for the first frame only: frame 1 = 1 call (slot
// 0), frames 2.. = 2 calls, so after frame f neck_calls = 1 + 2 (f - 1) = 2f - 1: 599 after frame 300 (no line yet), 601
// after frame 301 (one line, calls=601 and corrections=601: every call moved). A count that lands on 600 never happens.
void CaseNeckProgressCrossesWithoutLanding() {
  Scratch s("neck_v");
  InstallNeck({NeckEntry(s, "neckA", BuildResource(), &kRowA), NeckEntry(s, "neckB", BuildResource2(), &kRowB)});
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  NeckGuest(0, 0, 0, kRowA.character);
  NeckGuest(1, 1, 1, kRowB.character);
  NeckOwner(0, 0, kHolder, kModel);
  NeckOwner(1, 4, kHolder2, kModelB);  // frame 1: slot 1 skipped (byte 4)
  NeckFrames(1);
  Guest()[OwnerAt(1) + eyes::kOwnerPlayer] = 1;  // frames 2..: slot 1 names player 1
  ShowFighter(1, 1);
  NeckFrames(299);
  CHECK(CountLines("DOA2U neck progress:") == 0);  // 599 calls after frame 300
  NeckFrames(1);
  CheckNeckProgress({.calls = 601, .corrections = 601});
  if (g_failures) DumpLog();
}

// (w) Review M2, as A3a leaves it: case (c)'s mix slot 0 (player 0) beside a clean candidate slot 1 naming player 0 (table
// T1, character 8; A on T1, palette 0: t = (22.6, -10.0, -7.8) mm), and player 0's panel names slot 1: slot 0 is idle
// before its mix test, slot 1 moves palette 0 and is filled; per frame 2 calls, idle 1, mix 0, twoslot 0, 1 correction:
// 300 frames give calls 600, idle 300, corrections 300.
void CaseNeckMixBesideCandidateNoTwoslot() {
  Scratch s("neck_w");
  NeckSetupMix(s);
  const NeckFx fx = NeckGuest(0, 1, 1, kRowA.character);  // palette 0 again, head row 3 on T1's guard, slot 1's table
  NeckOwner(1, 0, kHolder, kModel);
  CheckNeckFixture(fx, kRowA.v);
  CheckShown(0, 1);
  CheckNeckMoved(0, 1, neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4), 300);
  CheckNeckProgress({.corrections = 300, .idle = 300});
  if (g_failures) DumpLog();
}

// (x) Review M3: tworow is checked before character. (d)'s fixture with slot 0's character byte = 3 (row B's; row A
// in part 0 is 8), so both fail: tworow 600, character 0. 600 x 1 call.
void CaseNeckTworowBeforeCharacter() {
  Scratch s("neck_x");
  InstallNeck({NeckEntry(s, "neckA", BuildResource(), &kRowA), NeckEntry(s, "neckB", BuildResource2(), &kRowB)});
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  NeckGuest(0, 0, 0, kRowB.character);
  NeckOwner(0, 0, kHolder, kModel, kHolder2, kModelB);
  CHECK(kRowA.character != kRowB.character);
  CheckNeckUntouched();
  CheckNeckProgress({.tworow = 600});
  CHECK(CountExact("ERROR DOA2U neck rejected: tworow player=0 slot=0") == 3);
  if (g_failures) DumpLog();
}

// (y) Review M3: character is checked before table. (h)'s fixture (character byte 9) with the pivot table pointer also
// outside the image (0x00640000, as (i)): character 600, table 0. 600 x 1 call.
void CaseNeckCharacterBeforeTable() {
  Scratch s("neck_y");
  NeckSetupA(s);
  Guest()[kSlotCharacterAt[0]] = 9;
  Put32(eyes::kPivotPointers, 0x00640000);
  CheckNeckUntouched();
  CheckNeckProgress({.character = 600});
  CHECK(CountExact("ERROR DOA2U neck rejected: character player=0 slot=0") == 3);
  if (g_failures) DumpLog();
}

// (z0), (z1) Review M4: the switch is off only for exactly "1"; "0" and "10" leave the window on: case (a)'s fixture
// moved and restored, corrections 600. ("10" separates exact "1" from a first-character test.)
void NeckOffValueIsOn(const char* value, const char* scratch) {
#if defined(_WIN32)
  CHECK(_putenv_s("DOA4_DOA2U_NECK_OFF", value) == 0);
#else
  CHECK(setenv("DOA4_DOA2U_NECK_OFF", value, 1) == 0);
#endif
  Scratch s(scratch);
  const NeckFx fx = NeckSetupA(s);
  CheckNeckMoved(0, 0, neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4));
  CheckNeckProgress({.corrections = 600});
  if (g_failures) DumpLog();
}
void CaseNeckOffValueZeroIsOn() { NeckOffValueIsOn("0", "neck_z0"); }
void CaseNeckOffValueTenIsOn() { NeckOffValueIsOn("10", "neck_z1"); }

// ---- DOA2U fix 4b Task 6 (A3, A3a): the game's fill runs again after the move, behind the game's own gate -------------
// Fixtures: the neck cases' own. Counts per 600 frames come from the progress line, fills from g_fill.calls.

// The order: the move, the fill (which sees the moved palette), the generated body. 600 frames = 600 fills.
void CaseNeckFillAfterMoveBeforeBody() {
  Scratch s("neck_fill_order");
  const NeckFx fx = NeckSetupA(s);
  const Bytes before = Palettes(), moved = WithWords(before, 0, neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4));
  CHECK(moved != before);
  g_fill.record = true;
  CHECK(NeckApplied(NeckApply(), {{0, 0}}));
  g_fill.record = false;
  CHECK(g_fill.palettes == std::vector<Bytes>{moved});
  CHECK(Palettes() == moved);
  CHECK(NeckRestored(NeckRestore()));
  CHECK(Palettes() == before);
  NeckFrames(599);
  CHECK(g_fill.calls == 600);
  CheckNeckProgress({.corrections = 600});
  CHECK(NeckRejected() == 0);
  if (g_failures) DumpLog();
}

// r4 is the owner slot, not the player: owner slot 2 names player 1 (table T2).
void CaseNeckFillSlotIsNotPlayer() {
  Scratch s("neck_fill_slot");
  InstallNeck({NeckEntry(s, "neckA", BuildResource(), &kRowA)});
  Bind(kModel);
  const NeckFx fx = NeckGuest(1, 2, 2, kRowA.character);
  NeckOwner(2, 1, kHolder, kModel);
  CheckNeckFixture(fx, kRowA.v);
  CheckNeckMoved(1, 2, neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4));
  CheckNeckProgress({.corrections = 600});
  if (g_failures) DumpLog();
}

// Player 2 (slot 1, row B, table T1): its gate is the struct 0x830BCEB0. Player 3's struct holds the off values.
NeckFx NeckSetupPartner(const Scratch& s) {
  InstallNeck({NeckEntry(s, "neckB", BuildResource(), &kRowB)});
  Bind(kModel);
  const NeckFx fx = NeckGuest(2, 1, 1, kRowB.character);
  NeckOwner(1, 2, kHolder, kModel);
  CheckNeckFixture(fx, kRowB.v);
  return fx;
}
void SetPartnerOff(uint32_t p, uint32_t slot) {
  Guest()[kShownOnAt[p]] = 0;
  Guest()[kShownSlotAt[p]] = uint8_t(slot);
  Guest()[kShownHiddenAt[p]] = 1;
}
void CaseNeckFillPartnerEven() {
  Scratch s("neck_fill_even");
  const NeckFx fx = NeckSetupPartner(s);
  SetPartnerOff(3, 0);
  CheckNeckMoved(2, 1, neck::Moved(fx.pristine, fx.chest, kRowB.v, fx.h4));
  CheckNeckProgress({.corrections = 600});
  if (g_failures) DumpLog();
}
// Player 3 (slot 3, row A, table T2, as (u)): the struct 0x830BC6C0; player 2's holds the off values.
void CaseNeckFillPartnerOdd() {
  Scratch s("neck_fill_odd");
  InstallNeck({NeckEntry(s, "neckA", BuildResource(), &kRowA)});
  Bind(kModel);
  const NeckFx fx = NeckGuest(3, 3, 2, kRowA.character);
  NeckOwner(3, 3, kHolder, kModel);
  CheckNeckFixture(fx, kRowA.v);
  SetPartnerOff(2, 0);
  CheckNeckMoved(3, 3, neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4));
  CheckNeckProgress({.corrections = 600});
  if (g_failures) DumpLog();
}

// Distinct values in the 41 draw-state globals (the last is the byte).
FillGlobals DistinctFillGlobals() {
  FillGlobals d{};
  for (uint32_t i = 0; i < 40; ++i) d[i] = 0x51000000u + i * 0x00010203u;
  d[40] = 0x5A;
  return d;
}

// (k)'s two players: both palettes are moved before the first fill; each fill is its own (p, s), and the second one sees
// the globals as they were before the first (which overwrote them all), as does the body.
void CaseNeckFillTwoPlayers() {
  Scratch s("neck_fill_two");
  InstallNeck({NeckEntry(s, "neckA", BuildResource(), &kRowA), NeckEntry(s, "neckB", BuildResource2(), &kRowB)});
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  const NeckFx fx0 = NeckGuest(0, 0, 0, kRowA.character), fx1 = NeckGuest(1, 1, 1, kRowB.character);
  NeckOwner(0, 0, kHolder, kModel);
  NeckOwner(1, 1, kHolder2, kModelB);
  CheckNeckFixture(fx0, kRowA.v);
  CheckNeckFixture(fx1, kRowB.v);
  const Bytes before = Palettes(),
              moved = WithWords(WithWords(before, 0, neck::Moved(fx0.pristine, fx0.chest, kRowA.v, fx0.h4)), 1,
                                neck::Moved(fx1.pristine, fx1.chest, kRowB.v, fx1.h4));
  const FillGlobals want = DistinctFillGlobals();
  PutFillGlobals(want);
  g_fill.record = g_fill.clobber = true;
  CHECK(NeckApplied(NeckApply(), {{0, 0}, {1, 1}}));
  g_fill.record = g_fill.clobber = false;
  CHECK((g_fill.palettes == std::vector<Bytes>{moved, moved}));
  CHECK((g_fill.states == std::vector<FillGlobals>{want, want}));
  CHECK(GetFillGlobals() == want);
  CHECK(NeckRestored(NeckRestore()));
  CHECK(Palettes() == before);
  NeckFrames(299);
  CHECK(g_fill.calls == 600);
  CheckNeckProgress({.corrections = 600});
  if (g_failures) DumpLog();
}

// The fills come in slot order, not player order (not in the plan's list): slot 0 names player 1, slot 1 names player 0.
void CaseNeckFillInSlotOrder() {
  Scratch s("neck_fill_slot_order");
  InstallNeck({NeckEntry(s, "neckA", BuildResource(), &kRowA), NeckEntry(s, "neckB", BuildResource2(), &kRowB)});
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  const NeckFx fx1 = NeckGuest(1, 0, 0, kRowA.character), fx0 = NeckGuest(0, 1, 1, kRowB.character);
  NeckOwner(0, 1, kHolder, kModel);
  NeckOwner(1, 0, kHolder2, kModelB);
  CheckNeckFixture(fx1, kRowA.v);
  CheckNeckFixture(fx0, kRowB.v);
  CHECK(NeckApplied(NeckApply(), {{1, 0}, {0, 1}}));
  CHECK(NeckRestored(NeckRestore()));
  if (g_failures) DumpLog();
}

// The hook called directly, on a context with a value of its own in every register and a host csr of its own (round
// toward zero): the fill, which changes all of them, leaves none changed. The low 6 bits of the host csr are sticky
// status, set by neck_apply's own float work, so they are masked off. r1 at the fill is the caller's.
void CaseNeckFillRestoresGlobalsAndContext() {
  Scratch s("neck_fill_restores");
  NeckSetupA(s);
  const FillGlobals want = DistinctFillGlobals();
  PutFillGlobals(want);
  PPCContext ctx{};
  uint64_t v = 0x1100000000000000ull;
  for (auto* r : ContextRegisters(ctx)) r->u64 = v += 0x0001000100010001ull;
  ctx.r1.u64 = kStack;
  ctx.lr = 0x82345678;
  ctx.fpscr.csr = 0x1FA0;
  uint32_t field = 0;
  for (auto* f : ContextFields(ctx)) f->SetRaw(++field);
  PPCContext before = ctx;
  g_fill.record = g_fill.clobber = true;
  g_events.clear();
  constexpr uint32_t kOwnCsr = 0x1F80 | 0x6000, kStatus = 0x3F;
  CHECK(kOwnCsr != kFillHostCsr);
  const uint32_t host = _mm_getcsr();
  _mm_setcsr(kOwnCsr);
  doa4::source_neck_apply_hook(ctx, Guest());
  const uint32_t after = _mm_getcsr();
  _mm_setcsr(host);
  CHECK(Is(g_events, {{"fill", 0, 0}}));
  CHECK(g_fill.r1 == std::vector<uint64_t>{kStack});
  CHECK((after & ~kStatus) == kOwnCsr);
  CHECK(GetFillGlobals() == want);
  const auto now = ContextRegisters(ctx), then = ContextRegisters(before);
  for (size_t i = 0; i < now.size(); ++i) CHECK(now[i]->u64 == then[i]->u64);
  const auto now_fields = ContextFields(ctx), then_fields = ContextFields(before);
  for (size_t i = 0; i < now_fields.size(); ++i) CHECK(now_fields[i]->GetRaw() == then_fields[i]->GetRaw());
  CHECK(ctx.lr == before.lr);
  CHECK(ctx.fpscr.csr == before.fpscr.csr);
  if (g_failures) DumpLog();
}

// No lock of ours is held across the fill: another thread runs RESTORE (the four neck mutexes) and a destroy
// (registry_mutex) while the fill runs, and comes back within 2 s. RESTORE closes the window, so palettes are not checked.
void CaseNeckFillHoldsNoLock() {
  Scratch s("neck_fill_no_lock");
  NeckSetupA(s);
  bool came_back = false;
  g_fill.inside = [&] {
    std::mutex mu;
    std::condition_variable cv;
    bool done = false;
    std::thread other([&] {
      PPCContext own{};
      doa4::source_neck_restore_hook(own, Guest());
      doa4::surface_destroy_hook(0);
      std::lock_guard lock(mu);
      done = true;
      cv.notify_one();
    });
    {
      std::unique_lock lock(mu);
      if (!cv.wait_for(lock, std::chrono::seconds(2), [&] { return done; })) {
        std::printf("FAIL: a neck mutex or registry_mutex is held across the fill\n");
        std::fflush(stdout);
        std::_Exit(4);
      }
    }
    other.join();
    came_back = true;
  };
  CHECK(NeckApplied(NeckApply(), {{0, 0}}));
  CHECK(came_back);
  g_fill.inside = nullptr;
  if (g_failures) DumpLog();
}

// The idle cases: after one fault in the game's gate nothing moves and nothing is filled for 600 frames; each is a call
// counted `idle`, never a rejection.
void CheckNeckIdle() {
  CheckNeckUntouched();
  CheckNeckProgress({.idle = 600});
  CHECK(NeckRejected() == 0);
  if (g_failures) DumpLog();
}
void CaseNeckIdlePanelOff() {
  Scratch s("neck_idle_panel_off");
  NeckSetupA(s);
  CheckShown(0, 0);
  Guest()[kShownOnAt[0]] = 0;
  CheckNeckIdle();
}
// R18: the other slot's part 0 word is non-zero, so the slot compare decides, not the table word.
void CaseNeckIdlePanelOtherSlot() {
  Scratch s("neck_idle_panel_other");
  NeckSetupA(s);
  Put32(kTableAt[0][1], kHolder2);
  CheckShown(0, 0);
  Guest()[kShownSlotAt[0]] = 1;
  CheckShown(0, 1);
  CheckNeckIdle();
}
void CaseNeckIdlePartnerOff() {
  Scratch s("neck_idle_partner_off");
  NeckSetupPartner(s);
  CheckShown(2, 1);
  Guest()[kShownOnAt[2]] = 0;
  CheckNeckIdle();
}
void CaseNeckIdlePartnerHidden() {
  Scratch s("neck_idle_partner_hidden");
  NeckSetupPartner(s);
  CheckShown(2, 1);
  Guest()[kShownHiddenAt[2]] = 1;
  CheckNeckIdle();
}
void CaseNeckIdlePartnerOtherSlot() {
  Scratch s("neck_idle_partner_other");
  NeckSetupPartner(s);
  Put32(kTableAt[0][3], kHolder2);
  CheckShown(2, 1);
  Guest()[kShownSlotAt[2]] = 3;
  CheckShown(2, 3);
  CheckNeckIdle();
}
// The slot's part 0 holder word is zero: the game skips the fill (and draws nothing). The neck package is in part 1 and the
// owner's part 0 is null with it, so the owner's words and the table's agree and only the gate's table word decides.
void CaseNeckIdleSlotHolderZero() {
  Scratch s("neck_idle_holder_zero");
  InstallNeck({NeckEntry(s, "neckA", BuildResource(), &kRowA), NeckEntry(s, "plain", BuildResource2(), nullptr)});
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  NeckGuest(0, 0, 0, kRowA.character);
  NeckOwner(0, 0, kHolder2, kModelB, kHolder, kModel);
  CheckShown(0, 0);
  NeckOwner(0, 0, 0, 0, kHolder, kModel);  // the table word and the owner's part 0, both now 0
  CHECK(Guest()[kShownOnAt[0]] != 0 && Guest()[kShownSlotAt[0]] == 0);
  CheckNeckIdle();
}

// The holder cases: a holder word the fill would use is not the owner's (a model just swapped): no move, no fill, counted
// `holder`, never a rejection.
void CheckNeckHolder() {
  CheckNeckUntouched();
  CheckNeckProgress({.holder = 600});
  CHECK(NeckRejected() == 0);
  if (g_failures) DumpLog();
}
void CaseNeckHolderPart0Differs() {
  Scratch s("neck_holder_0");
  NeckSetupA(s);
  Put32(kTableAt[0][0], kHolder2);
  CheckShown(0, 0);
  CheckNeckHolder();
}
// (t)'s fixture: neck package in part 0, a DOA2U package without a neck in part 1.
void NeckSetupTwoParts(const Scratch& s) {
  InstallNeck({NeckEntry(s, "neckA", BuildResource(), &kRowA), NeckEntry(s, "plain", BuildResource2(), nullptr)});
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  NeckGuest(0, 0, 0, kRowA.character);
  NeckOwner(0, 0, kHolder, kModel, kHolder2, kModelB);
}
void CaseNeckHolderPart1Differs() {
  Scratch s("neck_holder_1");
  NeckSetupTwoParts(s);
  Put32(kTableAt[1][0], kNeckHolder3);
  CheckShown(0, 0);
  CheckNeckHolder();
}
void CaseNeckHolderPart1OnlyInTable() {
  Scratch s("neck_holder_1_table");
  NeckSetupA(s);
  Put32(kTableAt[1][0], kHolder2);
  CheckShown(0, 0);
  CheckNeckHolder();
}
// The other direction (not in the plan's list): the owner still names a part 1 the table no longer holds.
void CaseNeckHolderPart1OnlyInOwner() {
  Scratch s("neck_holder_1_owner");
  NeckSetupTwoParts(s);
  Put32(kTableAt[1][0], 0);
  CheckShown(0, 0);
  CheckNeckHolder();
}

// The order of the tests: idle, then mix ... model, then holder.
void CaseNeckIdleBeforeModel() {
  Scratch s("neck_idle_model");
  const NeckFx fx = NeckSetupA(s);
  SetHeadRow3(fx, 0.002f);  // (j)'s fault
  CheckShown(0, 0);
  Guest()[kShownOnAt[0]] = 0;
  CheckNeckIdle();
}
void CaseNeckIdleBeforeMix() {
  Scratch s("neck_idle_mix");
  NeckSetupMix(s);
  CheckShown(0, 0);
  Guest()[kShownOnAt[0]] = 0;
  CheckNeckIdle();
}
void CaseNeckModelBeforeHolder() {
  Scratch s("neck_model_holder");
  const NeckFx fx = NeckSetupA(s);
  SetHeadRow3(fx, 0.002f);
  Put32(kTableAt[0][0], kHolder2);
  CheckShown(0, 0);
  CheckNeckUntouched();
  CheckNeckProgress({.model = 600});
  CHECK(CountExact("ERROR DOA2U neck rejected: model player=0 slot=0") == 3);
  if (g_failures) DumpLog();
}

// A retail fighter (player 1, slot 1, never bound) beside the DOA2U one: one fill a frame, player 0's.
void CaseNeckFillNotForRetail() {
  Scratch s("neck_fill_retail");
  const NeckFx fx = NeckSetupA(s);
  NeckGuest(1, 1, 1, kRowA.character);
  NeckOwner(1, 1, kNeckHolder3, kModel2);
  Put32(kModel2, kResource);  // never bound
  CheckShown(1, 1);
  CheckNeckMoved(0, 0, neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4));
  CheckNeckProgress({.corrections = 600});
  if (g_failures) DumpLog();
}

// ---- DOA2U fix 4b Task 2: draw()'s attachment guard compares head and eye objects with the window's saved rows ------
// Between APPLY and RESTORE the bank draw() reads is the moved palette. `composed` is refilled after APPLY, in a fight
// (A3's fill) and in the select box, so the live frame is the usual one; a draw the fill did not reach still carries the
// pristine frame, so for draw bones 1, 17 and 21 the guard accepts either of two whole frames: the one whose row 3 comes
// from Window::GuardRow, and the live one. These cases (whose fill stand-in refills nothing) call the real hook
// (ctx, base, target, composed) and read the verdict from the one `surface draw rejected` line each draw adds: REFUSED
// = the guard's text; PASSED = the next stop after it (sub_82377B18's stand-in leaves r3 = the table, never 1).
// Fixture: the neck cases' own, with the palette where the game has it, a turned root at 0x83031300 + p * 64, bones 1,
// 17, 21 and the chest affine with their own row 3, and a package whose four rigid objects name draw bones 1, 17, 21
// and 0 (bone1 = the draw bone, bone2 = the chest). PRISTINE(b) / MOVED(b) = root . palette bone b before / after
// APPLY, stored as floats at `composed`. draw() logs 3 failures per bound instance: at most 3 draws an instance a case.
namespace surf = doa4::doa2u;

constexpr uint32_t kComposed = 0x00540000;  // the game's cached product of the object drawn
constexpr uint32_t kBankCopy = 0x00560000;  // a palette copy that is not palette `actor`
constexpr uint32_t kDrawRoots = 0x83031300;
struct DrawRow {
  uint32_t target, draw_bone;
};
constexpr DrawRow kHeadObject = {10, 1}, kEye17Object = {11, 17}, kEye21Object = {12, 21}, kChestObject = {13, 0};
constexpr DrawRow kDrawRows[4] = {kHeadObject, kEye17Object, kEye21Object, kChestObject};
const std::string kRefused = "actual object attachment differs from declared source draw frame";
const std::string kPassed = "source object requires exactly one dynamic stream";

// LiveSurface's layout with each object's own draw bone, bone1 = that draw bone and bone2 = the chest (R13).
Bytes DrawSurface(const Hash& hash) {
  constexpr uint32_t kVertices = 3;
  Bytes payload;
  Magic(payload, "D2SURF1\0");
  Le32(payload, 4);
  for (uint32_t i = 0; i < 4; ++i) {
    for (uint32_t w : {i + 1, kDrawRows[i].draw_bone, 0u, 0u, kVertices, 0u}) Le32(payload, w);
    for (int k = 0; k < 30; ++k) F32(payload, 0.0f);
    for (uint32_t v = 0; v < kVertices; ++v)
      for (float f : {float(v), 0.0f, 0.0f, 0.0f, 0.0f, 1.0f}) F32(payload, f);
  }
  Bytes b;
  Magic(b, "D2LIVE2\0");
  Le32(b, kModelBytes);
  Append(b, hash);
  Le32(b, 4);
  Le32(b, uint32_t(payload.size()));
  for (uint32_t i = 0; i < 4; ++i)
    for (uint32_t w : {i + 1, kDrawRows[i].target, kDrawRows[i].draw_bone, kVertices, 0u}) Le32(b, w);
  Append(b, payload);
  return b;
}
doa4::doa2u::PackageFiles DrawEntry(const Scratch& s, const std::string& name, const Hash& h, const NeckRowSpec& row) {
  doa4::doa2u::PackageFiles p{.name = name, .surface = s.Write(name + "/s.bin", DrawSurface(h))};
  p.neck = s.Write(name + "/neck.bin", NeckFile(row.character, row.v[0], row.v[1], row.v[2]));
  return p;
}
uint32_t DrawRoot(uint32_t p) { return kDrawRoots + p * 64; }
surf::Matrix DrawMatrix(uint32_t address) {
  surf::Matrix m{};
  for (uint32_t k = 0; k < 16; ++k) m[k] = GetF(address + 4 * k);
  return m;
}
// root p . palette p's bone, from the words in guest memory now.
surf::Matrix DrawFrame(uint32_t p, uint32_t bone) {
  return surf::Multiply(DrawMatrix(DrawRoot(p)), DrawMatrix(Palette(p) + bone * 64));
}
double FrameGap(const surf::Matrix& a, const surf::Matrix& b) {
  double gap = 0;
  for (size_t k = 0; k < 16; ++k) gap = std::max(gap, std::fabs(a[k] - b[k]));
  return gap;
}
// Palette p as NeckGuest builds it, then bones 17 and 21 affine with their own row 3, and player p's turned root.
NeckFx DrawGuest(uint32_t p, uint32_t s, uint32_t ti, const NeckRowSpec& row) {
  NeckFx fx = NeckGuest(p, s, ti, row.character);
  PutM(Palette(p) + eyes::kEyeSlots[0], F(Rot({1, 0, 2}, 0.3 + 0.1 * p, {0.31 + 0.1 * p, 1.43, 0.23})));
  PutM(Palette(p) + eyes::kEyeSlots[1], F(Rot({2, 1, 0}, -0.5 + 0.1 * p, {-0.27 + 0.1 * p, 1.57, 0.35})));
  PutM(DrawRoot(p), F(Rot({1, 2, -1}, 0.9 + 0.2 * p, {0.6 - 0.3 * p, 0.2, -1.1})));
  fx.pristine = Words9At(p);
  CheckNeckFixture(fx, row.v);
  // fixture: the three bones' row 3 differ from one another, so no bone's words can stand in for another's
  for (uint32_t a = 0; a < 3; ++a)
    for (uint32_t b = 0; b < a; ++b)
      CHECK(std::fabs(GetF(Palette(p) + kMovedAt[a]) - GetF(Palette(p) + kMovedAt[b])) > 0.001f);
  return fx;
}
// Player 0, slot 0, row A on T0, part 0 = kHolder, kModel bound.
NeckFx DrawSetupA(const Scratch& s) {
  InstallNeck({DrawEntry(s, "drawA", BuildResource(), kRowA)});
  Bind(kModel);
  const NeckFx fx = DrawGuest(0, 0, 0, kRowA);
  NeckOwner(0, 0, kHolder, kModel);
  return fx;
}
// APPLY, shown to have moved palette fx.p's nine words and nothing else.
void DrawApply(const NeckFx& fx) {
  const Bytes moved = WithWords(Palettes(), fx.p, neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4));
  CHECK(moved != Palettes());
  CHECK(NeckApplied(NeckApply(), {{fx.p, fx.s}}));
  CHECK(Palettes() == moved);
}
// One draw of player p's object through the hook: kRefused or kPassed when exactly one `surface draw rejected` line
// came and it ends with that text, else what came instead. The draw's slot global is 2: never the window's player.
std::string Draw(uint32_t p, uint32_t holder, const DrawRow& object, const surf::Matrix& composed, uint32_t bank = 0) {
  Put32(0x8302B8E8, p);
  Put32(0x8302B8DC, 2);
  Put32(0x8302B8D4, bank ? bank : Palette(p));
  Put32(0x8302B8D0, DrawRoot(p));
  Put32(0x8302B908, holder);
  Put32(0x83301930, 0);
  for (uint32_t k = 0; k < 16; ++k) PutF(kComposed + 4 * k, float(composed[k]));
  std::string verdict = "no draw hook";
  if (doa4::surface_draw_hook) {
    const int before = CountLines("surface draw rejected");
    PPCContext ctx{};
    ctx.r1.u64 = kStack;
    doa4::surface_draw_hook(ctx, Guest(), object.target, kComposed);
    const int lines = CountLines("surface draw rejected") - before;
    std::string last;
    for (const auto& line : doa4_test_log::Lines())
      if (line.find("surface draw rejected") != std::string::npos) last = line;
    const bool refused = last.ends_with(" object=" + std::to_string(object.target) + " " + kRefused);
    const bool passed = last.ends_with(" object=" + std::to_string(object.target) + " " + kPassed);
    verdict = lines != 1 ? std::to_string(lines) + " new lines" : refused ? kRefused : passed ? kPassed : last;
  }
  std::printf("  draw p=%u draw_bone=%u: %s\n", p, object.draw_bone,
              verdict == kRefused ? "REFUSED" : verdict == kPassed ? "PASSED" : verdict.c_str());
  std::fflush(stdout);
  return verdict;
}

// No APPLY (a retail or equal-row frame): the guard is today's, and the fixture reaches it.
void CaseDrawControlNoWindowPasses() {
  Scratch s("draw_control");
  DrawSetupA(s);
  CHECK(Draw(0, kHolder, kHeadObject, DrawFrame(0, 1)) == kPassed);
  if (g_failures) DumpLog();
}

// A frame that a private match plays again after a rollback is never shown: the hook leaves before its guard, so neither
// verdict line comes. The same draw outside of one, before and after, reaches the guard.
void CaseDrawLeavesReplayedFrames() {
  Scratch s("draw_replayed");
  DrawSetupA(s);
  const surf::Matrix frame = DrawFrame(0, 1);
  CHECK(Draw(0, kHolder, kHeadObject, frame) == kPassed);
  g_resim = true;
  CHECK(Draw(0, kHolder, kHeadObject, frame) == "0 new lines");
  g_resim = false;
  CHECK(Draw(0, kHolder, kHeadObject, frame) == kPassed);
  if (g_failures) DumpLog();
}

// The fix: on a moved frame the object composed before APPLY passes.
void CaseDrawMovedFramePasses() {
  Scratch s("draw_moved");
  const NeckFx fx = DrawSetupA(s);
  const surf::Matrix pristine = DrawFrame(0, 1);
  DrawApply(fx);
  CHECK(FrameGap(pristine, DrawFrame(0, 1)) > 0.001);  // fixture: far over the guard's 3e-5
  CHECK(Draw(0, kHolder, kHeadObject, pristine) == kPassed);
  if (g_failures) DumpLog();
}

// `composed` refilled after APPLY, from the moved palette (the fight's fill and the select box's): the moved frame passes
// too. Same fixture: PRISTINE(1), the frame of a draw the fill did not reach, passes.
void CaseDrawMovedComposedPasses() {
  Scratch s("draw_moved_composed");
  const NeckFx fx = DrawSetupA(s);
  const surf::Matrix pristine = DrawFrame(0, 1);
  DrawApply(fx);
  const surf::Matrix moved = DrawFrame(0, 1);
  CHECK(FrameGap(pristine, moved) > 0.001);
  CHECK(Draw(0, kHolder, kHeadObject, moved) == kPassed);
  CHECK(Draw(0, kHolder, kHeadObject, pristine) == kPassed);
  if (g_failures) DumpLog();
}

// The guard still refuses on a moved frame: 2 mm off PRISTINE(1) (row 3) and 0.002 off MOVED(1) in one rotation element
// (row 1) are equal to neither frame. NOT a compare of row 3 alone (i from 12), which passes the second.
// Controls: PRISTINE(1) here, MOVED(1) in draw_moved_composed_passes (same fixture; three draws per instance).
void CaseDrawNeitherFrameIsRefused() {
  Scratch s("draw_neither");
  const NeckFx fx = DrawSetupA(s);
  const surf::Matrix pristine = DrawFrame(0, 1);
  DrawApply(fx);
  const surf::Matrix moved = DrawFrame(0, 1);
  surf::Matrix near_pristine = pristine, near_moved = moved;
  near_pristine[13] += 0.002;
  near_moved[4] += 0.002;
  CHECK(FrameGap(near_pristine, moved) > 0.001);
  CHECK(FrameGap(near_moved, pristine) > 0.001);
  CHECK(Draw(0, kHolder, kHeadObject, near_pristine) == kRefused);
  CHECK(Draw(0, kHolder, kHeadObject, near_moved) == kRefused);
  CHECK(Draw(0, kHolder, kHeadObject, pristine) == kPassed);
  if (g_failures) DumpLog();
}

// One whole frame must match: x from PRISTINE(1) with y and z from MOVED(1) is neither (NOT an element-wise minimum).
void CaseDrawMixedFrameIsRefused() {
  Scratch s("draw_mixed");
  const NeckFx fx = DrawSetupA(s);
  const surf::Matrix pristine = DrawFrame(0, 1);
  DrawApply(fx);
  const surf::Matrix moved = DrawFrame(0, 1);
  CHECK(std::fabs(pristine[12] - moved[12]) > 3e-5);  // fixture: both halves of the mix differ past the guard's bound
  CHECK(std::max(std::fabs(pristine[13] - moved[13]), std::fabs(pristine[14] - moved[14])) > 3e-5);
  surf::Matrix mixed = moved;
  mixed[12] = pristine[12];
  CHECK(Draw(0, kHolder, kHeadObject, mixed) == kRefused);
  CHECK(Draw(0, kHolder, kHeadObject, pristine) == kPassed);
  if (g_failures) DumpLog();
}

// The game rewrote bone 1's row 3 inside the window: that bone is judged on the live words (the first draw is the
// second's control).
void CaseDrawRewrittenRowJudgedLive() {
  Scratch s("draw_rewritten");
  const NeckFx fx = DrawSetupA(s);
  const surf::Matrix pristine = DrawFrame(0, 1);
  DrawApply(fx);
  const surf::Matrix moved = DrawFrame(0, 1);
  const float game[3] = {0.45f, 1.02f, -0.37f};
  for (uint32_t j = 0; j < 3; ++j) PutF(Palette(0) + kMovedAt[0] + 4 * j, game[j]);
  const surf::Matrix live = DrawFrame(0, 1);
  CHECK(FrameGap(live, pristine) > 0.001);
  CHECK(FrameGap(live, moved) > 0.001);
  CHECK(Draw(0, kHolder, kHeadObject, live) == kPassed);
  CHECK(Draw(0, kHolder, kHeadObject, pristine) == kRefused);
  if (g_failures) DumpLog();
}

// After RESTORE the window is closed and the palette holds the pristine words again.
void CaseDrawClosedWindowPasses() {
  Scratch s("draw_closed");
  const NeckFx fx = DrawSetupA(s);
  const surf::Matrix pristine = DrawFrame(0, 1);
  const Bytes before = Palettes();
  DrawApply(fx);
  CHECK(NeckRestored(NeckRestore()));
  CHECK(Palettes() == before);
  CHECK(Draw(0, kHolder, kHeadObject, pristine) == kPassed);
  if (g_failures) DumpLog();
}

// Players 0 (row A, T0) and 1 (row B, T1) both moved: player 1's draw uses player 1's window. The refused frame is
// root 1 . (palette 1's bone 1 with player 0's pristine row 3): right but for whose words it took (R12).
void CaseDrawTwoPlayersOwnWindow() {
  Scratch s("draw_two_players");
  InstallNeck({DrawEntry(s, "drawA", BuildResource(), kRowA), DrawEntry(s, "drawB", BuildResource2(), kRowB)});
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  const NeckFx fx0 = DrawGuest(0, 0, 0, kRowA), fx1 = DrawGuest(1, 1, 1, kRowB);
  NeckOwner(0, 0, kHolder, kModel);
  NeckOwner(1, 1, kHolder2, kModelB);
  const surf::Matrix own = DrawFrame(1, 1);
  surf::Matrix bone = DrawMatrix(Palette(1) + eyes::kHeadSlot);
  for (size_t j = 0; j < 3; ++j) bone[12 + j] = std::bit_cast<float>(fx0.pristine[j]);
  const surf::Matrix others = surf::Multiply(DrawMatrix(DrawRoot(1)), bone);
  const Bytes moved =
      WithWords(WithWords(Palettes(), 0, neck::Moved(fx0.pristine, fx0.chest, kRowA.v, fx0.h4)), 1,
                neck::Moved(fx1.pristine, fx1.chest, kRowB.v, fx1.h4));
  CHECK(NeckApplied(NeckApply(), {{0, 0}, {1, 1}}));
  CHECK(Palettes() == moved);  // both windows open
  CHECK(FrameGap(own, DrawFrame(1, 1)) > 0.001);
  CHECK(FrameGap(others, own) > 0.001);
  CHECK(FrameGap(others, DrawFrame(1, 1)) > 0.001);
  CHECK(Draw(1, kHolder2, kHeadObject, own) == kPassed);
  CHECK(Draw(1, kHolder2, kHeadObject, others) == kRefused);
  if (g_failures) DumpLog();
}

// Bones 17 and 21 use their own words (NOT bone 1's, whose row 3 differs).
void DrawEyeBone(const char* scratch, const DrawRow& object) {
  Scratch s(scratch);
  const NeckFx fx = DrawSetupA(s);
  const surf::Matrix pristine = DrawFrame(0, object.draw_bone);
  DrawApply(fx);
  CHECK(FrameGap(pristine, DrawFrame(0, object.draw_bone)) > 0.001);
  CHECK(Draw(0, kHolder, object, pristine) == kPassed);
  if (g_failures) DumpLog();
}
void CaseDrawBone17UsesItsOwnWords() { DrawEyeBone("draw_bone17", kEye17Object); }
void CaseDrawBone21Passes() { DrawEyeBone("draw_bone21", kEye21Object); }

// An object on another draw bone (the chest) with a window open: the guard is today's. The chest's rows with bone 1's
// pristine row 3 are refused: no window words are accepted for that object.
void CaseDrawOtherBoneUnaffected() {
  Scratch s("draw_other_bone");
  const NeckFx fx = DrawSetupA(s);
  DrawApply(fx);
  surf::Matrix bone = DrawMatrix(Palette(0) + neck::kChestSlot);
  for (size_t j = 0; j < 3; ++j) bone[12 + j] = std::bit_cast<float>(fx.pristine[j]);
  const surf::Matrix others = surf::Multiply(DrawMatrix(DrawRoot(0)), bone);
  CHECK(FrameGap(others, DrawFrame(0, 0)) > 0.001);
  CHECK(Draw(0, kHolder, kChestObject, others) == kRefused);
  CHECK(Draw(0, kHolder, kChestObject, DrawFrame(0, 0)) == kPassed);
  if (g_failures) DumpLog();
}

// The bank is a copy of the moved palette in another block, not palette `actor`: no window is used, so PRISTINE(1) is
// refused and MOVED(1) passes (control: the copy block itself is a good bank).
void CaseDrawBankElsewhereIsTodaysGuard() {
  Scratch s("draw_bank_elsewhere");
  const NeckFx fx = DrawSetupA(s);
  const surf::Matrix pristine = DrawFrame(0, 1);
  DrawApply(fx);
  std::memcpy(Guest() + kBankCopy, Guest() + Palette(0), kPaletteBytes);
  CHECK(Draw(0, kHolder, kHeadObject, pristine, kBankCopy) == kRefused);
  CHECK(Draw(0, kHolder, kHeadObject, DrawFrame(0, 1), kBankCopy) == kPassed);
  if (g_failures) DumpLog();
}

// DOA4_DOA2U_NECK_OFF=1: APPLY is inert, so the palette never moves and PRISTINE(1) passes today's guard.
void CaseDrawNeckOff() {
#if defined(_WIN32)
  CHECK(_putenv_s("DOA4_DOA2U_NECK_OFF", "1") == 0);
#else
  CHECK(setenv("DOA4_DOA2U_NECK_OFF", "1", 1) == 0);
#endif
  Scratch s("draw_neck_off");
  DrawSetupA(s);
  const surf::Matrix pristine = DrawFrame(0, 1);
  const Bytes before = Palettes();
  CheckShown(0, 0);
  CHECK(NeckApplied(NeckApply(), {}));
  CHECK(Palettes() == before);
  CHECK(Draw(0, kHolder, kHeadObject, pristine) == kPassed);
  if (g_failures) DumpLog();
}

// ---- DOA2U fix 4 Task 5 (plan P7, design G5; test builds only): the eye hook's counters and the owner log ----------
// Cases (a)-(f) are compiled only WITH DOA4_DOA2U_EYE_COUNTERS (the runtime runner's second argument:
// "" /DDOA4_DOA2U_EYE_COUNTERS), case (g) only WITHOUT it: each check is written for the one build it is compiled into.
// Every expected line is built here from P7's and R4's text (whole-line compares), never by the runtime's formatting.
// Eye fixtures as Task 9's: player p = 1, slot s = 2, owner s's byte +0x3873F, holders +0x38708 / +0x3870C.

#ifdef DOA4_DOA2U_EYE_COUNTERS
struct EyeCounts {
  uint64_t owner = 0, nohold = 0, noeyes = 0, both = 0, corrected = 0, failed = 0;
};
EyeCounts Times(EyeCounts c, uint64_t k) {
  c.owner *= k;
  c.nohold *= k;
  c.noeyes *= k;
  c.both *= k;
  c.corrected *= k;
  c.failed *= k;
  return c;
}
// The whole stored line (the shim's "INFO " prefix, single spaces); calls = the sum of the six paths (P7).
std::string EyeLine(const std::string& p, const EyeCounts& c) {
  const auto n = [](uint64_t v) { return std::to_string(v); };
  return "INFO DOA2U eye counters p=" + p + " calls=" +
         n(c.owner + c.nohold + c.noeyes + c.both + c.corrected + c.failed) + " owner=" + n(c.owner) +
         " nohold=" + n(c.nohold) + " noeyes=" + n(c.noeyes) + " both=" + n(c.both) + " corrected=" + n(c.corrected) +
         " failed=" + n(c.failed);
}
// Exactly `total` counter lines in the log, and each wanted line exactly once.
void CheckEyeLines(const char* when, int total, const std::vector<std::string>& want) {
  const int lines = CountLines("DOA2U eye counters");
  if (lines != total) std::printf("  %s: %d counter lines, want %d\n", when, lines, total);
  CHECK(lines == total);
  for (const auto& w : want) {
    const int n = CountExact(w);
    if (n != 1) std::printf("  %s: %d times, want once: %s\n", when, n, w.c_str());
    CHECK(n == 1);
  }
}
// (a) One path on one bucket: after the first call its line alone (calls=1, that path 1); after the 600th call exactly
// two lines, the second with calls=600 and that path 600, the other five 0. after1 / after600 add the case's own checks.
void CheckEyePath(const std::string& p, const EyeCounts& one, const std::function<void()>& call,
                  const std::function<void()>& after1 = {}, const std::function<void()>& after600 = {}) {
  CHECK(CountLines("DOA2U eye counters") == 0);  // nothing counted before the first call
  call();
  CheckEyeLines("after call 1", 1, {EyeLine(p, one)});
  if (after1) after1();
  for (int i = 1; i < 599; ++i) call();
  CheckEyeLines("after call 599", 1, {EyeLine(p, one)});
  call();
  CheckEyeLines("after call 600", 2, {EyeLine(p, one), EyeLine(p, Times(one, 600))});
  if (after600) after600();
}
// Task 9's applied fixture (eyes_applied_to_registered_instance): eyesA on kModel, bound; owner s byte p, part 0 = kHolder.
void EyeFxApplied(const Scratch& s) {
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", BuildResource(), &kEyesA)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Bind(kModel);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP, kHolder);
}
// Owner s byte p with part 0 = kNeckHolder3 -> kModel2 over kResource, never bound (not registered), part 1 = kHolder2
// -> kModelB (the case binds kModelB over kResource2 with its own package).
void EyeOwnerUnregisteredBesideB() {
  uint8_t* base = Guest();
  base[OwnerAt(kEyeS) + eyes::kOwnerPlayer] = uint8_t(kEyeP);
  Put32(OwnerAt(kEyeS) + eyes::kOwnerHolders, kNeckHolder3);
  Put32(OwnerAt(kEyeS) + eyes::kOwnerHolders + 4, kHolder2);
  Put32(kNeckHolder3, kModel2);
  Put32(kModel2, kResource);
  Put32(kHolder2, kModelB);
}

// (a) owner: owner s's byte is p + 1, so the cross-check returns. Bucket p=1.
void CaseEyeCountersOwner() {
  Scratch s("eyec_owner");
  EyeFxApplied(s);
  SetOwner(kEyeS, kEyeP + 1, kHolder);
  CheckEyePath("1", {.owner = 1}, [] { RunEyeWriter(); }, [] { CHECK(EyesUnchanged()); });
  CHECK(Rejected() == 0);
  if (g_failures) DumpLog();
}
// (a) nohold: both holder words zero.
void CaseEyeCountersNoholdZero() {
  Scratch s("eyec_nohold_zero");
  EyeFxApplied(s);
  SetOwner(kEyeS, kEyeP, 0, 0);
  CheckEyePath("1", {.nohold = 1}, [] { RunEyeWriter(); }, [] { CHECK(EyesUnchanged()); });
  CHECK(Rejected() == 0);
  if (g_failures) DumpLog();
}
// (a) nohold: part 0's holder non-zero, its model never bound (not registered); part 1 zero.
void CaseEyeCountersNoholdUnregistered() {
  Scratch s("eyec_nohold_unreg");
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", BuildResource(), &kEyesA)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Put32(kModel, kResource);  // the model object exists but was never bound
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP, kHolder);
  CHECK(Guest()[OwnerAt(kEyeS) + eyes::kOwnerPlayer] == kEyeP);  // the owner test passes: not `owner`
  CheckEyePath("1", {.nohold = 1}, [] { RunEyeWriter(); }, [] { CHECK(EyesUnchanged()); });
  CHECK(Rejected() == 0);
  if (g_failures) DumpLog();
}
// (a) noeyes: part 0 = a registered, ready DOA2U package without an eyes file.
void CaseEyeCountersNoeyes() {
  Scratch s("eyec_noeyes");
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "plain", BuildResource(), nullptr)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Bind(kModel);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP, kHolder);
  CheckEyePath("1", {.noeyes = 1}, [] { RunEyeWriter(); }, [] { CHECK(EyesUnchanged()); });
  CHECK(Rejected() == 0);
  if (g_failures) DumpLog();
}
// (a) both, and (e): both parts carry eyes. The existing rejection line still comes (1 after one call, 3 = its cap after
// 600) and the slots stay as written; the counter is `both`, not `failed`.
void CaseEyeCountersBoth() {
  Scratch s("eyec_both");
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "partA", BuildResource(), &kEyesA),
                                 EyePackage(s, "partB", BuildResource2(), &kEyesB)}, &threw);
  CHECK(!threw && r.loaded == 2);
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP, kHolder, kHolder2);
  CheckEyePath(
      "1", {.both = 1}, [] { RunEyeWriter(); },
      [] {
        CHECK(Rejected() == 1);
        CHECK(CountExact("ERROR DOA2U eyes rejected: both parts of player 1 have eyes") == 1);
        CHECK(EyesUnchanged());
      },
      [] {
        CHECK(Rejected() == 3);
        CHECK(EyesUnchanged());
      });
  if (g_failures) DumpLog();
}
// (a) corrected, and (e): the slots are corrected exactly as eyes_applied_to_registered_instance expects, after the
// first call and after the 600th.
void CaseEyeCountersCorrected() {
  Scratch s("eyec_corrected");
  EyeFxApplied(s);
  CheckEyePath(
      "1", {.corrected = 1}, [] { RunEyeWriter(); }, [] { CHECK(EyesCorrected(kEyesA)); },
      [] {
        CHECK(EyesCorrected(kEyesA));
        CHECK(Rejected() == 0);
      });
  if (g_failures) DumpLog();
}
// (a) failed: s = 4 (the slot require runs before the owner test); slot 4's pivot pointer is set to the table, so only
// the bound refuses it.
void CaseEyeCountersFailedSlot4() {
  Scratch s("eyec_failed_slot4");
  EyeFxApplied(s);
  SetEyeGuest(kEyeP, 4);
  CheckEyePath(
      "1", {.failed = 1}, [] { RunEyeWriter(kEyeP, 4); },
      [] {
        CHECK(CountExact("ERROR DOA2U eyes rejected: eye slot outside 0..3") == 1);
        CHECK(EyesUnchanged());
      });
  if (g_failures) DumpLog();
}
// (a) failed: player 4 with owner s's byte 4 (the owner test passes) and one bound eyes package: the player require
// refuses. Bucket `other`. Then one call on p = 3 (owner byte 3): its own first-call line, so bucket 3 held none of
// player 4's calls.
void CaseEyeCountersFailedPlayer4() {
  Scratch s("eyec_failed_player4");
  EyeFxApplied(s);
  SetEyeGuest(4);
  SetOwner(kEyeS, 4, kHolder);
  CheckEyePath(
      "other", {.failed = 1}, [] { RunEyeWriter(4); },
      [] {
        CHECK(CountExact("ERROR DOA2U eyes rejected: eye player outside 0..3") == 1);
        CHECK(EyesUnchanged(4));
      });
  SetEyeGuest(3);
  SetOwner(kEyeS, 3, kHolder);
  RunEyeWriter(3);
  CHECK(EyesCorrected(kEyesA, 3));
  CheckEyeLines("after p=3's call", 3, {EyeLine("3", {.corrected = 1})});
  if (g_failures) DumpLog();
}
// (a) failed: slot s's pivot table pointer one below the image (the stand-in reads committed rows elsewhere).
void CaseEyeCountersFailedTable() {
  Scratch s("eyec_failed_table");
  EyeFxApplied(s);
  Put32(eyes::kPivotPointers + kEyeS * 4, eyes::kImageBegin - 1);
  g_eye_writer_table_override = kPivotTable;
  CheckEyePath(
      "1", {.failed = 1}, [] { RunEyeWriter(); },
      [] {
        CHECK(CountExact("ERROR DOA2U eyes rejected: eye pivot table outside the game image") == 1);
        CHECK(EyesUnchanged());
      });
  g_eye_writer_table_override = 0;
  if (g_failures) DumpLog();
}
// (a) boundary of nohold / noeyes: part 0 not registered, part 1 a ready package without eyes: `noeyes`.
void CaseEyeCountersNoeyesBesideUnregistered() {
  Scratch s("eyec_noeyes_unreg");
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "plainB", BuildResource2(), nullptr)}, &threw);
  CHECK(!threw && r.loaded == 1);
  BindTo(kModelB, kResource2);
  SetEyeGuest();
  EyeOwnerUnregisteredBesideB();
  CheckEyePath("1", {.noeyes = 1}, [] { RunEyeWriter(); }, [] { CHECK(EyesUnchanged()); });
  if (g_failures) DumpLog();
}
// (a) boundary: part 0 not registered, part 1 a ready package with eyes: `corrected` (by part 1's pivots).
void CaseEyeCountersCorrectedBesideUnregistered() {
  Scratch s("eyec_corrected_unreg");
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "headB", BuildResource2(), &kEyesB)}, &threw);
  CHECK(!threw && r.loaded == 1);
  BindTo(kModelB, kResource2);
  SetEyeGuest();
  EyeOwnerUnregisteredBesideB();
  CheckEyePath("1", {.corrected = 1}, [] { RunEyeWriter(); }, [] { CHECK(EyesCorrected(kEyesB)); });
  if (g_failures) DumpLog();
}
// (a) the last numbered bucket: p = 3, corrected.
void CaseEyeCountersP3() {
  Scratch s("eyec_p3");
  EyeFxApplied(s);
  SetEyeGuest(3);
  SetOwner(kEyeS, 3, kHolder);
  CheckEyePath("3", {.corrected = 1}, [] { RunEyeWriter(3); }, [] { CHECK(EyesCorrected(kEyesA, 3)); });
  if (g_failures) DumpLog();
}
// (b) A mixed run on p = 1: 200 owner, then 150 noeyes (part 1 = a ready package without eyes), then 250 corrected.
// The 600th call's line shows each and calls = 600.
void CaseEyeCountersMixed() {
  Scratch s("eyec_mixed");
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", BuildResource(), &kEyesA),
                                 EyePackage(s, "plainB", BuildResource2(), nullptr)}, &threw);
  CHECK(!threw && r.loaded == 2);
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP + 1, kHolder);
  for (int i = 0; i < 200; ++i) RunEyeWriter();
  SetOwner(kEyeS, kEyeP, 0, kHolder2);
  for (int i = 0; i < 150; ++i) RunEyeWriter();
  SetOwner(kEyeS, kEyeP, kHolder);
  for (int i = 0; i < 249; ++i) RunEyeWriter();
  CheckEyeLines("after call 599", 1, {EyeLine("1", {.owner = 1})});
  RunEyeWriter();
  CHECK(EyesCorrected(kEyesA));
  CheckEyeLines("after call 600", 2,
                {EyeLine("1", {.owner = 1}), EyeLine("1", {.owner = 200, .noeyes = 150, .corrected = 250})});
  if (g_failures) DumpLog();
}
// (c) The crossing: 1 call -> one line; 599 -> one; 600 -> two; 1199 -> two; 1200 -> three (owner path, p = 1).
void CaseEyeCountersCrossing() {
  Scratch s("eyec_crossing");
  EyeFxApplied(s);
  SetOwner(kEyeS, kEyeP + 1, kHolder);
  const auto run = [](int n) {
    for (int i = 0; i < n; ++i) RunEyeWriter();
  };
  run(1);
  CheckEyeLines("after call 1", 1, {EyeLine("1", {.owner = 1})});
  run(598);
  CheckEyeLines("after call 599", 1, {});
  run(1);
  CheckEyeLines("after call 600", 2, {EyeLine("1", {.owner = 600})});
  run(599);
  CheckEyeLines("after call 1199", 2, {});
  run(1);
  CheckEyeLines("after call 1200", 3, {EyeLine("1", {.owner = 1}), EyeLine("1", {.owner = 600}),
                                       EyeLine("1", {.owner = 1200})});
  if (g_failures) DumpLog();
}
// (d) Buckets: 300 calls on p = 2 first, then 600 on p = 1 (owner s's byte 3: the owner path for both). No crossing line
// after p = 1's 300th call (a count over all players would cross there); one, p=1 calls=600, after its 600th.
void CaseEyeCountersBuckets() {
  Scratch s("eyec_buckets");
  EyeFxApplied(s);
  SetOwner(kEyeS, 3, kHolder);
  for (int i = 0; i < 300; ++i) RunEyeWriter(2);
  CheckEyeLines("after p=2's 300 calls", 1, {EyeLine("2", {.owner = 1})});
  for (int i = 0; i < 300; ++i) RunEyeWriter(1);
  CheckEyeLines("after p=1's 300th call", 2, {EyeLine("2", {.owner = 1}), EyeLine("1", {.owner = 1})});
  for (int i = 0; i < 300; ++i) RunEyeWriter(1);
  CheckEyeLines("after p=1's 600th call", 3,
                {EyeLine("2", {.owner = 1}), EyeLine("1", {.owner = 1}), EyeLine("1", {.owner = 600})});
  if (g_failures) DumpLog();
}

// (f) The owner log (plan Task 5 Step 4 (A1r), ruling R4), written by neck_apply before the neck window, once per change
// of the tuple, at most 64 lines. The select box's slot byte of panel p sits at 0x83033B40 + p * 156 + 33 (design G5,
// reader F4), written here at literal addresses; the bytes at +32 and +34 of each record hold 7, so a wrong offset or
// stride prints another box=.
constexpr uint32_t kBoxSlotAt[4] = {0x83033B61, 0x83033BFD, 0x83033C99, 0x83033D35};
// s0: byte 0, part 0 = kHolder -> kModel (bound: d); s1: byte 1, part 0 = kNeckHolder3 -> kModel2 (never bound: x);
// s2: byte 2, no holder; s3: byte 7 (>= 4: neck_apply skips it, the log still reads it), part 1 = kHolder (d).
// Box bytes 3, 1, 0, 2.
void EyeOwnersFixture(const Scratch& s) {
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "plain", BuildResource(), nullptr)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Bind(kModel);
  uint8_t* base = Guest();
  const uint32_t words[4][3] = {{0, kHolder, 0}, {1, kNeckHolder3, 0}, {2, 0, 0}, {7, 0, kHolder}};
  for (uint32_t k = 0; k < 4; ++k) {
    base[OwnerAt(k) + eyes::kOwnerPlayer] = uint8_t(words[k][0]);
    Put32(OwnerAt(k) + eyes::kOwnerHolders, words[k][1]);
    Put32(OwnerAt(k) + eyes::kOwnerHolders + 4, words[k][2]);
  }
  Put32(kHolder, kModel);
  Put32(kNeckHolder3, kModel2);
  Put32(kModel2, kResource);
  const uint8_t box[4] = {3, 1, 0, 2};
  for (uint32_t p = 0; p < 4; ++p) {
    CHECK(kBoxSlotAt[p] == 0x83033B40u + p * 156u + 33u);
    base[kBoxSlotAt[p] - 1] = 7;
    base[kBoxSlotAt[p]] = box[p];
    base[kBoxSlotAt[p] + 1] = 7;
  }
}
int OwnerLines() { return CountLines("DOA2U eye owners"); }
void CheckOwnerLine(const char* when, int total, const std::string& want) {
  const int lines = OwnerLines(), n = CountExact(want);
  if (lines != total || n != 1) std::printf("  %s: %d owner lines (want %d), %d of: %s\n", when, lines, total, n, want.c_str());
  CHECK(lines == total);
  CHECK(n == 1);
}
void CaseEyeOwnersLog() {
  Scratch s("eyeo_log");
  EyeOwnersFixture(s);
  CHECK(OwnerLines() == 0);
  CHECK(NeckApplied(NeckApply(), {}));
  CheckOwnerLine("first call", 1,
                 "INFO DOA2U eye owners: s0 p=0 h=0x00300000/0x00000000 r=d- s1 p=1 h=0x00300200/0x00000000 r=x- "
                 "s2 p=2 h=0x00000000/0x00000000 r=-- s3 p=7 h=0x00000000/0x00300000 r=-d box=3,1,0,2");
  CHECK(NeckApplied(NeckApply(), {}));
  CHECK(OwnerLines() == 1);  // nothing changed: nothing logged
  uint8_t* base = Guest();
  base[OwnerAt(2) + eyes::kOwnerPlayer] = 3;  // an owner byte
  CHECK(NeckApplied(NeckApply(), {}));
  CheckOwnerLine("owner byte", 2,
                 "INFO DOA2U eye owners: s0 p=0 h=0x00300000/0x00000000 r=d- s1 p=1 h=0x00300200/0x00000000 r=x- "
                 "s2 p=3 h=0x00000000/0x00000000 r=-- s3 p=7 h=0x00000000/0x00300000 r=-d box=3,1,0,2");
  Put32(OwnerAt(2) + eyes::kOwnerHolders, 0x00300300);  // one holder word, byte unchanged ([0x00300300] = 0: x)
  CHECK(NeckApplied(NeckApply(), {}));
  CheckOwnerLine("holder word", 3,
                 "INFO DOA2U eye owners: s0 p=0 h=0x00300000/0x00000000 r=d- s1 p=1 h=0x00300200/0x00000000 r=x- "
                 "s2 p=3 h=0x00300300/0x00000000 r=x- s3 p=7 h=0x00000000/0x00300000 r=-d box=3,1,0,2");
  BindTo(kModel2, kResource);  // s1's holder word unchanged, its model now bound: x -> d
  CHECK(NeckApplied(NeckApply(), {}));
  CheckOwnerLine("status only", 4,
                 "INFO DOA2U eye owners: s0 p=0 h=0x00300000/0x00000000 r=d- s1 p=1 h=0x00300200/0x00000000 r=d- "
                 "s2 p=3 h=0x00300300/0x00000000 r=x- s3 p=7 h=0x00000000/0x00300000 r=-d box=3,1,0,2");
  base[kBoxSlotAt[2]] = 9;  // one box byte
  CHECK(NeckApplied(NeckApply(), {}));
  CheckOwnerLine("box byte", 5,
                 "INFO DOA2U eye owners: s0 p=0 h=0x00300000/0x00000000 r=d- s1 p=1 h=0x00300200/0x00000000 r=d- "
                 "s2 p=3 h=0x00300300/0x00000000 r=x- s3 p=7 h=0x00000000/0x00300000 r=-d box=3,1,9,2");
  // 80 further changes, each tuple different from the one before (panel 3's byte 10, 11, ... 89): lines 6..64, then
  // nothing (the 64th line is box=...,68; the 65th change, box=...,69, is not logged)
  bool all_differ = true;
  for (int i = 0; i < 80; ++i) {
    const uint8_t v = uint8_t(10 + i);
    if (base[kBoxSlotAt[3]] == v) all_differ = false;
    base[kBoxSlotAt[3]] = v;
    CHECK(NeckApplied(NeckApply(), {}));
    if (i == 58) CHECK(OwnerLines() == 64);
  }
  CHECK(all_differ);
  CHECK(OwnerLines() == 64);
  CHECK(CountExact("INFO DOA2U eye owners: s0 p=0 h=0x00300000/0x00000000 r=d- s1 p=1 h=0x00300200/0x00000000 r=d- "
                   "s2 p=3 h=0x00300300/0x00000000 r=x- s3 p=7 h=0x00000000/0x00300000 r=-d box=3,1,9,68") == 1);
  CHECK(CountExact("INFO DOA2U eye owners: s0 p=0 h=0x00300000/0x00000000 r=d- s1 p=1 h=0x00300200/0x00000000 r=d- "
                   "s2 p=3 h=0x00300300/0x00000000 r=x- s3 p=7 h=0x00000000/0x00300000 r=-d box=3,1,9,69") == 0);
  CHECK(CountLines("eye owner") == 64);  // no other line about the owners (no "suppressed" line)
  if (g_failures) DumpLog();
}
// (f) DOA4_DOA2U_NECK_OFF=1: neck_apply returns first, so no owner line, while the hook is set and the wrapper ran.
void CaseEyeOwnersNeckOff() {
#if defined(_WIN32)
  CHECK(_putenv_s("DOA4_DOA2U_NECK_OFF", "1") == 0);
#else
  CHECK(setenv("DOA4_DOA2U_NECK_OFF", "1", 1) == 0);
#endif
  Scratch s("eyeo_neck_off");
  EyeOwnersFixture(s);
  CHECK(doa4::source_neck_apply_hook != nullptr);
  CHECK(NeckApplied(NeckApply(), {}));
  Guest()[OwnerAt(2) + eyes::kOwnerPlayer] = 3;
  CHECK(NeckApplied(NeckApply(), {}));
  CHECK(OwnerLines() == 0);
  if (g_failures) DumpLog();
}
#endif  // DOA4_DOA2U_EYE_COUNTERS

#ifndef DOA4_DOA2U_EYE_COUNTERS
// (g) The default build: 600 corrected eye calls and two neck_apply calls with different owners log no counter line and
// no owner line, beside the evidence that both hooks ran (the eyes corrected; the neck hook set and the wrapper run).
void CaseEyeCountersDefaultSilent() {
  Scratch s("eyec_default");
  bool threw;
  const auto r = InstallNoThrow({EyePackage(s, "eyesA", BuildResource(), &kEyesA)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Bind(kModel);
  SetEyeGuest();
  SetOwner(kEyeS, kEyeP, kHolder);
  for (int i = 0; i < 600; ++i) RunEyeWriter();
  CHECK(EyesCorrected(kEyesA));
  CHECK(CountLines("DOA2U eye counters") == 0);
  CHECK(doa4::source_neck_apply_hook != nullptr);
  CHECK(NeckApplied(NeckApply(), {}));
  Guest()[OwnerAt(0) + eyes::kOwnerPlayer] = 3;  // owner 0's byte 0 -> 3
  CHECK(NeckApplied(NeckApply(), {}));
  CHECK(CountLines("DOA2U eye owners") == 0);
  if (g_failures) DumpLog();
}
#endif  // !DOA4_DOA2U_EYE_COUNTERS

// Fix 2b (DESIGN D4): the source head-chain hook accepts a filled alternate slot (runtime descriptor +0x64), because
// DOA4's own chain code applies the alternate binding after the hooked step; the main-binding normal-program refusal
// (+0x60) stays. Arguments: (pattern tag, object, main normal, alternate). One check per row, so a FAIL line names it.
void CaseHeadChainOutputRule() {
  using doa4::doa2u::HeadChainOutputSupported;
  CHECK(HeadChainOutputSupported(0xfffe, 3, 0, 0x1234) == true);   // a filled alternate is accepted
  CHECK(HeadChainOutputSupported(0xfffe, 3, 0x10, 0) == false);    // a main normal program is still refused
  CHECK(HeadChainOutputSupported(0xffff, 3, 0, 0) == false);       // a pattern tag other than 0xfffe is refused
  CHECK(HeadChainOutputSupported(0xfffe, 256, 0, 0) == false);     // object 256 is past the bound
  CHECK(HeadChainOutputSupported(0xfffe, 255, 0, 0) == true);      // object 255 is the last accepted
}

// Fix 2b review I1: pins the call inside EvaluateNativeHeadChain (main normal = descriptor +0x60, alternate = +0x64).
// The descriptor passes the first require (count 1, bone 1, +2 = 1, +0x44 = 0, owner, index 0, binding, body); the
// binding is the head pattern (0xfffe, object 3); the owner's physical banks (+0x38700/+0x38704) are 0, so a chain the
// output rule accepts stops at the next require, "physical banks missing", before anything reads ctx. Each row is read
// by its message, so it shows which require it reached. +0x60 and +0x64 get different non-zero values (0x10, 0x1234).
std::string HeadChainError(uint32_t main_normal, uint32_t alternate) {
  constexpr uint32_t kChain = 0x00200000, kBinding = 0x00201000, kBody = 0x00202000, kChainOwner = 0x00300000;
  uint8_t* base = Guest();
  Put32(kChain, 0x01010100);  // count 1, bone 1, +2 = 1, +3 = 0
  Put32(kChain + 0x44, 0);
  Put32(kChain + 0x4c, kBody);
  Put32(kChain + 0x50, kBinding);
  Put32(kChain + 0x60, main_normal);
  Put32(kChain + 0x64, alternate);
  Put32(kChain + 0x68, kChainOwner);
  Put32(kChain + 0x6c, 0);
  Put32(kBinding, 0xfffe0003);  // pattern tag 0xfffe, object 3
  Put32(kChainOwner + 0x38700, 0);
  Put32(kChainOwner + 0x38704, 0);
  PPCContext ctx{};
  try {
    doa4::doa2u::EvaluateNativeHeadChain(ctx, base, kChain, false);
  } catch (const std::exception& e) {
    return e.what();
  } catch (...) {
    return "<non-standard exception>";
  }
  return "<no exception>";
}

void CaseHeadChainOutputWiring() {
  const std::string banks = "source head-chain physical banks missing";
  const std::string normal = "source head chain requires direct head output without an extra normal program";
  CHECK(HeadChainError(0, 0x1234) == banks);  // a filled alternate passes the output rule
  CHECK(HeadChainError(0x10, 0) == normal);   // a filled main normal is refused by the output rule
  CHECK(HeadChainError(0, 0) == banks);       // control: both empty pass the output rule
}

// ---- fix 2b flicker: the per-model swap lock (src/doa4_doa2u_swap_lock.h; progress.md R12) ------------------------
// Stripe values from `py -3 -I -c` over (owner * 0x9E3779B1 mod 2^32) >> 28 (the controller's, re-run by the implementer).
constexpr uint32_t kOwnerA = 0x83258000;  // stripe 14
constexpr uint32_t kOwnerB = 0x8324A000;  // stripe 5
constexpr uint32_t kSwapChains = 0x00580000;  // committed, clear of kResource..kStack
constexpr uint32_t kSwapStride = 112;
constexpr uint32_t kSwapAlt = 0x00581000;  // chain 0's alternate record
constexpr uint32_t kMainPattern = 0x0000A0A1;

bool CountsEqual(const sl::Counts& a, const sl::Counts& b) {
  return a.calls == b.calls && a.contended == b.contended && a.timeouts == b.timeouts && a.stuck == b.stuck &&
         a.checked == b.checked && a.migrated == b.migrated && a.reset_calls == b.reset_calls &&
         a.reset_contended == b.reset_contended && a.reset_timeouts == b.reset_timeouts;
}

void PrintDelta(const char* what, const sl::Counts& a, const sl::Counts& b) {
  std::printf("  %s: calls+%llu contended+%llu timeouts+%llu stuck+%llu checked+%llu migrated+%llu reset_calls+%llu "
              "reset_contended+%llu reset_timeouts+%llu\n",
              what, (unsigned long long)(b.calls - a.calls), (unsigned long long)(b.contended - a.contended),
              (unsigned long long)(b.timeouts - a.timeouts), (unsigned long long)(b.stuck - a.stuck),
              (unsigned long long)(b.checked - a.checked), (unsigned long long)(b.migrated - a.migrated),
              (unsigned long long)(b.reset_calls - a.reset_calls),
              (unsigned long long)(b.reset_contended - a.reset_contended),
              (unsigned long long)(b.reset_timeouts - a.reset_timeouts));
  std::fflush(stdout);
}

// Log lines holding both needles (CountLines is one needle).
int CountLines2(const std::string& a, const std::string& b) {
  int n = 0;
  for (const auto& line : doa4_test_log::Lines())
    if (line.find(a) != std::string::npos && line.find(b) != std::string::npos) ++n;
  return n;
}

// R13 (M4): the after-check probe, called by the sub_823391D0 wrapper after its stuck loop and before it releases the
// guard. It checks from another thread which stripes are still held and records the call's stuck and checked values.
struct AfterCheck {
  int calls = 0;
  bool held14 = false, held5 = false;
  uint64_t stuck = 0, checked = 0;
} g_after;

void AfterCheckProbe(uint64_t stuck, uint64_t checked) {
  ++g_after.calls;
  g_after.held14 = !FreeElsewhere(14);
  g_after.held5 = !FreeElsewhere(5);
  g_after.stuck = stuck;
  g_after.checked = checked;
}

// Two chains (stride 112): chain 0 owned by kOwnerA with an alternate record whose word 0 equals chain 0's +80 (stuck)
// and differs from chain 0's +84; chain 1 owned by kOwnerB with no alternate (+100 = 0).
void BuildSwapChains() {
  for (uint32_t k = 0; k < 2 * kSwapStride; k += 4) Put32(kSwapChains + k, 0);
  Put32(kSwapChains + 80, kMainPattern);
  Put32(kSwapChains + 84, 0x0000B0B2);
  Put32(kSwapChains + 100, kSwapAlt);
  Put32(kSwapChains + 104, kOwnerA);
  Put32(kSwapAlt + 0, kMainPattern);
  Put32(kSwapAlt + 4, 0x0000C0C3);
  Put32(kSwapChains + kSwapStride + 80, 0x0000D0D4);
  Put32(kSwapChains + kSwapStride + 104, kOwnerB);
}

void InstallOnePackage(const char* tag) {
  Scratch s(tag);
  doa4::doa2u::PackageFiles a{.name = "locked", .surface = s.Write("a/s.bin", LiveSurface(FixedHash(0x2B)))};
  bool threw;
  const auto r = InstallNoThrow({a}, &threw);
  CHECK(!threw && r.loaded == 1);
  CHECK(doa4::doa2u::Active());
}

void CaseSwapLockStripes() {
  CHECK(sl::StripeOf(0x83258000) == 14);
  CHECK(sl::StripeOf(0x8324A000) == 5);
  CHECK(sl::StripeOf(0x83210000) == 4);
  CHECK(sl::StripeOf(0x40000000) == 4);
  const uint32_t three[] = {0x83258000, 0x83258000, 0x8324A000};
  CHECK((sl::StripesFor(three, 3) == std::vector<int>{5, 14}));  // ascending and distinct, NOT {14, 14, 5} or {14, 5}
  const uint32_t two[] = {0x83210000, 0x40000000};
  CHECK((sl::StripesFor(two, 2) == std::vector<int>{4}));  // two owners, one stripe
  CHECK(sl::StripesFor(three, 0).empty());
  CHECK(sl::ParseSwitch(nullptr));
  CHECK(!sl::ParseSwitch("off"));
  CHECK(sl::ParseSwitch("OFF"));
  CHECK(sl::ParseSwitch(""));
}

void CaseSwapLockContention() {
  using namespace std::chrono;
  {
    StripeHolder holder(5);
    CHECK(holder.got());
    const auto t0 = steady_clock::now();
    sl::Guard g({5}, milliseconds(30));
    const auto waited = duration_cast<milliseconds>(steady_clock::now() - t0).count();
    std::printf("  contended guard waited %lld ms\n", (long long)waited);
    CHECK(!g.locked());
    CHECK(g.contended());
    CHECK(waited >= 25);
  }
  {
    sl::Guard g({5}, milliseconds(30));
    CHECK(g.locked());
    CHECK(!g.contended());
    {
      sl::Guard nested({5}, milliseconds(30));
      CHECK(nested.locked());  // recursive on one thread
    }
    CHECK(!FreeElsewhere(5));  // the outer guard still holds it
  }
  CHECK(FreeElsewhere(5));  // both released
  {
    StripeHolder holder(5);
    CHECK(holder.got());
    {
      sl::Guard g({4, 5}, milliseconds(30));
      CHECK(!g.locked());
      CHECK(FreeElsewhere(4));  // the stripe taken first was given back
    }
  }
  CHECK(FreeElsewhere(4));
}

// A host model of the race (no guest memory): two threads swap an alternate record over a shared 5-word record and
// restore it, each iteration under the owner's Guard. Words are atomics read and written one at a time (relaxed), so the
// unguarded version is a data race the optimiser cannot fold away (it is mutant 8, not a case).
void CaseSwapLockRaceModel() {
  constexpr uint32_t kM = 0x4D4D0001, kA = 0x41410002;
  constexpr int kIterations = 200000;
  const uint32_t owner = kOwnerA;
  std::array<std::atomic<uint32_t>, 5> record{}, alternate{};
  const uint32_t start_record[5] = {kM, 1, 2, 3, 4}, start_alternate[5] = {kA, 5, 6, 7, 8};
  for (int k = 0; k < 5; ++k) {
    record[k].store(start_record[k]);
    alternate[k].store(start_alternate[k]);
  }
  std::atomic<uint64_t> bad{0};
  std::atomic<int> unlocked{0}, ready{0};
  const auto worker = [&] {
    ready.fetch_add(1);
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (ready.load() < 2 && std::chrono::steady_clock::now() < give_up) {
    }
    for (int i = 0; i < kIterations; ++i) {
      sl::Guard g(sl::StripesFor(&owner, 1), sl::kTimeout);
      if (!g.locked()) {
        unlocked.fetch_add(1);
        return;
      }
      if (record[0].load(std::memory_order_relaxed) != kM) bad.fetch_add(1);
      uint32_t saved[5];
      for (int k = 0; k < 5; ++k) saved[k] = record[k].load(std::memory_order_relaxed);
      for (int k = 0; k < 5; ++k) record[k].store(alternate[k].load(std::memory_order_relaxed), std::memory_order_relaxed);
      if (record[0].load(std::memory_order_relaxed) != kA) bad.fetch_add(1);
      for (int k = 0; k < 5; ++k) record[k].store(saved[k], std::memory_order_relaxed);
    }
  };
  const auto t0 = std::chrono::steady_clock::now();
  std::thread t1(worker), t2(worker);
  t1.join();
  t2.join();
  const auto ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  std::printf("  race model: bad reads %llu, guards not locked %d, %lld ms\n", (unsigned long long)bad.load(),
              unlocked.load(), (long long)ms);
  std::fflush(stdout);
  CHECK(unlocked.load() == 0);
  CHECK(bad.load() == 0);
  bool intact = true;
  for (int k = 0; k < 5; ++k) intact = intact && record[k].load() == start_record[k];
  CHECK(intact);
}

void CaseSwapLockHookWiring() {
  using namespace std::chrono;
  InstallOnePackage("swaplock");
  BuildSwapChains();
  // 1. Uncontended: stripes 14 and 5 held by the wrapper while the body runs, stripe 4 not.
  ArmProbe({14, 5}, {4});
  g_after = AfterCheck{};
  sl::SetAfterCheckProbeForTest(AfterCheckProbe);  // part 1 only: part 2's stand-down runs with the stripes free
  const sl::Counts before = sl::Snapshot();
  const auto e = Drive(sub_823391D0, kSwapChains, 2, 0x5005);
  const sl::Counts after = sl::Snapshot();
  sl::SetAfterCheckProbeForTest(nullptr);
  g_probe.on = false;
  PrintDelta("wiring", before, after);
  std::printf("  after-check probe: calls %d held14 %d held5 %d stuck %llu checked %llu\n", g_after.calls,
              int(g_after.held14), int(g_after.held5), (unsigned long long)g_after.stuck,
              (unsigned long long)g_after.checked);
  // R13 (M4): the stuck check runs under the guard: the probe after the stuck loop sees both stripes still held, with
  // this call's stuck and checked (NOT stripes free: the release moved before the loop; NOT 0/0: the probe moved before
  // the loop).
  CHECK(g_after.calls == 1);
  CHECK(g_after.held14 && g_after.held5);
  CHECK(g_after.stuck == 1);
  CHECK(g_after.checked == 1);
  if (!Is(e, {{"imp sub_823391D0", kSwapChains}})) Print("sub_823391D0", e);
  CHECK(Is(e, {{"imp sub_823391D0", kSwapChains}}));
  CHECK(g_probe.calls == 1);
  CHECK(g_probe.ok);
  CHECK(FreeElsewhere(14));
  CHECK(FreeElsewhere(5));
  CHECK(FreeElsewhere(4));
  CHECK(after.calls - before.calls == 1);
  CHECK(after.stuck - before.stuck == 1);
  CHECK(after.checked - before.checked == 1);
  CHECK(after.timeouts - before.timeouts == 0);
  CHECK(after.contended - before.contended == 0);
  CHECK(after.migrated - before.migrated == 0);
  // The first call's counter line (INFO; the first stuck chain also logs one WARN line with the same fields).
  CHECK(CountLines("INFO DOA2U swap lock: calls=1 ") == 1);
  CHECK(CountLines("WARN DOA2U swap lock: calls=1 ") == 1);
  // R13 (M2): both lines (Record's INFO and Record's WARN formats) carry the reset step's three fields, appended after
  // enabled= (no reset call in this case yet).
  CHECK(CountLines2("INFO DOA2U swap lock: calls=1 ", " reset_calls=0 reset_contended=0 reset_timeouts=0") == 1);
  CHECK(CountLines2("WARN DOA2U swap lock: calls=1 ", " reset_calls=0 reset_contended=0 reset_timeouts=0") == 1);
  // 2. Stripe 14 held by another thread for the whole call: the wrapper takes 5, waits kTimeout on 14, gives 5 back and
  //    runs the body unlocked (stand down).
  {
    StripeHolder holder(14);
    CHECK(holder.got());
    ArmProbe({}, {5});
    const sl::Counts b2 = sl::Snapshot();
    const auto t0 = steady_clock::now();
    const auto e2 = Drive(sub_823391D0, kSwapChains, 2, 0x5005);
    const auto waited = duration_cast<milliseconds>(steady_clock::now() - t0).count();
    const sl::Counts a2 = sl::Snapshot();
    g_probe.on = false;
    holder.Release();
    PrintDelta("stand-down", b2, a2);
    std::printf("  stand-down call took %lld ms\n", (long long)waited);
    CHECK(Is(e2, {{"imp sub_823391D0", kSwapChains}}));
    CHECK(g_probe.calls == 1);
    CHECK(g_probe.ok);
    CHECK(a2.calls - b2.calls == 1);
    CHECK(a2.timeouts - b2.timeouts == 1);
    CHECK(a2.contended - b2.contended == 1);
    CHECK(waited >= 90);
  }
  // 3. R16 (m1): contended, then locked. Stripe 14 is held by another thread when the call starts and released about
  //    30 ms in, inside kTimeout (100 ms): the wrapper waits, takes 14 and runs the body locked. contended +1 with
  //    timeouts +0, the one fixture where the two flags differ (NOT timeouts +1: Record given timed_out as contended;
  //    NOT contended +0: the same with the arguments the other way).
  {
    StripeHolder holder(14);
    CHECK(holder.got());
    ArmProbe({14, 5}, {4});
    const sl::Counts b3 = sl::Snapshot();
    std::thread release([&holder] {  // bounded: one 30 ms sleep, then Release() (which joins within 5 s)
      std::this_thread::sleep_for(milliseconds(30));
      holder.Release();
    });
    const auto t0 = steady_clock::now();
    const auto e3 = Drive(sub_823391D0, kSwapChains, 2, 0x5005);
    const auto waited = duration_cast<milliseconds>(steady_clock::now() - t0).count();
    const sl::Counts a3 = sl::Snapshot();
    release.join();
    g_probe.on = false;
    PrintDelta("contended then locked", b3, a3);
    std::printf("  contended-then-locked call took %lld ms\n", (long long)waited);
    CHECK(Is(e3, {{"imp sub_823391D0", kSwapChains}}));
    CHECK(g_probe.calls == 1);
    CHECK(g_probe.ok);  // the body ran with stripes 14 and 5 held (locked, not stood down)
    CHECK(a3.calls - b3.calls == 1);
    CHECK(a3.contended - b3.contended == 1);
    CHECK(a3.timeouts - b3.timeouts == 0);
    CHECK(waited >= 20);  // it did wait for the holder (lower bound only)
  }
  CHECK(FreeElsewhere(14));
  if (g_failures) DumpLog();
}

// No DOA2U package: vanilla DOA4 costumes still populate chain+100 (82338538/82346888), so swap_lock still protects
// sub_823391D0's body on the owners' stripes and counts the call.
void CaseSwapLockHookInactive() {
  CHECK(!doa4::doa2u::Active());
  BuildSwapChains();
  ArmProbe({14, 5}, {});
  const sl::Counts before = sl::Snapshot();
  const auto e = Drive(sub_823391D0, kSwapChains, 2, 0x5005);
  const sl::Counts after = sl::Snapshot();
  g_probe.on = false;
  PrintDelta("inactive", before, after);
  CHECK(Is(e, {{"imp sub_823391D0", kSwapChains}}));
  CHECK(g_probe.calls == 1);
  CHECK(g_probe.ok);
  CHECK(after.calls - before.calls == 1);
  CHECK(after.checked - before.checked == 1);
  CHECK(after.stuck - before.stuck == 1);
}

// Counts outside 1..256: the body alone, no stripe, nothing counted; count 256 (the edge) is locked and counted.
void CaseSwapLockHookBounds() {
  InstallOnePackage("swapbounds");
  BuildSwapChains();
  for (const uint32_t count : {0u, 257u}) {
    ArmProbe({}, {14, 5});
    const sl::Counts before = sl::Snapshot();
    const auto e = Drive(sub_823391D0, kSwapChains, count, 0x5005);
    const sl::Counts after = sl::Snapshot();
    g_probe.on = false;
    std::printf("  count %u:", count);
    PrintDelta("bounds", before, after);
    CHECK(Is(e, {{"imp sub_823391D0", kSwapChains}}));
    CHECK(g_probe.calls == 1);
    CHECK(g_probe.ok);
    CHECK(after.calls - before.calls == 0);
  }
  // R13 (M4): count 256, the largest accepted (NOT refused as by `count >= 256`): 256 chains (0x00580000..0x00587000,
  // below kStack), every owner kOwnerB (stripe 5), every +100 = 0 (BuildSwapChains left chain 0's +100 = kSwapAlt, so
  // every chain is rewritten here). Locked on stripe 5 while the body runs; counted, no chain checked.
  for (uint32_t i = 0; i < 256; ++i) {
    const uint32_t chain = kSwapChains + i * kSwapStride;
    for (uint32_t k = 0; k < kSwapStride; k += 4) Put32(chain + k, 0);
    Put32(chain + 104, kOwnerB);
  }
  ArmProbe({5}, {});
  const sl::Counts before = sl::Snapshot();
  const auto e = Drive(sub_823391D0, kSwapChains, 256, 0x5005);
  const sl::Counts after = sl::Snapshot();
  g_probe.on = false;
  std::printf("  count 256:");
  PrintDelta("bounds", before, after);
  CHECK(Is(e, {{"imp sub_823391D0", kSwapChains}}));
  CHECK(g_probe.calls == 1);
  CHECK(g_probe.ok);
  CHECK(after.calls - before.calls == 1);
  CHECK(after.checked - before.checked == 0);
}

// DOA4_D2U_SWAPLOCK=off (set before the first wrapper call in this process): counted and checked, never locked.
void CaseSwapLockSwitchOff() {
#if defined(_WIN32)
  CHECK(_putenv_s("DOA4_D2U_SWAPLOCK", "off") == 0);
#else
  CHECK(setenv("DOA4_D2U_SWAPLOCK", "off", 1) == 0);
#endif
  InstallOnePackage("swapoff");
  BuildSwapChains();
  ArmProbe({}, {14, 5});
  const sl::Counts before = sl::Snapshot();
  const auto e = Drive(sub_823391D0, kSwapChains, 2, 0x5005);
  const sl::Counts after = sl::Snapshot();
  g_probe.on = false;
  PrintDelta("switch off", before, after);
  CHECK(Is(e, {{"imp sub_823391D0", kSwapChains}}));
  CHECK(g_probe.calls == 1);
  CHECK(g_probe.ok);
  CHECK(after.calls - before.calls == 1);
  CHECK(after.stuck - before.stuck == 1);
  CHECK(after.checked - before.checked == 1);
  CHECK(after.contended - before.contended == 0);
  CHECK(after.timeouts - before.timeouts == 0);
  // R13 (M2): the reset wrapper under the switch: unlocked (the chain at kSwapChains + kSwapStride is kOwnerB, stripe
  // 5; the one at kSwapChains is kOwnerA, stripe 14, so both are probed free), and still counted by RecordReset with
  // both flags false.
  ArmProbe({}, {14, 5});
  const sl::Counts b2 = sl::Snapshot();
  const auto e2 = Drive(sub_82338668, kSwapChains + kSwapStride, 0x6004, 0x6005);
  const sl::Counts a2 = sl::Snapshot();
  g_probe.on = false;
  PrintDelta("switch off reset", b2, a2);
  CHECK(Is(e2, {{"copy sub_82338668", kSwapChains + kSwapStride}}));
  CHECK(g_probe.calls == 1);
  CHECK(g_probe.ok);
  CHECK(a2.reset_calls - b2.reset_calls == 1);
  CHECK(a2.reset_contended - b2.reset_contended == 0);
  CHECK(a2.reset_timeouts - b2.reset_timeouts == 0);
  CHECK(a2.calls - b2.calls == 0);
}

// sub_82338668 (the reset step): the chain's owner stripe is held while the copy runs, and free afterwards.
void CaseSwapLockHookWiringReset() {
  InstallOnePackage("swapreset");
  for (uint32_t k = 0; k < kSwapStride; k += 4) Put32(kSwapChains + k, 0);
  Put32(kSwapChains + 104, kOwnerB);
  ArmProbe({5}, {14});
  const sl::Counts before = sl::Snapshot();
  const auto e = Drive(sub_82338668, kSwapChains, 0x6004, 0x6005);
  const sl::Counts after = sl::Snapshot();
  g_probe.on = false;
  CHECK(Is(e, {{"copy sub_82338668", kSwapChains}}));
  CHECK(g_probe.calls == 1);
  CHECK(g_probe.ok);
  CHECK(FreeElsewhere(5));
  CHECK(after.calls - before.calls == 0);  // RecordReset here, never Record (case swap_lock_reset_counts)
}

// R13 (M4): Guard takes its stripes in ascending order. Stripe 4 is held elsewhere; B's Guard({4, 5}) waits on 4 and
// has not taken 5 yet (NOT reverse order, which takes 5 first and then waits on 4). After the release B gets both.
void CaseSwapLockGuardOrder() {
  using namespace std::chrono;
  StripeHolder holder(4);
  CHECK(holder.got());
  std::atomic<bool> entering{false}, b_locked{false}, b_contended{false};
  std::thread b([&] {
    entering.store(true);
    sl::Guard g({4, 5}, milliseconds(1000));
    b_locked.store(g.locked());
    b_contended.store(g.contended());
  });
  const auto give_up = steady_clock::now() + seconds(1);
  while (!entering.load() && steady_clock::now() < give_up) std::this_thread::yield();
  CHECK(entering.load());
  // R16 (m3): 200 ms (was 50) for B to reach its wait on 4 after `entering`; B's own bound stays 1000 ms.
  std::this_thread::sleep_for(milliseconds(200));
  CHECK(FreeElsewhere(5));
  holder.Release();
  b.join();  // bounded by B's own 1 s guard timeout
  std::printf("  guard order: B locked %d contended %d\n", int(b_locked.load()), int(b_contended.load()));
  CHECK(b_locked.load());
  CHECK(b_contended.load());
}

// R13 (M2): the reset wrapper's calls, contention and stand-downs are counted (RecordReset), never in `calls`.
void CaseSwapLockResetCounts() {
  using namespace std::chrono;
  InstallOnePackage("swapresetcounts");
  for (uint32_t k = 0; k < kSwapStride; k += 4) Put32(kSwapChains + k, 0);
  Put32(kSwapChains + 104, kOwnerB);  // stripe 5
  // (a) A plain call: counted, no flag, no log line (RecordReset writes no INFO line, and no WARN without a timeout).
  const sl::Counts b1 = sl::Snapshot();
  const auto e1 = Drive(sub_82338668, kSwapChains, 0x6004, 0x6005);
  const sl::Counts a1 = sl::Snapshot();
  PrintDelta("reset", b1, a1);
  CHECK(Is(e1, {{"copy sub_82338668", kSwapChains}}));
  CHECK(a1.reset_calls - b1.reset_calls == 1);
  CHECK(a1.reset_contended - b1.reset_contended == 0);
  CHECK(a1.reset_timeouts - b1.reset_timeouts == 0);
  CHECK(a1.calls - b1.calls == 0);
  CHECK(CountLines("DOA2U swap lock:") == 0);
  // (b) Stripe 5 held by another thread for the whole call: the wrapper waits kTimeout, stands down (the copy runs
  //     unlocked) and counts a contended, timed-out reset call, with one warning.
  const sl::Counts b2 = sl::Snapshot();
  {
    StripeHolder holder(5);
    CHECK(holder.got());
    const auto t0 = steady_clock::now();
    const auto e2 = Drive(sub_82338668, kSwapChains, 0x6004, 0x6005);
    const auto waited = duration_cast<milliseconds>(steady_clock::now() - t0).count();
    const sl::Counts a2 = sl::Snapshot();
    holder.Release();
    PrintDelta("reset stand-down", b2, a2);
    std::printf("  reset stand-down call took %lld ms\n", (long long)waited);
    CHECK(Is(e2, {{"copy sub_82338668", kSwapChains}}));
    CHECK(a2.reset_calls - b2.reset_calls == 1);
    CHECK(a2.reset_contended - b2.reset_contended == 1);
    CHECK(a2.reset_timeouts - b2.reset_timeouts == 1);
    CHECK(a2.calls - b2.calls == 0);
    CHECK(waited >= 90);
  }
  // (b2) R16 (m2): a second stand-down. Counted (reset_timeouts +2 since before (b)), and no second warning: the WARN
  //      is one-shot (NOT one per timed-out call, whose second line would carry reset_timeouts=2; see the end).
  {
    StripeHolder holder(5);
    CHECK(holder.got());
    const auto e3 = Drive(sub_82338668, kSwapChains, 0x6004, 0x6005);
    const sl::Counts a3 = sl::Snapshot();
    holder.Release();
    PrintDelta("reset stand-down x2", b2, a3);
    CHECK(Is(e3, {{"copy sub_82338668", kSwapChains}}));
    CHECK(a3.reset_timeouts - b2.reset_timeouts == 2);
  }
  // (c) R16 (m1): contended, then locked. Stripe 5 is held by another thread when the call starts and released about
  //     30 ms in, inside kTimeout (100 ms): the copy runs with stripe 5 held. reset_contended +1 with reset_timeouts +0,
  //     the one fixture where the two flags differ (NOT reset_contended +0 / reset_timeouts +1: RecordReset swaps them).
  {
    StripeHolder holder(5);
    CHECK(holder.got());
    ArmProbe({5}, {14});
    const sl::Counts b4 = sl::Snapshot();
    std::thread release([&holder] {  // bounded: one 30 ms sleep, then Release() (which joins within 5 s)
      std::this_thread::sleep_for(milliseconds(30));
      holder.Release();
    });
    const auto t0 = steady_clock::now();
    const auto e4 = Drive(sub_82338668, kSwapChains, 0x6004, 0x6005);
    const auto waited = duration_cast<milliseconds>(steady_clock::now() - t0).count();
    const sl::Counts a4 = sl::Snapshot();
    release.join();
    g_probe.on = false;
    PrintDelta("reset contended then locked", b4, a4);
    std::printf("  reset contended-then-locked call took %lld ms\n", (long long)waited);
    CHECK(Is(e4, {{"copy sub_82338668", kSwapChains}}));
    CHECK(g_probe.calls == 1);
    CHECK(g_probe.ok);  // the copy ran with stripe 5 held (locked, not stood down)
    CHECK(a4.reset_calls - b4.reset_calls == 1);
    CHECK(a4.reset_contended - b4.reset_contended == 1);
    CHECK(a4.reset_timeouts - b4.reset_timeouts == 0);
    CHECK(a4.calls - b4.calls == 0);
    CHECK(waited >= 20);  // it did wait for the holder (lower bound only)
  }
  // One warning over the whole case, from (b): the first line pins its value, the second counts every RecordReset
  // WARN line whatever its value (each format line carries ` reset_timeouts=`).
  CHECK(CountLines2("WARN DOA2U swap lock:", "reset_timeouts=1") == 1);
  CHECK(CountLines2("WARN DOA2U swap lock:", " reset_timeouts=") == 1);
  CHECK(FreeElsewhere(5));
  if (g_failures) DumpLog();
}

// ---- DOA2U fix 5 Task 2: select-box portraits (rulings R1, P4, P6, P7, P9, P13) ---------------------------------------
// APPLY (neck_apply) decides per player p, stamped with the frame counter; the box draw's wrapper (sub_8252B020) moves
// panel p's camera record c (shape V) while the generated body runs, then puts every word back and re-copies the last
// drawn panel's camera. Fixtures build on fix 4's (player 0 in slot 0, character 8, row A). The camera records hold
// distinct floats; the moved words expected inside the body are the test's own float arithmetic on the words it wrote:
// eye y (+172) and aim y (+188) minus r, row 3 [j] + r * row 1 [j] for view (+400) and view_proj (+528), nothing else.
// A case drives its frames as the game does (APPLY, the box draw, RESTORE), then plain frames until neck_calls reaches
// 600, where the portrait progress line rides on the neck progress line.
// The raise needs a row. Task 5 compiled the measured table, which has a row for the fixtures' character 8 (and for 3),
// so a case with no accepted override moves by the compiled r = RaiseFor(kRows, 8, -1) in every build; the test build's
// cases with an accepted env override (the runner's second argument "" /DDOA4_DOA2U_PORTRAIT_TEST) move by the
// override's rows, which replace the compiled table entirely. portrait_zero_row keeps the no-row answer (character 10).
namespace portrait = doa4::doa2u_portrait;
void SetPortraitEnv(const char* value) {
#if defined(_WIN32)
  CHECK(_putenv_s("DOA4_DOA2U_PORTRAIT_TEST", value) == 0);
#else
  CHECK(setenv("DOA4_DOA2U_PORTRAIT_TEST", value, 1) == 0);
#endif
}
// Camera records 0..5: word k of record c = 0.125 + 0.0625 c + 0.001 k (row 1 and row 3 non-zero, every record distinct).
void FillCameras() {
  for (uint32_t c = 0; c <= kCameraCount; ++c)
    for (uint32_t k = 0; k < kCameraStride / 4; ++k) PutF(CamAt(c) + 4 * k, 0.125f + 0.0625f * float(c) + 0.001f * float(k));
}
// Panel p: enable byte, camera index c, character byte 10 + p, viewport x 16 p, y 64, w 320, h 128.
void BoxPanel(uint32_t p, uint32_t c, bool on) {
  Guest()[kBoxEnableAt + p] = on ? 1 : 0;
  Put32(RecAt(p) + 12, c);
  Guest()[RecAt(p) + 25] = uint8_t(10 + p);
  PutF(RecAt(p) + 28, 16.0f * float(p));
  PutF(RecAt(p) + 32, 64.0f);
  PutF(RecAt(p) + 36, 320.0f);
  PutF(RecAt(p) + 40, 128.0f);
}
void BoxGate(uint32_t word) { Put32(kBoxRecords, word); }  // after BoxPanel: panel 3's viewport does not reach it
void SetFrame(uint32_t f) { Put32(kFrameAt, f); }
// One call of the box draw's wrapper with known registers; *out = the context as the wrapper left it.
std::vector<Event> BoxDraw(PPCContext* out = nullptr) {
  g_events.clear();
  PPCContext ctx{};
  ctx.r3.u64 = 0x4303;
  ctx.r4.u64 = 0x4304;
  ctx.r5.u64 = 0x4305;
  ctx.r31.u64 = 0x4331;
  ctx.f1.f64 = 2.5;
  ctx.lr = 0x4399;
  sub_8252B020(ctx, Guest());
  if (out) *out = ctx;
  return g_events;
}
void PortraitFrames(int n, bool box) {
  for (int i = 0; i < n; ++i) {
    NeckApply();
    if (box) BoxDraw();
    NeckRestore();
  }
}
float BeF(const Bytes& b, size_t at) {
  return std::bit_cast<float>(uint32_t(b[at]) << 24 | uint32_t(b[at + 1]) << 16 | uint32_t(b[at + 2]) << 8 | uint32_t(b[at + 3]));
}
void PutBeF(Bytes& b, size_t at, float f) {
  const uint32_t u = std::bit_cast<uint32_t>(f);
  for (size_t i = 0; i < 4; ++i) b[at + i] = uint8_t(u >> (24 - 8 * i));
}
// The records `cams` with camera c lowered by r (shape V), the test's own arithmetic.
Bytes Lowered(Bytes cams, uint32_t c, float r) {
  const size_t at = size_t(c) * kCameraStride;
  PutBeF(cams, at + 172, BeF(cams, at + 172) - r);
  PutBeF(cams, at + 188, BeF(cams, at + 188) - r);
  for (const size_t m : {size_t(400), size_t(528)})
    for (size_t j = 0; j < 4; ++j) PutBeF(cams, at + m + 48 + 4 * j, BeF(cams, at + m + 48 + 4 * j) + r * BeF(cams, at + m + 16 + 4 * j));
  return cams;
}
bool AllInside(const Bytes& want) {
  bool ok = !g_box.inside.empty();
  for (const auto& b : g_box.inside) ok = ok && b == want;
  return ok;
}
// Every record set in `seen` is `want` (true for an empty list: the callers check the size first).
bool AllAre(const std::vector<Bytes>& seen, const Bytes& want) {
  return std::all_of(seen.begin(), seen.end(), [&](const Bytes& b) { return b == want; });
}
struct PortraitCountsT {
  uint64_t raised = 0, skipped_unkeyed = 0, skipped_fight = 0, zero_row = 0, stale = 0, shared_c = 0, bad_c = 0,
           key_conflict = 0, late_restore = 0;
};
// Exactly one portrait progress line, and it is this one (the brief's names, in its order).
void CheckPortraitProgress(const PortraitCountsT& c) {
  const auto n = [](uint64_t v) { return std::to_string(v); };
  const std::string want = "INFO DOA2U portrait progress: raised=" + n(c.raised) + " skipped_unkeyed=" +
                           n(c.skipped_unkeyed) + " skipped_fight=" + n(c.skipped_fight) + " zero_row=" + n(c.zero_row) +
                           " stale=" + n(c.stale) + " shared_c=" + n(c.shared_c) + " bad_c=" + n(c.bad_c) +
                           " key_conflict=" + n(c.key_conflict) + " late_restore=" + n(c.late_restore);
  const int lines = CountLines("DOA2U portrait progress:"), exact = CountExact(want);
  if (lines != 1 || exact != 1) std::printf("  expected one line: %s\n", want.c_str());
  CHECK(lines == 1);
  CHECK(exact == 1);
}
// The first log line that starts with `prefix`, or "".
std::string LineStarting(const std::string& prefix) {
  for (const auto& line : doa4_test_log::Lines())
    if (line.rfind(prefix, 0) == 0) return line;
  return "";
}
// The number after " <name>=" in `line`, or NaN.
double FieldOf(const std::string& line, const std::string& name) {
  const size_t at = line.find(" " + name + "=");
  if (at == std::string::npos) return std::nan("");
  try {
    return std::stod(line.substr(at + name.size() + 2));
  } catch (...) {
    return std::nan("");
  }
}

// DOA2U portrait fixture helper (DOA3 Task 6): same as NeckSetupA, with "doa2u/" prefix so IsDoa2uNames passes.
NeckFx PortraitSetupA(const Scratch& s) {
  InstallNeck({NeckEntry(s, "doa2u/neckA", BuildResource(), &kRowA)});
  Bind(kModel);
  const NeckFx fx = NeckGuest(0, 0, 0, kRowA.character);
  NeckOwner(0, 0, kHolder, kModel);
  CheckNeckFixture(fx, kRowA.v);
  return fx;
}

// (portrait_d) Retail and neck-less (both builds): slot 0 = player 0 with the neck package (fix 4 moves it), slot 1 =
// player 1 with a registered DOA2U package without a neck role, slot 2 = player 2 retail (never bound); all three in the
// box. No override, so the compiled table answers player 0 (character 8, key -1: "doa2u/neckA") its row r (non-zero, checked
// first): panel 0's camera 0 is lowered by r inside each of the 600 box draws; the body reaches the loop end
// (loop_end), where every word goes back bit-exact and the re-copy runs twice (sub_8231D750, sub_8231DCD8) seeing every
// word back. Fix 4's counters on this fixture are its own (calls 600, corrections 600: slots 1 and 2 are not neck
// calls); the portrait line: player 0 raised 600, player 1 skipped_unkeyed 600, player 2 nothing, late_restore 0.
void CasePortraitRetailAndNeckless() {
  const float r = portrait::RaiseFor(portrait::kRows, kRowA.character, -1);
  CHECK(r != 0.0f);
  Scratch s("portrait_d");
  InstallNeck({NeckEntry(s, "doa2u/neckA", BuildResource(), &kRowA), NeckEntry(s, "plain", BuildResource2(), nullptr)});
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  NeckGuest(0, 0, 0, kRowA.character);
  NeckGuest(1, 1, 1, kRowA.character);
  NeckGuest(2, 2, 2, kRowA.character);
  NeckOwner(0, 0, kHolder, kModel);
  NeckOwner(1, 1, kHolder2, kModelB);
  NeckOwner(2, 2, kNeckHolder3, kModel2);
  Put32(kModel2, kResource);  // never bound
  FillCameras();
  for (uint32_t p = 0; p < 3; ++p) BoxPanel(p, p, true);
  BoxPanel(3, 3, false);
  BoxGate(1);
  SetFrame(100);
  const Bytes before = Cameras(), want = Lowered(before, 0, r);
  CHECK(want != before);
  g_box = {};
  g_box.loop_end = true;
  PortraitFrames(600, true);
  CHECK(g_box.calls == 600);
  CHECK(AllInside(want));
  CHECK(g_box.recopy.size() == 1200 && AllAre(g_box.recopy, before));
  CHECK(g_box.at_end.size() == 600 && AllAre(g_box.at_end, before));
  CHECK(Cameras() == before);
  CheckNeckProgress({.corrections = 600});
  CheckPortraitProgress({.raised = 600, .skipped_unkeyed = 600});
  CHECK(CountLines("DOA2U portrait override") == 0);  // env unset: no line
  if (g_failures) DumpLog();
}

// (portrait_c) Not in the box (both builds): 300 frames with the box gate's first term 0 ([0x82E762B0] == 0, panel 0
// enabled), then 300 with its second term 0 (the word set, panel 0's enable byte 0). Every one counts skipped_fight;
// nothing moves. Character 8 has a row in every build (the compiled table; in the test build the override "8=0.05"), so
// a dropped term would raise instead.
void CasePortraitNotInBox() {
#ifdef DOA4_DOA2U_PORTRAIT_TEST
  SetPortraitEnv("8=0.05");
#endif
  Scratch s("portrait_c");
  PortraitSetupA(s);
  FillCameras();
  BoxPanel(0, 1, true);
  BoxGate(0);
  SetFrame(100);
  const Bytes before = Cameras();
  g_box = {};
  PortraitFrames(300, true);
  BoxPanel(0, 1, false);
  BoxGate(1);
  PortraitFrames(300, true);
  CHECK(g_box.calls == 600);
  CHECK(AllInside(before));
  CHECK(g_box.recopy.empty());
  CHECK(Cameras() == before);
  CheckNeckProgress({.corrections = 600});
  CheckPortraitProgress({.skipped_fight = 600});
  if (g_failures) DumpLog();
}

// (portrait_mix_conflict, review M-2; both builds) One package under two names that disagree on NN
// ("doa2u/gen03 gen03-pv.tpr", "doa2u/gen04 gen04-pv.tpr": same bytes, so one package with both names) on part 0 of
// slot 0 (player 0), a retail (never bound) model on part 1: fix 4's `mix` (calls 600, mix 600); the portrait line
// counts skipped_unkeyed 600 (the mix branch) and key_conflict 600 (the names' keys 3 and 4 differ).
void CasePortraitMixAndConflict() {
  Scratch s("portrait_mix");
  const Hash h = BuildResource();
  bool threw = false;
  const auto r = InstallNoThrow({NeckEntry(s, "doa2u/gen03 gen03-pv.tpr", h, &kRowA),
                                 NeckEntry(s, "doa2u/gen04 gen04-pv.tpr", h, &kRowA)}, &threw);
  CHECK(!threw && r.loaded == 1 && r.refused.empty());
  Bind(kModel);
  NeckGuest(0, 0, 0, kRowA.character);
  NeckOwner(0, 0, kHolder, kModel, kNeckHolder3, kModel2);
  Put32(kModel2, kResource);  // never bound
  FillCameras();
  BoxPanel(0, 1, true);
  BoxGate(1);
  SetFrame(100);
  PortraitFrames(600, true);
  CheckNeckProgress({.mix = 600});
  CheckPortraitProgress({.skipped_unkeyed = 600, .key_conflict = 600});
  if (g_failures) DumpLog();
}

// (portrait_zero_row, Task 5; all builds, no env) The compiled table has no row for the neck package's character: (a)'s
// fixture with the neck row's and the slot's character 10 (no DOA2U costumes, so no compiled row; checked first), key -1
// (KeyFromNames of "doa2u/neckA"), panel 0 (camera 1) enabled, box gate on. Fix 4 still moves the head (corrections 600);
// r = 0, so zero_row 600: nothing moves inside the body, and with the loop end reached no re-copy runs.
void CasePortraitZeroRow() {
  const NeckRowSpec row10 = {10, kRowA.v};
  CHECK(portrait::RaiseFor(portrait::kRows, uint8_t(row10.character), -1) == 0.0f);
  Scratch s("portrait_zero_row");
  InstallNeck({NeckEntry(s, "doa2u/neckA", BuildResource(), &row10)});
  Bind(kModel);
  const NeckFx fx = NeckGuest(0, 0, 0, row10.character);
  NeckOwner(0, 0, kHolder, kModel);
  CheckNeckFixture(fx, row10.v);
  FillCameras();
  BoxPanel(0, 1, true);
  BoxGate(1);
  SetFrame(100);
  const Bytes before = Cameras();
  g_box = {};
  g_box.loop_end = true;
  PortraitFrames(600, true);
  CHECK(g_box.calls == 600);
  CHECK(AllInside(before));
  CHECK(g_box.recopy.empty());
  CHECK(Cameras() == before);
  CheckNeckProgress({.corrections = 600});
  CheckPortraitProgress({.zero_row = 600});
  if (g_failures) DumpLog();
}

// Review N-3 cases (Task 5; all builds, no env): (b)'s panels (0: camera 1, player 0 with "doa2u/neckA"; 1: camera 2, no owner)
// with the compiled r for character 8 (non-zero, checked first). G and G2 are game values no fixture word holds.
constexpr float kGameEyeY = 7.25f, kGameEyeX = -3.5f;
Bytes PortraitN3Setup(const Scratch& s) {
  PortraitSetupA(s);
  FillCameras();
  BoxPanel(0, 1, true);
  BoxPanel(1, 2, true);
  BoxGate(1);
  SetFrame(100);
  return Cameras();
}
// (portrait_late_rewritten) A throw out of the body leaves camera 1 lowered (under this runner's /EHsc the wrapper's
// scope guard is skipped; checked as a precondition: if it ran, the case says so and stops, as it would be vacuous).
// Before the next box draw the "game" writes two words of camera 1: eye y (+172), which the lowering moved, to G
// (neither its original nor its lowered value), and eye x (+168), which the lowering left as it was, to G2 (not its
// original). The next BEFORE's late put-back restores only the words that still hold the value lowering wrote: both
// rewritten words keep the game's values, every other word goes back. That BEFORE then saves the records as its
// baseline (base2 = before with the two words rewritten) and lowers again: inside the body Lowered(base2, 1, r). The
// body does not reach the loop end, so AFTER puts base2 back. late_restore 2 (the late path counts once though it left
// two words, and AFTER once); raised 600 (2 box frames + 598 plain ones).
void CasePortraitLateRewritten() {
  const float r = portrait::RaiseFor(portrait::kRows, kRowA.character, -1);
  CHECK(r != 0.0f);
  Scratch s("portrait_late_rewritten");
  const Bytes before = PortraitN3Setup(s), lowered = Lowered(before, 1, r);
  const size_t at = kCameraStride;  // camera 1 within Cameras()
  CHECK(kGameEyeY != BeF(before, at + 172) && kGameEyeY != BeF(lowered, at + 172));
  CHECK(BeF(lowered, at + 168) == BeF(before, at + 168) && kGameEyeX != BeF(before, at + 168));
  NeckApply();
  g_box = {};
  g_box.raise = true;
  bool threw = false;
  try {
    BoxDraw();
  } catch (const std::runtime_error&) {
    threw = true;
  }
  CHECK(threw);
  const bool left_moved = Cameras() != before;
  CHECK(left_moved);
  if (!left_moved) {
    std::printf("  vacuous here: the scope guard ran after the throw, so the late put-back never runs\n");
    return;
  }
  CHECK(Cameras() == lowered);
  NeckRestore();
  PutF(CamAt(1) + 172, kGameEyeY);  // the game, between the frames
  PutF(CamAt(1) + 168, kGameEyeX);
  Bytes base2 = before;
  PutBeF(base2, at + 172, kGameEyeY);
  PutBeF(base2, at + 168, kGameEyeX);
  NeckApply();
  g_box = {};
  BoxDraw();
  CHECK(AllInside(Lowered(base2, 1, r)));
  CHECK(Cameras() == base2);
  CHECK(g_box.recopy.empty());
  NeckRestore();
  PortraitFrames(598, false);
  CheckPortraitProgress({.raised = 600, .late_restore = 2});
  if (g_failures) DumpLog();
}
// (portrait_rewritten_in_body) Pins the put-backs N-3 leaves unconditional. The "game" rewrites camera 1's eye y (+172,
// moved by the lowering) to G inside the body (`during`, after the body's own record of the cameras). Frame 1 reaches the
// loop end: its put-back restores every word, G's word included, before the re-copy (at_end and both re-copies see
// `before`). Frame 2 does not reach the loop end: AFTER restores every word, G's included (late_restore 1). raised 600.
void CasePortraitRewrittenInBody() {
  const float r = portrait::RaiseFor(portrait::kRows, kRowA.character, -1);
  CHECK(r != 0.0f);
  Scratch s("portrait_rewritten_in_body");
  const Bytes before = PortraitN3Setup(s), lowered = Lowered(before, 1, r);
  CHECK(kGameEyeY != BeF(before, kCameraStride + 172) && kGameEyeY != BeF(lowered, kCameraStride + 172));
  const auto game = [] { PutF(CamAt(1) + 172, kGameEyeY); };
  g_box = {};
  g_box.loop_end = true;
  g_box.during = game;
  NeckApply();
  BoxDraw();
  NeckRestore();
  CHECK(AllInside(lowered));
  CHECK(g_box.at_end.size() == 1 && g_box.at_end[0] == before);
  CHECK(g_box.recopy.size() == 2 && AllAre(g_box.recopy, before));
  CHECK(Cameras() == before);  // frame 1: the loop end's put-back
  g_box = {};
  g_box.during = game;
  NeckApply();
  BoxDraw();
  NeckRestore();
  CHECK(AllInside(lowered));
  CHECK(g_box.recopy.empty());
  CHECK(Cameras() == before);  // frame 2: AFTER's put-back
  g_box = {};
  PortraitFrames(598, false);
  CheckPortraitProgress({.raised = 600, .late_restore = 1});
  if (g_failures) DumpLog();
}

#ifndef DOA4_DOA2U_PORTRAIT_TEST
// (portrait_env) The default build ignores the override env: no override line, no instrument line. The env's "8=0.05" is
// not what moves: the compiled table's r for character 8 (non-zero and not 0.05, checked first) lowers panel 0's camera 1
// inside each of the 600 box draws; the body reaches the loop end, where every word goes back and the re-copy (twice per
// draw) sees every word back. raised 600, late_restore 0.
void CasePortraitDefaultIgnoresEnv() {
  const float r = portrait::RaiseFor(portrait::kRows, kRowA.character, -1);
  CHECK(r != 0.0f);
  CHECK(r != 0.05f);
  SetPortraitEnv("8=0.05");
  Scratch s("portrait_env");
  PortraitSetupA(s);
  FillCameras();
  BoxPanel(0, 1, true);
  BoxGate(1);
  SetFrame(100);
  const Bytes before = Cameras(), want = Lowered(before, 1, r);
  CHECK(want != before && want != Lowered(before, 1, 0.05f));
  g_box = {};
  g_box.loop_end = true;
  PortraitFrames(600, true);
  CHECK(AllInside(want));
  CHECK(g_box.recopy.size() == 1200 && AllAre(g_box.recopy, before));
  CHECK(g_box.at_end.size() == 600 && AllAre(g_box.at_end, before));
  CHECK(Cameras() == before);
  CheckPortraitProgress({.raised = 600});
  CHECK(CountLines("DOA2U portrait override") == 0);
  CHECK(CountLines("DOA2U box eyes:") == 0);
  if (g_failures) DumpLog();
}
#else
// (portrait_b) Applied: package "doa2u/gen03 gen03-pv.tpr" (key 3) on player 0, override "8.3=0.05" (only key 3 of
// character 8 has a row). Panels 0 (c = 1) and 1 (c = 2, no owner) enabled, panel 2 (c = 3) and 3 (c = 4) disabled: the
// last drawn panel is 1 (c = 2), neither panel 0 (c = 1) nor a disabled higher one. Inside the body camera 1 is lowered
// by 0.05 and every other word is as written; after the wrapper every word is back; the re-copy runs after the restore,
// once each, with r3 = 2 and the box's return addresses (0x8252B100, 0x8252B104), and every register is as the body
// left it.
void CasePortraitApplied() {
  SetPortraitEnv("8.3=0.05");
  Scratch s("portrait_b");
  InstallNeck({NeckEntry(s, "doa2u/gen03 gen03-pv.tpr", BuildResource(), &kRowA)});
  Bind(kModel);
  NeckGuest(0, 0, 0, kRowA.character);
  NeckOwner(0, 0, kHolder, kModel);
  CHECK(CountExact("INFO DOA2U portrait override: 1 rows") == 1);
  FillCameras();
  BoxPanel(0, 1, true);
  BoxPanel(1, 2, true);
  BoxPanel(2, 3, false);
  BoxPanel(3, 4, false);
  BoxGate(1);
  SetFrame(100);
  const Bytes before = Cameras(), want = Lowered(before, 1, 0.05f);
  CHECK(want != before);
  NeckApply();
  Put32(kTwoD, 0);
  g_box = {};
  g_box.loop_end = true;  // fix round 1 (P15): the body reaches the loop end, then runs its final step
  g_box.tail = true;
  PPCContext after{};
  const auto e = BoxDraw(&after);
  CHECK(g_box.calls == 1);
  CHECK(AllInside(want));
  CHECK(Cameras() == before);
  const bool order = Is(e, {{"imp sub_8252B020", 0x4303}, {"loop end", 0x8252B17C}, {"guest sub_8231D750", 2, 0x8252B100},
                            {"guest sub_8231DCD8", 0, 0x8252B104}, {"final step"}});
  if (!order) Print("box", e);
  CHECK(order);
  CHECK(g_box.recopy.size() == 2 && g_box.recopy[0] == before && g_box.recopy[1] == before);
  CHECK(g_box.at_end.size() == 1 && g_box.at_end[0] == before);  // put back at the loop end, before the final step
  CHECK(Get32(kTwoD) == kTwoDWord);                               // the final step's word survives the wrapper (C-1)
  CHECK(g_box.end_regs_kept);                                      // the re-copy's context is put back (ContextGuard)
  CHECK(after.r3.u64 == kClobber + 3 && after.r4.u64 == kClobber + 4 && after.r5.u64 == kClobber + 5);
  CHECK(after.r31.u64 == 0x4331 && after.f1.f64 == 2.5 && after.lr == 0x4399);
  NeckRestore();
  PortraitFrames(599, false);
  CheckPortraitProgress({.raised = 600});
  CheckNeckProgress({.corrections = 600});
  if (g_failures) DumpLog();
}

// Fix round 1 (P15) cases. Setup: (b)'s panels and override with package doa2u/neckA (character 8, override "8=0.05").
Bytes PortraitMovedSetup(const Scratch& s) {
  PortraitSetupA(s);
  FillCameras();
  BoxPanel(0, 1, true);
  BoxPanel(1, 2, true);
  BoxGate(1);
  SetFrame(100);
  Put32(kTwoD, 0);
  return Cameras();
}
// (portrait_no_loop_end) The body never reaches the loop end: after the wrapper every word is back, no re-copy ran, the
// final step's word stands, late_restore 1.
void CasePortraitNoLoopEnd() {
  SetPortraitEnv("8=0.05");
  Scratch s("portrait_nle");
  const Bytes before = PortraitMovedSetup(s);
  NeckApply();
  g_box = {};
  g_box.tail = true;
  const auto e = BoxDraw();
  CHECK(AllInside(Lowered(before, 1, 0.05f)));
  CHECK(Cameras() == before);
  CHECK(Is(e, {{"imp sub_8252B020", 0x4303}, {"final step"}}));
  CHECK(g_box.recopy.empty());
  CHECK(Get32(kTwoD) == kTwoDWord);
  NeckRestore();
  PortraitFrames(599, false);
  CheckPortraitProgress({.raised = 600, .late_restore = 1});
  if (g_failures) DumpLog();
}
// (portrait_throw) A throw out of the body (review M-1). Under this runner's /EHsc the wrapper's scope guard may not run
// (the body is extern "C"; observed: it did not), so the case pins the outcome that must hold either way: by the next
// box draw the camera is back to the baseline before it is saved again. The next frame's body sees it lowered ONCE
// (not twice), every word is back after it, no re-copy ran, and late_restore counts the throw frame once.
void CasePortraitThrowRestored() {
  SetPortraitEnv("8=0.05");
  Scratch s("portrait_throw");
  const Bytes before = PortraitMovedSetup(s), want = Lowered(before, 1, 0.05f);
  NeckApply();
  g_box = {};
  g_box.raise = true;
  bool threw = false;
  try {
    BoxDraw();
  } catch (const std::runtime_error&) {
    threw = true;
  }
  CHECK(threw);
  std::printf("  after the throw the camera is %s\n", Cameras() == before ? "back (scope guard ran)" : "still moved");
  NeckRestore();
  NeckApply();
  g_box = {};
  BoxDraw();
  CHECK(AllInside(want));
  CHECK(Cameras() == before);
  CHECK(g_box.recopy.empty());
  NeckRestore();
  PortraitFrames(598, false);
  CheckPortraitProgress({.raised = 600, .late_restore = 2});
  if (g_failures) DumpLog();
}
// (portrait_other_lr) sub_82733A90 reached with another return address (0x8252B180): the bridge does nothing (the camera
// is still lowered after it, no re-copy); the fallback puts it back, late_restore 1.
void CasePortraitLoopEndOtherLr() {
  SetPortraitEnv("8=0.05");
  Scratch s("portrait_lr");
  const Bytes before = PortraitMovedSetup(s);
  NeckApply();
  g_box = {};
  g_box.loop_end = true;
  g_box.loop_end_lr = 0x8252B180;
  const auto e = BoxDraw();
  CHECK(g_box.at_end.size() == 1 && g_box.at_end[0] == Lowered(before, 1, 0.05f));
  CHECK(Is(e, {{"imp sub_8252B020", 0x4303}, {"loop end", 0x8252B180}}));
  CHECK(Cameras() == before);
  NeckRestore();
  PortraitFrames(599, false);
  CheckPortraitProgress({.raised = 600, .late_restore = 1});
  if (g_failures) DumpLog();
}

// (portrait_a) Stale: APPLY at frame 100 decides r = 0.05; the box draws with the counter at 101: nothing moves, no
// re-copy, stale 1.
void CasePortraitStale() {
  SetPortraitEnv("8=0.05");
  Scratch s("portrait_a");
  PortraitSetupA(s);
  FillCameras();
  BoxPanel(0, 1, true);
  BoxGate(1);
  SetFrame(100);
  NeckApply();
  SetFrame(101);
  const Bytes before = Cameras();
  g_box = {};
  const auto e = BoxDraw();
  CHECK(AllInside(before));
  CHECK(Is(e, {{"imp sub_8252B020", 0x4303}}));
  CHECK(Cameras() == before);
  NeckRestore();
  PortraitFrames(599, false);
  CheckPortraitProgress({.raised = 600, .stale = 1});
  if (g_failures) DumpLog();
}

// (portrait_e) Two enabled panels with one camera: panel 0 (raised) and panel 1 both c = 1: neither moves, shared_c 1.
void CasePortraitSharedCamera() {
  SetPortraitEnv("8=0.05");
  Scratch s("portrait_e");
  PortraitSetupA(s);
  FillCameras();
  BoxPanel(0, 1, true);
  BoxPanel(1, 1, true);
  BoxGate(1);
  SetFrame(100);
  NeckApply();
  const Bytes before = Cameras();
  g_box = {};
  const auto e = BoxDraw();
  CHECK(AllInside(before));
  CHECK(Is(e, {{"imp sub_8252B020", 0x4303}}));
  NeckRestore();
  PortraitFrames(599, false);
  CheckPortraitProgress({.raised = 600, .shared_c = 1});
  if (g_failures) DumpLog();
}

// (portrait_bad_c) Camera index outside records 0..4 (the allocator sub_8231C348 scans five): c = 5, then c = -1. Neither
// moves (record 5 lies past the array), bad_c 2.
void CasePortraitBadCamera() {
  SetPortraitEnv("8=0.05");
  Scratch s("portrait_bad_c");
  PortraitSetupA(s);
  FillCameras();
  BoxPanel(0, 5, true);
  BoxGate(1);
  SetFrame(100);
  const Bytes before = Cameras();
  g_box = {};
  NeckApply();
  BoxDraw();
  NeckRestore();
  Put32(RecAt(0) + 12, 0xFFFFFFFFu);
  NeckApply();
  BoxDraw();
  NeckRestore();
  CHECK(g_box.calls == 2);
  CHECK(AllInside(before));
  CHECK(g_box.recopy.empty());
  PortraitFrames(598, false);
  CheckPortraitProgress({.raised = 600, .bad_c = 2});
  if (g_failures) DumpLog();
}

// (portrait_g) No neck mutex is held across the generated body: inside it another thread runs RESTORE (the four neck
// mutexes) and comes back within 2 s.
void CasePortraitNoLockInsideBody() {
  SetPortraitEnv("8=0.05");
  Scratch s("portrait_g");
  PortraitSetupA(s);
  FillCameras();
  BoxPanel(0, 1, true);
  BoxGate(1);
  SetFrame(100);
  const Bytes want = Lowered(Cameras(), 1, 0.05f);
  NeckApply();
  bool came_back = false;
  g_box = {};
  g_box.during = [&] {
    std::mutex mu;
    std::condition_variable cv;
    bool done = false;
    std::thread other([&] {
      PPCContext own{};
      doa4::source_neck_restore_hook(own, Guest());
      std::lock_guard lock(mu);
      done = true;
      cv.notify_one();
    });
    {
      std::unique_lock lock(mu);
      if (!cv.wait_for(lock, std::chrono::seconds(2), [&] { return done; })) {
        std::printf("FAIL: a neck mutex is held across the box draw's body\n");
        std::fflush(stdout);
        std::_Exit(4);
      }
    }
    other.join();
    came_back = true;
  };
  BoxDraw();
  CHECK(came_back);
  CHECK(AllInside(want));  // the case did move (the probe ran while a camera was lowered)
  g_box.during = nullptr;
  if (g_failures) DumpLog();
}

// (portrait_override_refused) A refused override: one refusal line naming the item, no accepted line; the compiled
// table answers character 8 its r (non-zero, checked first): panel 0's camera 1 is lowered by r inside each of the 600
// box draws, put back at the loop end and re-copied (twice per draw) with every word back. raised 600, late_restore 0.
void CasePortraitOverrideRefused() {
  const float r = portrait::RaiseFor(portrait::kRows, kRowA.character, -1);
  CHECK(r != 0.0f);
  SetPortraitEnv("8=0.5");
  Scratch s("portrait_refused");
  PortraitSetupA(s);
  FillCameras();
  BoxPanel(0, 1, true);
  BoxGate(1);
  SetFrame(100);
  const Bytes before = Cameras(), want = Lowered(before, 1, r);
  CHECK(want != before);
  g_box = {};
  g_box.loop_end = true;
  PortraitFrames(600, true);
  CHECK(AllInside(want));
  CHECK(g_box.recopy.size() == 1200 && AllAre(g_box.recopy, before));
  CHECK(g_box.at_end.size() == 600 && AllAre(g_box.at_end, before));
  CHECK(Cameras() == before);
  CHECK(CountExact("WARN DOA2U portrait override refused: 8=0.5") == 1);
  CHECK(CountLines("DOA2U portrait override") == 1);
  CheckPortraitProgress({.raised = 600});
  if (g_failures) DumpLog();
}

// (portrait_h) The instrument line. Camera 1: view = identity, view_proj = (x, 2 y, z, w = z) (row 3 zero); after the
// move by r = 0.05 view row 3 = (0, 0.05, 0, 1) and view_proj row 3 = (0, 0.1, 0, 0). Panel 0's viewport y 100, h 200.
// The midpoint m = the mean of row 3 of bones 17 and 21 of palette 0 as APPLY left them (fix 4's moved words,
// doa2u_neck::Moved on the fixture's own values): ndc_y = (2 m.y + 0.1) / m.z, eye_px = 100 + (1 - ndc_y) / 2 * 200,
// depth = m.z, px_per_m = (2 * 0.01 / m.z) / 2 * 200 / 0.01 = 200 / m.z. Panel 1 (c = 2, no owner): decided frame,
// d2u 0, key -1; panel 2 disabled: no line. A frame without APPLY: key=- d2u=-.
void CasePortraitInstrument() {
  SetPortraitEnv("8=0.05");
  Scratch s("portrait_h");
  const NeckFx fx = PortraitSetupA(s);
  FillCameras();
  BoxPanel(0, 1, true);
  BoxPanel(1, 2, true);
  BoxPanel(2, 3, false);
  PutF(RecAt(0) + 32, 100.0f);
  PutF(RecAt(0) + 40, 200.0f);
  BoxGate(1);
  eyes::Matrix identity{}, vp{};
  identity[0] = identity[5] = identity[10] = identity[15] = 1.0f;
  vp[0] = 1.0f;
  vp[5] = 2.0f;
  vp[10] = 1.0f;
  vp[11] = 1.0f;
  PutM(CamAt(1) + 400, identity);
  PutM(CamAt(1) + 528, vp);
  SetFrame(100);
  NeckApply();
  BoxDraw();
  NeckRestore();
  const neck::Words9 w = neck::Moved(fx.pristine, fx.chest, kRowA.v, fx.h4);  // bones 1, 17, 21: [0..2], [3..5], [6..8]
  double m[3];
  for (int j = 0; j < 3; ++j) m[j] = (double(std::bit_cast<float>(w[3 + j])) + double(std::bit_cast<float>(w[6 + j]))) / 2;
  const double ndc = (2 * m[1] + 0.1) / m[2], px = 100 + (1 - ndc) / 2 * 200, k = 200 / m[2];
  const std::string line0 = LineStarting("INFO DOA2U box eyes: f=100 p=0 ");
  if (line0.empty()) DumpLog();
  CHECK(line0.find(" chr=10 key=-1 d2u=1 r=0.05 gate=11 c=1 ") != std::string::npos);
  CHECK(std::fabs(FieldOf(line0, "eye_px") - px) <= 1e-3 * std::fmax(1.0, std::fabs(px)));
  CHECK(std::fabs(FieldOf(line0, "ndc_y") - ndc) <= 1e-5 * std::fmax(1.0, std::fabs(ndc)));
  CHECK(std::fabs(FieldOf(line0, "depth") - m[2]) <= 1e-5 * std::fmax(1.0, std::fabs(m[2])));
  CHECK(std::fabs(FieldOf(line0, "px_per_m") - k) <= 1e-3 * std::fmax(1.0, std::fabs(k)));
  CHECK(FieldOf(line0, "box_y") == 100.0 && FieldOf(line0, "box_h") == 200.0);
  const std::string line1 = LineStarting("INFO DOA2U box eyes: f=100 p=1 ");
  CHECK(line1.find(" chr=11 key=-1 d2u=0 r=0 gate=11 c=2 ") != std::string::npos);
  CHECK(CountLines("DOA2U box eyes: f=100 p=2 ") == 0);
  CHECK(CountLines("DOA2U box eyes: f=100 ") == 2);
  SetFrame(101);  // no APPLY in this frame
  BoxDraw();
  const std::string stale = LineStarting("INFO DOA2U box eyes: f=101 p=0 ");
  CHECK(stale.find(" key=- d2u=- r=0 gate=11 c=1 ") != std::string::npos);
  if (g_failures) DumpLog();
}
#endif

// ---- DOA3 Task 6: 1024 package cap & DOA3 portrait collision guard ----

Hash UniquePackageHash(uint32_t i) {
  Hash h = FixedHash(0xA5);
  h[0] = uint8_t(i & 0xFF);
  h[1] = uint8_t((i >> 8) & 0xFF);
  h[2] = uint8_t((i >> 16) & 0xFF);
  h[3] = uint8_t((i >> 24) & 0xFF);
  return h;
}

void TestRuntimeAcceptsOver512Packages() {
  Scratch s("cap_520");
  std::vector<doa4::doa2u::PackageFiles> pkgs;
  pkgs.reserve(520);
  for (uint32_t i = 0; i < 520; ++i) {
    doa4::doa2u::PackageFiles f;
    f.name = "pkg_" + std::to_string(i);
    f.surface = s.Write("p" + std::to_string(i) + "/s.bin", LiveSurface(UniquePackageHash(i), {1}, 1));
    pkgs.push_back(std::move(f));
  }
  bool threw = false;
  const auto r = InstallNoThrow(pkgs, &threw);
  CHECK(!threw);
  CHECK(r.loaded == 520);
  CHECK(r.refused.empty());
  if (g_failures) DumpLog();
}

void TestRuntimeCap1024Refuses1025th() {
  Scratch s("cap_1025");
  std::vector<doa4::doa2u::PackageFiles> pkgs;
  pkgs.reserve(1025);
  for (uint32_t i = 0; i < 1025; ++i) {
    doa4::doa2u::PackageFiles f;
    f.name = "pkg_" + std::to_string(i);
    f.surface = s.Write("p" + std::to_string(i) + "/s.bin", LiveSurface(UniquePackageHash(i), {1}, 1));
    pkgs.push_back(std::move(f));
  }
  bool threw = false;
  const auto r = InstallNoThrow(pkgs, &threw);
  CHECK(!threw);
  CHECK(r.loaded == 1024);
  CHECK(r.refused.size() == 1);
  CHECK(RefusedWith(r, "pkg_1024", "too many source packages"));
  if (g_failures) DumpLog();
}

void TestDoa3NeckPackageMovesHeadWithZeroPortraitRaise() {
  // d40b2164 aligned DOA3 portraits via portrait::kDoa3Rows (Bass = char 9 raises by kDoa3Rows).
  const float r_bass = portrait::RaiseFor(portrait::kDoa3Rows, 9, 0);
  CHECK(r_bass != 0.0f);
  const NeckRowSpec bass_row = {9, kRowA.v};
  Scratch s("doa3_portrait_guard");
  InstallNeck({NeckEntry(s, "doa3/bas00 bas00-pv.tpr", BuildResource(), &bass_row)});
  Bind(kModel);
  const NeckFx fx = NeckGuest(0, 0, 0, 9);
  NeckOwner(0, 0, kHolder, kModel);
  CheckNeckFixture(fx, bass_row.v);
  FillCameras();
  BoxPanel(0, 1, true);
  BoxGate(1);
  SetFrame(100);
  const Bytes cam_before = Cameras();
  const Bytes cam_want = Lowered(cam_before, 1, r_bass);
  CHECK(cam_want != cam_before);
  const Bytes pal_before = Palettes();
  const neck::Words9 moved_words = neck::Moved(fx.pristine, fx.chest, bass_row.v, fx.h4);
  const Bytes pal_moved = WithWords(pal_before, 0, moved_words);
  CHECK(pal_moved != pal_before);
  g_box = {};
  g_box.loop_end = true;
  NeckApply();
  CHECK(Palettes() == pal_moved);
  BoxDraw();
  CHECK(AllInside(cam_want));
  CHECK(!g_box.recopy.empty());
  CHECK(Cameras() == cam_before);
  NeckRestore();
  CHECK(Palettes() == pal_before);
  PortraitFrames(599, true);
  CheckNeckProgress({.corrections = 600});
  CheckPortraitProgress({.raised = 600});
  if (g_failures) DumpLog();
}

void TestDoa3VsDoa2uNeckPortraitContrast() {
  // Hayate (character 11) is in kDoa3Rows (DOA3-only neck raise) and absent from DOA2U kRows,
  // verifying that doa3/* and doa2u/* dispatch to their respective tables.
  const float r_hayate_doa3 = portrait::RaiseFor(portrait::kDoa3Rows, 11, 0);
  const float r_hayate_doa2u = portrait::RaiseFor(portrait::kRows, 11, 0);
  CHECK(r_hayate_doa3 != 0.0f);
  CHECK(r_hayate_doa2u == 0.0f);
  const NeckRowSpec hyt_a = {11, kRowA.v};
  const NeckRowSpec hyt_b = {11, kRowB.v};
  Scratch s("doa3_vs_doa2u_portrait");
  InstallNeck({NeckEntry(s, "doa3/hyt00 hyt00-pv.tpr", BuildResource(), &hyt_a),
               NeckEntry(s, "doa2u/hyt00 hyt00-pv.tpr", BuildResource2(), &hyt_b)});
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  const NeckFx fx0 = NeckGuest(0, 0, 0, 11);
  const NeckFx fx1 = NeckGuest(1, 1, 1, 11);
  NeckOwner(0, 0, kHolder, kModel);
  NeckOwner(1, 1, kHolder2, kModelB);
  CheckNeckFixture(fx0, hyt_a.v);
  CheckNeckFixture(fx1, hyt_b.v);
  FillCameras();
  BoxPanel(0, 0, true);
  BoxPanel(1, 1, true);
  BoxGate(1);
  SetFrame(100);
  const Bytes cam_before = Cameras();
  const Bytes cam_want = Lowered(cam_before, 0, r_hayate_doa3);
  CHECK(cam_want != cam_before);
  const Bytes pal_before = Palettes();
  const neck::Words9 w0 = neck::Moved(fx0.pristine, fx0.chest, hyt_a.v, fx0.h4);
  const neck::Words9 w1 = neck::Moved(fx1.pristine, fx1.chest, hyt_b.v, fx1.h4);
  const Bytes pal_moved = WithWords(WithWords(pal_before, 0, w0), 1, w1);
  g_box = {};
  g_box.loop_end = true;
  NeckApply();
  CHECK(Palettes() == pal_moved);
  BoxDraw();
  CHECK(AllInside(cam_want));
  CHECK(Cameras() == cam_before);
  NeckRestore();
  CHECK(Palettes() == pal_before);
  PortraitFrames(299, true);
  CheckNeckProgress({.corrections = 600});
  CheckPortraitProgress({.raised = 300, .zero_row = 300});
  if (g_failures) DumpLog();
}

// Stale higher slot sharing player p (e.g. slot 3 left with owner.player == 1 after a Tag match) must never overwrite
// the active slot's portraits[p].character/key or suppress/corrupt the active slot's portrait camera raise.
void CasePortraitStaleOwnerDoesNotClobber() {
  const float r_leon = portrait::RaiseFor(portrait::kRows, 8, 0);
  const float r_zack = portrait::RaiseFor(portrait::kRows, 0, 0);
  CHECK(r_leon != 0.0f && r_zack != 0.0f && r_leon != r_zack);
  Scratch s("portrait_stale_owner");
  InstallNeck({NeckEntry(s, "doa2u/leo00 leo00-pv.tpr", BuildResource(), &kRowA)});
  Bind(kModel);
  const NeckFx fx = NeckGuest(1, 1, 1, 8);
  // Stale slot 3 left behind with player byte 1, non-null retail holder, and a non-neck character (Kasumi = 5).
  SetNeckSlot(3, 2, 5);
  Put32(kModel2, kResource);  // unregistered retail model
  NeckOwner(3, 1, kNeckHolder3, kModel2);
  // Active slot 1 is shown for player 1 (Leon = 8).
  NeckOwner(1, 1, kHolder, kModel);
  CheckNeckFixture(fx, kRowA.v);
  CheckShown(1, 1);
  FillCameras();
  BoxPanel(0, 1, false);
  BoxPanel(1, 2, true);
  BoxGate(1);
  SetFrame(100);
  const Bytes before = Cameras(), want = Lowered(before, 2, r_leon);
  CHECK(want != before);
  g_box = {};
  g_box.loop_end = true;
  PortraitFrames(300, true);
  CHECK(g_box.calls == 300);
  CHECK(AllInside(want));
  CHECK(Cameras() == before);
  // Now put another neck character (Zack = 0) in stale slot 3: player 1 must still receive Leon's raise, not Zack's.
  SetNeckSlot(3, 2, 0);
  g_box = {};
  g_box.loop_end = true;
  PortraitFrames(300, true);
  CHECK(g_box.calls == 300);
  CHECK(AllInside(want));
  CHECK(Cameras() == before);
  CheckNeckProgress({.corrections = 600});
  CheckPortraitProgress({.raised = 600});
  if (g_failures) DumpLog();
}

// Neck-less DOA3 package with an explicit kDoa3Rows entry (Lei Fang = char 12) raises in the select box and is untouched
// outside the box, while a DOA2U Lei Fang package (no row in kRows) stays unraised (skipped_unkeyed).
void CasePortraitNecklessDoa3Raise() {
  const float r_lei_doa3 = portrait::RaiseFor(portrait::kDoa3Rows, 12, 0);
  const float r_lei_doa2u = portrait::RaiseFor(portrait::kRows, 12, 0);
  CHECK(r_lei_doa3 != 0.0f && r_lei_doa2u == 0.0f);
  Scratch s("portrait_neckless_doa3");
  InstallNeck({NeckEntry(s, "doa3/lei00 lei00-pv.tpr", BuildResource(), nullptr),
               NeckEntry(s, "doa2u/lei00 lei00-ed.tpr", BuildResource2(), nullptr)});
  BindTo(kModel, kResource);
  BindTo(kModelB, kResource2);
  NeckGuest(0, 0, 0, 12);
  NeckGuest(1, 1, 1, 12);
  NeckOwner(0, 0, kHolder, kModel);
  NeckOwner(1, 1, kHolder2, kModelB);
  FillCameras();
  BoxPanel(0, 1, true);
  BoxPanel(1, 2, true);
  BoxGate(1);
  SetFrame(100);
  const Bytes before = Cameras(), want = Lowered(before, 1, r_lei_doa3);
  CHECK(want != before);
  g_box = {};
  g_box.loop_end = true;
  PortraitFrames(10, true);
  CHECK(g_box.calls == 10);
  CHECK(AllInside(want));
  CHECK(Cameras() == before);
  // Outside the box: camera untouched.
  BoxGate(0);
  g_box = {};
  g_box.loop_end = true;
  PortraitFrames(10, true);
  CHECK(g_box.calls == 10);
  CHECK(AllInside(before));
  CHECK(Cameras() == before);
  // Mixed retail part 1 on slot 0: must not raise even in the box.
  BoxGate(1);
  Put32(kModel2, kResource);  // unregistered retail part 1
  NeckOwner(0, 0, kHolder, kModel, kNeckHolder3, kModel2);
  g_box = {};
  g_box.loop_end = true;
  PortraitFrames(10, true);
  CHECK(g_box.calls == 10);
  CHECK(AllInside(before));
  CHECK(Cameras() == before);
  if (g_failures) DumpLog();
}

void CaseModelInitSanitizesDoa2uEyeMorphsOnly() {
  // End-to-end check through the sub_823550C8 wrapper: a registered DOA2U/DOA3 head model whose APA[1] maps
  // req 101 to a closed-eye pose has req 101 rewritten to pose 0, while blink (1), wink (2), open (102), and an
  // unregistered retail DOA4 model (even with a closed-eye req >= 100 like retail Helena 108) are untouched.
  Scratch s("eye_morph_init");
  const Hash h = BuildResource();
  bool threw = false;
  const auto r = InstallNoThrow({EyePackage(s, "kas00", h, nullptr)}, &threw);
  CHECK(!threw && r.loaded == 1);
  Bind(kModel);

  uint8_t* base = Guest();
  constexpr uint32_t kHolderHead = 0x00140000u;
  constexpr uint32_t kRetailModel = 0x00140020u;
  constexpr uint32_t kRetailHolder = 0x00140040u;
  constexpr uint32_t kMpp = 0x00140100u;
  constexpr uint32_t kMap = 0x00140200u;
  constexpr uint32_t kPoseBase = 0x00141000u;
  constexpr uint32_t kApaDoa2u = 0x00142000u;
  constexpr uint32_t kApaRetail = 0x00142100u;
  Put32(kHolderHead, kModel);
  Put32(kRetailModel, 0x00150000u);
  Put32(kRetailHolder, kRetailModel);

  Put32(kMpp + 0, eyes::kMppMagic);
  Put32(kMpp + 8, 1u);   // relocated
  Put32(kMpp + 16, 0u);  // kind 0 (stride 12)
  Put32(kMpp + 20, 4u);  // 4 poses: 0=open, 1=blink, 2=closed(101), 3=open(102)
  Put32(kMpp + 24, kMap);
  for (uint32_t p = 0; p < 4; ++p) Put32(kMpp + 28 + p * 4, kPoseBase + p * 64);
  for (uint32_t ri = 0; ri < 4; ++ri) Put32(kMap + ri * 4, (ri * 32u) | (ri ? 0x80000000u : 0u));
  Put32(kMap + 16, 0xFFFFFFFFu);

  const float xs[4] = {0.03f, 0.025f, -0.03f, -0.025f};
  const float dys[4] = {0.0f, -0.024f, -0.024f, -0.001f};
  for (uint32_t p = 0; p < 4; ++p) {
    for (uint32_t ri = 0; ri < 4; ++ri) {
      const uint32_t at = kPoseBase + p * 64 + ri * 12;
      PutF(at + 0, xs[ri]);
      PutF(at + 4, 0.12f + dys[p]);
      PutF(at + 8, 0.08f);
    }
  }
  const int8_t pairs[10] = {0, 0, 1, 1, 2, 1, 101, 2, 102, 3};
  for (uint32_t i = 0; i < 10; ++i) {
    base[kApaDoa2u + i] = uint8_t(pairs[i]);
    base[kApaRetail + i] = uint8_t(pairs[i]);
  }

  // Slot 0: registered DOA2U head -> req 101 (pose 2) sanitized to 0; blink(1), wink(2), open(102) kept.
  Put32(eyes::kEyeMorphBindingBase + 0, kMpp);
  Put32(eyes::kEyeMorphBindingBase + 8, kHolderHead);
  Put32(eyes::kEyeMorphApaPtrBase + 0, kApaDoa2u);
  Put32(eyes::kEyeMorphApaPtrBase + 4, 5u);
  {
    PPCContext ctx{};
    ctx.r3.u64 = 0;
    sub_823550C8(ctx, base);
  }
  CHECK(int8_t(base[kApaDoa2u + 1]) == 0);
  CHECK(int8_t(base[kApaDoa2u + 3]) == 1);
  CHECK(int8_t(base[kApaDoa2u + 5]) == 1);
  CHECK(int8_t(base[kApaDoa2u + 7]) == 0);  // req 101 sanitized!
  CHECK(int8_t(base[kApaDoa2u + 9]) == 3);  // req 102 open-eyed preserved!
  CHECK(CountLines("DOA2U/DOA3 eye morph sanitized:") == 1);

  // Slot 1: unregistered retail model -> completely untouched.
  Put32(eyes::kEyeMorphBindingBase + eyes::kEyeMorphSlotStride + 0, kMpp);
  Put32(eyes::kEyeMorphBindingBase + eyes::kEyeMorphSlotStride + 8, kRetailHolder);
  Put32(eyes::kEyeMorphApaPtrBase + eyes::kEyeMorphSlotStride + 0, kApaRetail);
  Put32(eyes::kEyeMorphApaPtrBase + eyes::kEyeMorphSlotStride + 4, 5u);
  {
    PPCContext ctx{};
    ctx.r3.u64 = 1;
    sub_823550C8(ctx, base);
  }
  CHECK(int8_t(base[kApaRetail + 7]) == 2);  // retail untouched!
  CHECK(CountLines("DOA2U/DOA3 eye morph sanitized:") == 1);
  if (g_failures) DumpLog();
}

// Issue #63: DOA2U route-5 eyelash materials were emitted by the importer with blend=0, alphatest=1, alpharef=2,
// pass_class=2 (opaque pass binary alpha cutout) instead of blend=1, pass_class=8 (alpha-blended pass).
// Verify that binding a registered DOA2U model enables alpha blending + pass_class=8 (and updates ObjInfo pass_mask)
// exclusively for matching submeshes, while leaving non-matching submeshes and unregistered retail models untouched.
void CaseBindEnablesDoa2uEyelashAlphaBlend() {
  uint8_t* base = Guest();
  constexpr uint32_t kRes1 = kResource;
  constexpr uint32_t kRes2 = kResource2;
  constexpr uint32_t kModel1 = kModel;
  constexpr uint32_t kModelRetail = kModelB;

  struct SubSpec {
    uint32_t blend, src, dst, op, atest, aref, zwrite, unk, cull, pass_class;
  };
  struct BuiltXpr {
    uint32_t sub_addrs[2][4]{};
    uint32_t isub_addrs[2][4]{};
    uint32_t info_addrs[2]{};
    Hash hash{};
  };

  auto build_xpr = [&](uint32_t res) -> BuiltXpr {
    BuiltXpr out{};
    std::memset(base + res, 0, kModelBytes);
    Put32(res + 0, 0x58505232u);  // "XPR2"
    Put32(res + 4, 0xE00u);       // header_size
    Put32(res + 8, kModelBytes - 12u - 0xE00u);  // payload_size
    Put32(res + 12, 3u);          // 3 directory entries: USER[0..2]

    // Directory entries at +16, +32, +48 (tag, offset_from_12, size, name)
    constexpr uint32_t kUser0Off = 0x100u;
    constexpr uint32_t kUser1Off = 0x200u;  // ObjGeo container
    constexpr uint32_t kUser2Off = 0x900u;  // ObjInfo container
    Put32(res + 16, 0x55534552u); Put32(res + 20, kUser0Off); Put32(res + 24, 0x100u);
    Put32(res + 32, 0x55534552u); Put32(res + 36, kUser1Off); Put32(res + 40, 0x700u);
    Put32(res + 48, 0x55534552u); Put32(res + 52, kUser2Off); Put32(res + 56, 0x400u);

    const uint32_t user1 = res + kUser1Off + 12u;
    const uint32_t user2 = res + kUser2Off + 12u;
    const uint32_t geo_tbl = user1 + 0x40u;
    const uint32_t info_tbl = user2 + 0x40u;
    Put32(user1 + 20, 2u); Put32(user1 + 32, geo_tbl);
    Put32(user2 + 20, 2u); Put32(user2 + 32, info_tbl);

    const std::vector<std::vector<SubSpec>> objs = {
        {
            {0, 6, 7, 0, 0, 0, 1, 0, 0, 2},    // sub 0: opaque skin
            {0, 6, 7, 0, 1, 2, 1, 0, 0, 2},    // sub 1: broken route-5 eyelash
            {1, 6, 7, 0, 1, 2, 1, 0, 0, 8},    // sub 2: already-blended hair
            {0, 6, 7, 0, 1, 128, 1, 0, 0, 2},  // sub 3: non-matching alpharef
        },
        {
            {0, 6, 7, 0, 1, 2, 1, 0, 0, 2},    // sub 0: eyelash-only object
        },
    };
    const uint32_t init_masks[2] = {0xAu, 0x2u};

    uint32_t geo_cur = geo_tbl + 0x20u;
    uint32_t info_cur = info_tbl + 0x20u;
    for (uint32_t oi = 0; oi < 2u; ++oi) {
      const uint32_t geo = geo_cur;
      const uint32_t info = info_cur;
      out.info_addrs[oi] = info;
      Put32(geo_tbl + oi * 4u, geo);
      Put32(info_tbl + oi * 4u, info);
      const uint32_t n = uint32_t(objs[oi].size());
      const uint32_t sub_tbl = geo + 0x40u;
      const uint32_t isub_tbl = info + 0x60u;
      Put32(geo + 20, n); Put32(geo + 32, sub_tbl);
      Put32(info + 20, n); Put32(info + 32, isub_tbl);
      Put32(info + 0x4cu, init_masks[oi]);
      uint32_t sub_cur = sub_tbl + 0x20u;
      uint32_t isub_cur = isub_tbl + 0x20u;
      for (uint32_t si = 0; si < n; ++si) {
        const auto& s = objs[oi][si];
        out.sub_addrs[oi][si] = sub_cur;
        out.isub_addrs[oi][si] = isub_cur;
        Put32(sub_tbl + si * 4u, sub_cur);
        Put32(isub_tbl + si * 4u, isub_cur);
        Put32(sub_cur + 0x50u, s.blend);
        Put32(sub_cur + 0x54u, s.src);
        Put32(sub_cur + 0x58u, s.dst);
        Put32(sub_cur + 0x5cu, s.op);
        Put32(sub_cur + 0x60u, s.atest);
        Put32(sub_cur + 0x64u, s.aref);
        Put32(sub_cur + 0x68u, s.zwrite);
        Put32(sub_cur + 0x6cu, s.unk);
        Put32(sub_cur + 0x70u, s.cull);
        Put32(isub_cur + 4u, si);
        Put32(isub_cur + 8u, s.pass_class);
        sub_cur += 0x80u;
        isub_cur += 0x20u;
      }
      geo_cur = sub_cur + 0x20u;
      info_cur = isub_cur + 0x20u;
    }
    out.hash = doa4::Sha256(std::span<const uint8_t>(base + res, kModelBytes));
    return out;
  };

  const BuiltXpr x1 = build_xpr(kRes1);
  const BuiltXpr x2 = build_xpr(kRes2);
  // Make kRes2 have a distinct hash so it is unregistered (retail).
  base[kRes2 + 0x180u] = 0x5Au;

  Scratch s("eyelash_blend");
  bool threw = false;
  const auto res = InstallNoThrow({EyePackage(s, "lei00", x1.hash, nullptr)}, &threw);
  CHECK(!threw && res.loaded == 1);

  // Bind registered DOA2U model (kRes1).
  Put32(kModel1, kRes1);
  {
    PPCContext ctx{};
    doa4::SurfaceBindingScope scope(ctx, base, kModel1, kRes1);
    ctx.r3.u64 = 1;
  }

  auto get32 = [&](uint32_t addr) { return REX_LOAD_U32(addr); };
  // obj 0 sub 0 (opaque skin): untouched
  CHECK(get32(x1.sub_addrs[0][0] + 0x50u) == 0u);
  CHECK(get32(x1.isub_addrs[0][0] + 8u) == 2u);
  // obj 0 sub 1 (route-5 eyelash): alpha blend enabled + moved to pass 8
  CHECK(get32(x1.sub_addrs[0][1] + 0x50u) == 1u);
  CHECK(get32(x1.sub_addrs[0][1] + 0x60u) == 1u);
  CHECK(get32(x1.sub_addrs[0][1] + 0x64u) == 2u);
  CHECK(get32(x1.sub_addrs[0][1] + 0x68u) == 1u);
  CHECK(get32(x1.isub_addrs[0][1] + 8u) == 8u);
  // obj 0 sub 2 (already-blended hair): untouched
  CHECK(get32(x1.sub_addrs[0][2] + 0x50u) == 1u);
  CHECK(get32(x1.isub_addrs[0][2] + 8u) == 8u);
  // obj 0 sub 3 (non-matching alpharef=128): untouched
  CHECK(get32(x1.sub_addrs[0][3] + 0x50u) == 0u);
  CHECK(get32(x1.isub_addrs[0][3] + 8u) == 2u);
  // obj 0 pass mask stays 0xA (2 | 8)
  CHECK(get32(x1.info_addrs[0] + 0x4cu) == 0xAu);
  // obj 1 sub 0 (eyelash-only object): enabled + pass mask updated 2 -> 8
  CHECK(get32(x1.sub_addrs[1][0] + 0x50u) == 1u);
  CHECK(get32(x1.isub_addrs[1][0] + 8u) == 8u);
  CHECK(get32(x1.info_addrs[1] + 0x4cu) == 0x8u);

  // Bind unregistered retail model (kRes2): completely untouched!
  Put32(kModelRetail, kRes2);
  {
    PPCContext ctx{};
    doa4::SurfaceBindingScope scope(ctx, base, kModelRetail, kRes2);
    ctx.r3.u64 = 1;
  }
  CHECK(get32(x2.sub_addrs[0][1] + 0x50u) == 0u);
  CHECK(get32(x2.isub_addrs[0][1] + 8u) == 2u);
  CHECK(get32(x2.sub_addrs[1][0] + 0x50u) == 0u);
  CHECK(get32(x2.isub_addrs[1][0] + 8u) == 2u);
  CHECK(get32(x2.info_addrs[1] + 0x4cu) == 0x2u);

  if (g_failures) DumpLog();
}

// Kasumi DOA2U C14 (kas15/35/55/75) white dress under sheer corset: DOA2U's kas15.cat opcode-3 override set
// amb=[0.5, 0.5, 0.7], spc=[0.32, 0.326, 0.826], pow=20, and the importer halved only diffuse ([0.7, 0.75, 0.75]),
// turning the white dress strongly blue in DOA4. Verify bind-time neutralization hits only the exact signature and
// leaves unrelated submeshes and unregistered retail models untouched.
void CaseBindNeutralizesKasumiC14WhiteDressMaterial() {
  uint8_t* base = Guest();
  constexpr uint32_t kRes1 = kResource;
  constexpr uint32_t kRes2 = kResource2;
  constexpr uint32_t kModel1 = kModel;
  constexpr uint32_t kModelRetail = kModelB;

  auto put_f32 = [&](uint32_t addr, float v) { Put32(addr, std::bit_cast<uint32_t>(v)); };
  auto get_f32 = [&](uint32_t addr) { return std::bit_cast<float>(REX_LOAD_U32(addr)); };

  struct Built {
    uint32_t mat_addrs[2]{};
    Hash hash{};
  };
  auto build_xpr = [&](uint32_t res) -> Built {
    Built out{};
    std::memset(base + res, 0, kModelBytes);
    Put32(res + 0, 0x58505232u);
    Put32(res + 4, 0xE00u);
    Put32(res + 8, kModelBytes - 12u - 0xE00u);
    Put32(res + 12, 3u);
    constexpr uint32_t kUser0Off = 0x100u, kUser1Off = 0x200u, kUser2Off = 0x900u;
    Put32(res + 16, 0x55534552u); Put32(res + 20, kUser0Off); Put32(res + 24, 0x100u);
    Put32(res + 32, 0x55534552u); Put32(res + 36, kUser1Off); Put32(res + 40, 0x700u);
    Put32(res + 48, 0x55534552u); Put32(res + 52, kUser2Off); Put32(res + 56, 0x400u);

    const uint32_t user1 = res + kUser1Off + 12u;
    const uint32_t user2 = res + kUser2Off + 12u;
    const uint32_t geo_tbl = user1 + 0x40u;
    const uint32_t info_tbl = user2 + 0x40u;
    Put32(user1 + 20, 1u); Put32(user1 + 32, geo_tbl);
    Put32(user2 + 20, 1u); Put32(user2 + 32, info_tbl);

    const uint32_t geo = geo_tbl + 0x20u;
    const uint32_t info = info_tbl + 0x20u;
    Put32(geo_tbl, geo); Put32(info_tbl, info);
    const uint32_t sub_tbl = geo + 0x40u;
    const uint32_t isub_tbl = info + 0x80u;
    Put32(geo + 20, 2u); Put32(geo + 32, sub_tbl);
    Put32(info + 20, 2u); Put32(info + 32, isub_tbl);
    Put32(info + 0x4cu, 2u);

    const float mats[2][13] = {
        {0.5f, 0.5f, 0.7f, 0.0f, 0.7f, 0.75f, 0.75f, 0.0f, 0.32f, 0.326f, 0.826f, 0.0f, 20.0f},  // kas15 white dress
        {0.5f, 0.5f, 0.5f, 0.0f, 0.8f, 0.80f, 0.80f, 0.0f, 0.20f, 0.200f, 0.200f, 0.0f, 32.0f},  // unrelated cloth
    };
    for (uint32_t si = 0; si < 2u; ++si) {
      const uint32_t sub = sub_tbl + 0x20u + si * 0x100u;
      const uint32_t mat = sub + 0x80u;
      const uint32_t isub = isub_tbl + 0x20u + si * 0x20u;
      out.mat_addrs[si] = mat;
      Put32(sub_tbl + si * 4u, sub);
      Put32(isub_tbl + si * 4u, isub);
      Put32(sub + 0x20u, mat - sub);  // self-relative offset matching sub_827831A0
      Put32(isub + 8u, 2u);
      for (uint32_t k = 0; k < 13u; ++k) put_f32(mat + k * 4u, mats[si][k]);
    }
    out.hash = doa4::Sha256(std::span<const uint8_t>(base + res, kModelBytes));
    return out;
  };

  const Built x1 = build_xpr(kRes1);
  const Built x2 = build_xpr(kRes2);
  base[kRes2 + 0x180u] = 0x3Cu;

  Scratch s("kas15_dress_mat");
  bool threw = false;
  const auto res = InstallNoThrow({EyePackage(s, "kas15", x1.hash, nullptr)}, &threw);
  CHECK(!threw && res.loaded == 1);

  Put32(kModel1, kRes1);
  {
    PPCContext ctx{};
    doa4::SurfaceBindingScope scope(ctx, base, kModel1, kRes1);
    ctx.r3.u64 = 1;
  }
  // sub 0 neutralized to clean white cloth
  CHECK(std::fabs(get_f32(x1.mat_addrs[0] + 0x00u) - 0.90f) < 1e-5f);
  CHECK(std::fabs(get_f32(x1.mat_addrs[0] + 0x04u) - 0.90f) < 1e-5f);
  CHECK(std::fabs(get_f32(x1.mat_addrs[0] + 0x08u) - 0.90f) < 1e-5f);
  CHECK(std::fabs(get_f32(x1.mat_addrs[0] + 0x10u) - 0.65f) < 1e-5f);
  CHECK(std::fabs(get_f32(x1.mat_addrs[0] + 0x14u) - 0.65f) < 1e-5f);
  CHECK(std::fabs(get_f32(x1.mat_addrs[0] + 0x18u) - 0.65f) < 1e-5f);
  CHECK(std::fabs(get_f32(x1.mat_addrs[0] + 0x20u) - 0.18f) < 1e-5f);
  CHECK(std::fabs(get_f32(x1.mat_addrs[0] + 0x24u) - 0.18f) < 1e-5f);
  CHECK(std::fabs(get_f32(x1.mat_addrs[0] + 0x28u) - 0.18f) < 1e-5f);
  CHECK(std::fabs(get_f32(x1.mat_addrs[0] + 0x30u) - 20.0f) < 1e-5f);
  // sub 1 untouched
  CHECK(std::fabs(get_f32(x1.mat_addrs[1] + 0x08u) - 0.50f) < 1e-5f);
  CHECK(std::fabs(get_f32(x1.mat_addrs[1] + 0x28u) - 0.20f) < 1e-5f);

  // Simulate sub_823550C8 -> sub_823710B8 -> sub_823712B8 restoring kas15-body.cat's blue material on sub 0,
  // then verify source_model_init_hook re-neutralizes it (even with no eye morphs present).
  const float cat_restore[13] = {0.5f, 0.5f, 0.7f, 0.0f, 0.7f, 0.75f, 0.75f, 0.0f, 0.32f, 0.326f, 0.826f, 0.0f, 20.0f};
  for (uint32_t k = 0; k < 13u; ++k) put_f32(x1.mat_addrs[0] + k * 4u, cat_restore[k]);
  {
    PPCContext ctx{};
    doa4::source_model_init_hook(ctx, base, 0u);
  }
  CHECK(std::fabs(get_f32(x1.mat_addrs[0] + 0x08u) - 0.90f) < 1e-5f);
  CHECK(std::fabs(get_f32(x1.mat_addrs[0] + 0x10u) - 0.65f) < 1e-5f);
  CHECK(std::fabs(get_f32(x1.mat_addrs[0] + 0x28u) - 0.18f) < 1e-5f);

  // Unregistered retail model untouched
  Put32(kModelRetail, kRes2);
  {
    PPCContext ctx{};
    doa4::SurfaceBindingScope scope(ctx, base, kModelRetail, kRes2);
    ctx.r3.u64 = 1;
  }
  CHECK(std::fabs(get_f32(x2.mat_addrs[0] + 0x08u) - 0.70f) < 1e-5f);
  CHECK(std::fabs(get_f32(x2.mat_addrs[0] + 0x28u) - 0.826f) < 1e-5f);

  if (g_failures) DumpLog();
}

// Paired two-layer DOA2U hair (MAIN zwrite=1 + ALT zwrite=0, identical sort center and textures):
// 1. Bind raises MAIN's ALPHAREF from 2 to 192 while leaving ALT (zwrite=0) and unpaired sheer cloth at 2.
// 2. AdjustPass8SortKeys keeps paired hair drawing after the same fighter's nearby body Pass-8 sheer cloth
//    (within 0.35 m) without disturbing stage objects, another fighter, or far-forward body limbs.
void CaseBindRaisesPairedHairAlphaRefAndOrdersPass8() {
  uint8_t* base = Guest();
  constexpr uint32_t kRes1 = kResource;
  constexpr uint32_t kModel1 = kModel;

  auto put_f32 = [&](uint32_t addr, float v) { Put32(addr, std::bit_cast<uint32_t>(v)); };
  auto bswap32 = [](uint32_t v) -> uint32_t {
    return ((v & 0x000000FFu) << 24) | ((v & 0x0000FF00u) << 8) | ((v & 0x00FF0000u) >> 8) |
           ((v & 0xFF000000u) >> 24);
  };

  std::memset(base + kRes1, 0, kModelBytes);
  Put32(kRes1 + 0, 0x58505232u);
  Put32(kRes1 + 4, 0xE00u);
  Put32(kRes1 + 8, kModelBytes - 12u - 0xE00u);
  Put32(kRes1 + 12, 3u);
  constexpr uint32_t kUser0Off = 0x100u, kUser1Off = 0x200u, kUser2Off = 0x900u;
  Put32(kRes1 + 16, 0x55534552u); Put32(kRes1 + 20, kUser0Off); Put32(kRes1 + 24, 0x100u);
  Put32(kRes1 + 32, 0x55534552u); Put32(kRes1 + 36, kUser1Off); Put32(kRes1 + 40, 0x700u);
  Put32(kRes1 + 48, 0x55534552u); Put32(kRes1 + 52, kUser2Off); Put32(kRes1 + 56, 0x600u);

  const uint32_t user1 = kRes1 + kUser1Off + 12u;
  const uint32_t user2 = kRes1 + kUser2Off + 12u;
  const uint32_t geo_tbl = user1 + 0x40u;
  const uint32_t info_tbl = user2 + 0x40u;
  Put32(user1 + 20, 3u); Put32(user1 + 32, geo_tbl);
  Put32(user2 + 20, 3u); Put32(user2 + 32, info_tbl);

  struct SubItem { uint32_t tex, zwrite, blend, pass_class; };
  struct ObjSpec {
    float cx, cy, cz;
    std::vector<SubItem> subs;
  };
  const std::vector<ObjSpec> specs = {
      // OBJ 0: route-5 eyelash (bl=0, pc=2) alongside paired hair MAIN (bl=1, pc=8, zw=1) — matches kas00/kas15!
      {0.0f, -0.0425f, 0.0293f, {{7u, 1u, 0u, 2u}, {9u, 1u, 1u, 8u}, {11u, 1u, 1u, 8u}}},
      {0.0f, -0.0425f, 0.0293f, {{9u, 0u, 1u, 8u}, {11u, 0u, 1u, 8u}}},  // OBJ 1: paired hair ALT
      {0.0f,  0.0193f, 0.0076f, {{30u, 1u, 1u, 8u}}},                     // OBJ 2: unpaired sheer corset
  };
  uint32_t sub_addrs[3][3]{};
  uint32_t info_addrs[3]{};
  uint32_t geo_cur = geo_tbl + 0x20u;
  uint32_t info_cur = info_tbl + 0x20u;
  for (uint32_t oi = 0; oi < 3u; ++oi) {
    const uint32_t geo = geo_cur, info = info_cur;
    info_addrs[oi] = info;
    Put32(geo_tbl + oi * 4u, geo);
    Put32(info_tbl + oi * 4u, info);
    const uint32_t n = uint32_t(specs[oi].subs.size());
    const uint32_t sub_tbl = geo + 0x40u;
    const uint32_t isub_tbl = info + 0x80u;
    Put32(geo + 20, n); Put32(geo + 32, sub_tbl);
    Put32(info + 20, n); Put32(info + 32, isub_tbl);
    Put32(info + 0x4cu, oi == 0u ? 0xAu : 8u);
    put_f32(info + 0x60u, specs[oi].cx);
    put_f32(info + 0x64u, specs[oi].cy);
    put_f32(info + 0x68u, specs[oi].cz);
    uint32_t sub_cur = sub_tbl + 0x10u;
    uint32_t isub_cur = isub_tbl + 0x10u;
    for (uint32_t si = 0; si < n; ++si) {
      const auto& s_item = specs[oi].subs[si];
      sub_addrs[oi][si] = sub_cur;
      Put32(sub_tbl + si * 4u, sub_cur);
      Put32(isub_tbl + si * 4u, isub_cur);
      Put32(sub_cur + 0x1cu, 0x80u);               // self-relative texture block offset
      Put32(sub_cur + 0x80u + 8u, s_item.tex);     // texture index
      Put32(sub_cur + 0x50u, s_item.blend);        // blend
      Put32(sub_cur + 0x54u, 6u);                  // SRCALPHA
      Put32(sub_cur + 0x58u, 7u);                  // INVSRCALPHA
      Put32(sub_cur + 0x5cu, 0u);                  // ADD
      Put32(sub_cur + 0x60u, 1u);                  // alphatest
      Put32(sub_cur + 0x64u, 2u);                  // alpharef=2
      Put32(sub_cur + 0x68u, s_item.zwrite);       // zwrite
      Put32(sub_cur + 0x6cu, 0u);                  // cull=0
      Put32(isub_cur + 8u, s_item.pass_class);     // pass_class
      sub_cur += 0x90u;
      isub_cur += 0x18u;
    }
    geo_cur = sub_cur + 0x10u;
    info_cur = isub_cur + 0x10u;
  }

  const Hash hash = doa4::Sha256(std::span<const uint8_t>(base + kRes1, kModelBytes));
  Scratch s("paired_hair_pass8");
  bool threw = false;
  const auto res = InstallNoThrow({EyePackage(s, "kas15", hash, nullptr)}, &threw);
  CHECK(!threw && res.loaded == 1);

  Put32(kModel1, kRes1);
  {
    PPCContext ctx{};
    doa4::SurfaceBindingScope scope(ctx, base, kModel1, kRes1);
    ctx.r3.u64 = 1;
  }

  // 1) Eyelash on OBJ 0 sub 0 gets blend=1 + pass 8 while keeping ALPHAREF=2; paired MAIN hair (subs 1,2)
  //    gets ALPHAREF=192; ALT (OBJ 1) and unpaired sheer corset (OBJ 2) stay at ALPHAREF=2.
  CHECK(REX_LOAD_U32(sub_addrs[0][0] + 0x50u) == 1u);
  CHECK(REX_LOAD_U32(sub_addrs[0][0] + 0x64u) == 2u);
  CHECK(REX_LOAD_U32(sub_addrs[0][1] + 0x64u) == 192u);
  CHECK(REX_LOAD_U32(sub_addrs[0][2] + 0x64u) == 192u);
  CHECK(REX_LOAD_U32(sub_addrs[0][1] + 0x68u) == 1u);
  CHECK(REX_LOAD_U32(sub_addrs[1][0] + 0x64u) == 2u);
  CHECK(REX_LOAD_U32(sub_addrs[1][1] + 0x64u) == 2u);
  CHECK(REX_LOAD_U32(sub_addrs[1][0] + 0x68u) == 0u);
  CHECK(REX_LOAD_U32(sub_addrs[2][0] + 0x64u) == 2u);

  // 2) Pass-8 sort adjustment: construct fake Pass-8 draw entries in committed scratch guest memory.
  uint32_t cur = 0x00590000u;
  auto make_entry = [&](uint32_t obj_info, uint32_t light_ctx, bool is_stage) -> uint32_t {
    const uint32_t entry = cur; cur += 0x20u;
    const uint32_t p8_node = cur; cur += 0x20u;
    const uint32_t f_node = cur; cur += 0x20u;
    Put32(entry + 4u, 0x82783050u);
    Put32(entry + 8u, p8_node);
    Put32(p8_node + 0u, 0x822BB100u);
    Put32(p8_node + 4u, is_stage ? 0u : f_node);
    Put32(p8_node + 8u, obj_info);
    Put32(p8_node + 12u, 8u);
    if (!is_stage) {
      Put32(f_node + 0u, 0x821FF770u);
      Put32(f_node + 4u, 0u);
      Put32(f_node + 16u, light_ctx);
    }
    return entry;
  };
  const uint32_t e_stage_bg = make_entry(0x00600000u, 0u, true);
  const uint32_t e_hair_main = make_entry(info_addrs[0], 0x11110000u, false);
  const uint32_t e_hair_alt = make_entry(info_addrs[1], 0x11110000u, false);
  const uint32_t e_body_corset = make_entry(info_addrs[2], 0x11110000u, false);
  const uint32_t e_p2_body = make_entry(info_addrs[2], 0x22220000u, false);
  const uint32_t e_stage_fg = make_entry(0x00600100u, 0u, true);

  std::vector<std::pair<float, uint32_t>> items = {
      {5.00f, bswap32(e_stage_bg)},
      {3.05f, bswap32(e_hair_main)},
      {3.05f, bswap32(e_hair_alt)},
      {2.95f, bswap32(e_body_corset)},
      {2.90f, bswap32(e_p2_body)},
      {1.50f, bswap32(e_stage_fg)},
  };
  doa4::doa2u::AdjustPass8SortKeys(base, items);
  std::stable_sort(items.begin(), items.end(),
                   [](const auto& a, const auto& b) { return a.first > b.first; });
  CHECK(bswap32(items[0].second) == e_stage_bg);
  CHECK(bswap32(items[1].second) == e_body_corset);
  CHECK(bswap32(items[2].second) == e_hair_main);
  CHECK(bswap32(items[3].second) == e_hair_alt);
  CHECK(bswap32(items[4].second) == e_p2_body);
  CHECK(bswap32(items[5].second) == e_stage_fg);

  // Far-forward body limb (gap 0.65 > 0.35 m) must NOT pull hair in front of it.
  std::vector<std::pair<float, uint32_t>> far_items = {
      {3.05f, bswap32(e_hair_main)},
      {3.05f, bswap32(e_hair_alt)},
      {2.40f, bswap32(e_body_corset)},
  };
  doa4::doa2u::AdjustPass8SortKeys(base, far_items);
  CHECK(far_items[0].first == 3.05f);
  CHECK(far_items[1].first == 3.05f);

  // Retiring the model removes its Pass-8 entries cleanly.
  doa4::surface_destroy_hook(kModel1);
  std::vector<std::pair<float, uint32_t>> after_retire = {
      {3.05f, bswap32(e_hair_main)},
      {2.95f, bswap32(e_body_corset)},
  };
  doa4::doa2u::AdjustPass8SortKeys(base, after_retire);
  CHECK(after_retire[0].first == 3.05f);

  if (g_failures) DumpLog();
}

// Kasumi DOA2U h0 outer back-hair chains (ch[8] left, ch[9] right): under a DOA4 fighting-stance head turn
// (chest pitch 15 deg, head yaw 35 deg), untuned ch[8] (rest_z=-0.004) snaps forward over her left shoulder (+Z)
// while inner back-hair ch[10] stays behind her back (-Z), splitting a strand off the back hair curtain.
// Verify head_chain() matches ch[8]'s exact descriptor and applies local_rest_z=-0.016, keeping ch[8] on the -Z
// back side while leaving non-matching chains untouched.
void CaseKasumiH0OuterBackHairTuningPreventsSplit() {
  uint8_t* base = Guest();
  constexpr uint32_t kModel1 = kModel;
  constexpr uint32_t kRes1 = kResource;
  constexpr uint32_t kOwner = 0x00300000u;
  constexpr uint32_t kHolder = 0x00340000u;
  constexpr uint32_t kWorldBank = 0x00342000u;
  constexpr uint32_t kInvBank = 0x00343000u;
  constexpr uint32_t kDesc = 0x00344000u;
  constexpr uint32_t kBody = 0x00345000u;
  constexpr uint32_t kBind = 0x00346000u;
  constexpr uint32_t kNodes = 0x00347000u;

  auto put_f32 = [&](uint32_t addr, float v) { Put32(addr, std::bit_cast<uint32_t>(v)); };
  auto get_f32 = [&](uint32_t addr) { return std::bit_cast<float>(REX_LOAD_U32(addr)); };

  // Build exact Kasumi h0 ch[8] descriptor + body[0] rounded chest box.
  std::memset(base + kDesc, 0, 0x80u);
  base[kDesc + 0] = 10u;  // count
  base[kDesc + 1] = 1u;   // bone=head
  base[kDesc + 2] = 1u;   // kind=1
  put_f32(kDesc + 4u, 0.047f);   // length
  put_f32(kDesc + 8u, 0.010f);   // gravity
  put_f32(kDesc + 12u, 0.30f);   // displacement
  put_f32(kDesc + 16u, 0.80f);   // retention
  put_f32(kDesc + 20u, -0.0669f);
  put_f32(kDesc + 24u, 0.1359f);
  put_f32(kDesc + 28u, -0.0086f);
  put_f32(kDesc + 36u, 0.0f);
  put_f32(kDesc + 40u, -0.010f);
  put_f32(kDesc + 44u, -0.004f);
  put_f32(kDesc + 52u, 0.85f);   // rest_decay
  put_f32(kDesc + 56u, 0.20f);   // alignment
  put_f32(kDesc + 64u, 0.05f);   // step_cap
  Put32(kDesc + 0x44u, 0u);
  Put32(kDesc + 0x48u, kNodes);
  Put32(kDesc + 0x4cu, kBody);
  Put32(kDesc + 0x50u, kBind);
  Put32(kDesc + 0x60u, 0u);
  Put32(kDesc + 0x64u, 0u);
  Put32(kDesc + 0x68u, kOwner);
  Put32(kDesc + 0x6cu, 0u);

  Put32(kBind, 0xfffe0000u);  // pattern 0xfffe, object 0

  // body[0]: bone=0, shape=1 (rounded chest box), [-0.275, 0.275], [-0.118, 0.314], [-0.113, 0.132]
  std::memset(base + kBody, 0, 64u);
  base[kBody + 0] = 0u;
  base[kBody + 1] = 1u;
  put_f32(kBody + 4u, -0.275f);
  put_f32(kBody + 8u, 0.275f);
  put_f32(kBody + 12u, -0.118f);
  put_f32(kBody + 16u, 0.314f);
  put_f32(kBody + 20u, -0.113f);
  put_f32(kBody + 24u, 0.132f);
  base[kBody + 28u + 1u] = 255u;  // terminator

  // Build D2HEAD1 allowlist containing exact 100-byte signature of kDesc + kBody[0].
  std::memset(base + kRes1, 0, kModelBytes);
  Put32(kRes1, 0x58505232u);
  Put32(kRes1 + 4u, 0x100u);
  Put32(kRes1 + 8u, kModelBytes - 12u - 0x100u);
  const Hash hash = doa4::Sha256(std::span<const uint8_t>(base + kRes1, kModelBytes));
  Bytes sig(100, 0);
  std::memcpy(sig.data(), base + kDesc, 72);
  std::fill_n(sig.begin() + 32, 4, 0);
  std::fill_n(sig.begin() + 48, 4, 0);
  std::memcpy(sig.data() + 72, base + kBody, 28);
  Bytes hc;
  Magic(hc, "D2HEAD1\0");
  Append(hc, hash);
  Le32(hc, 1u);
  Le32(hc, 8u);
  Append(hc, sig);

  Scratch s("kas00_h0_hair_split");
  doa4::doa2u::PackageFiles pkg{.name = "kas00", .surface = s.Write("s.bin", LiveSurface(hash))};
  pkg.head_chains = s.Write("h.bin", hc);
  bool threw = false;
  const auto res = InstallNoThrow({pkg}, &threw);
  CHECK(!threw && res.loaded == 1);

  Put32(kModel1, kRes1);
  {
    PPCContext ctx{};
    doa4::SurfaceBindingScope scope(ctx, base, kModel1, kRes1);
    ctx.r3.u64 = 1;
  }

  // Set up owner banks and fighting-stance matrices (chest pitch=15 deg, head yaw=35 deg, head pitch=5 deg).
  Put32(kHolder, kModel1);
  Put32(kOwner + 0x38700u, kWorldBank);
  Put32(kOwner + 0x38704u, kInvBank);
  Put32(kOwner + 0x38708u, kHolder);
  put_f32(kOwner + 0x38730u, 1.0f);  // dt=1
  put_f32(kOwner + 0x386f0u, 0.0f); put_f32(kOwner + 0x386f4u, 0.0f); put_f32(kOwner + 0x386f8u, 0.0f);

  auto make_mat = [](float tx, float ty, float tz, float yaw_d, float pitch_d, float roll_d) {
    constexpr float kDeg = 3.14159265358979323846f / 180.0f;
    const float cy = std::cos(yaw_d * kDeg), sy = std::sin(yaw_d * kDeg);
    const float cp = std::cos(pitch_d * kDeg), sp = std::sin(pitch_d * kDeg);
    const float cr = std::cos(roll_d * kDeg), sr = std::sin(roll_d * kDeg);
    std::array<float, 16> m{};
    m[0] = cy * cr - sy * sp * sr; m[1] = cy * sr + sy * sp * cr; m[2] = -sy * cp;
    m[4] = -cp * sr;               m[5] = cp * cr;                m[6] = sp;
    m[8] = sy * cr + cy * sp * sr; m[9] = sy * sr - cy * sp * cr; m[10] = cy * cp;
    m[12] = tx; m[13] = ty; m[14] = tz; m[15] = 1.0f;
    return m;
  };
  auto inv_rigid = [](const std::array<float, 16>& m) {
    std::array<float, 16> inv{};
    for (int r = 0; r < 3; ++r)
      for (int c = 0; c < 3; ++c) inv[r * 4 + c] = m[c * 4 + r];
    inv[12] = -(m[12] * inv[0] + m[13] * inv[4] + m[14] * inv[8]);
    inv[13] = -(m[12] * inv[1] + m[13] * inv[5] + m[14] * inv[9]);
    inv[14] = -(m[12] * inv[2] + m[13] * inv[6] + m[14] * inv[10]);
    inv[15] = 1.0f;
    return inv;
  };
  auto mul_pt = [](const std::array<float, 3>& p, const std::array<float, 16>& m) {
    return std::array<float, 3>{
        p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12],
        p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13],
        p[0] * m[2] + p[1] * m[6] + p[2] * m[10] + m[14],
    };
  };
  auto store_mat = [&](uint32_t addr, const std::array<float, 16>& m) {
    for (unsigned k = 0; k < 16u; ++k) put_f32(addr + k * 4u, m[k]);
  };

  const auto m_chest = make_mat(0.0f, 1.1f, 0.0f, 0.0f, 15.0f, 0.0f);
  const auto hpos = mul_pt({0.0f, 0.2875f, -0.03f}, m_chest);
  const auto m_head = make_mat(hpos[0], hpos[1], hpos[2], 35.0f, 5.0f, 5.0f);
  const auto inv_chest = inv_rigid(m_chest);
  store_mat(kWorldBank + 0u, m_chest);
  store_mat(kWorldBank + 64u, m_head);
  store_mat(kInvBank + 0u, inv_chest);
  store_mat(kInvBank + 64u, inv_rigid(m_head));

  const auto anc_w = mul_pt({-0.0669f, 0.1359f, -0.0086f}, m_head);
  const std::array<float, 3> rest_w = {
      -0.010f * m_head[4] + -0.004f * m_head[8],
      -0.010f * m_head[5] + -0.004f * m_head[9],
      -0.010f * m_head[6] + -0.004f * m_head[10],
  };

  auto run_chain = [&](bool use_hook) -> float {
    std::memset(base + kNodes, 0, 10u * 64u);
    PPCContext ctx{};
    ctx.r1.u64 = 0x00500000u;
    ctx.f23.f64 = 0.0;
    for (unsigned i = 0; i < 3u; ++i) {
      put_f32(ctx.r1.u32 + 5664u + i * 4u, anc_w[i]);
      put_f32(ctx.r1.u32 + 5648u + i * 4u, rest_w[i]);
    }
    put_f32(ctx.r1.u32 + 5680u, 0.0f);
    if (use_hook) {
      CHECK(doa4::source_chain_hook(ctx, base, kDesc, true));
      for (int f = 0; f < 120; ++f) {
        CHECK(doa4::source_chain_hook(ctx, base, kDesc, false));
      }
    } else {
      auto s0 = doa4::doa2u::EvaluateNativeHeadChain(ctx, base, kDesc, true, nullptr);
      doa4::doa2u::CommitNativeHeadChain(base, s0);
      for (int f = 0; f < 120; ++f) {
        auto sf = doa4::doa2u::EvaluateNativeHeadChain(ctx, base, kDesc, false, nullptr);
        doa4::doa2u::CommitNativeHeadChain(base, sf);
      }
    }
    // Read node 8 tip in chest-local space.
    const uint32_t n8 = kNodes + 8u * 64u;
    const std::array<float, 3> tip_w = {
        get_f32(n8 + 0u) + get_f32(n8 + 16u),
        get_f32(n8 + 4u) + get_f32(n8 + 20u),
        get_f32(n8 + 8u) + get_f32(n8 + 24u),
    };
    return mul_pt(tip_w, inv_chest)[2];
  };

  const float z_untuned = run_chain(false);
  const float z_tuned = run_chain(true);
  // Untuned snaps forward over the shoulder (+Z); tuned stays cleanly on the -Z back side.
  CHECK(z_untuned > 0.08f);
  CHECK(z_tuned < -0.08f);

  if (g_failures) DumpLog();
}

void CaseArmRollDegenerateForearmFallsBack() {
  using namespace doa4::doa2u;
  Surface surface{};
  auto make_obj = [](uint32_t id, uint32_t bone, double x) {
    Object o{};
    o.source_object = id;
    o.kind = 0;
    o.bone1 = bone;
    o.bone2 = bone;
    o.rest.push_back(Vertex{{x, 1.0, 0.0}, {0.0, 1.0, 0.0}});
    return o;
  };
  // One side with upper_end > upper_start (direction = +1): wrist collapses behind lower_start = 0.5.
  // Second side with upper_end < upper_start (direction = -1): valid forearm length = 0.5 (control).
  surface.objects.push_back(make_obj(10, 8, 0.25));   // side 0 upper arm
  surface.objects.push_back(make_obj(11, 4, 0.20));   // side 0 forearm (collapsed behind lower_start = 0.5)
  surface.objects.push_back(make_obj(12, 4, 0.10));   // side 0 wrist (collapsed behind lower_start = 0.5)
  surface.objects.push_back(make_obj(20, 14, -0.25)); // side 1 upper arm
  surface.objects.push_back(make_obj(21, 10, -0.80)); // side 1 forearm
  surface.objects.push_back(make_obj(22, 10, -1.00)); // side 1 wrist (length = 0.5 along direction = -1)

  ArmRollRules rules{};
  ArmRollRule r0{};
  r0.upper = 8; r0.forearm = 4; r0.raw = 30; r0.aligned = 26;
  r0.shoulder = UINT32_MAX; r0.elbow = UINT32_MAX;
  r0.arm = 10; r0.lower = 11; r0.wrist = 12;
  r0.upper_start = 0.0; r0.upper_end = 0.5; r0.lower_start = 0.5;
  r0.lower_parts = {11};
  rules.arms.push_back(r0);

  ArmRollRule r1{};
  r1.upper = 14; r1.forearm = 10; r1.raw = 31; r1.aligned = 27;
  r1.shoulder = UINT32_MAX; r1.elbow = UINT32_MAX;
  r1.arm = 20; r1.lower = 21; r1.wrist = 22;
  r1.upper_start = 0.0; r1.upper_end = -0.5; r1.lower_start = -0.5;
  r1.lower_parts = {21};
  rules.arms.push_back(r1);

  BoneBank bank{};
  for (auto& m : bank) m = Identity();
  // Apply a 0.6 rad roll on aligned bones 26 and 27.
  const double roll_a = 0.6;
  bank[26][5] = bank[26][10] = std::cos(roll_a);
  bank[26][6] = std::sin(roll_a);
  bank[26][9] = -bank[26][6];
  bank[27] = bank[26];

  const ArmRollFrame f = PrepareArmRoll(rules, surface, bank);
  CHECK(f.angles.size() == 2);
  CHECK(std::abs(f.angles[0] - roll_a) < 1e-9);
  CHECK(f.elbow_angles[0] == 0.0);
  CHECK(std::abs(f.lower_ends[0] - (r0.lower_start + 0.01)) < 1e-12);
  // Control side 1: upper_length = 0.5, length = 0.3 (min of wrist -1.0 and lower -0.8 along -1 is 0.8 -> -0.8, len = 0.3).
  const double expected_elbow1 = roll_a * 0.3 / (0.5 + 0.3);
  CHECK(std::abs(f.elbow_angles[1] - expected_elbow1) < 1e-9);

  // EvaluateArmRoll must succeed without throwing on collapsed side 0 (both upper arm and forearm).
  const auto out_arm = EvaluateArmRoll(rules, f, surface.objects[0], bank, Identity());
  const auto out_low = EvaluateArmRoll(rules, f, surface.objects[1], bank, Identity());
  CHECK(out_arm.size() == 1 && std::isfinite(out_arm[0].position[1]) && std::isfinite(out_arm[0].normal[1]));
  CHECK(out_low.size() == 1 && std::abs(out_low[0].position[1] - 1.0) < 1e-9 && std::abs(out_low[0].position[2]) < 1e-9);
}

// ---- DOA2U/DOA3 draw-time 2-bone arm proportion solver runtime integration tests --------------------------------------
namespace arms = doa4::doa2u_arms;

Bytes BuildArmTestSurface(const Hash& hash, const arms::Vec3& shL, float elL, float wrL,
                          bool include_shoulders = true) {
  struct ObjSpec {
    uint32_t so, target, draw_bone, b1, b2;
    arms::Vec3 pivot;
  };
  std::vector<ObjSpec> specs;
  if (include_shoulders) {
    specs.push_back({5, 4, 26, 8, 0, shL});
    specs.push_back({19, 18, 27, 14, 0, {-shL[0], shL[1], shL[2]}});
  }
  specs.push_back({6, 5, 4, 4, 8, {elL, 0.0f, 0.0f}});
  specs.push_back({20, 19, 10, 10, 14, {-elL, 0.0f, 0.0f}});
  specs.push_back({16, 15, 5, 5, 24, {wrL, 0.0f, 0.0f}});
  specs.push_back({30, 29, 11, 11, 25, {-wrL, 0.0f, 0.0f}});
  constexpr uint32_t kVerts = 4;
  Bytes payload;
  Magic(payload, "D2SURF2\0");
  Le32(payload, uint32_t(specs.size()));
  Le32(payload, 2);  // aliases (8->26, 14->27)
  for (uint32_t w : {8u, 26u, 14u, 27u}) Le32(payload, w);
  for (const auto& sp : specs) {
    for (uint32_t w : {sp.so, sp.b1, sp.b2, 1u, kVerts, 1u}) Le32(payload, w);
    for (int k = 0; k < 30; ++k) F32(payload, 0.0f);
    for (uint32_t v = 0; v < kVerts; ++v) {
      const float x = 0.01f * float(v), y = -0.02f * float(v), z = 0.005f * float(v);
      for (float f : {x, y, z, 0.0f, 1.0f, 0.0f}) F32(payload, f);
    }
    Le32(payload, 16);      // group weight = 16
    Le32(payload, kVerts);  // 4 records
    for (uint32_t v = 0; v < kVerts; ++v) {
      const float x = 0.01f * float(v), y = -0.02f * float(v), z = 0.005f * float(v);
      for (float f : {x + sp.pivot[0], y + sp.pivot[1], z + sp.pivot[2], 0.0f, 1.0f, 0.0f}) F32(payload, f);
      Le32(payload, 1);
      Le32(payload, v);
    }
  }
  Bytes b;
  Magic(b, "D2LIVE2\0");
  Le32(b, kModelBytes);
  Append(b, hash);
  Le32(b, uint32_t(specs.size()));
  Le32(b, uint32_t(payload.size()));
  for (const auto& sp : specs)
    for (uint32_t w : {sp.so, sp.target, sp.draw_bone, kVerts, 0u}) Le32(b, w);
  Append(b, payload);
  return b;
}

void SetupEinArmPalette(uint32_t p, uint32_t s, uint32_t table_addr, const eyes::Matrix& chest,
                        const arms::Vec3& sh4L, float el4L, float wr4L) {
  auto put_row = [&](uint32_t bone, const arms::Vec3& v) {
    for (uint32_t j = 0; j < 3; ++j) PutF(table_addr + bone * 16 + j * 4, v[j]);
  };
  put_row(8, sh4L);
  put_row(14, {-sh4L[0], sh4L[1], sh4L[2]});
  put_row(4, {el4L, 0.0f, 0.0f});
  put_row(10, {-el4L, 0.0f, 0.0f});
  put_row(5, {wr4L, 0.0f, 0.0f});
  put_row(11, {-wr4L, 0.0f, 0.0f});
  Put32(eyes::kPivotPointers + s * 4, table_addr);

  auto xf = [](const eyes::Matrix& m, const arms::Vec3& v) {
    arms::Vec3 out{};
    for (size_t i = 0; i < 3; ++i) out[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2] + m[12 + i];
    return out;
  };
  auto mul_m = [](const eyes::Matrix& a, const eyes::Matrix& b) {
    eyes::Matrix out{};
    for (size_t col = 0; col < 4; ++col)
      for (size_t row = 0; row < 4; ++row)
        for (size_t k = 0; k < 4; ++k) out[col * 4 + row] += a[k * 4 + row] * b[col * 4 + k];
    return out;
  };
  const uint32_t pal = Palette(p);
  for (size_t side = 0; side < 2; ++side) {
    const auto& sp = arms::kSides[side];
    const float sgn = float(sp.axis_sign);
    const arms::Vec3 sh{sgn * sh4L[0], sh4L[1], sh4L[2]};
    const arms::Vec3 el{sgn * el4L, 0.0f, 0.0f};
    const arms::Vec3 wr{sgn * wr4L, 0.0f, 0.0f};
    eyes::Matrix ru = mul_m(chest, F(Rot({0, 0, 1}, sgn * 0.25)));
    const auto r0 = xf(chest, sh);
    ru[12] = r0[0];
    ru[13] = r0[1];
    ru[14] = r0[2];
    eyes::Matrix au = mul_m(ru, F(Rot({1, 0, 0}, 0.4)));
    au[12] = r0[0];
    au[13] = r0[1];
    au[14] = r0[2];
    eyes::Matrix u = mul_m(ru, F(Rot({1, 0, 0}, 0.2)));
    u[12] = r0[0];
    u[13] = r0[1];
    u[14] = r0[2];
    eyes::Matrix rf = mul_m(ru, F(Rot({0, 1, 0}, -sgn * 0.7)));
    const auto e0 = xf(ru, el);
    rf[12] = e0[0];
    rf[13] = e0[1];
    rf[14] = e0[2];
    eyes::Matrix af = mul_m(rf, F(Rot({1, 0, 0}, -0.3)));
    af[12] = e0[0];
    af[13] = e0[1];
    af[14] = e0[2];
    eyes::Matrix f = mul_m(rf, F(Rot({1, 0, 0}, -0.15)));
    f[12] = e0[0];
    f[13] = e0[1];
    f[14] = e0[2];
    eyes::Matrix h = af;
    const auto w0 = xf(rf, wr);
    h[12] = w0[0];
    h[13] = w0[1];
    h[14] = w0[2];
    PutM(pal + sp.upper * 64, u);
    PutM(pal + sp.raw_upper * 64, ru);
    PutM(pal + sp.aligned_upper * 64, au);
    PutM(pal + sp.forearm * 64, f);
    PutM(pal + sp.raw_forearm * 64, rf);
    PutM(pal + sp.aligned_forearm * 64, af);
    PutM(pal + sp.hand * 64, h);
  }
}

void CaseArmsEinApplyDrawRestore() {
  Scratch s("arms_ein_apply_draw_restore");
  const Hash h = BuildResource();
  const arms::Vec3 ein2_sh{+0.1540f, +0.2331f, -0.0217f};
  const arms::Vec3 ein4_sh{+0.1850f, +0.2800f, -0.0300f};
  doa4::doa2u::PackageFiles pkg{
      .name = "ein00-pv",
      .surface = s.Write("ein00/s.bin", BuildArmTestSurface(h, ein2_sh, 0.3150f, 0.2745f)),
      .neck = s.Write("ein00/neck.bin", NeckFile(3, 0.0f, 0.3000f, -0.0240f)),
  };
  InstallNeck({pkg});
  Bind(kModel);
  const NeckFx fx = DrawGuest(0, 0, 0, {3, {0.0f, 0.3000f, -0.0240f}});
  // Override row 1 (DOA4 Ein neck) and arm rows on T0.
  for (uint32_t j = 0; j < 3; ++j) PutF(fx.table + 16 + j * 4, (j == 1 ? 0.3450f : j == 2 ? -0.0250f : 0.0f));
  NeckFx fx_ein = fx;
  fx_ein.h4 = {0.0f, 0.3450f, -0.0250f};
  SetHeadRow3(fx_ein);
  SetupEinArmPalette(0, 0, fx.table, fx.chest, ein4_sh, 0.2650f, 0.2650f);
  NeckOwner(0, 0, kHolder, kModel);

  const Bytes pristine = Palettes();
  const surf::Matrix pristine_b26 = DrawFrame(0, 26);
  const surf::Matrix pristine_b4 = DrawFrame(0, 4);
  const arms::Vec3 live_hand_L = {GetF(Palette(0) + 5 * 64 + 48), GetF(Palette(0) + 5 * 64 + 52), GetF(Palette(0) + 5 * 64 + 56)};

  // APPLY must fill player 0 slot 0 ONCE (deduplicated across neck + arms) and move both neck and arm bones.
  CHECK(NeckApplied(NeckApply(), {{0, 0}}));
  CHECK(Palettes() != pristine);

  // Left shoulder (bone 26) must now sit at DOA2U Ein's chest socket.
  auto xf = [](const eyes::Matrix& m, const arms::Vec3& v) {
    arms::Vec3 out{};
    for (size_t i = 0; i < 3; ++i) out[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2] + m[12 + i];
    return out;
  };
  const arms::Vec3 exp_r0 = xf(fx.chest, ein2_sh);
  for (uint32_t j = 0; j < 3; ++j) {
    CHECK(std::fabs(GetF(Palette(0) + 26 * 64 + 48 + j * 4) - exp_r0[j]) < 1e-4f);
    CHECK(std::fabs(GetF(Palette(0) + 8 * 64 + 48 + j * 4) - exp_r0[j]) < 1e-4f);
    CHECK(std::fabs(GetF(Palette(0) + 30 * 64 + 48 + j * 4) - exp_r0[j]) < 1e-4f);
    // Left hand (bone 5) stays anchored at DOA4's live hand position (0.0mm drift).
    CHECK(std::fabs(GetF(Palette(0) + 5 * 64 + 48 + j * 4) - live_hand_L[j]) < 1e-4f);
  }
  // Draw guard accepts BOTH live moved arm frame AND pre-APPLY pristine frame, and refuses a bogus frame.
  // (draw() logs at most 3 failures per bound instance, so test 3 draws here.)
  const surf::Matrix moved_b26 = DrawFrame(0, 26);
  CHECK(FrameGap(moved_b26, pristine_b26) > 0.04);
  CHECK(Draw(0, kHolder, {4, 26}, moved_b26) == kPassed);
  CHECK(Draw(0, kHolder, {4, 26}, pristine_b26) == kPassed);
  surf::Matrix bogus = moved_b26;
  bogus[12] += 0.01;
  CHECK(Draw(0, kHolder, {4, 26}, bogus) == kRefused);

  // RESTORE returns every single palette byte bit-exact to pristine.
  NeckRestore();
  CHECK(Palettes() == pristine);
  if (g_failures) DumpLog();
}

void CaseArmsOffSwitch() {
  Scratch s("arms_off_switch");
#if defined(_WIN32)
  CHECK(_putenv_s("DOA4_DOA2U_ARMS_OFF", "1") == 0);
#else
  CHECK(setenv("DOA4_DOA2U_ARMS_OFF", "1", 1) == 0);
#endif
  const Hash h = BuildResource();
  const arms::Vec3 ein2_sh{+0.1540f, +0.2331f, -0.0217f};
  const arms::Vec3 ein4_sh{+0.1850f, +0.2800f, -0.0300f};
  doa4::doa2u::PackageFiles pkg{
      .name = "ein00-pv",
      .surface = s.Write("ein00/s.bin", BuildArmTestSurface(h, ein2_sh, 0.3150f, 0.2745f)),
  };
  InstallNeck({pkg});
  Bind(kModel);
  const NeckFx fx = NeckGuest(0, 0, 0, 3);
  SetupEinArmPalette(0, 0, fx.table, fx.chest, ein4_sh, 0.2650f, 0.2650f);
  NeckOwner(0, 0, kHolder, kModel);
  const Bytes pristine = Palettes();
  CHECK(NeckApplied(NeckApply(), {}));  // no fill, no arm move
  CHECK(Palettes() == pristine);
  NeckRestore();
  CHECK(Palettes() == pristine);
  if (g_failures) DumpLog();
}

void CaseArmsMatchingRigNoop() {
  Scratch s("arms_matching_rig_noop");
  const Hash h = BuildResource();
  const arms::Vec3 sh{+0.1600f, +0.2400f, -0.0200f};
  doa4::doa2u::PackageFiles pkg{
      .name = "kas00-pv",
      .surface = s.Write("kas00/s.bin", BuildArmTestSurface(h, sh, 0.2400f, 0.2300f)),
  };
  InstallNeck({pkg});
  Bind(kModel);
  const NeckFx fx = NeckGuest(0, 0, 0, 5);
  SetupEinArmPalette(0, 0, fx.table, fx.chest, sh, 0.2400f, 0.2300f);
  NeckOwner(0, 0, kHolder, kModel);
  const Bytes pristine = Palettes();
  CHECK(NeckApplied(NeckApply(), {}));  // 0mm diff -> no move, no fill
  CHECK(Palettes() == pristine);
  NeckRestore();
  CHECK(Palettes() == pristine);
  if (g_failures) DumpLog();
}

void CaseArmsRyuMissingShoulderFallback() {
  Scratch s("arms_ryu_missing_shoulder_fallback");
  const Hash h = BuildResource();
  const arms::Vec3 ryu4_sh{+0.1850f, +0.2800f, -0.0300f};
  const arms::Vec3 ryu2_sh_l{+0.1800f, +0.2600f, 0.0f};
  const arms::Vec3 ryu2_sh_r{-0.1800f, +0.2600f, 0.0f};
  // Like doa2u/ryu00..07 when duplicate hiding removes doa2u/ryu08: elbow + wrist splines only, no shoulder splines.
  doa4::doa2u::PackageFiles pkg{
      .name = "doa2u/ryu01 ryu01-pv.tpr",
      .surface = s.Write("ryu01/s.bin", BuildArmTestSurface(h, {}, 0.3000f, 0.2486f, /*include_shoulders=*/false)),
      .neck = s.Write("ryu01/neck.bin", NeckFile(4, 0.0f, 0.3000f, -0.0240f)),
  };
  InstallNeck({pkg});
  CHECK(CountExact("INFO DOA2U arms: completed missing pivots on 1 package(s)") == 1);
  Bind(kModel);
  const NeckFx fx = DrawGuest(0, 0, 0, {4, {0.0f, 0.3000f, -0.0240f}});
  SetupEinArmPalette(0, 0, fx.table, fx.chest, ryu4_sh, 0.2650f, 0.2650f);
  NeckOwner(0, 0, kHolder, kModel);

  const Bytes pristine = Palettes();
  CHECK(NeckApplied(NeckApply(), {{0, 0}}));
  CHECK(Palettes() != pristine);

  auto xf = [](const eyes::Matrix& m, const arms::Vec3& v) {
    arms::Vec3 out{};
    for (size_t i = 0; i < 3; ++i) out[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2] + m[12 + i];
    return out;
  };
  const arms::Vec3 exp_l = xf(fx.chest, ryu2_sh_l);
  const arms::Vec3 exp_r = xf(fx.chest, ryu2_sh_r);
  for (uint32_t j = 0; j < 3; ++j) {
    CHECK(std::fabs(GetF(Palette(0) + 8 * 64 + 48 + j * 4) - exp_l[j]) < 1e-4f);
    CHECK(std::fabs(GetF(Palette(0) + 14 * 64 + 48 + j * 4) - exp_r[j]) < 1e-4f);
  }
  NeckRestore();
  CHECK(Palettes() == pristine);
  if (g_failures) DumpLog();
}

void CaseArmsRyuWithPropSidecarHolder1() {
  Scratch s("arms_ryu_with_prop_sidecar_holder1");
  const Hash h = BuildResource();
  // Build a second distinct XPR2 resource in guest memory for the virtual part-1 nunchuck prop sidecar.
  constexpr uint32_t kPropResource = 0x00180000;
  constexpr uint32_t kPropHolder = 0x00300100;
  constexpr uint32_t kPropBytes = 4096;
  uint8_t* base = Guest();
  for (uint32_t i = 12; i < kPropBytes; ++i) base[kPropResource + i] = uint8_t(i * 13 + 9);
  Put32(kPropResource, 0x58505232);
  Put32(kPropResource + 4, 2048);
  Put32(kPropResource + 8, kPropBytes - 12 - 2048);
  const Hash prop_hash = doa4::Sha256(std::span<const uint8_t>(base + kPropResource, kPropBytes));

  doa4::doa2u::SetPropSidecars({{kPropBytes, prop_hash}});
  const arms::Vec3 ryu4_sh{+0.1850f, +0.2800f, -0.0300f};
  const arms::Vec3 ryu2_sh_l{+0.1800f, +0.2600f, 0.0f};
  doa4::doa2u::PackageFiles pkg{
      .name = "doa2u/ryu01 ryu01-pv.tpr",
      .surface = s.Write("ryu01/s.bin", BuildArmTestSurface(h, {}, 0.3000f, 0.2486f, /*include_shoulders=*/false)),
      .neck = s.Write("ryu01/neck.bin", NeckFile(4, 0.0f, 0.3000f, -0.0240f)),
  };
  InstallNeck({pkg});
  Bind(kModel);
  // Bind prop sidecar on kModel2 via sub_8277E158 binding scope.
  Put32(kModel2, kPropResource);
  {
    PPCContext ctx{};
    doa4::SurfaceBindingScope scope(ctx, base, kModel2, kPropResource);
    ctx.r3.u64 = 1;
  }

  const NeckFx fx = DrawGuest(0, 0, 0, {4, {0.0f, 0.3000f, -0.0240f}});
  SetupEinArmPalette(0, 0, fx.table, fx.chest, ryu4_sh, 0.2650f, 0.2650f);
  NeckOwner(0, 0, kHolder, kModel, kPropHolder, kModel2);

  const Bytes pristine = Palettes();
  // Prop sidecar in holder 1 must NOT trigger neck_mix / arm_mix: both neck and Ryu's DOA2U shoulder move cleanly.
  CHECK(NeckApplied(NeckApply(), {{0, 0}}));
  CHECK(CountLines("DOA2U neck rejected: mix") == 0);
  auto xf = [](const eyes::Matrix& m, const arms::Vec3& v) {
    arms::Vec3 out{};
    for (size_t i = 0; i < 3; ++i) out[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2] + m[12 + i];
    return out;
  };
  const arms::Vec3 exp_l = xf(fx.chest, ryu2_sh_l);
  for (uint32_t j = 0; j < 3; ++j) {
    CHECK(std::fabs(GetF(Palette(0) + 8 * 64 + 48 + j * 4) - exp_l[j]) < 1e-4f);
  }
  NeckRestore();
  CHECK(Palettes() == pristine);

  // Destroying the prop sidecar model unregisters it, so a stale/unregistered holder 1 is again rejected as mix.
  if (doa4::surface_destroy_hook) doa4::surface_destroy_hook(kModel2);
  CHECK(NeckApplied(NeckApply(), {}));
  CHECK(CountLines("DOA2U neck rejected: mix") == 1);
  if (g_failures) DumpLog();
}

void CasePropSidecarHidesPart1DuringBodyMpvBind() {
  Scratch s("prop_sidecar_hides_part1_during_body_mpv_bind");
  const Hash h = BuildResource();
  constexpr uint32_t kPropResource = 0x00180000;
  constexpr uint32_t kPropHolder = 0x00300100;
  constexpr uint32_t kRetailHolder = 0x00300200;
  constexpr uint32_t kRetailModel = 0x00200200;
  constexpr uint32_t kPropBytes = 4096;
  uint8_t* base = Guest();
  for (uint32_t i = 12; i < kPropBytes; ++i) base[kPropResource + i] = uint8_t(i * 17 + 5);
  Put32(kPropResource, 0x58505232);
  Put32(kPropResource + 4, 2048);
  Put32(kPropResource + 8, kPropBytes - 12 - 2048);
  const Hash prop_hash = doa4::Sha256(std::span<const uint8_t>(base + kPropResource, kPropBytes));

  doa4::doa2u::SetPropSidecars({{kPropBytes, prop_hash}});
  doa4::doa2u::PackageFiles pkg{
      .name = "doa2u/ryu06 ryu06-pv.tpr",
      .surface = s.Write("ryu06/s.bin", LiveSurface(h)),
  };
  CHECK(doa4::doa2u::InstallPackages({pkg}).loaded == 1);

  Bind(kModel);
  Put32(kModel2, kPropResource);
  {
    PPCContext ctx{};
    doa4::SurfaceBindingScope scope(ctx, base, kModel2, kPropResource);
    ctx.r3.u64 = 1;
  }

  constexpr uint32_t kSlot = 2;
  const uint32_t part0_addr = doa4::doa2u_neck::kSlotHolders[0] + kSlot * 4u;
  const uint32_t part1_addr = doa4::doa2u_neck::kSlotHolders[1] + kSlot * 4u;
  Put32(kHolder, kModel);
  Put32(kPropHolder, kModel2);
  Put32(kRetailHolder, kRetailModel);
  Put32(kRetailModel, 0x00190000);
  Put32(part0_addr, kHolder);

  // 1. Bound prop sidecar in part 1:
  //    - hidden (0) during sub_823745A8, then restored on exit despite clobbered r3.
  //    - mode 1 -> 3 during sub_82354F80 so face state resets; mode 0/2/3 unchanged.
  //    - r6=1 -> 0 during sub_82374858 so APA[1] (eyes) and APA[2] (mouth/lip-sync) re-bind from part 0.
  Put32(part1_addr, kPropHolder);
  g_mpv_bind_calls = 0;
  g_mpv_bind_seen_part1 = 0xFFFFFFFFu;
  g_face_reset_calls = 0;
  g_apa_bind_calls = 0;
  {
    PPCContext ctx{};
    ctx.r3.u64 = kSlot;
    ctx.r4.u64 = 0x100C8A80;
    sub_823745A8(ctx, base);
  }
  CHECK(g_mpv_bind_calls == 1);
  CHECK(g_mpv_bind_seen_part1 == 0u);
  CHECK(REX_LOAD_U32(part1_addr) == kPropHolder);
  {
    PPCContext ctx{};
    ctx.r3.u64 = kSlot;
    ctx.r4.u64 = 1u;
    sub_82354F80(ctx, base);
  }
  CHECK(g_face_reset_calls == 1);
  CHECK(g_face_reset_seen_mode == 3u);
  {
    PPCContext ctx{};
    ctx.r3.u64 = kSlot;
    ctx.r4.u64 = 2u;
    sub_82354F80(ctx, base);
  }
  CHECK(g_face_reset_calls == 2);
  CHECK(g_face_reset_seen_mode == 2u);
  {
    PPCContext ctx{};
    ctx.r3.u64 = kSlot;
    ctx.r4.u64 = 0x100C9D10;
    ctx.r5.u64 = 0x10000000;
    ctx.r6.u64 = 1u;
    sub_82374858(ctx, base);
  }
  CHECK(g_apa_bind_calls == 1);
  CHECK(g_apa_bind_seen_skip == 0u);

  // 2. Unregistered retail head in part 1: untouched across sub_823745A8, sub_82354F80, and sub_82374858.
  Put32(part1_addr, kRetailHolder);
  g_mpv_bind_seen_part1 = 0xFFFFFFFFu;
  {
    PPCContext ctx{};
    ctx.r3.u64 = kSlot;
    ctx.r4.u64 = 0x100C8A80;
    sub_823745A8(ctx, base);
  }
  CHECK(g_mpv_bind_calls == 2);
  CHECK(g_mpv_bind_seen_part1 == kRetailHolder);
  CHECK(REX_LOAD_U32(part1_addr) == kRetailHolder);
  {
    PPCContext ctx{};
    ctx.r3.u64 = kSlot;
    ctx.r4.u64 = 1u;
    sub_82354F80(ctx, base);
  }
  CHECK(g_face_reset_calls == 3);
  CHECK(g_face_reset_seen_mode == 1u);
  {
    PPCContext ctx{};
    ctx.r3.u64 = kSlot;
    ctx.r4.u64 = 0x100C9D10;
    ctx.r5.u64 = 0x10000000;
    ctx.r6.u64 = 1u;
    sub_82374858(ctx, base);
  }
  CHECK(g_apa_bind_calls == 2);
  CHECK(g_apa_bind_seen_skip == 1u);

  // 3. Regular registered DOA2U part-1 head: untouched across sub_823745A8, sub_82354F80, and sub_82374858.
  Put32(part1_addr, kHolder);
  g_mpv_bind_seen_part1 = 0xFFFFFFFFu;
  {
    PPCContext ctx{};
    ctx.r3.u64 = kSlot;
    ctx.r4.u64 = 0x100C8A80;
    sub_823745A8(ctx, base);
  }
  CHECK(g_mpv_bind_calls == 3);
  CHECK(g_mpv_bind_seen_part1 == kHolder);
  CHECK(REX_LOAD_U32(part1_addr) == kHolder);
  {
    PPCContext ctx{};
    ctx.r3.u64 = kSlot;
    ctx.r4.u64 = 1u;
    sub_82354F80(ctx, base);
  }
  CHECK(g_face_reset_calls == 4);
  CHECK(g_face_reset_seen_mode == 1u);
  {
    PPCContext ctx{};
    ctx.r3.u64 = kSlot;
    ctx.r4.u64 = 0x100C9D10;
    ctx.r5.u64 = 0x10000000;
    ctx.r6.u64 = 1u;
    sub_82374858(ctx, base);
  }
  CHECK(g_apa_bind_calls == 3);
  CHECK(g_apa_bind_seen_skip == 1u);

  // 4. After prop sidecar is destroyed, it is no longer treated as a virtual prop sidecar.
  Put32(part1_addr, kPropHolder);
  if (doa4::surface_destroy_hook) doa4::surface_destroy_hook(kModel2);
  g_mpv_bind_seen_part1 = 0xFFFFFFFFu;
  {
    PPCContext ctx{};
    ctx.r3.u64 = kSlot;
    ctx.r4.u64 = 0x100C8A80;
    sub_823745A8(ctx, base);
  }
  CHECK(g_mpv_bind_calls == 4);
  CHECK(g_mpv_bind_seen_part1 == kPropHolder);
  CHECK(REX_LOAD_U32(part1_addr) == kPropHolder);
  {
    PPCContext ctx{};
    ctx.r3.u64 = kSlot;
    ctx.r4.u64 = 1u;
    sub_82354F80(ctx, base);
  }
  CHECK(g_face_reset_calls == 5);
  CHECK(g_face_reset_seen_mode == 1u);
  {
    PPCContext ctx{};
    ctx.r3.u64 = kSlot;
    ctx.r4.u64 = 0x100C9D10;
    ctx.r5.u64 = 0x10000000;
    ctx.r6.u64 = 1u;
    sub_82374858(ctx, base);
  }
  CHECK(g_apa_bind_calls == 4);
  CHECK(g_apa_bind_seen_skip == 1u);
  if (g_failures) DumpLog();
}

// DOA4 Online (issue #77): Ayane's DOA2U C20 (aya18) helmet visor placeholder replacement + 2-stage sh=12 reflection.
struct VisorXprFixture {
  uint32_t res = 0;
  uint32_t bytes = 0;
  uint32_t tx0_px = 0, tx1_px = 0;
  uint32_t tx0_desc = 0, tx1_desc = 0;
  uint32_t sub0 = 0, sub1 = 0;
  uint32_t mat0 = 0, mat1 = 0;
  uint32_t decl0 = 0, decl1 = 0;
  uint32_t gap_addr = 0;
  Hash xpr_hash{};
  Hash tx0_hash{};
  Hash tx1_hash{};
};

VisorXprFixture BuildAyaneC20VisorXpr(uint32_t res, uint8_t px_seed0, uint8_t px_seed1, bool dirty_gap = false) {
  uint8_t* base = Guest();
  constexpr uint32_t kHdrSz = 0x1FF4u;  // payload = 12 + 0x1FF4 = 0x2000
  constexpr uint32_t kPayload = 0x2000u;
  constexpr uint32_t kDataSz = 0x20000u;  // two 64 KB 128x128 RGBA8 textures
  constexpr uint32_t kTotal = kPayload + kDataSz;

  auto put_f32 = [&](uint32_t addr, float v) { Put32(addr, std::bit_cast<uint32_t>(v)); };

  VisorXprFixture fx{};
  fx.res = res;
  fx.bytes = kTotal;
  std::memset(base + res, 0, kTotal);

  Put32(res + 0u, 0x58505232u);
  Put32(res + 4u, kHdrSz);
  Put32(res + 8u, kDataSz);
  Put32(res + 12u, 5u);  // USER0, USER1, USER2, TX2D[0], TX2D[1]

  constexpr uint32_t kUser0Off = 0x100u, kUser1Off = 0x200u, kUser2Off = 0x900u;
  constexpr uint32_t kTx0Off = 0xD00u, kTx1Off = 0xD30u;
  Put32(res + 16u + 0u * 16u, 0x55534552u); Put32(res + 20u + 0u * 16u, kUser0Off); Put32(res + 24u + 0u * 16u, 0x100u);
  Put32(res + 16u + 1u * 16u, 0x55534552u); Put32(res + 20u + 1u * 16u, kUser1Off); Put32(res + 24u + 1u * 16u, 0x700u);
  Put32(res + 16u + 2u * 16u, 0x55534552u); Put32(res + 20u + 2u * 16u, kUser2Off); Put32(res + 24u + 2u * 16u, 0x300u);
  Put32(res + 16u + 3u * 16u, 0x54583244u); Put32(res + 20u + 3u * 16u, kTx0Off);   Put32(res + 24u + 3u * 16u, 40u);
  Put32(res + 16u + 4u * 16u, 0x54583244u); Put32(res + 20u + 4u * 16u, kTx1Off);   Put32(res + 24u + 4u * 16u, 40u);

  fx.tx0_desc = res + 12u + kTx0Off;
  fx.tx1_desc = res + 12u + kTx1Off;
  // Linear untiled 128x128 fmt=6 pitch=128 mips=0 TX2D descriptors matching aya18-ed.tpr
  auto init_tx = [&](uint32_t desc, uint32_t data_off) {
    Put32(desc + 0u, 0x00030001u);
    Put32(desc + 8u, 0xFFFF0000u);
    Put32(desc + 12u, 0xFFFF0000u);
    Put32(desc + 16u, 0x01000002u);        // tiled=0, pitch=4*32=128
    Put32(desc + 20u, data_off | 6u);      // fmt=6 (8_8_8_8)
    Put32(desc + 24u, 0x000FE07Fu);        // 128x128
    Put32(desc + 28u, 0x00000D10u);        // RGBA swizzle
    Put32(desc + 32u, 0u);                 // mips=0
    Put32(desc + 36u, 0x00000200u);
  };
  init_tx(fx.tx0_desc, 0x00000u);
  init_tx(fx.tx1_desc, 0x10000u);

  // Header gap starts at align16(12 + kTx1Off + 40) = align16(0xD64) = 0xD70
  fx.gap_addr = res + 0xD70u;
  if (dirty_gap) base[fx.gap_addr + 17u] = 0xABu;

  const uint32_t user1 = res + kUser1Off + 12u;
  const uint32_t geo_tbl = user1 + 0x40u;
  Put32(user1 + 20u, 1u);
  Put32(user1 + 32u, geo_tbl);
  const uint32_t geo = geo_tbl + 0x20u;
  Put32(geo_tbl, geo);
  const uint32_t sub_tbl = geo + 0x40u;
  Put32(geo + 20u, 2u);
  Put32(geo + 32u, sub_tbl);

  const uint32_t decl_base = sub_tbl + 0x240u;
  const float mats[2][13] = {
      {0.5f, 0.5f, 0.5f, 0.0f, 0.25f, 0.25f, 0.25f, 0.0f, 6.9f, 6.9f, 5.92f, 0.0f, 10.0f},  // aya18 visor
      {0.5f, 0.5f, 0.5f, 0.0f, 0.60f, 0.60f, 0.60f, 0.0f, 0.2f, 0.2f, 0.20f, 0.0f, 32.0f},  // unrelated suit
  };
  for (uint32_t si = 0u; si < 2u; ++si) {
    const uint32_t sub = sub_tbl + 0x20u + si * 0x100u;
    const uint32_t mat = sub + 0x80u;
    const uint32_t st0 = sub + 0xC0u;
    const uint32_t decl = decl_base + si * 0x40u;
    Put32(sub_tbl + si * 4u, sub);
    Put32(sub + 0x0Cu, decl);
    Put32(sub + 0x18u, 1u);
    Put32(sub + 0x1Cu, st0 - sub);
    Put32(sub + 0x20u, mat - sub);
    Put32(sub + 0x30u, 2u);          // sh=2
    Put32(sub + 0x34u, 1u);
    Put32(sub + 0x38u, 0u);
    Put32(sub + 0x3Cu, 0xFFFFFFFFu); // -1
    // Stage 0
    Put32(st0 + 0x00u, 0u);
    Put32(st0 + 0x04u, 1u);
    Put32(st0 + 0x08u, si == 0u ? 0u : 99u);
    Put32(st0 + 0x0Cu, si == 0u ? fx.tx0_desc : 0u);
    Put32(st0 + 0x24u, 0xBF800000u);
    for (uint32_t k = 0u; k < 13u; ++k) put_f32(mat + k * 4u, mats[si][k]);
    Put32(decl + 28u, 1u);  // non-zero until sh12_VS binding clears it
    if (si == 0u) {
      fx.sub0 = sub; fx.mat0 = mat; fx.decl0 = decl;
    } else {
      fx.sub1 = sub; fx.mat1 = mat; fx.decl1 = decl;
    }
  }

  fx.tx0_px = res + kPayload + 0x00000u;
  fx.tx1_px = res + kPayload + 0x10000u;
  for (uint32_t i = 0u; i < 65536u; ++i) {
    base[fx.tx0_px + i] = uint8_t((i * 19u + px_seed0) & 0xFFu);
    base[fx.tx1_px + i] = uint8_t((i * 31u + px_seed1) & 0xFFu);
  }
  fx.tx0_hash = doa4::Sha256(std::span<const uint8_t>(base + fx.tx0_px, 65536u));
  fx.tx1_hash = doa4::Sha256(std::span<const uint8_t>(base + fx.tx1_px, 65536u));
  fx.xpr_hash = doa4::Sha256(std::span<const uint8_t>(base + res, kTotal));
  return fx;
}

void CaseBindFixesAyaneC20VisorReflectionAndMaterial() {
  uint8_t* base = Guest();
  auto get_f32 = [&](uint32_t addr) { return std::bit_cast<float>(REX_LOAD_U32(addr)); };
  auto put_f32 = [&](uint32_t addr, float v) { Put32(addr, std::bit_cast<uint32_t>(v)); };

  constexpr uint32_t kResMatch = 0x00100000u;
  constexpr uint32_t kResOther = 0x00130000u;
  constexpr uint32_t kResRetail = 0x00160000u;
  constexpr uint32_t kModelMatch = kModel;
  constexpr uint32_t kModelOther = kModel2;
  constexpr uint32_t kModelRetail = 0x00200300u;

  const VisorXprFixture match = BuildAyaneC20VisorXpr(kResMatch, 0x11u, 0x22u);
  const VisorXprFixture other = BuildAyaneC20VisorXpr(kResOther, 0x55u, 0x66u);
  const VisorXprFixture retail = BuildAyaneC20VisorXpr(kResRetail, 0x11u, 0x22u);
  const Bytes other_tx0_before(base + other.tx0_px, base + other.tx0_px + 65536u);
  const Bytes retail_tx0_before(base + retail.tx0_px, base + retail.tx0_px + 65536u);

  doa4::doa2u::SetAyaneC20VisorHashesForTest(match.tx0_hash, match.tx1_hash);

  Scratch s("ayane_c20_visor");
  doa4::doa2u::PackageFiles pkg_match{
      .name = "doa2u/aya18 aya18-ed.tpr",
      .surface = s.Write("aya18/s.bin", LiveSurface(match.xpr_hash, {1, 2, 3, 4}, 3, match.bytes)),
  };
  doa4::doa2u::PackageFiles pkg_other{
      .name = "doa2u/other other-ed.tpr",
      .surface = s.Write("other/s.bin", LiveSurface(other.xpr_hash, {1, 2, 3, 4}, 3, other.bytes)),
  };
  bool threw = false;
  const auto ir = InstallNoThrow({pkg_match, pkg_other}, &threw);
  CHECK(!threw && ir.loaded == 2);

  // 1. Bind matching Ayane C20 model.
  Put32(kModelMatch, kResMatch);
  {
    PPCContext ctx{};
    doa4::SurfaceBindingScope scope(ctx, base, kModelMatch, kResMatch);
    ctx.r3.u64 = 1;
  }
  // Both placeholder textures overwritten with smooth procedural metallic base + studio-chrome sphere env.
  CHECK(doa4::Sha256(std::span<const uint8_t>(base + match.tx0_px, 65536u)) != match.tx0_hash);
  CHECK(doa4::Sha256(std::span<const uint8_t>(base + match.tx1_px, 65536u)) != match.tx1_hash);
  bool base_alpha_255 = true;
  for (uint32_t i = 0u; i < 128u * 128u; ++i) {
    if (base[match.tx0_px + i * 4u + 3u] != 255u) { base_alpha_255 = false; break; }
  }
  CHECK(base_alpha_255);
  // Studio dome top (y=30, x=41) is brighter than dark chrome horizon dip (y=67, x=64), with reflectance alpha in range.
  const uint8_t dome_r = base[match.tx1_px + (30u * 128u + 41u) * 4u];
  const uint8_t dip_r = base[match.tx1_px + (67u * 128u + 64u) * 4u];
  const uint8_t dome_a = base[match.tx1_px + (30u * 128u + 41u) * 4u + 3u];
  CHECK(dome_r > dip_r + 80u);
  CHECK(dome_a >= 100u && dome_a <= 200u);

  // Sub 0 promoted to 2-stage reflection while keeping sh=2 (for planar reflection safety).
  CHECK(REX_LOAD_U32(match.sub0 + 0x30u) == 2u);
  CHECK(REX_LOAD_U32(match.sub0 + 0x18u) == 2u);
  CHECK(REX_LOAD_U32(match.sub0 + 0x3Cu) == 1u);
  const uint32_t tbl = match.sub0 + REX_LOAD_U32(match.sub0 + 0x1Cu);
  CHECK(tbl == match.gap_addr);
  CHECK(REX_LOAD_U32(tbl + 0x08u) == 0u);
  CHECK(REX_LOAD_U32(tbl + 0x0Cu) == match.tx0_desc);
  CHECK(REX_LOAD_U32(tbl + 0x24u) == 0xBF800000u);
  CHECK(REX_LOAD_U32(tbl + 0x40u + 0x00u) == 1u);
  CHECK(REX_LOAD_U32(tbl + 0x40u + 0x04u) == 5u);
  CHECK(REX_LOAD_U32(tbl + 0x40u + 0x08u) == 1u);
  CHECK(REX_LOAD_U32(tbl + 0x40u + 0x0Cu) == match.tx1_desc);
  CHECK(REX_LOAD_U32(tbl + 0x40u + 0x24u) == 0xBF800000u);

  // Sub 0 material neutralized to DOA4 aya05 values; sub 1 untouched.
  CHECK(std::fabs(get_f32(match.mat0 + 0x00u) - 1.0f) < 1e-5f);
  CHECK(std::fabs(get_f32(match.mat0 + 0x10u) - 0.5f) < 1e-5f);
  CHECK(std::fabs(get_f32(match.mat0 + 0x20u) - 1.99f) < 1e-5f);
  CHECK(std::fabs(get_f32(match.mat0 + 0x28u) - 1.99f) < 1e-5f);
  CHECK(std::fabs(get_f32(match.mat0 + 0x30u) - 5.0f) < 1e-5f);
  CHECK(REX_LOAD_U32(match.sub1 + 0x18u) == 1u);
  CHECK(REX_LOAD_U32(match.sub1 + 0x3Cu) == 0xFFFFFFFFu);
  CHECK(std::fabs(get_f32(match.mat1 + 0x20u) - 0.20f) < 1e-5f);

  // 2. material() binds declaration-based sh12_VS + sh12_PS and clears decl+28 on normal color pass only.
  constexpr uint32_t kShaders = 0x8357A970u;
  constexpr uint32_t kFakeSh12Vs = 0x8205FC18u;
  constexpr uint32_t kFakeSh12Ps = 0x8209D8A8u;
  Put32(kShaders + 0x94u, kFakeSh12Vs);
  Put32(kShaders + 0x3E4u, kFakeSh12Ps);
  Put32(kShaders + 0x940u, 0u);
  Put32(kShaders + 0x9D4u, 1u);
  Put32(kShaders + 0x9D8u, 1u);
  g_guest.bind_vs = 0; g_guest.last_vs = 0;
  g_guest.bind_ps = 0; g_guest.last_ps = 0;
  {
    PPCContext ctx{};
    doa4::source_material_hook(ctx, base, match.sub0);
  }
  CHECK(g_guest.bind_vs == 1 && g_guest.last_vs == kFakeSh12Vs);
  CHECK(g_guest.bind_ps == 1 && g_guest.last_ps == kFakeSh12Ps);
  CHECK(REX_LOAD_U32(match.decl0 + 28u) == 0u);

  // Unrelated sub 1 does NOT bind sh12.
  {
    PPCContext ctx{};
    doa4::source_material_hook(ctx, base, match.sub1);
  }
  CHECK(g_guest.bind_vs == 1 && g_guest.bind_ps == 1);
  CHECK(REX_LOAD_U32(match.decl1 + 28u) == 1u);

  // Planar reflection VS override (0x9D4 == 0): material() must NOT bind sh12_PS with mismatched VS!
  Put32(kShaders + 0x9D4u, 0u);
  {
    PPCContext ctx{};
    doa4::source_material_hook(ctx, base, match.sub0);
  }
  CHECK(g_guest.bind_vs == 1 && g_guest.bind_ps == 1);

  // reflect_shader() still proxies sub0 (sh=2) -> mode 1 (32-byte reflect_sh1).
  {
    PPCContext ctx{};
    ctx.r1.u64 = kStack;
    const uint32_t proxy = doa4::source_reflect_shader_hook(ctx, base, match.sub0);
    CHECK(proxy != 0u);
    if (proxy) CHECK(REX_LOAD_U32(proxy + 48u) == 1u);
  }

  // 3. CAT 0x01000400 material restore during sub_823550C8 is re-neutralized by source_model_init_hook.
  const float cat_restore[13] = {0.5f, 0.5f, 0.5f, 0.0f, 0.25f, 0.25f, 0.25f, 0.0f, 6.9f, 6.9f, 5.92f, 0.0f, 10.0f};
  for (uint32_t k = 0u; k < 13u; ++k) put_f32(match.mat0 + k * 4u, cat_restore[k]);
  {
    PPCContext ctx{};
    doa4::source_model_init_hook(ctx, base, 0u);
  }
  CHECK(std::fabs(get_f32(match.mat0 + 0x00u) - 1.0f) < 1e-5f);
  CHECK(std::fabs(get_f32(match.mat0 + 0x20u) - 1.99f) < 1e-5f);
  CHECK(std::fabs(get_f32(match.mat0 + 0x30u) - 5.0f) < 1e-5f);

  // 4. Non-matching registered model keeps its textures and 1-stage submesh untouched.
  Put32(kModelOther, kResOther);
  {
    PPCContext ctx{};
    doa4::SurfaceBindingScope scope(ctx, base, kModelOther, kResOther);
    ctx.r3.u64 = 1;
  }
  CHECK(Bytes(base + other.tx0_px, base + other.tx0_px + 65536u) == other_tx0_before);
  CHECK(REX_LOAD_U32(other.sub0 + 0x18u) == 1u);
  CHECK(REX_LOAD_U32(other.sub0 + 0x3Cu) == 0xFFFFFFFFu);

  // 5. Unregistered retail model is completely untouched (textures, submesh, material).
  Put32(kModelRetail, kResRetail);
  {
    PPCContext ctx{};
    doa4::SurfaceBindingScope scope(ctx, base, kModelRetail, kResRetail);
    ctx.r3.u64 = 1;
  }
  CHECK(Bytes(base + retail.tx0_px, base + retail.tx0_px + 65536u) == retail_tx0_before);
  CHECK(REX_LOAD_U32(retail.sub0 + 0x18u) == 1u);
  CHECK(std::fabs(get_f32(retail.mat0 + 0x20u) - 6.9f) < 1e-5f);
  if (g_failures) DumpLog();
}

void CaseBindAyaneC20VisorSkips2StageWhenHeaderGapNonZero() {
  uint8_t* base = Guest();
  constexpr uint32_t kResDirty = 0x00100000u;
  const VisorXprFixture dirty = BuildAyaneC20VisorXpr(kResDirty, 0x33u, 0x44u, /*dirty_gap=*/true);
  doa4::doa2u::SetAyaneC20VisorHashesForTest(dirty.tx0_hash, dirty.tx1_hash);

  Scratch s("ayane_c20_visor_dirty_gap");
  doa4::doa2u::PackageFiles pkg{
      .name = "doa2u/aya18 aya18-ed.tpr",
      .surface = s.Write("aya18/s.bin", LiveSurface(dirty.xpr_hash, {1, 2, 3, 4}, 3, dirty.bytes)),
  };
  bool threw = false;
  const auto ir = InstallNoThrow({pkg}, &threw);
  CHECK(!threw && ir.loaded == 1);

  Put32(kModel, kResDirty);
  {
    PPCContext ctx{};
    doa4::SurfaceBindingScope scope(ctx, base, kModel, kResDirty);
    ctx.r3.u64 = 1;
  }
  // Placeholder Beach texture is still painted away, while unsafe non-zero header gap is never clobbered.
  CHECK(doa4::Sha256(std::span<const uint8_t>(base + dirty.tx0_px, 65536u)) != dirty.tx0_hash);
  CHECK(base[dirty.gap_addr + 17u] == 0xABu);
  CHECK(REX_LOAD_U32(dirty.sub0 + 0x18u) == 1u);
  CHECK(REX_LOAD_U32(dirty.sub0 + 0x3Cu) == 0xFFFFFFFFu);

  constexpr uint32_t kShaders = 0x8357A970u;
  Put32(kShaders + 0x94u, 0x8205FC18u);
  Put32(kShaders + 0x3E4u, 0x8209D8A8u);
  Put32(kShaders + 0x940u, 0u);
  Put32(kShaders + 0x9D4u, 1u);
  Put32(kShaders + 0x9D8u, 1u);
  g_guest.bind_vs = 0;
  g_guest.bind_ps = 0;
  {
    PPCContext ctx{};
    doa4::source_material_hook(ctx, base, dirty.sub0);
  }
  CHECK(g_guest.bind_vs == 0 && g_guest.bind_ps == 0);
  if (g_failures) DumpLog();
}

// Optional real-asset verification (skipped unless DOA4_TEST_AYA18_TPR points to a real aya18-ed.tpr).
// Runs with the production SHA-256 digests (no SetAyaneC20VisorHashesForTest override) and verifies all 6 visor/forearm
// submeshes, 7 visor materials, TX2D[16]/TX2D[19] replacement, header slot placement, and sh=12 shader binding.
void CaseRealAya18VisorBind() {
  const char* tpr_env = std::getenv("DOA4_TEST_AYA18_TPR");
  if (!tpr_env || !*tpr_env) {
    std::printf("SKIPPED (DOA4_TEST_AYA18_TPR unset)\n");
    return;
  }
  const fs::path tpr_path(tpr_env);
  std::ifstream f(tpr_path, std::ios::binary);
  CHECK(bool(f));
  if (!f) return;
  const Bytes tpr{std::istreambuf_iterator<char>(f), {}};
  CHECK(tpr.size() > 0x18000u && tpr.size() <= 0x280000u);
  if (tpr.size() <= 0x18000u || tpr.size() > 0x280000u) return;

  uint8_t* base = Guest();
  constexpr uint32_t kRealRes = 0x00350000u;  // [0x350000, 0x5D0000), clear of kModel and kStack
  std::memcpy(base + kRealRes, tpr.data(), tpr.size());
  const Hash tpr_hash = doa4::Sha256(std::span<const uint8_t>(base + kRealRes, tpr.size()));

  const uint32_t hdr_sz = REX_LOAD_U32(kRealRes + 4u);
  const uint32_t payload = 12u + hdr_sz;
  const Hash tx16_before = doa4::Sha256(std::span<const uint8_t>(base + kRealRes + payload + 0x86000u, 65536u));
  const Hash tx19_before = doa4::Sha256(std::span<const uint8_t>(base + kRealRes + payload + 0xEC000u, 65536u));

  // Build TX2D index -> descriptor guest address table matching sub_8277E158's relocation callback.
  std::vector<uint32_t> tx_descs;
  const uint32_t res_cnt = REX_LOAD_U32(kRealRes + 12u);
  for (uint32_t i = 0u; i < res_cnt; ++i) {
    const uint32_t ent = kRealRes + 16u + i * 16u;
    if (REX_LOAD_U32(ent) == 0x54583244u) tx_descs.push_back(kRealRes + 12u + REX_LOAD_U32(ent + 4u));
  }
  CHECK(tx_descs.size() > 19u);

  Scratch s("real_aya18_visor");
  doa4::doa2u::PackageFiles pkg{
      .name = "doa2u/aya18 aya18-ed.tpr",
      .surface = s.Write("aya18/s.bin", LiveSurface(tpr_hash, {1, 2, 3, 4}, 3, uint32_t(tpr.size()))),
  };
  bool threw = false;
  const auto ir = InstallNoThrow({pkg}, &threw);
  CHECK(!threw && ir.loaded == 1);

  // Relocate USER1 (MdlGeo) pointers in-place between bind begin and bind end, mirroring sub_8277E158.
  auto relocate_mdlgeo = [&]() {
    const uint32_t u1 = kRealRes + REX_LOAD_U32(kRealRes + 36u) + 12u;
    const uint32_t obj_cnt = REX_LOAD_U32(u1 + 20u);
    const uint32_t geo_tbl = u1 + REX_LOAD_U32(u1 + 32u);
    Put32(u1 + 32u, geo_tbl);
    for (uint32_t oi = 0u; oi < obj_cnt; ++oi) {
      const uint32_t geo = u1 + REX_LOAD_U32(geo_tbl + oi * 4u);
      Put32(geo_tbl + oi * 4u, geo);
      const uint32_t sub_cnt = REX_LOAD_U32(geo + 20u);
      const uint32_t sub_tbl = geo + REX_LOAD_U32(geo + 32u);
      Put32(geo + 32u, sub_tbl);
      const uint32_t decls = geo + REX_LOAD_U32(geo + 40u);
      Put32(geo + 40u, decls);
      const uint32_t decl_cnt = REX_LOAD_U32(decls + 20u);
      const uint32_t decl_tbl = decls + REX_LOAD_U32(decls + 32u);
      Put32(decls + 32u, decl_tbl);
      for (uint32_t di = 0u; di < decl_cnt; ++di) Put32(decl_tbl + di * 4u, decls + REX_LOAD_U32(decl_tbl + di * 4u));
      for (uint32_t si = 0u; si < sub_cnt; ++si) {
        const uint32_t sub = geo + REX_LOAD_U32(sub_tbl + si * 4u);
        Put32(sub_tbl + si * 4u, sub);
        const uint32_t decl_idx = REX_LOAD_U32(sub + 8u);
        if (decl_idx < decl_cnt) Put32(sub + 12u, REX_LOAD_U32(decl_tbl + decl_idx * 4u));
        const uint32_t tcnt = REX_LOAD_U32(sub + 0x18u);
        const uint32_t trel = REX_LOAD_U32(sub + 0x1Cu);
        for (uint32_t st = 0u; st < tcnt; ++st) {
          const uint32_t st_addr = sub + trel + st * 0x40u;
          const uint32_t tidx = REX_LOAD_U32(st_addr + 8u);
          if (tidx < tx_descs.size()) Put32(st_addr + 12u, tx_descs[tidx]);
        }
      }
    }
  };

  Put32(kModel, kRealRes);
  {
    PPCContext ctx{};
    doa4::SurfaceBindingScope scope(ctx, base, kModel, kRealRes);
    relocate_mdlgeo();
    ctx.r3.u64 = 1;
  }

  CHECK(doa4::Sha256(std::span<const uint8_t>(base + kRealRes + payload + 0x86000u, 65536u)) != tx16_before);
  CHECK(doa4::Sha256(std::span<const uint8_t>(base + kRealRes + payload + 0xEC000u, 65536u)) != tx19_before);
  CHECK(CountLines("DOA2U Ayane C20 visor reflection patched: model=00200000 submeshes=6 material_submeshes=7") == 1);

  // Verify every submesh in aya18-ed.tpr: exactly the 6 visor/forearm submeshes bind sh12_VS + sh12_PS.
  constexpr uint32_t kShaders = 0x8357A970u;
  Put32(kShaders + 0x94u, 0x8205FC18u);
  Put32(kShaders + 0x3E4u, 0x8209D8A8u);
  Put32(kShaders + 0x940u, 0u);
  Put32(kShaders + 0x9D4u, 1u);
  Put32(kShaders + 0x9D8u, 1u);
  g_guest.bind_vs = 0;
  g_guest.bind_ps = 0;

  const uint32_t u1 = kRealRes + REX_LOAD_U32(kRealRes + 36u) + 12u;
  const uint32_t obj_cnt = REX_LOAD_U32(u1 + 20u);
  const uint32_t geo_tbl = REX_LOAD_U32(u1 + 32u);
  uint32_t promoted = 0u;
  for (uint32_t oi = 0u; oi < obj_cnt; ++oi) {
    const uint32_t geo = REX_LOAD_U32(geo_tbl + oi * 4u);
    const uint32_t sub_cnt = REX_LOAD_U32(geo + 20u);
    const uint32_t sub_tbl = REX_LOAD_U32(geo + 32u);
    for (uint32_t si = 0u; si < sub_cnt; ++si) {
      const uint32_t sub = REX_LOAD_U32(sub_tbl + si * 4u);
      const int prev_vs = g_guest.bind_vs;
      PPCContext ctx{};
      doa4::source_material_hook(ctx, base, sub);
      if (g_guest.bind_vs != prev_vs) {
        ++promoted;
        CHECK(REX_LOAD_U32(sub + 0x30u) == 2u);
        CHECK(REX_LOAD_U32(sub + 0x18u) == 2u);
        CHECK(REX_LOAD_U32(sub + 0x3Cu) == 1u);
        const uint32_t tbl = sub + REX_LOAD_U32(sub + 0x1Cu);
        CHECK(REX_LOAD_U32(tbl + 0x0Cu) == tx_descs[16]);
        CHECK(REX_LOAD_U32(tbl + 0x40u + 0x08u) == 19u);
        CHECK(REX_LOAD_U32(tbl + 0x40u + 0x0Cu) == tx_descs[19]);
      }
    }
  }
  CHECK(promoted == 6u);
  CHECK(g_guest.bind_vs == 6 && g_guest.bind_ps == 6);
  if (g_failures) DumpLog();
}

struct Case {
  const char* name;
  void (*run)();
};
const Case kCases[] = {
    {"sha256_vectors", CaseSha256Vectors},
    {"package_roles_parse", CasePackageRolesParse},
    {"bad_package_refused_not_thrown", CaseBadPackageRefusedNotThrown},
    {"same_model_two_names_one_package", CaseSameModelTwoNamesOnePackage},
    {"same_model_conflicting_packages_refused", CaseSameModelConflictingPackagesRefused},
    {"no_packages_inert", CaseNoPackagesInert},
    {"second_install_refused", CaseSecondInstallRefused},
    {"accessory_angles_not_written", CaseAccessoryAnglesNotWritten},
    {"bound_logged_once_per_package", CaseBoundLoggedOncePerPackage},
    {"captures_off_without_switch", CaseCapturesOffWithoutSwitch},
    {"captures_on_with_switch", CaseCapturesOnWithSwitch},
    {"shader_derived_from_image", CaseShaderDerivedFromImage},
    {"shader_hash_mismatch_refused", CaseShaderHashMismatchRefused},
    {"shader_range_outside_image_refused", CaseShaderRangeOutsideImageRefused},
    {"shader_refusal_keeps_native", CaseShaderRefusalKeepsNative},
    {"real_image_shaders", CaseRealImageShaders},
    {"layer_weight_is_layer_alpha", CaseLayerWeightIsLayerAlpha},
    {"role_hash_mismatch_refused", CaseRoleHashMismatchRefused},
    {"every_entry_refused_no_packages", CaseEveryEntryRefusedNoPackages},
    {"hooks_inert_without_packages", CaseHooksInertWithoutPackages},
    {"hooks_route_to_runtime_with_package", CaseHooksRouteToRuntimeWithPackage},
    {"startup_captures_set_first", CaseStartUpCapturesSetFirst},
    {"missing_package_a_refused_through_library", CasePackageRefusedThroughLibrary},
    {"missing_package_b_role_file_missing", CasePackageRoleFileMissing},
    {"missing_package_c_two_chain_roles", CasePackageTwoChainRoles},
    {"missing_package_d_shared_part_refuses_both", CasePackageSharedPartRefusesBoth},
    {"model_without_eyes_file_unchanged", CaseModelWithoutEyesFileUnchanged},
    {"eyes_applied_to_registered_instance", CaseEyesAppliedToRegisteredInstance},
    {"eyes_on_part_1_applied", CaseEyesOnPart1Applied},
    {"unregistered_model_unchanged", CaseUnregisteredModelUnchanged},
    {"both_parts_with_eyes_unchanged_and_counted", CaseBothPartsWithEyesUnchangedAndCounted},
    {"stale_owner_ignored", CaseStaleOwnerIgnored},
    {"owner_byte_mismatch_unchanged", CaseOwnerByteMismatchUnchanged},
    {"slot_edges", CaseSlotEdges},
    {"player_edges", CasePlayerEdges},
    {"pivot_pointer_edges", CasePivotPointerEdges},
    {"open_binding_unchanged", CaseOpenBindingUnchanged},
    {"resource_word_changed_unchanged", CaseResourceWordChangedUnchanged},
    {"wrapper_keeps_registers", CaseWrapperKeepsRegisters},
    {"bad_eyes_file_refuses_package", CaseBadEyesFileRefusesPackage},
    {"same_model_different_eyes_refused", CaseSameModelDifferentEyesRefused},
    {"eyes_exception_caught", CaseEyesExceptionCaught},
    {"neck_loaded", CaseNeckLoaded},
    {"bad_neck_file_refuses_package", CaseBadNeckFileRefusesPackage},
    {"same_model_different_neck_refused", CaseSameModelDifferentNeckRefused},
    {"eyes_and_neck_on_one_package", CaseEyesAndNeckOnOnePackage},
    {"neck_a_slot0_moved_and_restored", CaseNeckSlot0MovedAndRestored},
    {"neck_b_no_role_untouched", CaseNeckNoRoleUntouched},
    {"neck_c_retail_beside_is_mix", CaseNeckRetailBesideIsMix},
    {"neck_d_two_rows_is_tworow", CaseNeckTwoRowsIsTworow},
    {"neck_e_signed_zero_rows_is_tworow", CaseNeckSignedZeroRowsIsTworow},
    {"neck_f_stale_second_slot_is_idle", CaseNeckStaleSecondSlotIsIdle},
    {"neck_g_player_byte_4_skipped", CaseNeckPlayerFourSkipped},
    {"neck_h_character_mismatch", CaseNeckCharacterMismatch},
    {"neck_i_table_outside_image", CaseNeckTableOutsideImage},
    {"neck_j_head_off_guard_is_model", CaseNeckHeadOffGuardIsModel},
    {"neck_k_two_players_each_own_t", CaseNeckTwoPlayersEachOwnT},
    {"neck_l_rewritten_bone_kept", CaseNeckRewrittenBoneKept},
    {"neck_m_lost_restore_stale", CaseNeckLostRestoreStale},
    {"neck_n_after_eye_writer", CaseNeckAfterEyeWriter},
    {"neck_o_eye_writer_inside_window", CaseNeckEyeWriterInsideWindow},
    {"neck_p_idle_slots_no_twoslot", CaseNeckIdleSlotsNoTwoslot},
    {"neck_q_stale_owner", CaseNeckStaleOwner},
    {"neck_r_off_switch", CaseNeckOffSwitch},
    {"neck_s_rejection_budget", CaseNeckRejectionBudget},
    {"neck_t_neckless_part1_not_mix", CaseNeckNecklessPart1NotMix},
    {"neck_u_last_slot_last_player", CaseNeckLastSlotLastPlayer},
    {"neck_v_progress_crosses_without_landing", CaseNeckProgressCrossesWithoutLanding},
    {"neck_w_mix_beside_candidate_no_twoslot", CaseNeckMixBesideCandidateNoTwoslot},
    {"neck_x_tworow_before_character", CaseNeckTworowBeforeCharacter},
    {"neck_y_character_before_table", CaseNeckCharacterBeforeTable},
    {"neck_z0_off_value_0_is_on", CaseNeckOffValueZeroIsOn},
    {"neck_z1_off_value_10_is_on", CaseNeckOffValueTenIsOn},
    {"neck_fill_after_move_before_body", CaseNeckFillAfterMoveBeforeBody},
    {"neck_fill_slot_is_not_player", CaseNeckFillSlotIsNotPlayer},
    {"neck_fill_partner_even", CaseNeckFillPartnerEven},
    {"neck_fill_partner_odd", CaseNeckFillPartnerOdd},
    {"neck_fill_two_players", CaseNeckFillTwoPlayers},
    {"neck_fill_in_slot_order", CaseNeckFillInSlotOrder},
    {"neck_fill_restores_globals_and_context", CaseNeckFillRestoresGlobalsAndContext},
    {"neck_fill_holds_no_lock", CaseNeckFillHoldsNoLock},
    {"neck_fill_not_for_retail", CaseNeckFillNotForRetail},
    {"neck_idle_panel_off", CaseNeckIdlePanelOff},
    {"neck_idle_panel_other_slot", CaseNeckIdlePanelOtherSlot},
    {"neck_idle_partner_off", CaseNeckIdlePartnerOff},
    {"neck_idle_partner_hidden", CaseNeckIdlePartnerHidden},
    {"neck_idle_partner_other_slot", CaseNeckIdlePartnerOtherSlot},
    {"neck_idle_slot_holder_zero", CaseNeckIdleSlotHolderZero},
    {"neck_idle_before_model", CaseNeckIdleBeforeModel},
    {"neck_idle_before_mix", CaseNeckIdleBeforeMix},
    {"neck_holder_part0_differs", CaseNeckHolderPart0Differs},
    {"neck_holder_part1_differs", CaseNeckHolderPart1Differs},
    {"neck_holder_part1_only_in_table", CaseNeckHolderPart1OnlyInTable},
    {"neck_holder_part1_only_in_owner", CaseNeckHolderPart1OnlyInOwner},
    {"neck_model_before_holder", CaseNeckModelBeforeHolder},
    {"draw_control_no_window_passes", CaseDrawControlNoWindowPasses},
    {"draw_leaves_replayed_frames", CaseDrawLeavesReplayedFrames},
    {"draw_moved_frame_passes", CaseDrawMovedFramePasses},
    {"draw_moved_composed_passes", CaseDrawMovedComposedPasses},
    {"draw_neither_frame_is_refused", CaseDrawNeitherFrameIsRefused},
    {"draw_mixed_frame_is_refused", CaseDrawMixedFrameIsRefused},
    {"draw_rewritten_row_judged_live", CaseDrawRewrittenRowJudgedLive},
    {"draw_closed_window_passes", CaseDrawClosedWindowPasses},
    {"draw_two_players_own_window", CaseDrawTwoPlayersOwnWindow},
    {"draw_bone17_uses_its_own_words", CaseDrawBone17UsesItsOwnWords},
    {"draw_bone21_passes", CaseDrawBone21Passes},
    {"draw_other_bone_unaffected", CaseDrawOtherBoneUnaffected},
    {"draw_bank_elsewhere_is_todays_guard", CaseDrawBankElsewhereIsTodaysGuard},
    {"draw_neck_off", CaseDrawNeckOff},
#ifdef DOA4_DOA2U_EYE_COUNTERS
    {"eye_counters_a_owner", CaseEyeCountersOwner},
    {"eye_counters_a_nohold_zero", CaseEyeCountersNoholdZero},
    {"eye_counters_a_nohold_unregistered", CaseEyeCountersNoholdUnregistered},
    {"eye_counters_a_noeyes", CaseEyeCountersNoeyes},
    {"eye_counters_a_e_both", CaseEyeCountersBoth},
    {"eye_counters_a_e_corrected", CaseEyeCountersCorrected},
    {"eye_counters_a_failed_slot4", CaseEyeCountersFailedSlot4},
    {"eye_counters_a_failed_player4", CaseEyeCountersFailedPlayer4},
    {"eye_counters_a_failed_table", CaseEyeCountersFailedTable},
    {"eye_counters_a_noeyes_beside_unregistered", CaseEyeCountersNoeyesBesideUnregistered},
    {"eye_counters_a_corrected_beside_unregistered", CaseEyeCountersCorrectedBesideUnregistered},
    {"eye_counters_a_p3", CaseEyeCountersP3},
    {"eye_counters_b_mixed", CaseEyeCountersMixed},
    {"eye_counters_c_crossing", CaseEyeCountersCrossing},
    {"eye_counters_d_buckets", CaseEyeCountersBuckets},
    {"eye_owners_f_log", CaseEyeOwnersLog},
    {"eye_owners_f_neck_off", CaseEyeOwnersNeckOff},
#else
    {"eye_counters_g_default_silent", CaseEyeCountersDefaultSilent},
#endif
    {"head_chain_output_rule", CaseHeadChainOutputRule},
    {"head_chain_output_wiring", CaseHeadChainOutputWiring},
    {"swap_lock_stripes", CaseSwapLockStripes},
    {"swap_lock_contention", CaseSwapLockContention},
    {"swap_lock_race_model", CaseSwapLockRaceModel},
    {"swap_lock_hook_wiring", CaseSwapLockHookWiring},
    {"swap_lock_hook_inactive", CaseSwapLockHookInactive},
    {"swap_lock_hook_bounds", CaseSwapLockHookBounds},
    {"swap_lock_switch_off", CaseSwapLockSwitchOff},
    {"swap_lock_hook_wiring_reset", CaseSwapLockHookWiringReset},
    {"swap_lock_guard_order", CaseSwapLockGuardOrder},
    {"swap_lock_reset_counts", CaseSwapLockResetCounts},
    {"portrait_c_not_in_box", CasePortraitNotInBox},
    {"portrait_d_retail_and_neckless", CasePortraitRetailAndNeckless},
    {"portrait_mix_and_conflict", CasePortraitMixAndConflict},
    {"portrait_zero_row", CasePortraitZeroRow},
    {"portrait_late_rewritten", CasePortraitLateRewritten},
    {"portrait_rewritten_in_body", CasePortraitRewrittenInBody},
#ifndef DOA4_DOA2U_PORTRAIT_TEST
    {"portrait_env_default_ignored", CasePortraitDefaultIgnoresEnv},
#else
    {"portrait_a_stale", CasePortraitStale},
    {"portrait_b_applied", CasePortraitApplied},
    {"portrait_e_shared_camera", CasePortraitSharedCamera},
    {"portrait_bad_camera", CasePortraitBadCamera},
    {"portrait_g_no_lock_inside_body", CasePortraitNoLockInsideBody},
    {"portrait_override_refused", CasePortraitOverrideRefused},
    {"portrait_h_instrument", CasePortraitInstrument},
    {"portrait_no_loop_end", CasePortraitNoLoopEnd},
    {"portrait_throw_restored", CasePortraitThrowRestored},
    {"portrait_loop_end_other_lr", CasePortraitLoopEndOtherLr},
#endif
    {"runtime_accepts_over_512_packages", TestRuntimeAcceptsOver512Packages},
    {"runtime_cap_1024_refuses_1025th", TestRuntimeCap1024Refuses1025th},
    {"doa3_neck_package_moves_head_zero_portrait", TestDoa3NeckPackageMovesHeadWithZeroPortraitRaise},
    {"doa3_vs_doa2u_neck_portrait_contrast", TestDoa3VsDoa2uNeckPortraitContrast},
    {"portrait_stale_owner_does_not_clobber", CasePortraitStaleOwnerDoesNotClobber},
    {"portrait_neckless_doa3_raise", CasePortraitNecklessDoa3Raise},
    {"model_init_sanitizes_doa2u_eye_morphs_only", CaseModelInitSanitizesDoa2uEyeMorphsOnly},
    {"bind_enables_doa2u_eyelash_alpha_blend", CaseBindEnablesDoa2uEyelashAlphaBlend},
    {"bind_neutralizes_kasumi_c14_white_dress_material", CaseBindNeutralizesKasumiC14WhiteDressMaterial},
    {"bind_raises_paired_hair_alpharef_and_orders_pass8", CaseBindRaisesPairedHairAlphaRefAndOrdersPass8},
    {"kasumi_h0_outer_back_hair_tuning_prevents_split", CaseKasumiH0OuterBackHairTuningPreventsSplit},
    {"arm_roll_degenerate_forearm_falls_back", CaseArmRollDegenerateForearmFallsBack},
    {"arms_ein_apply_draw_restore", CaseArmsEinApplyDrawRestore},
    {"arms_off_switch", CaseArmsOffSwitch},
    {"arms_matching_rig_noop", CaseArmsMatchingRigNoop},
    {"arms_ryu_missing_shoulder_fallback", CaseArmsRyuMissingShoulderFallback},
    {"arms_ryu_with_prop_sidecar_holder1", CaseArmsRyuWithPropSidecarHolder1},
    {"prop_sidecar_hides_part1_during_body_mpv_bind", CasePropSidecarHidesPart1DuringBodyMpvBind},
    {"bind_fixes_ayane_c20_visor_reflection_and_material", CaseBindFixesAyaneC20VisorReflectionAndMaterial},
    {"bind_ayane_c20_visor_skips_2stage_when_header_gap_nonzero", CaseBindAyaneC20VisorSkips2StageWhenHeaderGapNonZero},
    {"real_aya18_visor_bind", CaseRealAya18VisorBind},
};

int RunCase(const std::string& name) {
  for (const auto& c : kCases) {
    if (name != c.name) continue;
    try {
      c.run();
    } catch (const std::exception& e) {
      std::printf("FAIL: case %s threw: %s\n", c.name, e.what());
      ++g_failures;
    }
    std::printf("CASE %s checks=%d failures=%d\n", c.name, g_checks, g_failures);
    std::fflush(stdout);
    return g_failures ? 1 : 0;
  }
  std::printf("FAIL: no case named %s\n", name.c_str());
  return 2;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 3 && std::string(argv[1]) == "--case") return RunCase(argv[2]);
  const std::string exe = argv[0];
  int checks = 0, failures = 0;
  for (const auto& c : kCases) {
    std::printf("== %s\n", c.name);
    std::fflush(stdout);
#if defined(_WIN32)
    const std::string command = "\"\"" + exe + "\" --case " + c.name + " 2>&1\"";
    FILE* pipe = _popen(command.c_str(), "r");
#else
    const std::string command = "'" + exe + "' --case " + c.name + " 2>&1";
    FILE* pipe = popen(command.c_str(), "r");
#endif
    int child_checks = -1, child_failures = -1;
    if (pipe) {
      char line[4096];
      const std::string tag = std::string("CASE ") + c.name + " checks=";
      while (std::fgets(line, sizeof line, pipe)) {
        std::fputs(line, stdout);
        const std::string text = line;
        const size_t f = text.find(" failures=");
        if (text.rfind(tag, 0) == 0 && f != std::string::npos) {
          child_checks = std::atoi(text.c_str() + tag.size());
          child_failures = std::atoi(text.c_str() + f + 10);
        }
      }
    }
#if defined(_WIN32)
    const int status = pipe ? _pclose(pipe) : -1;
#else
    const int status = pipe ? pclose(pipe) : -1;
#endif
    ++checks;  // the case ran to its CASE line, and its exit status agrees with its count
    if (child_checks < 0) {
      std::printf("FAIL: case %s ended without its CASE line (exit status %d)\n", c.name, status);
      ++failures;
      continue;
    }
    if ((child_failures == 0) != (status == 0)) {
      std::printf("FAIL: case %s exit status %d disagrees with failures=%d\n", c.name, status, child_failures);
      ++failures;
    }
    checks += child_checks;
    failures += child_failures;
  }
  if (failures == 0)
    std::printf("PASSED: %d checks, 0 failures\n", checks);
  else
    std::printf("FAILED: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}

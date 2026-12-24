// Host test for the DOA ONLINE binary v2 Costume Catalog codec and remote-pick resolution engine
// (src/retail/rpo_catalog.h, src/retail/rpo_catalog.cpp). Built and run by run_rpo_catalog_test.bat.
// Pure: standard library only, no file, no socket, no thread.

#include "../../src/retail/rpo_catalog.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <vector>

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      std::fflush(stdout);                                        \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

namespace cat = doa4::rpo::catalog;

std::array<uint8_t, 20> MakeId(uint8_t seed) {
  std::array<uint8_t, 20> id{};
  for (size_t i = 0; i < id.size(); ++i) {
    id[i] = uint8_t((uint32_t(seed) * 31u + uint32_t(i) * 17u + 7u) & 0xFFu);
  }
  return id;
}

cat::CatalogEntry MakeRetailAdd(uint8_t c, uint8_t costume, uint8_t first_model, uint8_t retail_model) {
  cat::CatalogEntry e;
  e.character = c;
  e.kind = cat::EntryKind::kRetailAddition;
  e.costume_index = costume;
  e.first_model = first_model;
  e.underwear = 1;
  e.rows = 1;
  e.retail_model = retail_model;
  return e;
}

cat::CatalogEntry MakeCustomAppended(uint8_t c, uint8_t costume, uint8_t first_model, uint8_t u, uint8_t r,
                                     uint8_t id_seed, uint8_t default_row = 0) {
  cat::CatalogEntry e;
  e.character = c;
  e.kind = cat::EntryKind::kCustomAppended;
  e.costume_index = costume;
  e.first_model = first_model;
  e.underwear = u;
  e.rows = r;
  e.default_row = default_row;
  e.identity = MakeId(id_seed);
  return e;
}

cat::CatalogEntry MakeCustomReplaced(uint8_t c, uint8_t costume, uint8_t first_model, uint8_t id_seed) {
  cat::CatalogEntry e;
  e.character = c;
  e.kind = cat::EntryKind::kCustomReplaced;
  e.costume_index = costume;
  e.first_model = first_model;
  e.underwear = 1;
  e.rows = 1;
  e.identity = MakeId(id_seed);
  return e;
}

cat::LocalStartupFacts DefaultFacts() {
  cat::LocalStartupFacts f;
  for (uint8_t c = 0; c < 25; ++c) {
    f.retail_max[c] = uint8_t(6 + (c % 5));
    f.retail_first_model[c] = uint8_t((c % 4) + 1);
    f.image_records[c] = 16;
  }
  return f;
}

// ---- 1. Round-trip empty and populated ----
void test_roundtrip_empty_and_populated() {
  CHECK(cat::kCatalogVersion == 2);
  CHECK(cat::kMaxCatalogBytes == 32768);
  CHECK(cat::kHelenaChar == 7);
  CHECK(cat::kKokoroChar == 10);
  CHECK(cat::kChristieChar == 20);
  CHECK(cat::kAlpha152Char == 16);

  {  // Empty catalog encodes to exact 2-byte header {2, 0} and decodes back to empty.
    const cat::Catalog empty;
    const std::vector<uint8_t> wire = cat::Encode(empty);
    CHECK(wire.size() == 2);
    CHECK(wire[0] == 2 && wire[1] == 0);
    const std::optional<cat::Catalog> decoded = cat::Decode(wire);
    CHECK(decoded.has_value() && decoded->entries.empty() && *decoded == empty);
  }

  {  // Populated catalog across boundary charIds (0, 7, 10, 20, 24) and all 3 EntryKinds + max DOA2U dimensions.
    cat::Catalog src;
    src.entries.push_back(MakeCustomReplaced(0, 1, 20, 11));
    src.entries.push_back(MakeCustomAppended(0, 8, 21, 1, 1, 12));
    src.entries.push_back(MakeCustomAppended(0, 254, 191, 4, 16, 13, 15));  // 191 + 4*16 = 255 exact boundary
    src.entries.push_back(MakeRetailAdd(cat::kHelenaChar, 8, 9, 9));
    src.entries.push_back(MakeCustomAppended(cat::kHelenaChar, 9, 30, 3, 5, 14, 2));
    src.entries.push_back(MakeRetailAdd(cat::kKokoroChar, 9, 11, 11));
    src.entries.push_back(MakeRetailAdd(cat::kChristieChar, 7, 8, 8));
    src.entries.push_back(MakeCustomAppended(24, 5, 18, 2, 1, 15));

    const std::vector<uint8_t> wire = cat::Encode(src);
    // Expected size:
    // header(2) + 5 char headers (5*2 = 10)
    // + 5 custom entries (5 * 25 = 125) + 3 retail additions (3 * 6 = 18) = 155 bytes
    CHECK(wire.size() == 155);
    CHECK(wire[0] == 2 && wire[1] == 5);
    CHECK(wire[2] == 0 && wire[3] == 3);  // char 0, 3 entries

    const std::optional<cat::Catalog> decoded = cat::Decode(wire);
    CHECK(decoded.has_value());
    CHECK(decoded && *decoded == src);
  }

  {  // Encode sorts charId groups ascending while preserving intra-character live entry order.
    cat::Catalog unsorted_chars;
    const auto c10_a = MakeCustomAppended(10, 11, 40, 1, 1, 1);
    const auto c10_b = MakeCustomAppended(10, 9, 30, 1, 1, 2);  // intentionally out of costume_index order
    const auto c2_a = MakeCustomAppended(2, 7, 25, 2, 2, 3);
    unsorted_chars.entries = {c10_a, c2_a, c10_b};

    const std::vector<uint8_t> wire = cat::Encode(unsorted_chars);
    CHECK(!wire.empty());
    const std::optional<cat::Catalog> decoded = cat::Decode(wire);
    CHECK(decoded.has_value() && decoded->entries.size() == 3);
    if (decoded && decoded->entries.size() == 3) {
      CHECK(decoded->entries[0] == c2_a);
      CHECK(decoded->entries[1] == c10_a);
      CHECK(decoded->entries[2] == c10_b);
    }
  }

  {  // Adjacent non-overlapping model ranges within the same character must be accepted.
    cat::Catalog adj;
    adj.entries.push_back(MakeCustomAppended(3, 8, 20, 2, 3, 21));   // [20, 26)
    adj.entries.push_back(MakeCustomAppended(3, 9, 26, 1, 4, 22));   // [26, 30)
    adj.entries.push_back(MakeCustomAppended(3, 10, 16, 2, 2, 23));  // [16, 20)
    const std::vector<uint8_t> wire = cat::Encode(adj);
    CHECK(!wire.empty());
    const std::optional<cat::Catalog> decoded = cat::Decode(wire);
    CHECK(decoded.has_value() && *decoded == adj);
  }

  {  // Encode rejects invalid catalogs (returns empty vector).
    {  // charId >= 25
      cat::Catalog bad;
      bad.entries.push_back(MakeCustomAppended(25, 0, 10, 1, 1, 1));
      CHECK(cat::Encode(bad).empty());
    }
    {  // first_model + U*R > 255
      cat::Catalog bad;
      bad.entries.push_back(MakeCustomAppended(1, 0, 192, 4, 16, 1));  // 192 + 64 = 256
      CHECK(cat::Encode(bad).empty());
    }
    {  // kind == kCustomReplaced with rows > 1
      cat::Catalog bad;
      auto e = MakeCustomReplaced(1, 0, 20, 1);
      e.rows = 2;
      bad.entries.push_back(e);
      CHECK(cat::Encode(bad).empty());
    }
    {  // kind == kRetailAddition with underwear > 1 or retail_model == 255
      cat::Catalog bad1;
      auto e1 = MakeRetailAdd(7, 8, 9, 9);
      e1.underwear = 2;
      bad1.entries.push_back(e1);
      CHECK(cat::Encode(bad1).empty());

      cat::Catalog bad2;
      bad2.entries.push_back(MakeRetailAdd(7, 8, 9, 255));
      CHECK(cat::Encode(bad2).empty());
    }
    {  // Duplicate costume_index in same character
      cat::Catalog bad;
      bad.entries.push_back(MakeCustomAppended(4, 8, 20, 1, 1, 1));
      bad.entries.push_back(MakeCustomAppended(4, 8, 21, 1, 1, 2));
      CHECK(cat::Encode(bad).empty());
    }
    {  // Overlapping model ranges in same character
      cat::Catalog bad;
      bad.entries.push_back(MakeCustomAppended(4, 8, 20, 2, 3, 1));  // [20, 26)
      bad.entries.push_back(MakeCustomAppended(4, 9, 25, 1, 2, 2));  // [25, 27)
      CHECK(cat::Encode(bad).empty());
    }
    {  // Valid per-character entries whose encoded size exceeds kMaxCatalogBytes (32768) -> Encode returns empty.
      cat::Catalog huge;
      // 7 chars * 200 custom entries * 25 bytes = 35000 + headers > 32768
      for (uint8_t c = 0; c < 7; ++c) {
        for (uint8_t i = 0; i < 200; ++i) {
          huge.entries.push_back(MakeCustomAppended(c, i, i, 1, 1, uint8_t(c * 37 + i)));
        }
      }
      CHECK(cat::Encode(huge).empty());
    }
  }
}

// Helper to build a single-char raw wire payload with one entry.
// Note: `packed_kind` carries kind in bits 0..1, reserved bits 2..3, and default_row in bits 4..7.
std::vector<uint8_t> RawSingleEntry(uint8_t version, uint8_t char_count, uint8_t char_id, uint8_t entry_count,
                                    uint8_t packed_kind, uint8_t costume, uint8_t first_model, uint8_t u, uint8_t r,
                                    uint8_t tail_byte) {
  std::vector<uint8_t> b = {version, char_count, char_id, entry_count, packed_kind, costume, first_model, u, r};
  if ((packed_kind & 0x03u) == 0) {
    b.push_back(tail_byte);
  } else {
    for (int i = 0; i < 20; ++i) b.push_back(uint8_t(tail_byte + i));
  }
  return b;
}

// ---- 2. Decode rejects hostile inputs ----
void test_decode_rejects_hostile_inputs() {
  // Empty and 1-byte inputs
  CHECK(!cat::Decode(std::span<const uint8_t>{}).has_value());
  {
    const std::array<uint8_t, 1> one = {2};
    CHECK(!cat::Decode(one).has_value());
  }

  // Wrong versions (including stale v1 payloads!)
  for (uint8_t v : {uint8_t(0), uint8_t(1), uint8_t(3), uint8_t(255)}) {
    const std::array<uint8_t, 2> hdr = {v, 0};
    CHECK(!cat::Decode(hdr).has_value());
  }
  CHECK(!cat::Decode(RawSingleEntry(1, 1, 3, 1, 1, 8, 20, 1, 1, 0x42)).has_value());

  // char_count > 25
  {
    const std::array<uint8_t, 2> hdr = {2, 26};
    CHECK(!cat::Decode(hdr).has_value());
  }

  // Trailing bytes on empty and populated catalogs
  {
    const std::array<uint8_t, 3> extra_empty = {2, 0, 0};
    CHECK(!cat::Decode(extra_empty).has_value());
  }
  {
    auto valid = RawSingleEntry(2, 1, 3, 1, 1, 8, 20, 1, 1, 0x42);
    CHECK(cat::Decode(valid).has_value());
    valid.push_back(0x00);
    CHECK(!cat::Decode(valid).has_value());
  }

  // Every possible truncation of a multi-entry populated catalog is rejected
  {
    cat::Catalog c;
    c.entries.push_back(MakeRetailAdd(7, 8, 9, 9));
    c.entries.push_back(MakeCustomAppended(7, 9, 20, 2, 3, 77, 2));
    c.entries.push_back(MakeCustomReplaced(12, 1, 25, 88));
    const std::vector<uint8_t> full = cat::Encode(c);
    CHECK(!full.empty());
    bool all_truncated_rejected = true;
    for (size_t len = 0; len < full.size(); ++len) {
      if (cat::Decode(std::span<const uint8_t>(full.data(), len)).has_value()) {
        all_truncated_rejected = false;
      }
    }
    CHECK(all_truncated_rejected);
  }

  // charId >= 25
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 25, 1, 1, 8, 20, 1, 1, 1)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 255, 1, 1, 8, 20, 1, 1, 1)).has_value());

  // entry_count == 0
  {
    const std::array<uint8_t, 4> zero_entries = {2, 1, 0, 0};
    CHECK(!cat::Decode(zero_entries).has_value());
  }

  // Invalid kind (3, 255)
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 0, 1, 3, 8, 20, 1, 1, 1)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 0, 1, 255, 8, 20, 1, 1, 1)).has_value());

  // costume_index == 255 and first_model == 255
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 0, 1, 1, 255, 20, 1, 1, 1)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 0, 1, 1, 8, 255, 1, 1, 1)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 0, 1, 0, 255, 10, 1, 1, 10)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 0, 1, 0, 8, 255, 1, 1, 10)).has_value());

  // underwear == 0 / 5 and rows == 0 / 17
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 0, 1, 1, 8, 20, 0, 1, 1)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 0, 1, 1, 8, 20, 5, 1, 1)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 0, 1, 1, 8, 20, 1, 0, 1)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 0, 1, 1, 8, 20, 1, 17, 1)).has_value());

  // kind == 0 requires U==1, R==1, retail_model < 255
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 7, 1, 0, 8, 9, 2, 1, 9)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 7, 1, 0, 8, 9, 1, 2, 9)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 7, 1, 0, 8, 9, 1, 1, 255)).has_value());

  // kind == 2 requires U==1, R==1
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 7, 1, 2, 1, 20, 2, 1, 1)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 7, 1, 2, 1, 20, 1, 2, 1)).has_value());

  // first_model + U * R > 255 (192 + 64 = 256, 254 + 2 = 256, 250 + 6 = 256)
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 0, 1, 1, 8, 192, 4, 16, 1)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 0, 1, 1, 8, 254, 2, 1, 1)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 0, 1, 1, 8, 250, 2, 3, 1)).has_value());
  // Exact boundary 191 + 64 = 255 passes
  CHECK(cat::Decode(RawSingleEntry(2, 1, 0, 1, 1, 8, 191, 4, 16, 1)).has_value());

  // Duplicate costume_index within same charId
  {
    std::vector<uint8_t> wire = {2, 1, 5, 2};
    // entry 1: kind=0, costume=8, first_model=9, U=1, R=1, retail_model=9
    wire.insert(wire.end(), {0, 8, 9, 1, 1, 9});
    // entry 2: kind=0, costume=8 (duplicate!), first_model=10, U=1, R=1, retail_model=10
    wire.insert(wire.end(), {0, 8, 10, 1, 1, 10});
    CHECK(!cat::Decode(wire).has_value());
  }

  // Overlapping model ranges within same charId (both forward and reverse order)
  {
    std::vector<uint8_t> wire = {2, 1, 5, 2};
    wire.insert(wire.end(), {1, 8, 20, 2, 3});  // [20, 26)
    for (int i = 0; i < 20; ++i) wire.push_back(uint8_t(i + 1));
    wire.insert(wire.end(), {1, 9, 25, 1, 2});  // [25, 27) overlaps at 25
    for (int i = 0; i < 20; ++i) wire.push_back(uint8_t(i + 30));
    CHECK(!cat::Decode(wire).has_value());
  }
  {
    std::vector<uint8_t> wire = {2, 1, 5, 2};
    wire.insert(wire.end(), {1, 9, 25, 1, 2});  // [25, 27)
    for (int i = 0; i < 20; ++i) wire.push_back(uint8_t(i + 30));
    wire.insert(wire.end(), {1, 8, 20, 2, 3});  // [20, 26) overlaps at 25
    for (int i = 0; i < 20; ++i) wire.push_back(uint8_t(i + 1));
    CHECK(!cat::Decode(wire).has_value());
  }

  // Unsorted charId (char 5 then char 3)
  {
    std::vector<uint8_t> wire = {2, 2};
    wire.insert(wire.end(), {5, 1, 0, 8, 9, 1, 1, 9});
    wire.insert(wire.end(), {3, 1, 0, 8, 9, 1, 1, 9});
    CHECK(!cat::Decode(wire).has_value());
  }

  // Duplicate charId (char 5 then char 5)
  {
    std::vector<uint8_t> wire = {2, 2};
    wire.insert(wire.end(), {5, 1, 0, 8, 9, 1, 1, 9});
    wire.insert(wire.end(), {5, 1, 0, 9, 10, 1, 1, 10});
    CHECK(!cat::Decode(wire).has_value());
  }

  // Payload > kMaxCatalogBytes (32768) rejected even if structurally valid
  {
    // 7 chars * (2 + 200 * 25) + 2 = 35016 bytes > 32768
    std::vector<uint8_t> huge = {2, 7};
    for (uint8_t c = 0; c < 7; ++c) {
      huge.push_back(c);
      huge.push_back(200);
      for (uint8_t i = 0; i < 200; ++i) {
        huge.insert(huge.end(), {1, i, i, 1, 1});
        for (int k = 0; k < 20; ++k) huge.push_back(uint8_t(c + i + k));
      }
    }
    CHECK(huge.size() > cat::kMaxCatalogBytes);
    CHECK(!cat::Decode(huge).has_value());
  }

  // Payload right below kMaxCatalogBytes (<= 32768) succeeds
  {
    // 6 chars * (2 + 218 * 25) + 2 = 6 * 5452 + 2 = 32714 bytes <= 32768
    cat::Catalog big;
    for (uint8_t c = 0; c < 6; ++c) {
      for (uint8_t i = 0; i < 218; ++i) {
        big.entries.push_back(MakeCustomAppended(c, i, i, 1, 1, uint8_t(c * 29 + i)));
      }
    }
    const std::vector<uint8_t> wire = cat::Encode(big);
    CHECK(wire.size() == 32714 && wire.size() <= cat::kMaxCatalogBytes);
    const std::optional<cat::Catalog> decoded = cat::Decode(wire);
    CHECK(decoded.has_value() && decoded->entries.size() == 6 * 218);
  }
}

// ---- 3. Resolution: same identity in different install order & variant bounds ----
void test_resolve_same_identity_different_order_and_variant_bounds() {
  const cat::LocalStartupFacts facts = DefaultFacts();

  // Peer A's catalog:
  //   char 2: outfit X (id 50) at costume 12, first_model 30, U=2, R=3 (models 30..35)
  //           suit Y   (id 51) at costume 8,  first_model 20, U=1, R=1 (model 20)
  //           repl Z   (id 52) at costume 1,  first_model 25, U=1, R=1 (model 25)
  //   char 4: outfit W (id 53) at costume 10, first_model 40, U=2, R=3 (models 40..45)
  //   char 5: suit     (id 51 - SAME identity as char 2's Y, different character!) at costume 9, first_model 22
  cat::Catalog peer_cat;
  peer_cat.entries.push_back(MakeCustomAppended(2, 12, 30, 2, 3, 50));
  peer_cat.entries.push_back(MakeCustomAppended(2, 8, 20, 1, 1, 51));
  peer_cat.entries.push_back(MakeCustomReplaced(2, 1, 25, 52));
  peer_cat.entries.push_back(MakeCustomAppended(4, 10, 40, 2, 3, 53));
  peer_cat.entries.push_back(MakeCustomAppended(5, 9, 22, 1, 1, 51));

  // Local PC (Peer B) has completely different local indices/orders:
  //   char 2: suit Y (id 51) at costume 15, first_model 70, U=1, R=1
  //           outfit X (id 50) at costume 9, first_model 80, U=2, R=3
  //           repl Z (id 52) at costume 1, first_model 99, U=1, R=1
  //   char 4: outfit W (id 53) at costume 8, first_model 60, U=1, R=2 (ONLY 2 variants locally, vs peer's 6!)
  cat::Catalog local_cat;
  local_cat.entries.push_back(MakeCustomAppended(2, 15, 70, 1, 1, 51));
  local_cat.entries.push_back(MakeCustomAppended(2, 9, 80, 2, 3, 50));
  local_cat.entries.push_back(MakeCustomReplaced(2, 1, 99, 52));
  local_cat.entries.push_back(MakeCustomAppended(4, 8, 60, 1, 2, 53));

  const cat::LocalIndex local = cat::BuildLocalIndex(local_cat, facts);

  // FindByModel range & variant extraction
  CHECK(cat::FindByModel(peer_cat, 2, 29).entry == nullptr);
  CHECK(cat::FindByModel(peer_cat, 2, 36).entry == nullptr);
  for (uint8_t v = 0; v < 6; ++v) {
    const cat::PeerLookup hit = cat::FindByModel(peer_cat, 2, uint8_t(30 + v));
    CHECK(hit.entry != nullptr && hit.variant == v);
  }
  CHECK(cat::FindByModel(peer_cat, 2, 255).entry == nullptr);
  CHECK(cat::FindByModel(peer_cat, 25, 30).entry == nullptr);

  // Outfit X resolves across all 6 variants to local models 80..85
  for (uint8_t v = 0; v < 6; ++v) {
    const cat::ResolvedPick p = cat::ResolveRemoteModel(local, &peer_cat, 2, uint8_t(30 + v));
    CHECK(p == (cat::ResolvedPick{uint8_t(80 + v), true, false}));
  }

  // Suit Y and Replaced Z resolve to local models 70 and 99
  CHECK(cat::ResolveRemoteModel(local, &peer_cat, 2, 20) == (cat::ResolvedPick{70, true, false}));
  CHECK(cat::ResolveRemoteModel(local, &peer_cat, 2, 25) == (cat::ResolvedPick{99, true, false}));

  // Same identity on char 5 must NOT match char 2's local entry -> COS 1 fill-in for char 5
  CHECK(cat::ResolveRemoteModel(local, &peer_cat, 5, 22) ==
        (cat::ResolvedPick{facts.retail_first_model[5], true, true}));

  // Variant bounds on char 4: local only has U*R = 2 variants (0, 1); variants 2..5 fall back to COS 1
  CHECK(cat::ResolveRemoteModel(local, &peer_cat, 4, 40) == (cat::ResolvedPick{60, true, false}));
  CHECK(cat::ResolveRemoteModel(local, &peer_cat, 4, 41) == (cat::ResolvedPick{61, true, false}));
  for (uint8_t v = 2; v < 6; ++v) {
    CHECK(cat::ResolveRemoteModel(local, &peer_cat, 4, uint8_t(40 + v)) ==
          (cat::ResolvedPick{facts.retail_first_model[4], true, true}));
  }

  // Retail model (< image_records[2] = 16, not in peer_cat) passes through as retail
  CHECK(cat::ResolveRemoteModel(local, &peer_cat, 2, 5) == (cat::ResolvedPick{5, false, false}));
  CHECK(cat::ResolveRemoteModel(local, nullptr, 2, 5) == (cat::ResolvedPick{5, false, false}));

  // Sentinel 255 and out-of-range character pass through untouched with is_non_retail=false
  CHECK(cat::ResolveRemoteModel(local, &peer_cat, 2, 255) == (cat::ResolvedPick{255, false, false}));
  CHECK(cat::ResolveRemoteModel(local, &peer_cat, 25, 10) == (cat::ResolvedPick{10, false, false}));
}

// ---- 4. Missing identity / missing catalog uses COS 1 fill-in ----
void test_resolve_missing_identity_uses_cos1() {
  cat::LocalStartupFacts facts = DefaultFacts();
  facts.retail_first_model[3] = 2;
  facts.retail_first_model[7] = 4;
  facts.image_records[3] = 12;
  facts.image_records[7] = 14;
  facts.image_records[9] = 0;  // unknown image_records

  // Local has no custom costumes at all (e.g., Vanilla player).
  const cat::LocalIndex local = cat::BuildLocalIndex(cat::Catalog{}, facts);

  cat::Catalog peer_cat;
  peer_cat.entries.push_back(MakeCustomAppended(3, 8, 20, 2, 2, 91));
  peer_cat.entries.push_back(MakeCustomReplaced(7, 1, 22, 92));

  // Unowned appended custom -> COS 1 for char 3 (model 2)
  CHECK(cat::ResolveRemoteModel(local, &peer_cat, 3, 20) == (cat::ResolvedPick{2, true, true}));
  CHECK(cat::ResolveRemoteModel(local, &peer_cat, 3, 23) == (cat::ResolvedPick{2, true, true}));

  // Unowned replacing custom -> COS 1 for char 7 (model 4)
  CHECK(cat::ResolveRemoteModel(local, &peer_cat, 7, 22) == (cat::ResolvedPick{4, true, true}));

  // Model >= image_records[c] with no peer catalog entry (or nullptr peer_cat) -> COS 1 fill-in
  CHECK(cat::ResolveRemoteModel(local, &peer_cat, 3, 12) == (cat::ResolvedPick{2, true, true}));
  CHECK(cat::ResolveRemoteModel(local, nullptr, 7, 14) == (cat::ResolvedPick{4, true, true}));

  // Unknown image_records[9] == 0 and not in peer_cat -> conservative COS 1 fill-in
  CHECK(cat::ResolveRemoteModel(local, nullptr, 9, 3) ==
        (cat::ResolvedPick{facts.retail_first_model[9], true, true}));

  // Bayman (charId == 24, last block in image) with bounded image_records[24] = 2:
  // retail models 0 (COS 1) & 1 (COS 2) pass through with is_non_retail=false; model >= 2 falls back to COS 1.
  {
    cat::LocalStartupFacts bayman = DefaultFacts();
    bayman.retail_max[24] = 2;
    bayman.retail_first_model[24] = 0;
    bayman.image_records[24] = 2;
    const cat::LocalIndex bayman_local = cat::BuildLocalIndex(cat::Catalog{}, bayman);
    CHECK(cat::ResolveRemoteModel(bayman_local, &peer_cat, 24, 0) == (cat::ResolvedPick{0, false, false}));
    CHECK(cat::ResolveRemoteModel(bayman_local, &peer_cat, 24, 1) == (cat::ResolvedPick{1, false, false}));
    CHECK(cat::ResolveRemoteModel(bayman_local, nullptr, 24, 1) == (cat::ResolvedPick{1, false, false}));
    CHECK(cat::ResolveRemoteModel(bayman_local, &peer_cat, 24, 2) == (cat::ResolvedPick{0, true, true}));
    CHECK(cat::ResolveRemoteModel(bayman_local, nullptr, 24, 5) == (cat::ResolvedPick{0, true, true}));
  }
}

// ---- 5. Retail addition (Extras boxes) & startup copies rule ----
void test_resolve_retail_addition_extras_copies_rule() {
  cat::Catalog peer_cat;
  peer_cat.entries.push_back(MakeRetailAdd(cat::kHelenaChar, 8, 11, 11));    // Helena Opera
  peer_cat.entries.push_back(MakeRetailAdd(cat::kKokoroChar, 9, 12, 12));    // Kokoro Kimonos
  peer_cat.entries.push_back(MakeRetailAdd(cat::kChristieChar, 7, 10, 10));  // Christie extra

  // Case A: Neither Helena nor Kokoro startup copies built locally.
  {
    cat::LocalStartupFacts facts = DefaultFacts();
    facts.helena_opera_copies = false;
    facts.kokoro_kimonos_copies = false;
    facts.retail_first_model[cat::kHelenaChar] = 3;
    facts.retail_first_model[cat::kKokoroChar] = 2;
    facts.retail_first_model[cat::kChristieChar] = 1;
    const cat::LocalIndex local = cat::BuildLocalIndex(cat::Catalog{}, facts);

    // Helena Opera -> COS 1 fill-in (no copies)
    CHECK(cat::ResolveRemoteModel(local, &peer_cat, cat::kHelenaChar, 11) == (cat::ResolvedPick{3, true, true}));
    CHECK(cat::ResolveRemoteCostume(local, &peer_cat, cat::kHelenaChar, 8, 0) ==
          std::optional<cat::ResolvedPick>(cat::ResolvedPick{3, true, true}));

    // Kokoro Kimonos -> COS 1 fill-in (no copies)
    CHECK(cat::ResolveRemoteModel(local, &peer_cat, cat::kKokoroChar, 12) == (cat::ResolvedPick{2, true, true}));
    CHECK(cat::ResolveRemoteCostume(local, &peer_cat, cat::kKokoroChar, 9, 0) ==
          std::optional<cat::ResolvedPick>(cat::ResolvedPick{2, true, true}));

    // Christie -> resolves directly to retail_model 10 even without any copies!
    CHECK(cat::ResolveRemoteModel(local, &peer_cat, cat::kChristieChar, 10) == (cat::ResolvedPick{10, true, false}));
    CHECK(cat::ResolveRemoteCostume(local, &peer_cat, cat::kChristieChar, 7, 0) ==
          std::optional<cat::ResolvedPick>(cat::ResolvedPick{10, true, false}));
  }

  // Case B: Helena copies built, Kokoro copies NOT built.
  {
    cat::LocalStartupFacts facts = DefaultFacts();
    facts.helena_opera_copies = true;
    facts.kokoro_kimonos_copies = false;
    facts.retail_first_model[cat::kHelenaChar] = 3;
    facts.retail_first_model[cat::kKokoroChar] = 2;
    const cat::LocalIndex local = cat::BuildLocalIndex(cat::Catalog{}, facts);

    CHECK(cat::ResolveRemoteModel(local, &peer_cat, cat::kHelenaChar, 11) == (cat::ResolvedPick{11, true, false}));
    CHECK(cat::ResolveRemoteModel(local, &peer_cat, cat::kKokoroChar, 12) == (cat::ResolvedPick{2, true, true}));
  }

  // Case C: Kokoro copies built, Helena copies NOT built.
  {
    cat::LocalStartupFacts facts = DefaultFacts();
    facts.helena_opera_copies = false;
    facts.kokoro_kimonos_copies = true;
    facts.retail_first_model[cat::kHelenaChar] = 3;
    facts.retail_first_model[cat::kKokoroChar] = 2;
    const cat::LocalIndex local = cat::BuildLocalIndex(cat::Catalog{}, facts);

    CHECK(cat::ResolveRemoteModel(local, &peer_cat, cat::kHelenaChar, 11) == (cat::ResolvedPick{3, true, true}));
    CHECK(cat::ResolveRemoteModel(local, &peer_cat, cat::kKokoroChar, 12) == (cat::ResolvedPick{12, true, false}));
  }

  // Case D: retail_model >= image_records[c] (when image_records[c] != 0) falls back to COS 1;
  //         when image_records[c] == 0, valid retail_model resolves directly.
  {
    cat::LocalStartupFacts facts = DefaultFacts();
    facts.helena_opera_copies = true;
    facts.image_records[cat::kChristieChar] = 10;  // Christie retail_model == 10 is NOT < 10
    facts.image_records[cat::kHelenaChar] = 0;     // 0 means unchecked -> resolves directly
    facts.retail_first_model[cat::kChristieChar] = 1;
    const cat::LocalIndex local = cat::BuildLocalIndex(cat::Catalog{}, facts);

    CHECK(cat::ResolveRemoteModel(local, &peer_cat, cat::kChristieChar, 10) == (cat::ResolvedPick{1, true, true}));
    CHECK(cat::ResolveRemoteModel(local, &peer_cat, cat::kHelenaChar, 11) == (cat::ResolvedPick{11, true, false}));
  }
}

// ---- 6. TotalCountFor, HasAnyOutfits, MatchNeedsCustomSync ----
void test_total_count_and_custom_sync() {
  CHECK(cat::TotalCountFor(nullptr, 3, 8) == 8);
  CHECK(cat::TotalCountFor(nullptr, 25, 8) == 8);

  {
    cat::Catalog c;
    // Only replacing entries for char 3 -> total count stays at retail_max (8)
    c.entries.push_back(MakeCustomReplaced(3, 1, 20, 1));
    c.entries.push_back(MakeCustomReplaced(3, 2, 21, 2));
    // Entries for another character (char 4) do not affect char 3
    c.entries.push_back(MakeCustomAppended(4, 8, 20, 1, 1, 3));
    CHECK(cat::TotalCountFor(&c, 3, 8) == 8);
    CHECK(cat::TotalCountFor(&c, 4, 8) == 9);
    CHECK(!cat::HasAnyOutfits(c));

    // Add 2 custom appended + 1 retail addition to char 3 -> 8 + 3 = 11
    c.entries.push_back(MakeRetailAdd(3, 8, 10, 10));
    c.entries.push_back(MakeCustomAppended(3, 9, 22, 1, 1, 4));
    c.entries.push_back(MakeCustomAppended(3, 10, 23, 2, 1, 5));
    CHECK(cat::TotalCountFor(&c, 3, 8) == 11);
    CHECK(cat::HasAnyOutfits(c));  // underwear == 2
  }

  {  // HasAnyOutfits with rows > 1 only (underwear == 1)
    cat::Catalog c;
    c.entries.push_back(MakeCustomAppended(1, 8, 20, 1, 3, 9));
    CHECK(cat::HasAnyOutfits(c));
  }

  {  // Cap at 255
    cat::Catalog c;
    for (uint8_t i = 0; i < 10; ++i) {
      c.entries.push_back(MakeCustomAppended(2, uint8_t(245 + i), uint8_t(20 + i), 1, 1, i));
    }
    CHECK(cat::TotalCountFor(&c, 2, 250) == 255);
  }

  {  // MatchNeedsCustomSync
    const std::vector<cat::ResolvedPick> empty_fighters;
    CHECK(!cat::MatchNeedsCustomSync(empty_fighters));

    const std::array<cat::ResolvedPick, 2> retail_match = {
        cat::ResolvedPick{3, false, false},
        cat::ResolvedPick{5, false, false},
    };
    CHECK(!cat::MatchNeedsCustomSync(retail_match));

    const std::array<cat::ResolvedPick, 2> owned_custom_match = {
        cat::ResolvedPick{3, false, false},
        cat::ResolvedPick{24, true, false},
    };
    CHECK(cat::MatchNeedsCustomSync(owned_custom_match));

    const std::array<cat::ResolvedPick, 4> tag_fillin_match = {
        cat::ResolvedPick{1, false, false},
        cat::ResolvedPick{2, false, false},
        cat::ResolvedPick{1, true, true},
        cat::ResolvedPick{4, false, false},
    };
    CHECK(cat::MatchNeedsCustomSync(tag_fillin_match));
  }
}

// ---- 7. ResolveRemoteCostume: retail pass-through vs custom ----
void test_resolve_remote_costume_retail_passthrough_vs_custom() {
  cat::LocalStartupFacts facts = DefaultFacts();
  facts.retail_max[2] = 8;
  facts.retail_first_model[2] = 0;  // Intentionally model 0 to prove nullopt != model 0!

  cat::Catalog peer_cat;
  peer_cat.entries.push_back(MakeCustomReplaced(2, 1, 20, 61));      // replaces retail costume 1
  peer_cat.entries.push_back(MakeCustomReplaced(2, 2, 21, 62));      // replaces retail costume 2 (unowned locally)
  peer_cat.entries.push_back(MakeCustomAppended(2, 8, 22, 2, 3, 63));  // appended DOA2U outfit (owned locally)
  peer_cat.entries.push_back(MakeCustomAppended(2, 9, 28, 1, 1, 64));  // appended suit (unowned locally)

  cat::Catalog local_cat;
  local_cat.entries.push_back(MakeCustomReplaced(2, 1, 50, 61));
  local_cat.entries.push_back(MakeCustomAppended(2, 12, 60, 2, 3, 63));

  const cat::LocalIndex local = cat::BuildLocalIndex(local_cat, facts);

  // FindByCostume checks
  CHECK(cat::FindByCostume(peer_cat, 2, 0) == nullptr);
  CHECK(cat::FindByCostume(peer_cat, 2, 1) != nullptr);
  CHECK(cat::FindByCostume(peer_cat, 2, 8) != nullptr);
  CHECK(cat::FindByCostume(peer_cat, 3, 8) == nullptr);
  CHECK(cat::FindByCostume(peer_cat, 25, 8) == nullptr);
  CHECK(cat::FindByCostume(peer_cat, 2, 255) == nullptr);

  // Pure retail costumes (< retail_max[2]=8 and not replaced) return std::nullopt
  CHECK(!cat::ResolveRemoteCostume(local, &peer_cat, 2, 0, 0).has_value());
  CHECK(!cat::ResolveRemoteCostume(local, &peer_cat, 2, 7, 0).has_value());
  CHECK(!cat::ResolveRemoteCostume(local, nullptr, 2, 3, 0).has_value());

  // Out-of-range character or sentinel 255 -> std::nullopt
  CHECK(!cat::ResolveRemoteCostume(local, &peer_cat, 25, 0, 0).has_value());
  CHECK(!cat::ResolveRemoteCostume(local, &peer_cat, 2, 255, 0).has_value());

  // Replaced retail costume 1 (owned locally) -> resolves to local model 50
  CHECK(cat::ResolveRemoteCostume(local, &peer_cat, 2, 1, 0) ==
        std::optional<cat::ResolvedPick>(cat::ResolvedPick{50, true, false}));

  // Replaced retail costume 2 (unowned locally) -> COS 1 fill-in (model 0, distinct from nullopt!)
  const auto repl_fill = cat::ResolveRemoteCostume(local, &peer_cat, 2, 2, 0);
  CHECK(repl_fill.has_value() && *repl_fill == (cat::ResolvedPick{0, true, true}));

  // Appended DOA2U outfit at costume 8: valid variants 0..5 -> 60..65; out-of-bounds variant 6 -> COS 1 fill-in
  for (uint8_t v = 0; v < 6; ++v) {
    CHECK(cat::ResolveRemoteCostume(local, &peer_cat, 2, 8, v) ==
          std::optional<cat::ResolvedPick>(cat::ResolvedPick{uint8_t(60 + v), true, false}));
  }
  CHECK(cat::ResolveRemoteCostume(local, &peer_cat, 2, 8, 6) ==
        std::optional<cat::ResolvedPick>(cat::ResolvedPick{0, true, true}));

  // Appended unowned costume 9 -> COS 1 fill-in
  CHECK(cat::ResolveRemoteCostume(local, &peer_cat, 2, 9, 0) ==
        std::optional<cat::ResolvedPick>(cat::ResolvedPick{0, true, true}));

  // Costume >= retail_max[2] NOT found in peer_cat (or peer_cat == nullptr) -> COS 1 fill-in
  CHECK(cat::ResolveRemoteCostume(local, &peer_cat, 2, 10, 0) ==
        std::optional<cat::ResolvedPick>(cat::ResolvedPick{0, true, true}));
  CHECK(cat::ResolveRemoteCostume(local, nullptr, 2, 8, 0) ==
        std::optional<cat::ResolvedPick>(cat::ResolvedPick{0, true, true}));
}

// ---- 8. ResolveRemoteCostume when viewer has kCustomReplaced on a retail slot ----
void test_resolve_remote_costume_viewer_has_replaced_slot() {
  cat::LocalStartupFacts facts = DefaultFacts();
  facts.retail_max[2] = 8;
  facts.retail_first_model[2] = 0;
  // Unmodified retail models for char 2 (e.g., costume 0 -> model 0, costume 1 -> model 3 after hair variants,
  // costume 2 -> model 4).
  facts.retail_models[2][0] = 0;
  facts.retail_models[2][1] = 3;
  facts.retail_models[2][2] = 4;

  // Viewer installed kCustomReplaced (SHA-1 = 61, local model 50) on retail slot (char 2, costume 1).
  // In guest memory, list[2][sum(var[2][0..1))] was overwritten from 3 -> 50.
  cat::Catalog local_cat;
  local_cat.entries.push_back(MakeCustomReplaced(2, 1, 50, 61));
  const cat::LocalIndex local = cat::BuildLocalIndex(local_cat, facts);

  // 1. Vanilla remote peer (empty catalog or nullptr) picks retail costume (2, 1):
  // MUST resolve to unmodified retail model 3 with is_non_retail == false, used_fill_in == false
  // (bypassing __imp__sub_82526B78 so viewer never renders/broadcasts local replacement model 50!).
  const cat::Catalog vanilla_peer{};
  CHECK(cat::ResolveRemoteCostume(local, &vanilla_peer, 2, 1, 0) ==
        std::optional<cat::ResolvedPick>(cat::ResolvedPick{3, false, false}));
  CHECK(cat::ResolveRemoteCostume(local, nullptr, 2, 1, 0) ==
        std::optional<cat::ResolvedPick>(cat::ResolvedPick{3, false, false}));

  // Non-replaced retail slots on viewer still return std::nullopt (native __imp__sub_82526B78 path).
  CHECK(!cat::ResolveRemoteCostume(local, &vanilla_peer, 2, 0, 0).has_value());
  CHECK(!cat::ResolveRemoteCostume(local, &vanilla_peer, 2, 2, 0).has_value());

  // 2. Remote peer holding the SAME kCustomReplaced (SHA-1 = 61) on (2, 1) at a different model index (20):
  // resolves to viewer's local custom model 50 with is_non_retail == true, used_fill_in == false.
  cat::Catalog same_peer;
  same_peer.entries.push_back(MakeCustomReplaced(2, 1, 20, 61));
  CHECK(cat::ResolveRemoteCostume(local, &same_peer, 2, 1, 0) ==
        std::optional<cat::ResolvedPick>(cat::ResolvedPick{50, true, false}));

  // 3. Remote peer holding a DIFFERENT kCustomReplaced (SHA-1 = 77) on (2, 1):
  // resolves to COS 1 fill-in (retail_first_model[2] == 0) with is_non_retail == true, used_fill_in == true.
  cat::Catalog diff_peer;
  diff_peer.entries.push_back(MakeCustomReplaced(2, 1, 25, 77));
  CHECK(cat::ResolveRemoteCostume(local, &diff_peer, 2, 1, 0) ==
        std::optional<cat::ResolvedPick>(cat::ResolvedPick{0, true, true}));

  // 4. Uncaptured retail_models[2][1] == 255 falls back safely to std::nullopt.
  cat::LocalStartupFacts uncaptured_facts = facts;
  uncaptured_facts.retail_models[2][1] = 255;
  const cat::LocalIndex uncaptured_local = cat::BuildLocalIndex(local_cat, uncaptured_facts);
  CHECK(!cat::ResolveRemoteCostume(uncaptured_local, &vanilla_peer, 2, 1, 0).has_value());
}

// ---- 9. Catalog v2 default_row packing, validation & LocalIndex symmetry ----
void test_default_row_v2_packing_and_validation() {
  // 1. Round-trip preserves default_row (0, 1, 2, 3, and 15 when rows == 16) with identical wire byte size.
  {
    cat::Catalog src;
    src.entries.push_back(MakeCustomAppended(8, 10, 20, 1, 4, 1, 0));   // leo00 -> none (0)
    src.entries.push_back(MakeCustomAppended(8, 11, 24, 1, 4, 2, 1));   // leo03 -> g1 (1)
    src.entries.push_back(MakeCustomAppended(8, 12, 28, 1, 4, 3, 2));   // leo04 -> g2 (2)
    src.entries.push_back(MakeCustomAppended(8, 13, 32, 1, 4, 4, 3));   // leo06 -> g3 (3)
    src.entries.push_back(MakeCustomAppended(8, 14, 36, 1, 16, 5, 15)); // max 4-bit default_row == 15 with rows == 16

    const std::vector<uint8_t> wire = cat::Encode(src);
    // Exact same byte size as v1: header(2) + 1 char header(2) + 5 * 25 = 129 bytes (0 extra bytes per entry!)
    CHECK(wire.size() == 129);
    CHECK(wire[0] == 2 && wire[1] == 1);
    CHECK(wire[2] == 8 && wire[3] == 5);
    // Check packed kind bytes directly on the wire: kind(1) | (default_row << 4), bits 2..3 == 0.
    CHECK(wire[4 + 0 * 25] == uint8_t(1u | (0u << 4)));
    CHECK(wire[4 + 1 * 25] == uint8_t(1u | (1u << 4)));
    CHECK(wire[4 + 2 * 25] == uint8_t(1u | (2u << 4)));
    CHECK(wire[4 + 3 * 25] == uint8_t(1u | (3u << 4)));
    CHECK(wire[4 + 4 * 25] == uint8_t(1u | (15u << 4)));

    const std::optional<cat::Catalog> dec = cat::Decode(wire);
    CHECK(dec.has_value() && *dec == src);
    if (dec && dec->entries.size() == 5) {
      CHECK(dec->entries[0].default_row == 0);
      CHECK(dec->entries[1].default_row == 1);
      CHECK(dec->entries[2].default_row == 2);
      CHECK(dec->entries[3].default_row == 3);
      CHECK(dec->entries[4].default_row == 15);
    }

    // BuildLocalIndex propagates default_row into LocalCustomTarget.
    const cat::LocalIndex idx = cat::BuildLocalIndex(src, DefaultFacts());
    const auto it3 = idx.by_identity[8].find(MakeId(2));
    const auto it6 = idx.by_identity[8].find(MakeId(4));
    const auto it15 = idx.by_identity[8].find(MakeId(5));
    CHECK(it3 != idx.by_identity[8].end() && it3->second.default_row == 1);
    CHECK(it6 != idx.by_identity[8].end() && it6->second.default_row == 3);
    CHECK(it15 != idx.by_identity[8].end() && it15->second.default_row == 15);
  }

  // 2. Decode rejects reserved bits 2..3 non-zero in the packed kind byte.
  for (uint8_t reserved : {uint8_t(0x04), uint8_t(0x08), uint8_t(0x0C)}) {
    CHECK(!cat::Decode(RawSingleEntry(2, 1, 8, 1, uint8_t(1u | reserved), 10, 20, 1, 4, 1)).has_value());
    CHECK(!cat::Decode(RawSingleEntry(2, 1, 8, 1, uint8_t(1u | reserved | (2u << 4)), 10, 20, 1, 4, 1)).has_value());
    CHECK(!cat::Decode(RawSingleEntry(2, 1, 7, 1, uint8_t(0u | reserved), 8, 9, 1, 1, 9)).has_value());
    CHECK(!cat::Decode(RawSingleEntry(2, 1, 5, 1, uint8_t(2u | reserved), 1, 20, 1, 1, 1)).has_value());
  }

  // 3. Decode rejects default_row >= rows and non-zero default_row on kRetailAddition / kCustomReplaced.
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 8, 1, uint8_t(1u | (4u << 4)), 10, 20, 1, 4, 1)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 8, 1, uint8_t(1u | (1u << 4)), 10, 20, 1, 1, 1)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 8, 1, uint8_t(1u | (15u << 4)), 10, 20, 1, 15, 1)).has_value());
  CHECK(cat::Decode(RawSingleEntry(2, 1, 8, 1, uint8_t(1u | (15u << 4)), 10, 20, 1, 16, 1)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 7, 1, uint8_t(0u | (1u << 4)), 8, 9, 1, 1, 9)).has_value());
  CHECK(!cat::Decode(RawSingleEntry(2, 1, 5, 1, uint8_t(2u | (1u << 4)), 1, 20, 1, 1, 1)).has_value());

  // 4. Encode rejects default_row >= rows, default_row > 15, and non-zero default_row on kRetailAddition / kCustomReplaced.
  {
    cat::Catalog bad;
    bad.entries.push_back(MakeCustomAppended(8, 10, 20, 1, 4, 1, 4));
    CHECK(cat::Encode(bad).empty());
  }
  {
    cat::Catalog bad;
    bad.entries.push_back(MakeCustomAppended(8, 10, 20, 1, 16, 1, 16));
    CHECK(cat::Encode(bad).empty());
  }
  {
    cat::Catalog bad;
    auto e = MakeRetailAdd(7, 8, 9, 9);
    e.default_row = 1;
    bad.entries.push_back(e);
    CHECK(cat::Encode(bad).empty());
  }
  {
    cat::Catalog bad;
    auto e = MakeCustomReplaced(5, 1, 20, 1);
    e.default_row = 1;
    bad.entries.push_back(e);
    CHECK(cat::Encode(bad).empty());
  }
}

// Every costume that is not the game's own costs 25 bytes of the 32,768, over all characters together. One too many and
// the catalog that is published is empty: the other PC then sees none of them.
cat::Catalog CustomCostumes(size_t count) {
  cat::Catalog c;
  for (size_t i = 0; i < count; ++i) {  // 24 characters in turn
    const uint8_t at = uint8_t(i / 24);
    c.entries.push_back(MakeCustomAppended(uint8_t(i % 24), at, at, 1, 1, uint8_t(i)));
  }
  return c;
}

void test_size_limit_over_all_characters() {
  const std::vector<uint8_t> fits = cat::Encode(CustomCostumes(1200));
  CHECK(fits.size() == 2 + 24 * 2 + 1200 * 25);
  const auto back = cat::Decode(fits);
  CHECK(back.has_value() && back->entries.size() == 1200);
  CHECK(cat::Encode(CustomCostumes(1400)).empty());
  // The last count that fits, and the first that does not.
  CHECK(cat::Encode(CustomCostumes(1308)).size() == 2 + 24 * 2 + 1308 * 25);
  CHECK(cat::Encode(CustomCostumes(1309)).empty());
}

// ---- 10. 113 design-grouped DOAX2 swimsuits (367 colours across 9 girls) ----
void TestRpoCatalog113GroupedSwimsuits() {
  struct GirlDist {
    uint8_t character;
    std::vector<uint8_t> rows_per_design;
  };
  // Exact 9-girl, 113-design, 367-colour distribution (1..8 colours per design), counted from doa4_suits_picks.h:
  // Tina(1):13/41, Kasumi(5):12/41, Helena(7):12/39, Kokoro(10):13/51,
  // Lei Fang(12):12/35, Ayane(13):12/48, Lisa(15):13/34, Christie(20):13/37, Hitomi(21):13/41.
  const std::vector<GirlDist> dist = {
      {1, {5, 5, 4, 3, 3, 3, 3, 3, 3, 3, 3, 2, 1}},
      {5, {5, 5, 4, 4, 4, 4, 3, 3, 3, 3, 2, 1}},
      {7, {6, 5, 4, 3, 3, 3, 3, 3, 3, 3, 2, 1}},
      {10, {8, 6, 5, 5, 5, 4, 4, 3, 3, 3, 2, 2, 1}},
      {12, {5, 3, 3, 3, 3, 3, 3, 3, 3, 3, 2, 1}},
      {13, {7, 6, 5, 5, 5, 5, 3, 3, 3, 3, 2, 1}},
      {15, {5, 3, 3, 3, 3, 3, 3, 3, 3, 2, 1, 1, 1}},
      {20, {5, 4, 3, 3, 3, 3, 3, 3, 3, 3, 2, 1, 1}},
      {21, {5, 4, 4, 4, 3, 3, 3, 3, 3, 3, 3, 2, 1}},
  };

  cat::Catalog local_cat;
  cat::Catalog peer_cat;
  size_t total_designs = 0;
  size_t total_colours = 0;
  uint16_t id_counter = 1;
  for (const GirlDist& g : dist) {
    uint8_t local_cos = 8;
    uint8_t local_model = 20;
    uint8_t peer_cos = 12;
    uint8_t peer_model = 30;
    for (uint8_t r : g.rows_per_design) {
      CHECK(r >= 1 && r <= 8);
      std::array<uint8_t, 20> id{};
      for (size_t b = 0; b < id.size(); ++b) {
        id[b] = uint8_t((uint32_t(id_counter) * 37u + uint32_t(b) * 19u + uint32_t(g.character) * 7u) & 0xFFu);
      }
      ++id_counter;

      cat::CatalogEntry le;
      le.character = g.character;
      le.kind = cat::EntryKind::kCustomAppended;
      le.costume_index = local_cos++;
      le.first_model = local_model;
      le.underwear = 1;
      le.rows = r;
      le.default_row = 0;
      le.identity = id;
      local_model = uint8_t(local_model + r);
      local_cat.entries.push_back(le);

      cat::CatalogEntry pe = le;
      pe.costume_index = peer_cos++;
      pe.first_model = peer_model;
      peer_model = uint8_t(peer_model + r);
      peer_cat.entries.push_back(pe);

      ++total_designs;
      total_colours += r;
    }
  }

  CHECK(total_designs == 113);
  CHECK(total_colours == 367);
  CHECK(local_cat.entries.size() == 113);

  const std::vector<uint8_t> encoded = cat::Encode(local_cat);
  CHECK(!encoded.empty());
  CHECK(encoded.size() == 2845);  // 20 + 25 per costume
  CHECK(encoded.size() <= 3000);
  CHECK(encoded.size() < cat::kMaxCatalogBytes);

  const std::optional<cat::Catalog> decoded = cat::Decode(encoded);
  CHECK(decoded.has_value() && *decoded == local_cat);

  cat::LocalStartupFacts facts = DefaultFacts();
  for (uint8_t c = 0; c < 25; ++c) facts.retail_max[c] = 8;
  const cat::LocalIndex local = cat::BuildLocalIndex(*decoded, facts);

  size_t resolved_variants = 0;
  for (size_t i = 0; i < local_cat.entries.size(); ++i) {
    const cat::CatalogEntry& le = local_cat.entries[i];
    const cat::CatalogEntry& pe = peer_cat.entries[i];
    for (uint8_t r = 0; r < le.rows; ++r) {
      const auto by_cos = cat::ResolveRemoteCostume(local, &peer_cat, pe.character, pe.costume_index, r);
      CHECK(by_cos.has_value() && *by_cos == (cat::ResolvedPick{uint8_t(le.first_model + r), true, false}));
      const auto by_mod = cat::ResolveRemoteModel(local, &peer_cat, pe.character, uint8_t(pe.first_model + r));
      CHECK(by_mod == (cat::ResolvedPick{uint8_t(le.first_model + r), true, false}));
      ++resolved_variants;
    }
  }
  CHECK(resolved_variants == 367);
}

}  // namespace

int main() {
  test_roundtrip_empty_and_populated();
  test_decode_rejects_hostile_inputs();
  test_resolve_same_identity_different_order_and_variant_bounds();
  test_resolve_missing_identity_uses_cos1();
  test_resolve_retail_addition_extras_copies_rule();
  test_total_count_and_custom_sync();
  test_resolve_remote_costume_retail_passthrough_vs_custom();
  test_resolve_remote_costume_viewer_has_replaced_slot();
  test_default_row_v2_packing_and_validation();
  test_size_limit_over_all_characters();
  TestRpoCatalog113GroupedSwimsuits();
  std::printf("%s: %d checks, %d failures\n", g_failures ? "FAILED" : "PASSED", g_checks, g_failures);
  return g_failures ? 1 : 0;
}

// Host test of the DOA2U select-screen decode (src/doa4_doa2u_select.h, DOA2U phase 2 plan Task 7): the underwear
// buttons, the fold, the registry of outfit sizes, the open of the second list, the preview, and the pass-through of
// every other costume and of the random, CPU and mirror commits. Synthetic fixtures only (no game data). Each group
// prints "group <name>" (flushed) before its checks; a failed check prints "FAIL <file>:<line>: <expr>".
// Prints "PASSED: N checks, 0 failures" (or FAILED) as its last line.

#include "../../src/doa4_doa2u_select.h"

#include <cstdio>
#include <map>
#include <optional>
#include <tuple>
#include <vector>

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(cond)                                               \
  do {                                                            \
    ++g_checks;                                                   \
    if (!(cond)) {                                                \
      std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++g_failures;                                               \
    }                                                             \
  } while (0)

namespace sel = doa4::doa2u_select;
using sel::Dims;
constexpr int kCh = 3;  // the character of every commit and lookup below unless named

namespace {

void Group(const char* name) {
  std::printf("group %s\n", name);
  std::fflush(stdout);
}

bool Same(const Dims* d, int U, int R) { return d != nullptr && d->underwear == U && d->rows == R; }

// A fake guest: bytes by address, 0 elsewhere.
struct FakeGuest {
  std::map<uint32_t, uint8_t> mem;
  void Be32(uint32_t a, uint32_t v) {
    for (int i = 0; i < 4; ++i) mem[a + i] = uint8_t(v >> (24 - 8 * i));
  }
  doa4::GuestBytes Bytes() const {
    return doa4::GuestBytes{[this](uint32_t a) {
                              const auto it = mem.find(a);
                              return it == mem.end() ? uint8_t(0) : it->second;
                            },
                            {}};
  }
  // Character c's tables: costume variant counts `var` and the list `list` (blocks at `at`).
  void Tables(uint32_t c, const std::vector<uint8_t>& var, const std::vector<uint8_t>& list, uint32_t at) {
    mem[doa4::costume_lists::kMax + c] = uint8_t(var.size());
    mem[doa4::costume_lists::kLength + c] = uint8_t(list.size());
    Be32(doa4::costume_lists::kList + 4 * c, at);
    Be32(doa4::costume_lists::kVariants + 4 * c, at + 0x100);
    for (uint32_t i = 0; i < 256; ++i) {
      mem[at + i] = i < list.size() ? list[i] : 0;
      mem[at + 0x100 + i] = i < var.size() ? var[i] : 0;
    }
  }
};

doa4::library::Entry OutfitEntry(int character, int U, int R) {
  doa4::library::Entry e;
  e.costume.character = uint8_t(character);
  doa4::library::Outfit o;
  o.character = character;
  o.underwear = U;
  o.parts.resize(size_t(R));
  e.outfit = o;
  return e;
}
doa4::library::Entry PlainEntry(int character) {  // a colour slot or a format 1 costume: no outfit
  doa4::library::Entry e;
  e.costume.character = uint8_t(character);
  return e;
}
doa4::costumes::Applied AppliedRow(int character, int model, int costume, uint32_t variants) {
  doa4::costumes::Applied a;
  a.character = uint8_t(character);
  a.model = uint32_t(model);
  a.costume = uint32_t(costume);
  a.variants = variants;
  return a;
}

struct Counts {
  int original = 0, opened = 0, direction = 0;
};
sel::SelectStep Frame(sel::Players& players, const sel::SelectFrame& f, Counts& n, bool step = false) {
  return sel::OnSelect(
      players, f, [&] { ++n.direction; return step; }, [&] { ++n.original; }, [&] { ++n.opened; });
}

}  // namespace

int main() {
  const Dims u4r1{4, 1}, u3r1{3, 1}, u2r1{2, 1}, u2r3{2, 3}, u4r2{4, 2}, u3r2{3, 2};
  {
    Group("underwear_buttons");  // A, X, Y, Start -> 0..3 (Start confirmed by the user, P4.4)
    CHECK(sel::Underwear(sel::kA, 4) == 0);
    CHECK(sel::Underwear(sel::kX, 4) == 1);
    CHECK(sel::Underwear(sel::kY, 4) == 2);
    CHECK(sel::Underwear(sel::kStart, 4) == 3);
    CHECK(sel::ConfirmButton(sel::kStart) == std::optional<int>(3));
    CHECK(!sel::ConfirmButton(0x220).has_value());  // B/Back is no confirm
  }
  {
    Group("fold_out_of_range_button");  // a button index >= U gives 0, never U - 1
    CHECK(sel::Underwear(sel::kStart, 2) == 0);
    CHECK(sel::Underwear(sel::kY, 2) == 0);
    CHECK(sel::Underwear(sel::kStart, 3) == 0);  // a clamp to U - 1 gives 2
    CHECK(sel::Underwear(sel::kX, 1) == 0);
    CHECK(sel::Underwear(sel::kX, 2) == 1);
  }
  {
    Group("fold_order");  // row * U + underwear
    CHECK(sel::Fold(2, 1, 3) == 7);  // transposed (underwear * U + row) gives 5
    CHECK(sel::Fold(0, 1, 2) == 1);
    CHECK(sel::Fold(1, 0, 2) == 2);
    CHECK(sel::Fold(3, 3, 4) == 15);
  }
  {
    Group("multi_bit_first_in_original_order");  // A, X, Y, Start: the first pressed wins
    CHECK(sel::Underwear(sel::kA | sel::kStart, 4) == 0);  // reversed order gives 3
    CHECK(sel::Underwear(sel::kX | sel::kY, 4) == 1);      // reversed gives 2
    CHECK(sel::Underwear(sel::kY | sel::kStart, 4) == 2);
    sel::Players players{};
    Counts n;
    CHECK(Frame(players, {1, 5, sel::kX | sel::kY, &u4r2}, n) == sel::SelectStep::kOpened);
    CHECK(players[1].underwear == 1);
  }
  {
    Group("lei_retail_decode_kept");  // char 12, a retail costume: no Dims, so every hook passes through
    const int lei_r5[6] = {8, 9, 4, 5, 6, 7};  // kConfirmSites[2..7]
    for (size_t i = 0; i < 6; ++i) CHECK(!sel::ConfirmVariant(sel::kConfirmSites[2 + i], lei_r5[i], nullptr).has_value());
    CHECK(!sel::ConfirmVariant(0x8252550C, 2, nullptr).has_value());  // Lei's Y with none held
    sel::Players players{};
    Counts n;
    CHECK(Frame(players, {0, 3, sel::kY, nullptr}, n) == sel::SelectStep::kOriginal);
    CHECK(n.original == 1 && n.opened == 0 && !players[0].open);
  }
  {
    Group("lei_library_decode_taken_over");  // char 12 outfit: Y + held -> u 2 when U >= 3, else 0; never variant 4..9
    CHECK(sel::ConfirmVariant(0x82525440, 4, &u4r1) == std::optional<int>(2));  // held 0x1000 site; honoured gives 4
    CHECK(sel::ConfirmVariant(0x82525440, 4, &u2r1) == std::optional<int>(0));
    CHECK(sel::ConfirmVariant(0x825253D0, 8, &u3r1) == std::optional<int>(2));
    CHECK(sel::ConfirmVariant(0x82525410, 9, &u3r1) == std::optional<int>(2));
    CHECK(sel::ConfirmVariant(0x825254D8, 7, &u2r1) == std::optional<int>(0));
    sel::Players players{};
    Counts n;
    CHECK(Frame(players, {0, 6, sel::kY, &u3r2}, n) == sel::SelectStep::kOpened);  // R > 1: from the pressed word only
    CHECK(players[0].underwear == 2);
  }
  {
    Group("r1_commit_variant");  // R = 1 at the nine sites: the original's r5 picks the button
    CHECK(sel::ConfirmVariant(0x8252533C, 0, &u3r1) == std::optional<int>(0));
    CHECK(sel::ConfirmVariant(0x82525370, 1, &u3r1) == std::optional<int>(1));
    CHECK(sel::ConfirmVariant(0x8252550C, 2, &u3r1) == std::optional<int>(2));
    CHECK(sel::ConfirmVariant(0x8252550C, 3, &u3r1) == std::optional<int>(0));  // Start on U 3
    CHECK(sel::ConfirmVariant(0x8252550C, 3, &u4r1) == std::optional<int>(3));
    CHECK(!sel::ConfirmVariant(0x8252533C, 0, &u2r3).has_value());  // R > 1 never commits here (the open does)
  }
  {
    Group("retail_costume_pass_through");
    for (uint32_t lr : sel::kConfirmSites) CHECK(!sel::ConfirmVariant(lr, 2, nullptr).has_value());
    sel::Players players{};
    Counts n;
    CHECK(Frame(players, {3, 1, sel::kA, nullptr}, n) == sel::SelectStep::kOriginal);
    CHECK(n.original == 1 && n.opened == 0 && n.direction == 0 && !players[3].open);
    Counts m;  // an R = 1 outfit opens nothing: the commit hook substitutes
    CHECK(Frame(players, {3, 1, sel::kA, &u2r1}, m) == sel::SelectStep::kOriginal);
    CHECK(m.original == 1 && m.opened == 0 && !players[3].open);
    Counts k;  // a player outside 0..3
    CHECK(Frame(players, {-1, 1, sel::kA, &u2r3}, k) == sel::SelectStep::kOriginal);
    CHECK(k.original == 1 && k.opened == 0);
    CHECK(!sel::PreviewSubstitute(sel::kPreviewLookup, &players[3], kCh, 1, nullptr).has_value());
  }
  {
    Group("random_cpu_mirror_untouched");  // their sites (r5 0) and the other lookups pass through
    for (uint32_t lr : {0x82525120u, 0x82522CA0u, 0x82522CBCu}) CHECK(!sel::ConfirmVariant(lr, 0, &u2r1).has_value());
    sel::Players players{};
    players[0] = {true, 1, 1, 4};
    CHECK(!sel::PreviewSubstitute(0x82523200, &players[0], kCh, 4, &u2r3).has_value());  // another caller of the lookup
    CHECK(!sel::CommitDecision(players, 0, 0x82522CA0, 0, &u2r1, kCh, 4).has_value());
  }
  {
    Group("open_list_consumes_input");  // players 0 and 2: the open player's original is never called
    sel::Players players{};
    Counts p0, p2;
    CHECK(Frame(players, {0, 4, sel::kA, &u2r3}, p0) == sel::SelectStep::kOpened);
    CHECK(p0.original == 0 && p0.opened == 1);
    CHECK(players[0].open && players[0].cursor == 0 && players[0].underwear == 0 && players[0].costume == 4);
    CHECK(Frame(players, {0, 4, 0x220, &u2r3}, p0) == sel::SelectStep::kConsumed);  // B: the list's (Task 8)
    CHECK(Frame(players, {0, 4, 0, &u2r3}, p0) == sel::SelectStep::kConsumed);
    CHECK(p0.original == 0 && p0.opened == 1 && players[0].open);
    CHECK(Frame(players, {2, 1, sel::kA, nullptr}, p2) == sel::SelectStep::kOriginal);
    CHECK(Frame(players, {2, 1, 0, nullptr}, p2) == sel::SelectStep::kOriginal);
    CHECK(p2.original == 2 && p2.opened == 0 && !players[2].open && !players[1].open && !players[3].open);
  }
  {
    Group("direction_preempts_confirm");  // a step in the confirm frame: the original runs, no open
    sel::Players players{};
    Counts n;
    CHECK(Frame(players, {1, 4, sel::kA, &u2r3}, n, true) == sel::SelectStep::kOriginal);
    CHECK(n.original == 1 && n.opened == 0 && n.direction == 1 && !players[1].open);
  }
  {
    Group("commit_clears_open");  // a commit by any route clears that player's list
    sel::Players players{};
    players[2] = {true, 1, 1, 4};
    players[1] = {true, 0, 0, 2};
    CHECK(!sel::CommitDecision(players, 2, 0x82522CBC, 0, &u2r3, kCh, 4).has_value());
    CHECK(!players[2].open && players[1].open);
    players[3] = {true, 0, 0, 2};
    CHECK(sel::CommitDecision(players, 3, 0x8252533C, 0, &u2r1, kCh, 2) == std::optional<int>(0));
    CHECK(!players[3].open);
    CHECK(!sel::CommitDecision(players, -1, 0x8252533C, 0, nullptr, kCh, 2).has_value());  // no player: nothing to clear
  }
  {
    Group("preview_variant");  // open: Fold(cursor, u, U); closed: 0
    const sel::Player open{true, 2, 1, 4}, closed{false, 2, 1, 4};
    CHECK(sel::PreviewVariant(open, u2r3) == 5);
    CHECK(sel::PreviewVariant(closed, u2r3) == 0);
    CHECK(sel::PreviewSubstitute(sel::kPreviewLookup, &open, kCh, 4, &u2r3) == std::optional<int>(5));
    CHECK(!sel::PreviewSubstitute(sel::kPreviewLookup, &closed, kCh, 4, &u2r3).has_value());  // substituting closed gives 5
    CHECK(!sel::PreviewSubstitute(sel::kPreviewLookup, &open, kCh, 3, &u2r3).has_value());    // another costume
    CHECK(!sel::PreviewSubstitute(sel::kPreviewLookup, nullptr, kCh, 4, &u2r3).has_value());
  }
  {
    Group("player_index");
    CHECK(sel::PlayerIndex(0x83103240) == 0);
    CHECK(sel::PlayerIndex(0x83103240 + 140 * 3) == 3);
    CHECK(sel::PlayerIndex(0x83103240 + 140 * 4) == -1);
    CHECK(sel::PlayerIndex(0x83103240 + 141) == -1);
    CHECK(sel::PlayerIndex(0x83103240 - 140) == -1);
  }
  {
    Group("dims_registry_from_apply");  // Apply's accepted rows only, by its row map; 1 x 1 and non-outfits give none
    const std::vector<doa4::library::Entry> list{PlainEntry(3),         OutfitEntry(3, 2, 1), OutfitEntry(3, 2, 2),
                                                 OutfitEntry(3, 1, 1), OutfitEntry(3, 1, 3), PlainEntry(3),
                                                 OutfitEntry(5, 4, 2)};
    // Row 2 (2 x 2) was refused by Apply: no Applied row.
    const std::vector<doa4::costumes::Applied> applied{AppliedRow(3, 30, 8, 1), AppliedRow(3, 31, 9, 2),
                                                       AppliedRow(3, 33, 10, 1), AppliedRow(3, 34, 11, 3),
                                                       AppliedRow(3, 37, 12, 1), AppliedRow(5, 50, 7, 8)};
    const std::vector<size_t> rows{0, 1, 3, 4, 5, 6};
    const sel::DimsByCharacter d = sel::DimsFromApply(applied, rows, list);
    CHECK(d.size() == 2);
    CHECK(d.count(3) == 1 && d.at(3).size() == 2);
    CHECK(d.count(3) == 1 && d.at(3).size() == 2 && d.at(3)[0].first == 31 && Same(&d.at(3)[0].second, 2, 1));
    CHECK(d.count(3) == 1 && d.at(3).size() == 2 && d.at(3)[1].first == 34 && Same(&d.at(3)[1].second, 1, 3));
    CHECK(d.count(5) == 1 && d.at(5).size() == 1 && d.at(5)[0].first == 50 && Same(&d.at(5)[0].second, 4, 2));
    sel::ClearOutfits();
    for (const auto& [c, pairs] : d) sel::SetOutfits(c, pairs);
    CHECK(sel::AnyOutfits());
    CHECK(Same(sel::DimsOf(3, 31), 2, 1) && Same(sel::DimsOf(3, 34), 1, 3) && Same(sel::DimsOf(5, 50), 4, 2));
    CHECK(sel::DimsOf(3, 33) == nullptr);  // the 1 x 1 outfit
    CHECK(sel::DimsOf(3, 30) == nullptr && sel::DimsOf(3, 37) == nullptr);  // colour slot, format 1
    CHECK(sel::DimsOf(5, 31) == nullptr);  // another character's model
    sel::ClearOutfits();
    CHECK(!sel::AnyOutfits() && sel::DimsOf(3, 31) == nullptr);
  }
  {
    Group("dims_follow_box_toggle");  // keyed by the first model: found at costume n and at n + 1 after a toggle
    sel::ClearOutfits();
    sel::SetOutfits(7, {{40, Dims{2, 2}}});
    FakeGuest g;
    g.Tables(7, {1, 1, 1, 1, 4}, {10, 11, 12, 13, 40, 41, 42, 43}, 0x40000000);
    const doa4::GuestBytes bytes = g.Bytes();
    CHECK(sel::Variant0Model(bytes, 7, 4) == std::optional<int>(40));
    CHECK(Same(sel::DimsAt(bytes, 7, 4), 2, 2));
    CHECK(sel::DimsAt(bytes, 7, 3) == nullptr);
    CHECK(sel::DimsAt(bytes, 7, 5) == nullptr);   // past her maximum
    CHECK(!sel::Variant0Model(bytes, 7, 5).has_value());
    g.Tables(7, {1, 1, 1, 1, 1, 4}, {10, 11, 12, 13, 14, 40, 41, 42, 43}, 0x40000000);  // a box's costume put before it
    CHECK(Same(sel::DimsAt(bytes, 7, 5), 2, 2));
    CHECK(sel::DimsAt(bytes, 7, 4) == nullptr);
    CHECK(!sel::Variant0Model(bytes, 25, 0).has_value());
    sel::ClearOutfits();
  }
  // ---- Task 8: the second list (OnOpenList, ResetPlayer). Each call's callables record into one event list: the sound
  // id, the preview with the player's cursor / open and the variant the preview's lookup hook would show at that moment
  // (PreviewSubstitute, costume 4), the commit's variant.
  struct Event {
    char kind = 0;  // 's' sound, 'p' preview, 'c' commit
    int value = 0;  // sound id, previewed variant (-1 = pass through), committed variant
    int cursor = -1;
    bool open = false;
    bool operator==(const Event&) const = default;
  };
  using Events = std::vector<Event>;
  const auto List = [](sel::Player& p, int step, uint32_t pressed, const Dims* d, Events& ev) {
    return sel::OnOpenList(
        p, step, pressed, d, [&](uint32_t id) { ev.push_back({'s', int(id), p.cursor, p.open}); },
        [&] {
          const std::optional<int> v = sel::PreviewSubstitute(sel::kPreviewLookup, &p, kCh, 4, d);
          ev.push_back({'p', v ? *v : -1, p.cursor, p.open});
        },
        [&](int variant) { ev.push_back({'c', variant, p.cursor, p.open}); });
  };
  {
    Group("list_up_down_moves_and_previews");  // Q8.2: sound 9 then the preview of the NEW row, once per move (S3)
    sel::Player p{true, 0, 1, 4};
    Events ev;
    CHECK(List(p, +1, 0, &u2r3, ev) == sel::ListStep::kMoved);
    CHECK(p.cursor == 1 && p.open && p.underwear == 1 && p.costume == 4);
    CHECK(ev == (Events{{'s', 9, 1, true}, {'p', 3, 1, true}}));  // Fold(1, 1, 2); a preview before the move shows 1
    CHECK(List(p, +1, 0, &u2r3, ev) == sel::ListStep::kMoved);
    CHECK(List(p, -1, 0, &u2r3, ev) == sel::ListStep::kMoved);
    CHECK(p.cursor == 1 && ev.size() == 6 && ev[3] == (Event{'p', 5, 2, true}) && ev[5] == (Event{'p', 3, 1, true}));
    Events none;
    CHECK(List(p, 0, 0, &u2r3, none) == sel::ListStep::kNothing);  // no step, nothing pressed: no call
    CHECK(none.empty() && p.cursor == 1 && p.open);
    Events first;  // N4: a step wins over A and B pressed in the same frame
    CHECK(List(p, +1, sel::kA | sel::kBack, &u2r3, first) == sel::ListStep::kMoved);
    CHECK(first == (Events{{'s', 9, 2, true}, {'p', 5, 2, true}}) && p.open);
  }
  {
    Group("second_list_wraps");  // Q8.2: (cursor + step) mod R both ways, at R 3 and 16
    sel::Player p{true, 2, 0, 4};
    Events ev;
    CHECK(List(p, +1, 0, &u2r3, ev) == sel::ListStep::kMoved && p.cursor == 0);  // a clamp keeps 2
    CHECK(List(p, -1, 0, &u2r3, ev) == sel::ListStep::kMoved && p.cursor == 2);  // a clamp keeps 0
    CHECK(ev.size() == 4 && ev[1] == (Event{'p', 0, 0, true}) && ev[3] == (Event{'p', 4, 2, true}));
    const Dims u1r16{1, 16};
    sel::Player q{true, 15, 0, 4};
    CHECK(List(q, +1, 0, &u1r16, ev) == sel::ListStep::kMoved && q.cursor == 0);
    CHECK(List(q, -1, 0, &u1r16, ev) == sel::ListStep::kMoved && q.cursor == 15);
    CHECK(List(q, -1, 0, &u1r16, ev) == sel::ListStep::kMoved && q.cursor == 14);
  }
  {
    Group("list_a_commits_fold");  // Q8.2: commit(Fold(cursor, u, U)) then sound 60; no preview; open left to the commit
    sel::Players players{};
    players[2] = {true, 2, 1, 4};
    Events ev;
    CHECK(List(players[2], 0, sel::kA, &u2r3, ev) == sel::ListStep::kCommitted);
    CHECK(ev == (Events{{'c', 5, 2, true}, {'s', 60, 2, true}}));  // Fold(2, 1, 2) = 5; Fold(0, 1, 2) gives 1
    CHECK(players[2].open && players[2].cursor == 2 && players[2].underwear == 1 && players[2].costume == 4);
    Events both;  // N4: A wins over B
    CHECK(List(players[2], 0, sel::kA | sel::kBack, &u2r3, both) == sel::ListStep::kCommitted);
    CHECK(both.size() == 2 && both[0].kind == 'c' && both[1] == (Event{'s', 60, 2, true}));
    // S4: the hook's own sub_82525848 call keeps the dispatcher's lr (no confirm site): r5 = Fold passes through, and
    // the commit hook clears the list. 0x825246D4 is the return address of the dispatcher's state call (.19:~34057);
    // 0x82524700 is that of its later sub_825261B8 call.
    CHECK(!sel::CommitDecision(players, 2, 0x825246D4, 5, &u2r3, kCh, 4).has_value());
    CHECK(!players[2].open);
  }
  {
    // Looks ruling LK9: the box after a confirm shows the committed variant (the user's play4/play5 report: the
    // fight-pose box showed the first row). sub_82525848's body calls sub_82526CF0(struct, 1) AFTER the commit hook has
    // cleared `open`, so the lookup at kPreviewLookup must find the commit, not the cursor.
    Group("box_keeps_committed_row");
    sel::Players players{};
    players[2] = {true, 2, 1, 4};
    Events ev;
    CHECK(List(players[2], 0, sel::kA, &u2r3, ev) == sel::ListStep::kCommitted);
    CHECK(!sel::CommitDecision(players, 2, 0x825246D4, 5, &u2r3, kCh, 4).has_value());  // the list's commit: r5 = Fold = 5
    CHECK(!players[2].open);
    CHECK(sel::PreviewSubstitute(sel::kPreviewLookup, &players[2], kCh, 4, &u2r3) == std::optional<int>(5));  // was: none
    CHECK(!sel::PreviewSubstitute(sel::kPreviewLookup, &players[2], kCh, 3, &u2r3).has_value());  // another costume
    CHECK(!sel::PreviewSubstitute(0x82523200, &players[2], kCh, 4, &u2r3).has_value());          // another lookup caller
    CHECK(!sel::PreviewSubstitute(sel::kPreviewLookup, &players[2], kCh, 4, nullptr).has_value());  // no Dims
    // Another character's costume of the same number (review Minor 1: sub_82525848 draws a tag partner's box before the
    // state-1 reset): pass through, not the first fighter's 5.
    CHECK(!sel::PreviewSubstitute(sel::kPreviewLookup, &players[2], kCh + 4, 4, &u2r3).has_value());
    // The variant is r5, not Fold(cursor, u, U): a commit by another route with the list never opened (cursor 0,
    // underwear 0, so Fold gives 0) and r5 3.
    players[0] = {false, 0, 0, 4};
    CHECK(!sel::CommitDecision(players, 0, 0x825246D4, 3, &u2r3, kCh, 4).has_value());
    CHECK(sel::PreviewSubstitute(sel::kPreviewLookup, &players[0], kCh, 4, &u2r3) == std::optional<int>(3));
    // An R = 1 confirm site: the substituted variant (Start r5 3 with U 2 folds to underwear 0), not the raw r5 3.
    CHECK(sel::CommitDecision(players, 1, 0x8252550C, 3, &u2r1, kCh, 6) == std::optional<int>(0));
    CHECK(sel::PreviewSubstitute(sel::kPreviewLookup, &players[1], kCh, 6, &u2r1) == std::optional<int>(0));
    // The last commit decides: a commit with no Dims (a retail costume) leaves nothing to show.
    CHECK(!sel::CommitDecision(players, 0, 0x825246D4, 1, nullptr, kCh, 4).has_value());
    CHECK(!sel::PreviewSubstitute(sel::kPreviewLookup, &players[0], kCh, 4, &u2r3).has_value());
    // ResetPlayer (state 1, the screen's start) forgets the commit.
    sel::ResetPlayer(players, 2);
    CHECK(!sel::PreviewSubstitute(sel::kPreviewLookup, &players[2], kCh, 4, &u2r3).has_value());
    // A reopen forgets it too: commit, reopen (cursor 0), B closes -> the preview passes through (variant 0).
    players[3] = {true, 1, 1, 4};
    CHECK(!sel::CommitDecision(players, 3, 0x825246D4, 3, &u2r3, kCh, 4).has_value());
    CHECK(sel::PreviewSubstitute(sel::kPreviewLookup, &players[3], kCh, 4, &u2r3) == std::optional<int>(3));
    Counts n;
    CHECK(Frame(players, {3, 4, sel::kA, &u2r3}, n) == sel::SelectStep::kOpened);
    CHECK(sel::PreviewSubstitute(sel::kPreviewLookup, &players[3], kCh, 4, &u2r3) == std::optional<int>(0));  // open, row 0
    Events b;
    CHECK(List(players[3], 0, 0x20, &u2r3, b) == sel::ListStep::kClosed);
    CHECK(b == (Events{{'s', 5, 0, false}, {'p', -1, 0, false}}));
    CHECK(!sel::PreviewSubstitute(sel::kPreviewLookup, &players[3], kCh, 4, &u2r3).has_value());  // review Minor 3
  }
  {
    Group("list_b_closes");  // Q8.2: open = false BEFORE sound 5 and the preview (variant 0: pass through) (S3)
    for (uint32_t b : {0x20u, 0x200u, 0x220u}) {
      sel::Player p{true, 2, 1, 4};
      Events ev;
      CHECK(List(p, 0, b, &u2r3, ev) == sel::ListStep::kClosed);
      CHECK(ev == (Events{{'s', 5, 2, false}, {'p', -1, 2, false}}));  // a preview while open shows 5
      CHECK(!p.open && p.costume == 4 && p.underwear == 1);
    }
  }
  {
    Group("list_xys_ignored");  // S5: X, Y, Start while open: nothing
    for (uint32_t b : {sel::kX, sel::kY, sel::kStart, sel::kX | sel::kY | sel::kStart}) {
      sel::Player p{true, 1, 2, 4};
      Events ev;
      CHECK(List(p, 0, b, &u4r2, ev) == sel::ListStep::kNothing);
      CHECK(ev.empty() && p.open && p.cursor == 1 && p.underwear == 2 && p.costume == 4);
    }
  }
  {
    Group("list_dims_gone_drops");  // S2: no Dims or R <= 1 while open: closed, no call
    sel::Player p{true, 1, 1, 4};
    Events ev;
    CHECK(List(p, +1, sel::kA, nullptr, ev) == sel::ListStep::kDropped);
    CHECK(!p.open && ev.empty());
    sel::Player q{true, 0, 1, 4};
    CHECK(List(q, +1, 0, &u2r1, ev) == sel::ListStep::kDropped);
    CHECK(!q.open && ev.empty() && q.cursor == 0);
  }
  {
    Group("b_returns_cursor_unchanged");  // after B the costume list's input is the original's, the outfit unchanged
    sel::Players players{};
    Counts n;
    CHECK(Frame(players, {1, 4, sel::kX, &u2r3}, n) == sel::SelectStep::kOpened);
    Events ev;
    CHECK(List(players[1], +1, 0, &u2r3, ev) == sel::ListStep::kMoved);
    CHECK(List(players[1], 0, 0x20, &u2r3, ev) == sel::ListStep::kClosed);
    CHECK(players[1].costume == 4 && !players[1].open);
    CHECK(Frame(players, {1, 4, 0, &u2r3}, n) == sel::SelectStep::kOriginal);  // the costume list again
    CHECK(n.original == 1 && n.opened == 1);
    CHECK(Frame(players, {1, 4, sel::kA, &u2r3}, n) == sel::SelectStep::kOpened);  // reopened by A: underwear 0, row 0
    CHECK(players[1].open && players[1].cursor == 0 && players[1].underwear == 0 && players[1].costume == 4);
  }
  {
    Group("state_resets_on_leave");  // Q8.3: the opener never commits or presses B; the screen starts again
    sel::Players players{};
    Counts n0, n1;
    CHECK(Frame(players, {0, 4, sel::kY, &u4r2}, n0) == sel::SelectStep::kOpened);
    Events ev;
    CHECK(List(players[0], +1, 0, &u4r2, ev) == sel::ListStep::kMoved);
    CHECK(Frame(players, {1, 2, sel::kA, nullptr}, n1) == sel::SelectStep::kOriginal);  // the other player's route
    CHECK(players[0].open && players[0].cursor == 1 && players[0].underwear == 2);
    for (int s = 0; s < sel::kPlayers; ++s) sel::ResetPlayer(players, s);  // sub_825249A0, once per struct
    CHECK(!players[0].open && players[0].cursor == 0 && players[0].underwear == 0);
    CHECK(Frame(players, {0, 4, 0, &u4r2}, n0) == sel::SelectStep::kOriginal);  // pass-through
    CHECK(n0.original == 1 && n0.opened == 1);
    // sub_82524D78 (state 1) resets only its own struct's player; out-of-range players change nothing
    players[2] = {true, 1, 1, 6};
    players[3] = {true, 1, 3, 7};
    sel::ResetPlayer(players, 3);
    sel::ResetPlayer(players, -1);
    sel::ResetPlayer(players, 4);
    CHECK(!players[3].open && players[3].cursor == 0 && players[3].underwear == 0);
    CHECK(players[2].open && players[2].cursor == 1 && players[2].underwear == 1 && players[2].costume == 6);
  }
  {
    Group("remote_dims_zero_local_outfits");  // Task 5 Review Focus 4: zero local outfits, remote peer has U=2 R=4
    sel::ClearOutfits();
    sel::ClearRemoteDimsProvider();
    CHECK(!sel::AnyOutfits() && !sel::AnyOutfitsOrRemote());

    FakeGuest g;
    g.Tables(5, {1, 1, 1, 1, 1}, {0, 1, 2, 3, 4}, 0x40000000);
    const doa4::GuestBytes bytes = g.Bytes();

    sel::SetRemoteDimsProvider(
        [](int player, int character, int costume) -> sel::DimsQuery {
          if (player == 1 && character == 5 && costume == 10) return {true, Dims{2, 4}};
          if (player == 1) return {true, std::nullopt};
          return {false, std::nullopt};
        },
        [] { return true; });
    CHECK(!sel::AnyOutfits());
    CHECK(sel::AnyOutfitsOrRemote());

    const std::optional<Dims> d1 = sel::DimsForPlayer(bytes, 1, 5, 10);
    const std::optional<Dims> d0 = sel::DimsForPlayer(bytes, 0, 5, 10);
    CHECK(d1.has_value() && d1->underwear == 2 && d1->rows == 4);
    CHECK(!d0.has_value());

    // Slot 1 opens 4-row list, scrolls to row 2, commits Fold(2, 1, 2) = 5; slot 0 commits immediately on A.
    sel::Players players{};
    Counts n0, n1;
    const Dims d1_val = *d1;
    CHECK(Frame(players, {1, 10, sel::kX, &d1_val}, n1) == sel::SelectStep::kOpened);
    CHECK(players[1].open && players[1].underwear == 1 && players[1].cursor == 0 && players[1].costume == 10);
    CHECK(Frame(players, {0, 2, sel::kA, nullptr}, n0) == sel::SelectStep::kOriginal);
    CHECK(n0.original == 1 && !players[0].open);

    Events ev;
    CHECK(List(players[1], +1, 0, &d1_val, ev) == sel::ListStep::kMoved && players[1].cursor == 1);
    CHECK(List(players[1], +1, 0, &d1_val, ev) == sel::ListStep::kMoved && players[1].cursor == 2);
    CHECK(List(players[1], 0, sel::kA, &d1_val, ev) == sel::ListStep::kCommitted);
    CHECK(!ev.empty() && ev[ev.size() - 2].kind == 'c' && ev[ev.size() - 2].value == sel::Fold(2, 1, 2));

    sel::ClearRemoteDimsProvider();
    CHECK(!sel::AnyOutfitsOrRemote());
  }
  {
    Group("remote_handled_no_local_fallback");  // local player HAS outfit at costume 4, remote slot 1 does NOT
    sel::ClearOutfits();
    sel::SetOutfits(5, {{40, Dims{3, 2}}});
    FakeGuest g;
    g.Tables(5, {1, 1, 1, 1, 6}, {10, 11, 12, 13, 40, 41, 42, 43, 44, 45}, 0x40000000);
    const doa4::GuestBytes bytes = g.Bytes();

    sel::SetRemoteDimsProvider(
        [](int player, int /*character*/, int /*costume*/) -> sel::DimsQuery {
          if (player == 1) return {true, std::nullopt};  // remote peer has NO DOA2U outfit at costume 4
          return {false, std::nullopt};                  // local player: fall back to local g_outfits
        },
        [] { return false; });

    // Slot 0 (local) gets local Dims{3, 2}; slot 1 (remote) MUST NOT fall back to local g_outfits!
    const std::optional<Dims> d0 = sel::DimsForPlayer(bytes, 0, 5, 4);
    const std::optional<Dims> d1 = sel::DimsForPlayer(bytes, 1, 5, 4);
    CHECK(d0.has_value() && d0->underwear == 3 && d0->rows == 2);
    CHECK(!d1.has_value());

    sel::Players players{};
    Counts n1;
    CHECK(Frame(players, {1, 4, sel::kA, d1 ? &*d1 : nullptr}, n1) == sel::SelectStep::kOriginal);
    CHECK(!players[1].open && n1.original == 1);

    sel::ClearRemoteDimsProvider();
    sel::ClearOutfits();
  }
  {
    // DOA ONLINE's shared select: one PC has imported the DOAX2 swimsuit, the other has not. Both step both cursors, so
    // both must judge the pick by its costume number: no slot keeps mirror_variants, whoever owns the suit.
    Group("shared_select_judges_by_number");
    sel::ClearOutfits();
    sel::SetOutfits(5, {{40, Dims{1, 3, 0, true}}});
    FakeGuest g;
    g.Tables(5, {1, 1, 1, 1, 6}, {10, 11, 12, 13, 40, 41, 42, 43, 44, 45}, 0x40000000);
    const doa4::GuestBytes bytes = g.Bytes();
    CHECK(sel::JudgedByColour(sel::DimsForPlayer(bytes, 0, 5, 4)));  // offline: by colour
    sel::SetRemoteDimsProvider(
        [](int player, int, int) -> sel::DimsQuery {
          if (player == 1) return {true, Dims{1, 3, 0, true}, true};
          return {false, std::nullopt, true};
        },
        [] { return true; });
    for (int player = 0; player < 2; ++player) {
      const std::optional<Dims> d = sel::DimsForPlayer(bytes, player, 5, 4);
      CHECK(d.has_value() && d->rows == 3 && !d->mirror_variants && !sel::JudgedByColour(d));
    }
    sel::ClearRemoteDimsProvider();
    CHECK(sel::JudgedByColour(sel::DimsForPlayer(bytes, 0, 5, 4)));  // the registry itself is unchanged
    sel::ClearOutfits();

    // The accessory list's re-check: variant 3 of a 2 x 3 swimsuit is row 1.
    const std::optional<Dims> swim{Dims{2, 3, 0, true}};
    CHECK(sel::VariantColourTaken(swim, 3, 0b010u));
    CHECK(!sel::VariantColourTaken(swim, 3, 0b101u));
    CHECK(!sel::VariantColourTaken(swim, -1, 0b111u));
    CHECK(!sel::VariantColourTaken(swim, 6, 0b111u));  // past the last row
    CHECK(!sel::VariantColourTaken(Dims{2, 3, 0, false}, 3, 0b010u));  // a DOA2U outfit is judged by its number
    CHECK(!sel::VariantColourTaken(std::nullopt, 0, 0b111u));
    CHECK(!sel::JudgedByColour(Dims{2, 1, 0, true}));  // one colour
  }
  {
    Group("leon_default_glasses_row");  // DOA2U Leon C4 (leo03)->row 1, C5 (leo04)->row 2, C7 (leo06)->row 3
    auto make_leon_entry = [](const char* label) {
      doa4::library::Entry e;
      e.costume.character = uint8_t(doa4::library::kLeon);
      e.costume.label = label;
      doa4::library::Outfit o;
      o.character = doa4::library::kLeon;
      o.label = label;
      o.underwear = 1;
      doa4::library::PartRef none;
      none.kind = doa4::library::PartRef::Kind::kNone;
      none.row_name = "NO_GLASSES";
      auto make_g = [](const char* id, const char* tpr, const char* rn) {
        doa4::library::PartRef p;
        p.kind = doa4::library::PartRef::Kind::kPart;
        p.id = id;
        p.files.tpr.name = tpr;
        p.row_name = rn;
        return p;
      };
      o.parts = {none, make_g("g1", "leo03-ed.tpr", "GLASSES_1"), make_g("g2", "leo04-ed.tpr", "GLASSES_2"),
                 make_g("g3", "leo06-ed.tpr", "GLASSES_3")};
      e.outfit = std::move(o);
      return e;
    };
    const std::vector<doa4::library::Entry> list{
        make_leon_entry("leo00"), make_leon_entry("leo01"), make_leon_entry("leo02"), make_leon_entry("leo03"),
        make_leon_entry("leo04"), make_leon_entry("leo05"), make_leon_entry("leo06"),
    };
    const std::vector<doa4::costumes::Applied> applied{
        AppliedRow(8, 20, 4, 4), AppliedRow(8, 24, 5, 4), AppliedRow(8, 28, 6, 4), AppliedRow(8, 32, 7, 4),
        AppliedRow(8, 36, 8, 4), AppliedRow(8, 40, 9, 4), AppliedRow(8, 44, 10, 4),
    };
    const std::vector<size_t> rows{0, 1, 2, 3, 4, 5, 6};
    const sel::DimsByCharacter d = sel::DimsFromApply(applied, rows, list);
    CHECK(d.count(8) == 1 && d.at(8).size() == 7);
    const int want_def[7] = {0, 0, 0, 1, 2, 0, 3};
    for (size_t i = 0; i < 7; ++i) {
      CHECK(d.at(8)[i].second.underwear == 1 && d.at(8)[i].second.rows == 4 &&
            d.at(8)[i].second.default_row == want_def[i]);
    }
    // Out-of-range default_row clamps to 0.
    CHECK(sel::DefaultRow(Dims{1, 4, -1}) == 0);
    CHECK(sel::DefaultRow(Dims{1, 4, 4}) == 0);
    CHECK(sel::DefaultRow(Dims{1, 4, 3}) == 3);

    // Hovering C4 (row 1), C5 (row 2), C7 (row 3) previews default glasses at all 4 preview sites; non-preview passes through.
    const Dims leo_c4{1, 4, 1}, leo_c5{1, 4, 2}, leo_c7{1, 4, 3}, leo_c1{1, 4, 0};
    sel::Players players{};
    for (uint32_t lr : {sel::kPreviewLookup, sel::kPreviewCancelLookup, sel::kPreviewTeamLookup, sel::kPreviewInitLookup}) {
      CHECK(!sel::PreviewSubstitute(lr, &players[0], 8, 4, &leo_c1).has_value());
      CHECK(sel::PreviewSubstitute(lr, &players[0], 8, 7, &leo_c4) == std::optional<int>(1));
      CHECK(sel::PreviewSubstitute(lr, &players[0], 8, 8, &leo_c5) == std::optional<int>(2));
      CHECK(sel::PreviewSubstitute(lr, &players[0], 8, 10, &leo_c7) == std::optional<int>(3));
      CHECK(!sel::PreviewSubstitute(lr, nullptr, 8, 7, &leo_c4).has_value());
    }
    CHECK(!sel::PreviewSubstitute(0x82523200, &players[0], 8, 7, &leo_c4).has_value());
    CHECK(sel::PreviewVariant(players[0], leo_c4) == 1);
    CHECK(sel::PreviewVariant(players[0], leo_c5) == 2);
    CHECK(sel::PreviewVariant(players[0], leo_c7) == 3);

    // Pressing A on C4/C5/C7 opens 2nd list with cursor at default_row (1/2/3); immediate A commits default glasses.
    for (const auto& [cos, dims, want] :
         std::vector<std::tuple<int, Dims, int>>{{7, leo_c4, 1}, {8, leo_c5, 2}, {10, leo_c7, 3}}) {
      sel::Players ps{};
      Counts n;
      CHECK(Frame(ps, {0, cos, sel::kA, &dims}, n) == sel::SelectStep::kOpened);
      CHECK(ps[0].open && ps[0].cursor == want && ps[0].costume == cos);
      CHECK(sel::PreviewSubstitute(sel::kPreviewLookup, &ps[0], 8, cos, &dims) == std::optional<int>(want));
      Events ev;
      const auto run_list = [&](int step, uint32_t btn) {
        return sel::OnOpenList(
            ps[0], step, btn, &dims, [&](uint32_t id) { ev.push_back({'s', int(id), ps[0].cursor, ps[0].open}); },
            [&] {
              const auto v = sel::PreviewSubstitute(sel::kPreviewLookup, &ps[0], 8, cos, &dims);
              ev.push_back({'p', v ? *v : -1, ps[0].cursor, ps[0].open});
            },
            [&](int variant) { ev.push_back({'c', variant, ps[0].cursor, ps[0].open}); });
      };
      CHECK(run_list(0, sel::kA) == sel::ListStep::kCommitted);
      CHECK(ev == (Events{{'c', want, want, true}, {'s', 60, want, true}}));
    }

    // Player can still scroll up to NO_GLASSES (row 0) on C4 and commit 0; fight-pose box keeps committed 0 (not 1).
    {
      sel::Players ps{};
      Counts n;
      CHECK(Frame(ps, {0, 7, sel::kA, &leo_c4}, n) == sel::SelectStep::kOpened);
      CHECK(ps[0].cursor == 1);
      Events ev;
      const auto run_list = [&](int step, uint32_t btn) {
        return sel::OnOpenList(
            ps[0], step, btn, &leo_c4, [&](uint32_t id) { ev.push_back({'s', int(id), ps[0].cursor, ps[0].open}); },
            [&] {
              const auto v = sel::PreviewSubstitute(sel::kPreviewLookup, &ps[0], 8, 7, &leo_c4);
              ev.push_back({'p', v ? *v : -1, ps[0].cursor, ps[0].open});
            },
            [&](int variant) { ev.push_back({'c', variant, ps[0].cursor, ps[0].open}); });
      };
      CHECK(run_list(-1, 0) == sel::ListStep::kMoved && ps[0].cursor == 0);
      CHECK(ev.back() == (Event{'p', 0, 0, true}));
      CHECK(run_list(0, sel::kA) == sel::ListStep::kCommitted);
      CHECK(ev[ev.size() - 2] == (Event{'c', 0, 0, true}));
      CHECK(!sel::CommitDecision(ps, 0, 0x825246D4, 0, &leo_c4, 8, 7).has_value());
      CHECK(!ps[0].open && ps[0].committed_variant == 0);
      CHECK(sel::PreviewSubstitute(sel::kPreviewLookup, &ps[0], 8, 7, &leo_c4) == std::optional<int>(0));

      // Reopen C4 -> starts at default row 1 again; scroll to row 3, then press B -> preview returns to default row 1.
      CHECK(Frame(ps, {0, 7, sel::kA, &leo_c4}, n) == sel::SelectStep::kOpened);
      CHECK(ps[0].cursor == 1);
      CHECK(run_list(-1, 0) == sel::ListStep::kMoved && ps[0].cursor == 0);
      CHECK(run_list(-1, 0) == sel::ListStep::kMoved && ps[0].cursor == 3);
      ev.clear();
      CHECK(run_list(0, sel::kBack) == sel::ListStep::kClosed);
      CHECK(ev == (Events{{'s', 5, 3, false}, {'p', 1, 3, false}}));
      CHECK(sel::PreviewSubstitute(sel::kPreviewLookup, &ps[0], 8, 7, &leo_c4) == std::optional<int>(1));
    }
  }
  {
    Group("doax2_mirror_variants");
    // DimsFromApply marks mirror_variants ONLY for colour_rows outfits with rows > 1, never DOA2U outfits.
    auto make_entry = [](int ch, int U, int R, bool colour_rows) {
      doa4::library::Entry e;
      e.costume.character = uint8_t(ch);
      doa4::library::Outfit o;
      o.underwear = U;
      o.colour_rows = colour_rows;
      o.parts.resize(size_t(R));
      e.outfit = std::move(o);
      return e;
    };
    const std::vector<doa4::library::Entry> list = {
        make_entry(12, 1, 3, true),   // DOAX2 swimsuit, 3 colours -> mirror_variants = true
        make_entry(12, 2, 3, false),  // DOA2U outfit, 2x3 -> mirror_variants = false
        make_entry(12, 1, 1, true),   // DOAX2 swimsuit, 1 colour -> omitted (1x1)
    };
    const std::vector<doa4::costumes::Applied> applied = {
        {12, 50, 17, "vle_on_f", false, 3, "doax2_suits/c12/vle_on_f"},
        {12, 60, 18, "doa2u_lei", false, 6, "doa2u/doa2u_lei"},
        {12, 70, 19, "vle_single", false, 1, "doax2_suits/c12/vle_single"},
    };
    const std::vector<size_t> rows_map = {0, 1, 2};
    const sel::DimsByCharacter by_char = sel::DimsFromApply(applied, rows_map, list);
    CHECK(by_char.count(12) == 1 && by_char.at(12).size() == 2);
    CHECK(by_char.at(12)[0].first == 50 && by_char.at(12)[0].second.rows == 3 &&
          by_char.at(12)[0].second.mirror_variants);
    CHECK(by_char.at(12)[1].first == 60 && by_char.at(12)[1].second.rows == 3 &&
          !by_char.at(12)[1].second.mirror_variants);

    // Bitmask helpers.
    CHECK(!sel::AllRowsTaken(3, 0b000u));
    CHECK(!sel::AllRowsTaken(3, 0b001u));
    CHECK(!sel::AllRowsTaken(3, 0b101u));
    CHECK(sel::AllRowsTaken(3, 0b111u));
    CHECK(sel::FirstUntakenRow(3, 0b001u, 0) == 1);
    CHECK(sel::FirstUntakenRow(3, 0b011u, 0) == 2);
    CHECK(sel::FirstUntakenRow(3, 0b111u, 0) == -1);
    CHECK(sel::StepUntakenRow(1, +1, 3, 0b001u) == 2);
    CHECK(sel::StepUntakenRow(2, +1, 3, 0b001u) == 1);  // wraps over taken row 0
    CHECK(sel::StepUntakenRow(1, -1, 3, 0b001u) == 2);  // wraps backward over taken row 0
    CHECK(sel::StepUntakenRow(1, +1, 2, 0b001u) == 1);  // only untaken row stays put

    const Dims swim3{1, 3, 0, true};
    const Dims swim2{1, 2, 0, true};
    const Dims doa2u3{1, 3, 0, false};

    // OnSelect opens directly on first untaken row for mirror_variants; refuses when all taken.
    sel::Players players{};
    Counts n;
    CHECK(Frame(players, {1, 17, sel::kA, &swim3, 0b001u}, n) == sel::SelectStep::kOpened);
    CHECK(players[1].open && players[1].cursor == 1 && n.opened == 1);
    sel::Players players_full{};
    Counts n_full;
    CHECK(Frame(players_full, {1, 17, sel::kA, &swim2, 0b011u}, n_full) == sel::SelectStep::kConsumed);
    CHECK(!players_full[1].open && n_full.opened == 0 && n_full.original == 0);
    // DOA2U outfit ignores taken_rows (mirror_variants == false).
    sel::Players players_d2u{};
    Counts n_d2u;
    CHECK(Frame(players_d2u, {1, 18, sel::kA, &doa2u3, 0b001u}, n_d2u) == sel::SelectStep::kOpened);
    CHECK(players_d2u[1].open && players_d2u[1].cursor == 0);

    // OnOpenList skips taken rows, stays put when only 1 row left, and auto-bumps if opponent grabs hovered row.
    const auto ListTaken = [](sel::Player& p, int step, uint32_t pressed, const Dims* d, uint32_t taken, Events& ev) {
      return sel::OnOpenList(
          p, step, pressed, d, [&](uint32_t id) { ev.push_back({'s', int(id), p.cursor, p.open}); },
          [&] {
            const std::optional<int> v = sel::PreviewSubstitute(sel::kPreviewLookup, &p, 12, 17, d);
            ev.push_back({'p', v ? *v : -1, p.cursor, p.open});
          },
          [&](int variant) { ev.push_back({'c', variant, p.cursor, p.open}); }, taken);
    };
    Events ev;
    CHECK(ListTaken(players[1], +1, 0, &swim3, 0b001u, ev) == sel::ListStep::kMoved && players[1].cursor == 2);
    CHECK(ListTaken(players[1], +1, 0, &swim3, 0b001u, ev) == sel::ListStep::kMoved && players[1].cursor == 1);
    CHECK(ListTaken(players[1], -1, 0, &swim3, 0b001u, ev) == sel::ListStep::kMoved && players[1].cursor == 2);
    // Only 1 untaken row (2-colour swimsuit with row 0 taken): step is a no-op, A commits row 1.
    sel::Player p2{true, 1, 0, 17};
    Events ev2;
    CHECK(ListTaken(p2, +1, 0, &swim2, 0b001u, ev2) == sel::ListStep::kNothing && p2.cursor == 1 && ev2.empty());
    CHECK(ListTaken(p2, 0, sel::kA, &swim2, 0b001u, ev2) == sel::ListStep::kCommitted);
    CHECK(ev2 == (Events{{'c', 1, 1, true}, {'s', 60, 1, true}}));
    // Simultaneous open on row 0, opponent commits row 0 on the exact frame we press A -> auto-bump to row 1, no commit!
    sel::Player p_race{true, 0, 0, 17};
    Events ev_race;
    CHECK(ListTaken(p_race, 0, sel::kA, &swim3, 0b001u, ev_race) == sel::ListStep::kMoved);
    CHECK(p_race.open && p_race.cursor == 1 && ev_race == (Events{{'p', 1, 1, true}}));
    // Next frame A confirms row 1!
    Events ev_race2;
    CHECK(ListTaken(p_race, 0, sel::kA, &swim3, 0b001u, ev_race2) == sel::ListStep::kCommitted);
    CHECK(ev_race2 == (Events{{'c', 1, 1, true}, {'s', 60, 1, true}}));
    // Opponent takes the last remaining row mid-open -> cleanly closes list.
    sel::Player p_exhaust{true, 1, 0, 17};
    Events ev_ex;
    CHECK(ListTaken(p_exhaust, 0, 0, &swim2, 0b011u, ev_ex) == sel::ListStep::kClosed);
    CHECK(!p_exhaust.open && ev_ex == (Events{{'s', 5, 1, false}, {'p', -1, 1, false}}));
    // DOA2U outfit ignores taken_rows in OnOpenList too.
    sel::Player p_d2u_open{true, 0, 0, 17};
    Events ev_d2u;
    CHECK(ListTaken(p_d2u_open, 0, sel::kA, &doa2u3, 0b001u, ev_d2u) == sel::ListStep::kCommitted);
    CHECK(ev_d2u == (Events{{'c', 0, 0, true}, {'s', 60, 0, true}}));
    // PreviewSubstitute: hovering a mirror_variants swimsuit with row 0 taken previews row 1;
    // already-committed player keeps their committed variant; DOA2U ignores taken_rows.
    sel::Player p_hover{};
    CHECK(sel::PreviewSubstitute(sel::kPreviewLookup, &p_hover, 12, 17, &swim3, 0b001u) == std::optional<int>(1));
    CHECK(sel::PreviewSubstitute(sel::kPreviewLookup, &p_hover, 12, 17, &swim3, 0b011u) == std::optional<int>(2));
    CHECK(sel::PreviewSubstitute(sel::kPreviewLookup, &p_hover, 12, 17, &swim3, 0u) == std::nullopt);
    CHECK(sel::PreviewSubstitute(sel::kPreviewLookup, &p_hover, 12, 17, &doa2u3, 0b001u) == std::nullopt);
    sel::Player p_comm{false, 0, 0, 0, 12, 17, 0};
    CHECK(sel::PreviewSubstitute(sel::kPreviewLookup, &p_comm, 12, 17, &swim3, 0b001u) == std::optional<int>(0));
  }
  if (g_failures == 0) {
    std::printf("PASSED: %d checks, 0 failures\n", g_checks);
    return 0;
  }
  std::printf("FAILED: %d checks, %d failures\n", g_checks, g_failures);
  return 1;
}

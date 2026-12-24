// DOA4's costume tables, extended with imported suits (spec section 3.3). Byte access through
// GuestBytes, so host tests run on the image's real tables (read from your own image by tests/host/doa4_test_image.h).
//
// Per charId c:
//   max[c]   u8   0x82C34888 + c       costumes (caps the save's unlock count)
//   len[c]   u8   0x82C348A4 + c       list length (the sum of the variant counts)
//   list[c]  be32 0x82C348C0 + 4c  ->  u8 model index per (costume, variant), costume-major
//   var[c]   be32 0x82C34928 + 4c  ->  u8 variants per costume
//   records  be32 0x82C5E738 + 8c + 4 -> {be16 body tpr, body cat, part tpr, part cat} per model;
//            no count: a block runs to the next character's block (sub_823FE150 reads
//            records[model] unchecked)
//   split    {be32 tpr, be32 cat} 0x82C5E800 + 8c: the body's share of the per-player 20 MiB /
//            4 MiB; 0/0 = the whole budget (no head part)
//   files    {u8 archive, u8 0, be16 entry} 0x82C3B2E8 + 4 * file (1640 files);
//            archive 3 = chrone.afs, 4 = chrtwo.afs, 5 = chrthree.afs; files 1640 and up: the second table,
//            doa4_file_rows.h
// The lookup sub_82526B78(c, costume, variant) = list[c][sum(var[c][0..costume)) + variant].

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "doa4_costume_lists.h"
#include "doa4_file_rows.h"
#include "doa4_guest.h"
#include "doa4_suits_manifest.h"

namespace doa4::costumes {

inline constexpr uint32_t kMaxTable = costume_lists::kMax;
inline constexpr uint32_t kLenTable = costume_lists::kLength;
inline constexpr uint32_t kListTable = costume_lists::kList;
inline constexpr uint32_t kVarTable = costume_lists::kVariants;
inline constexpr uint32_t kModelTable = 0x82C5E738;
inline constexpr uint32_t kSplitTable = 0x82C5E800;
inline constexpr uint32_t kFileTable = 0x82C3B2E8;
inline constexpr uint32_t kCharCount = 25;
inline constexpr uint32_t kFileCount = 1640;
inline constexpr uint64_t kWholeTpr = 0x1400000;  // per player
inline constexpr uint64_t kWholeCat = 0x400000;
// The XEX image's sections. RecordCount reads a record block only inside them (one Apply moved lies outside: no count); a
// list pointer is a table when inside them, or outside the XEX heap (a box's or Apply's block): IsCostumeTable.
inline constexpr uint32_t kImageStart = 0x82000000;
inline constexpr uint32_t kImageEnd = 0x83000000;
// At most 255 costumes per character (doa4_costume_lists.h; 17 up to 0.3.8, the threshold readers' table, now clamped by
// their hooks). A costume number at or above max makes the lookup read variant bytes past the array, so the list and
// variant copies are 256 bytes with zeros after the data (a u8 costume number cannot reach past).
inline constexpr uint32_t kMaxCostumesLimit = costume_lists::kCostumeLimit;
inline constexpr uint32_t kTableBlock = costume_lists::kFullBlock;
// The file table these comments name is the retail one file_rows reads (ruling C25).
static_assert(kFileTable == file_rows::kRetailTable && kFileCount == file_rows::kRetailCount);

// A set of model indexes 0..255 (a model index is one byte). Words of 4 bytes, so GuardState has
// no tail padding: the host test's "one past her last record" read still lands on the neighbour
// it plants (a std::bitset would align the struct to 8 and put padding there).
class ModelSet {
 public:
  bool contains(uint32_t model) const { return model < 256 && ((words_[model >> 5] >> (model & 31)) & 1u) != 0; }
  void insert(uint32_t model) {
    if (model < 256) words_[model >> 5] |= 1u << (model & 31);
  }
  uint32_t size() const {
    uint32_t n = 0;
    for (uint32_t w : words_) {
      for (; w; w &= w - 1) ++n;
    }
    return n;
  }

 private:
  std::array<uint32_t, 8> words_{};
};

// What the load-request guard compares against. `records`: model records per character (0 =
// unknown, no count rule), taken from the image before any patch, then raised by Apply.
// `empty_slot`: per character, the models whose body .tpr or body .cat is an empty costume slot
// (16 bytes of 0x77) in the archives as the game reads them; filled by suits::MarkEmptySlots,
// empty until then. `records` stays the LAST member (see ModelSet).
struct GuardState {
  std::array<ModelSet, kCharCount> empty_slot{};
  std::array<uint32_t, kCharCount> records{};
};

// Records in character c's block: the distance to the next character's block (pointers inside
// the image only); 0 for the last block and for c >= 25.
uint32_t RecordCount(const GuestBytes& guest, uint32_t character);
// The same, with the last block (Bayman's, charId 24: 3 records end at the model table, census C16) ended at the model
// table's start kModelTable when no other block lies above it. For the library path only (Task 10); the match path, the
// guard and Apply keep RecordCount (ruling C1).
uint32_t RecordCountBounded(const GuestBytes& guest, uint32_t character);
GuardState ReadGuardState(const GuestBytes& guest);

struct FileLoc {
  const char* archive;  // "chrone.afs", "chrtwo.afs", "chrthree.afs" or "avt.afs"
  uint32_t entry;
};
// Where a global file number lives, for the three character archives and avt.afs (archive 0: files 914-1613 are its entries
// 0-699, file = 914 + entry; the colour costumes' files live there); nullopt for every other archive. CheckSuit still takes
// only the character archives for a suit's files. The row is file_rows::RowAddress's for the installed second table: files
// 1640 and up have a place only when that table has their row (never kSafeFile's), and a number above 0xFFFF has none.
std::optional<FileLoc> FileLocation(const GuestBytes& guest, uint32_t file);

// Whether a suit fits this game's tables as they stand: after the Extras boxes, before Apply (a box has already moved her list
// to the heap; after Apply her records have moved too and a second check of her suits would see other records). Empty when it
// fits, else why not. Its body files must be character archive files or an extra swimsuit's pair (doa4_suits_extra.h), which
// needs no row in any file table and an appended record. A named head part must be a pair one of her own records already
// uses, and both part files must be character archive files. When `suit_split_override` is true and the suit belongs to a
// character in kSuitSplitOverrides (Kasumi, Kokoro, Lei Fang, Ayane, Christie, Hitomi) with a split budget, her body .tpr/.cat budget is treated as at
// least her override entry without writing guest memory (used by suits::LoadImport so vanilla mode computes the same
// suits_checksum_ as a normal lobby while leaving kSplitTable retail).
std::string CheckSuit(const GuestBytes& guest, const suits::Suit& suit, bool suit_split_override = false);

// The suits of `suits` that pass CheckSuit, in order: what a session puts in the tables from the picks. It reads only the
// tables, which are equal on both PCs of a session, so both keep the same ones. `refused` (may be null): "<label>: <why>".
std::vector<suits::Suit> Fitting(const GuestBytes& guest, const std::vector<suits::Suit>& suits, std::vector<std::string>* refused);

struct Applied {
  uint8_t character = 0;
  uint32_t model = 0;    // her model index for the suit
  uint32_t costume = 0;  // her costume number for the suit (the lookup's argument)
  std::string label;
  bool replaced = false;  // an Extra that took the list entry of costume `costume` (no costume was added)
  // Its variant count: one list entry of `variants` models, `model` .. model + variants - 1 (a format 2 outfit's U x R
  // records, doa4_library_layout.h TableRows); 1 for a suit, a colour slot and a format 1 library costume.
  uint32_t variants = 1;
  // The key its refusal would be filed under (KeyOf of its Extra; a suit's Label()). Empty in an Applied made by hand: the
  // readers (colour_costumes::AppliedRows) then use the label.
  std::string key;
  // Real online Task 21 (R253): a replacing Extra's list entry as Apply read it before writing the new model there (her
  // tables as they stood at the call: after the Extras boxes, which keep every entry they copy); -1 for every other
  // record (an appended costume had no list entry before Apply). rpo_costume_gate.h RedirectLoad reads it.
  int32_t before = -1;
};
// One model record of an Extra: {body tpr, body cat, part tpr, part cat} file numbers.
struct ExtraRecord {
  uint16_t body_tpr = 0, body_cat = 0, part_tpr = 0xFFFF, part_cat = 0xFFFF;
};
// A costume put in by Apply before the suits: a colour costume (doa4_colour_costumes) or a library costume's row
// (doa4_library_layout.h TableRows). Its record is {body_tpr, body_cat, part_tpr, part_cat}.
struct Extra {
  uint8_t character = 0;
  uint16_t body_tpr = 0, body_cat = 0;  // the record's body pair; its part pair is the two fields below
  int replaces = -1;                    // costume number whose list entry becomes the new model, or -1 to append
  std::string label;
  // A library costume's head part (doa4_library_layout.h TableRows); 0xFFFF, 0xFFFF = no part (a colour slot's record).
  uint16_t part_tpr = 0xFFFF, part_cat = 0xFFFF;
  // "<source>/<label>" for a library row (doa4_library_layout.h TableRows), empty for a colour slot. Apply files a refusal
  // under KeyOf (this, or the label when empty); `label` stays the printed text.
  std::string key;
  // A format 2 outfit's U x R records in variant order (v = row * U + body; record 0 is also the fields above). Empty for
  // every other row: one record from the fields. An appending row only (replaces -1).
  std::vector<ExtraRecord> records;
};
// The key Apply files an Extra's refusal under, and its Applied carries: `key`, or `label` when the key is empty.
std::string KeyOf(const Extra& e);
// Its variant count: records.size(), or 1 when it has none.
uint32_t VariantsOf(const Extra& e);
// Groups swimsuits by (character, design) into multi-variant Extras (first-seen design order per character, then her
// animal suit, Chinese dress and sailor uniform last: picks::ListClassOf; colours sorted ascending c0, c1, ...). A copy of
// another girl's suit (picks::IsRetired) is left out. Each Extra carries label = design, key = "doax2_suits/c<char>/<design>",
// replaces = -1, records = all R {body_tpr, body_cat, part_tpr, part_cat}, and body/part fields mirrored from records[0].
std::vector<Extra> GroupSuitsAsExtras(const std::vector<suits::Suit>& suits);
struct ApplyResult {
  std::vector<Applied> applied;
  // One per character left unpatched, and one per suit refused while her others went in; each names what it refused.
  std::vector<std::string> errors;
  // key -> why, for a suit or extra refused while her others went in: a suit's Label(), an extra's KeyOf.
  std::map<std::string, std::string> refused;
  GuardState guard;
};
// The reason of the first row of `rows` labelled `label` whose key Apply refused, or null when none was: how a reader that
// knows only a label (the app's swimsuit status) asks, so an accepted row with the same label from another source is
// never read as refused.
const std::string* RefusedLabel(const ApplyResult& r, const std::vector<Extra>& rows, const std::string& label);
// Guest memory for the moved tables: a block of `size` bytes, or 0.
using AllocFn = std::function<uint32_t(uint32_t size)>;

// Adds the suits (each already passed CheckSuit) as each character's next costumes, in order:
// fills her own empty records' head parts or appends records to a copy of her record block,
// appends to copies of her list and variant array (one variant each, doa4_costume_lists.h: the
// tables as they stand at this call, so after the Extras boxes), raises len and max.
// Per character, every block is allocated before anything is written: a failed allocation
// leaves her tables as they were. At most kMaxCostumesLimit costumes per character, and at most
// 255 model records (model index 255 means "none" to the loader, sub_823FE870): a suit that would
// pass either is refused by name and her earlier suits stay. The record copy is never freed or
// moved: the loader caches a pointer into it (slot + 32, sub_823FE150).
// Afterwards the app hands her models to TweakPatcher::CarrySuits, so a box toggled later keeps them. The input's order, and
// which suits it holds, are the caller's: the import's offline, the picks in a session (doa4_suits.h).
//
// With `extras` (the colour costumes): per character her extras go first, in input order, then her suits, in ONE record-block
// copy and one list copy (after a block moved, RecordCount gives 0, so a second Apply cannot append to her: everything for
// her goes in this one call). Every extra appends a record {body_tpr, body_cat, part_tpr, part_cat}. An appending extra
// (replaces -1) adds a costume like a suit. A replacing extra writes its model into her list at index sum(var[0..replaces)),
// with max and len unchanged (it adds no costume); it needs 0 <= replaces < max as her tables stand before this call,
// var[replaces] == 1, that index inside her list, and no earlier extra replacing the same costume; else it is refused by name
// (`refused[KeyOf(extra)]`, adding no record) and the others go in. The three limits (list length 255, costumes
// kMaxCostumesLimit, 255 records) count extras and suits together: one past a limit is refused by name ("too many costumes
// (at most N)" for all three) and the ones before it stay. `Applied::replaced` marks a replacing extra.
// An appending extra with `records` (a format 2 outfit, DOA2U Task 4) is ONE costume of V = records.size() variants: V
// records (consecutive models, in variant order), V list entries and one variant byte V. It goes in only if her list length
// + V <= 255, her costumes + 1 <= costume_limit and her records + V <= 255 (each counting what went in before it for her),
// else it is refused whole. Its Applied has the first model and variants V. The errors line names an extra by its label.
// `costume_limit` is the costume maximum's limit; every product call leaves it at kMaxCostumesLimit (host tests pass 17 to
// show the raise changes nothing for a match process's input, ruling C60).
// `bounded_records` (the costume library's lobby path, ruling C64): each character's record count is RecordCountBounded
// instead of RecordCount, so the last block (Bayman's) can take rows. The match path leaves it false.
// `yielding` (DOA2U Task 6, ruling Q6.2; the keys of Layout::YieldingKeys, empty everywhere else): when a character's limit
// binds, her yielding extras give way to her others. Per character, her acceptance first runs over her other extras (list
// order, the rule above), then admits her yielding extras in list order while each still fits beside what it accepted; the
// first that does not fit and every yielding extra of hers after it are refused ("too many costumes (at most N); not added",
// an errors line and a refused entry, as any limit refusal), then the pass above runs over the rest in list order. With no
// yielding extra of hers, her pass is the one above unchanged. Suits never yield (the library's Apply passes none).
ApplyResult Apply(const GuestBytes& guest, const AllocFn& alloc, const std::vector<Extra>& extras,
                  const std::vector<suits::Suit>& suits, uint32_t costume_limit = kMaxCostumesLimit,
                  bool bounded_records = false, const std::set<std::string>& yielding = {});
// The same with no extras (every caller before the colour costumes).
ApplyResult Apply(const GuestBytes& guest, const AllocFn& alloc, const std::vector<suits::Suit>& suits);

// ---- Head-part splits (DOA2U Task 5; R2 Q3). The loader sub_823FE150 loads a record WITH a head part (a part to load now)
// with the body's limits {tpr, cat} = kSplitTable[c] and the part at buffer + split with the rest of the per-player budget
// (kWholeTpr - tpr, kWholeCat - cat); a record without a part gets the whole budget. {0, 0} gives no part any room.
struct Split {
  uint32_t tpr = 0, cat = 0;
};
using Splits = std::array<Split, kCharCount>;
inline constexpr uint32_t kJannLeeCharacter = 2;
inline constexpr uint32_t kRyuCharacter = 4;
inline constexpr uint32_t kLeonCharacter = 8;
// Leon's split, written at start-up when the library lists a Leon outfit with a `part` row (R2 Q3 [P]: retail Leon's largest
// body tpr 0xFA2800 and cat 0xE8D10 fit; his retail records have no part and keep the whole budget).
inline constexpr Split kLeonSplit{0x1000000, 0x200000};
// Fallback prop-sidecar split for characters whose retail kSplitTable entry is {0, 0} (Ryu): 18 MiB body / 2 MiB part
// (fits DOA2U/DOA3 bodies < 3 MiB while leaving 2 MiB for the ~1 MiB virtual nunchuck part-1 .tpr). Characters with an
// existing non-zero retail split (Jann Lee, whose retail janAA.tpr is 0x323800 bytes) keep their retail split untouched.
inline constexpr Split kPropPartSplit{0x1200000, 0x200000};
struct SuitSplitEntry {
  uint32_t character = 0;
  Split split{};
};
inline constexpr uint32_t kKasumiCharacter = 5;
inline constexpr uint32_t kKokoroCharacter = 10;
inline constexpr uint32_t kLeifangCharacter = 12;
inline constexpr uint32_t kAyaneCharacter = 13;
inline constexpr uint32_t kLisaCharacter = 15;
inline constexpr uint32_t kChristieCharacter = 20;
inline constexpr uint32_t kHitomiCharacter = 21;
// Per-girl swimsuit body/head split overrides (X041 Kasumi; X044 Wave 1 Ayane & Lei Fang; Wave 2 Kasumi & Christie;
// X046 Kokoro, whose crop top and skirt vco_cs_j is 0xCE0000 with its arm ribbons moving):
//   Kasumi   (5):  retail 0xA00000 -> 0xE00000 (room left 0x600000 >= max retail head kasDA.tpr 0x4E8000 = 5144576 B)
//   Kokoro   (10): retail 0xCB0000 -> 0xD00000 (room left 0x700000 >= max retail head hakAA.tpr 0x6FA800 = 7317504 B)
//   LeiFang  (12): retail 0xC00000 -> 0xE00000 (room left 0x600000 >= max retail head leiDA.tpr 0x401800 = 4200448 B)
//   Ayane    (13): retail 0x900000 -> 0xE00000 (room left 0x600000 >= max retail head ayaAA.tpr 0x248800 = 2394112 B)
//   Christie (20): retail 0xC40000 -> 0xE00000 (room left 0x600000 >= max retail head criAA.tpr 0x322800 = 3287040 B)
//   Hitomi   (21): retail 0xC00000 -> 0xE00000 (room left 0x600000 >= max retail head korAA.tpr 0x316000 = 3235840 B)
// Ayane and Hitomi carry the maple Chinese dress (colour 4 of vks_on_p / vle_on_i, up to 0xD7B000). Lisa (15) keeps
// 0xC00000: her retail heads lisCA / lisFA are 0x7AF000, so hers cannot pass 0xC51000 (SuitFix::pack_large_rgba).
inline constexpr Split kKasumiSplit{0xE00000, 0x200000};
inline constexpr Split kKokoroSplit{0xD00000, 0x300000};
inline constexpr Split kLeifangSplit{0xE00000, 0x200000};
inline constexpr Split kAyaneSplit{0xE00000, 0x200000};
inline constexpr Split kChristieSplit{0xE00000, 0x200000};
inline constexpr Split kHitomiSplit{0xE00000, 0x200000};
inline constexpr SuitSplitEntry kSuitSplitOverrides[] = {
    {kKasumiCharacter, kKasumiSplit},
    {kKokoroCharacter, kKokoroSplit},
    {kLeifangCharacter, kLeifangSplit},
    {kAyaneCharacter, kAyaneSplit},
    {kChristieCharacter, kChristieSplit},
    {kHitomiCharacter, kHitomiSplit},
};
constexpr const Split* SuitSplitOverrideFor(uint32_t character) {
  for (const SuitSplitEntry& e : kSuitSplitOverrides) {
    if (e.character == character) return &e.split;
  }
  return nullptr;
}
constexpr bool ShouldWriteSuitSplits(bool session, bool vanilla, bool session_has_suits) {
  return (!session && !vanilla) || session_has_suits;
}
void WriteSuitSplits(const GuestBytes& guest);  // writes every entry in kSuitSplitOverrides at kSplitTable + 8 * char
constexpr bool ShouldWriteKasumiSplit(bool session, bool vanilla, bool session_has_suits) {
  return ShouldWriteSuitSplits(session, vanilla, session_has_suits);
}
void WriteKasumiSplit(const GuestBytes& guest);  // writes kKasumiSplit at kSplitTable + 8 * kKasumiCharacter
// The 25 pairs as the table holds them now.
Splits ReadSplits(const GuestBytes& guest);

// One library costume or outfit as the split check reads it: every record it puts in the tables is one of its bodies with,
// or without, one of its head parts.
struct SplitFile {
  std::string name;
  uint64_t size = 0;
};
struct SplitFiles {
  SplitFile tpr, cat;
};
struct SplitRecord {
  std::string key;  // "<source>/<label>" (Extra::key): the refused map's key
  uint8_t character = 0;
  std::vector<SplitFiles> bodies;
  std::vector<SplitFiles> parts;  // its own head parts (format 1 `own`, format 2 `part` rows), with their sizes
  bool retail_part = false;       // a record carries a retail head part: it has no sizes here, only the body is checked
  bool without_part = false;      // a record carries no head part (`none`, retail on an empty list, format 1 head 0 there)
  bool outfit_part = false;       // a format 2 outfit with a `part` row: asks for Leon's split (kLeonSplit) when he is 8
};
// key -> why for each record that would overrun the loader's buffers with `splits` (checked in this order, the first
// failure naming it; a record with a part is one with `parts` or `retail_part`):
//   with a part on a character whose split is {0, 0}:  "character <c> has no room for a head part"
//   with a part, a body over the split:                "body tpr <name> is <size> bytes, over the split <tpr> (a head
//                                                       part takes the rest)", the same with "body cat"
//   an own part over the rest of the budget:           "head part tpr <name> is <size> bytes, over the room left <rest>",
//                                                       the same with "head part cat" (rest = kWhole* - split)
//   without a part, a body over the whole budget:      "body tpr <name> is <size> bytes, over the whole budget 0x1400000",
//                                                       the same with "body cat" and 0x400000
// Sizes as 0x and upper-case hex digits (0xA00001). A record whose character is 25 or more is skipped (Load refuses it
// first). No guest: the caller reads the splits after its writes.
std::map<std::string, std::string> CheckSplits(const Splits& splits, const std::vector<SplitRecord>& records);
// The start-up step before the library's Apply, in its process gate: writes kLeonSplit at kSplitTable + 8 * 8 (byte writes,
// as Apply's) when some record of character 8 has `outfit_part`, then reads the 25 pairs back and returns CheckSplits.
// Nothing is written otherwise.
std::map<std::string, std::string> WriteSplitsAndCheck(const GuestBytes& guest, const std::vector<SplitRecord>& records);
// Apply over the extras whose KeyOf is not in `refused`, with `refused` added to the result's refused map (an extra refused
// before Apply, by WriteSplitsAndCheck, prints through the same refusal lines; its key wins over none of Apply's own).
// `yielding` as Apply's.
ApplyResult ApplyExcept(const GuestBytes& guest, const AllocFn& alloc, const std::vector<Extra>& extras,
                        const std::map<std::string, std::string>& refused, uint32_t costume_limit = kMaxCostumesLimit,
                        bool bounded_records = false, const std::set<std::string>& yielding = {});

// Every byte of the costume tables as the game reads them, in a fixed order: per character her maximum, length, the list and
// variant pointers and what they point at, her record pointer and her `state.records[c]` records. The session logs its digest,
// so two peers' logs compare the moved blocks too, which the frame-0 .data dump does not reach.
std::vector<uint8_t> TableBytes(const GuestBytes& guest, const GuardState& state);

// How many costumes the select screen offers one girl. The save's count is one number per girl and the suits come after
// all her costumes, so a girl with suits is offered all of them (`list_length`: her costume maximum, which includes the
// suits) whatever the save's count says, and a girl without suits keeps the count: her other girls' suits do not change
// it. Never below the count (a count above the maximum is not lowered here).
uint8_t VisibleCount(uint8_t save_count, uint8_t list_length, bool has_suits);

// The select screen's per-player copy of the save's counts: u8[25] per player (row = base + 25 * player), indexed by
// charId. Written by exactly two guest functions: sub_82525E80 fills one player's row
// from the loaded profile when the screen starts, and sub_82523C18 refills every row from the screen's snapshot of the
// save. Read by the cursor sub_825265E0, the list drawer sub_82528190 and the random costume sub_82523120.
inline constexpr uint32_t kCountCopy = 0x83103000;
inline constexpr uint32_t kCountCopyRow = kCharCount;
inline constexpr uint32_t kCountCopyPlayers = 4;

// How many suits each character has in the tables (from Apply's result); 0 for a girl without. Only APPENDED costumes count
// (`replaced` false: suits and appending extras), so the save's own maximum (unlocks::SetSuitCostumes) stays retail: Alpha
// with red replacing COS. 2 and blue and lilac appended has maximum 4 and count 2.
using SuitCounts = std::array<uint8_t, kCharCount>;
SuitCounts CountSuits(const std::vector<Applied>& applied);

// Each character's APPENDED models (`replaced` false: suits and appending extras), in Apply's order: what the app hands
// TweakPatcher::CarrySuits, so a costume box toggled later keeps them. A replacing extra adds no costume, so it is left out
// (CarrySuits requires her costume count = her box's state + the models it is given). A character with none has no entry.
// The same rule as CountSuits: each list's size is her count there.
std::map<uint32_t, std::vector<uint8_t>> AppendedModels(const std::vector<Applied>& applied);
// The variant count of each of AppendedModels' costumes, in the same order (Applied::variants): with AppendedModels, the
// (first model, variant count) pairs CarrySuits takes.
std::map<uint32_t, std::vector<uint8_t>> AppendedVariants(const std::vector<Applied>& applied);

// One girl's copy raised to what VisibleCount offers.
struct Raised {
  uint8_t character = 0;
  uint8_t save = 0;   // the copy's count before (the save's, as the game filled it)
  uint8_t shows = 0;  // after
  uint8_t of = 0;     // her costume maximum
};
// Raises one player's row (`row` = the row's address) for every girl with suits; returns the girls it changed.
// Writes only the copy, never the save. A count of 0 is a place the game did not fill (a player not in the match, a
// charId outside the table; a save's count is 2 or more) and stays 0.
std::vector<Raised> RaiseCountRow(const GuestBytes& guest, uint32_t row, const SuitCounts& suits);

// Which rule of the load-request guard a request (character, model) meets, first match wins:
//  - model 255 and any character that is not one of the 25: none (255 means "none" to the loader,
//    sub_823FE870, which then loads nothing);
//  - kPastRecords: her record count is known and the model is at or past it (the loader reads
//    records[model] unchecked, so it would load another character's files);
//  - kEmptySlot: the model is marked in `empty_slot` (its body .tpr or .cat is an empty costume
//    slot: a suit that is not imported here, asked for by an old replay or a peer);
//  - kNone.
enum class GuardRule { kNone, kPastRecords, kEmptySlot };
GuardRule RuleFor(const GuardState& state, uint32_t character, uint32_t model);

// The model a load request for (character, model) should use: `model` under kNone, else
// `first_listed` (her first costume's model).
uint32_t GuardModel(const GuardState& state, uint32_t character, uint32_t model, uint32_t first_listed);

// The hook's whole decision for sub_823FE870(slot r3, character r4, model r5), on guest bytes so a
// host test can drive it: r4 and r5 are masked to a byte, the rule is looked up, and only when one
// fires her first listed model is read from the list table (list[c][0]); `use` is the model to
// load. With no state installed (`state` null) nothing is changed.
struct LoadDecision {
  uint32_t character = 0;  // r4 & 0xFF
  uint32_t asked = 0;      // r5 & 0xFF
  uint32_t use = 0;        // the model to load
  GuardRule rule = GuardRule::kNone;
};
LoadDecision DecideLoad(const GuardState* state, const GuestBytes& guest, uint32_t r4, uint32_t r5);

// The game's load slots: 4 rows of 44 bytes from kLoadSlots. +0 status (255 idle), +3 character and +4 model being loaded or asked for, +5 and +6
// the same once loaded. The game compares these with what it wants (sub_823FE9D0, from the fight's plan sub_823E4748 among others), so in a mixed
// session they must read the same on both PCs: a redirect written into them makes a tag to that fighter miss on the PC without the suit, and
// refuses the tag there alone. So in a mixed session the request keeps
// the model it was asked for, and only the loader's tick sub_823FE150, which turns the row's model into a record of files, reads the other one.
inline constexpr uint32_t kLoadSlots = 0x830ADBEC;
inline constexpr uint32_t kLoadSlotBytes = 44;
inline constexpr uint32_t kLoadSlotCount = 4;  // sub_823FE150 is called for slots 0 to 3 (sub_823FBE18); the table past them is other data

// What the request hook passes to sub_823FE870 as the model: `use`, except an empty slot in a mixed session, which keeps `asked`.
uint32_t RequestModel(const LoadDecision& d, bool mixed);

// Around one call of sub_823FE150(slot): only in a mixed session, while the row is loading a model that is an empty slot here, the row's +4 reads
// the model whose files this PC has; afterwards it reads what was asked again, and so does +6 when it holds the files' model for this fighter
// (+5 equal to the character, +6 equal to `file`). That test cannot tell a +6 the tick wrote from one it left: a cached row (C, F) asked again for
// the suit S takes the tick's "same files" shortcut (sub_823FE150, loc_823FE240: +0 becomes 11, +5 and +6 untouched), and End then writes S into
// +6 although the tick did not. That is safe and pinned by the test (costumes_host_test.cpp, TestMixedSlotKey): the matcher sub_823FE9D0 reads
// +5/+6 only while +0 is 255, and the next tick (status 11, loc_823FE83C) copies +3/+4 into +5/+6 and goes idle, where End puts +4 and +6 back
// to S whatever the swap left, so both PCs' idle rows end (C, S). Every other session, a slot of kLoadSlotCount or more, and every other row:
// nothing is touched; `mixed` is the caller's session test, so the guard is in here and is tested here. The hook is on the main thread; in a
// session the workers run beside it only after mode 3's 2 s wait gives up (np_det_workers.cpp), and in mode 4 (lanes) never.
struct LoaderTick {
  bool swapped = false;
  uint8_t character = 0, asked = 0, file = 0;
};
LoaderTick BeginLoaderTick(const GuardState* state, const GuestBytes& guest, uint32_t slot, bool mixed);
void EndLoaderTick(const LoaderTick& tick, const GuestBytes& guest, uint32_t slot);

// The bound body model of each slot (be32, 0 while unloaded): the per-frame owner setup sub_8234F030 returns early while it is 0 (loc_8234F110).
inline constexpr uint32_t kLoadSlotBodies = 0x830B5340;
// row + 32: the record the slot loaded last. Read by state 0 of sub_823FE150 alone; written by that state and, as 0, by the slot
// release sub_823FEC28 and the row reset sub_823FEB30.
inline constexpr uint32_t kLoadSlotPrevious = 32;

// Before one call of sub_823FE150(slot), after BeginLoaderTick: makes a part-only reload of a bound slot a full reload. The tick's state 0
// (loc_823FE240) reloads only the part when the new record's two body ids equal the previous record's (row + 32) and its part ids differ.
// It then frees the part and clears its model word while the body stays bound, so the owner setup keeps running and copies 0 into the
// part-1 holder under live chain records (the DOA2U hair-row crash, 2026-11-27: sub_8233B068 and others read it with no test). A full
// reload clears the body word too, which stops the owner setup until the load's end binds both again: the path every costume move takes.
// The load's end is then told "body and part" (row + 24 = 3) where it would have been told "part" (2), as on a costume move.
// True, and row + 32 written 0 (what the slot release writes; state 0 reads it once and then stores the new record there), only when ALL
// hold: slot < kLoadSlotCount; status row + 0 is 0; row + 32 is not 0; the new record (kModelTable + 4 + 8 * character, + 8 * model, as
// state 0 computes it) is not 0; the body ids are equal; the new record has a part (not both 0xFFFF); the part ids differ; the slot's
// body is bound. Otherwise nothing is written. Not gated on a session or on installed outfits: the condition is the cause itself.
bool ForceFullReload(const GuestBytes& guest, uint32_t slot);

// Guard for sub_823FE150(slot): returns false if running the loader tick would index past the 25-entry
// character table (charId >= kCharCount && charId != 0xFE) or dereference a NULL/OOB psVar20 in state 0
// (including charId == 0xFE in state 0). Idle slots (status == 0xFF) always return true.
inline bool LoaderSlotSafe(const GuestBytes& guest, uint32_t slot) {
  if (slot >= kLoadSlotCount) return false;
  const uint32_t row = kLoadSlots + slot * kLoadSlotBytes;
  const uint8_t status = guest.Read(row + 0);
  if (status == 0xFFu) return true;
  const uint8_t char_id = guest.Read(row + 3);
  if (char_id == 0xFEu) return status != 0u;
  if (char_id >= kCharCount) return false;
  if (status == 0u && guest.ReadBe32(kModelTable + 8u * char_id + 4u) == 0u) return false;
  return true;
}

}  // namespace doa4::costumes

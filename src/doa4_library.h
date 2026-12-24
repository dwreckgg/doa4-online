// The costume library: costumes, their identities, a character's retail head parts, the library manifest's parser
// (format 1 costumes; format 2 DOA2U outfits, parts and packages), the legacy swimsuit manifest's mapping, and Load,
// which reads and checks every costume source under a user-data folder.
//
// Identity (plan rule D5): SHA-1 over
//   the ASCII text "doa4-costume 1", one LF (0x0A),
//   one byte character, one byte head (kOwnHead = 255 for the costume's own head, else an index into RetailHeads),
//   then the 20 raw SHA-1 bytes of each PRESENT file, in the order body tpr, body cat, part tpr, part cat.
// Names, sizes, label and source are not part of it, so a renamed or re-labelled costume keeps its identity.

#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "doa4_afs_overlay.h"
#include "doa4_guest.h"
#include "doa4_suits_manifest.h"

namespace doa4::library {

inline constexpr uint8_t kOwnHead = 255;

struct File {
  std::string name;
  uint64_t size = 0;
  std::string sha1;  // 40 lower-case hex digits
};

struct Costume {
  uint8_t character = 0;
  uint8_t head = kOwnHead;  // kOwnHead, or an index into RetailHeads(character)
  std::string label, source;  // logs only
  File body_tpr;
  std::optional<File> body_cat;            // absent only for a colour slot (its record keeps a retail cat)
  std::optional<File> part_tpr, part_cat;  // present exactly when head == kOwnHead
  std::array<uint8_t, 20> identity{};
};

// D5. Reads only character, head and the present files' sha1. A sha1 that is not 40 lower-case hex digits is outside the
// contract (the library file's parser refuses it first); for one, the result is all zero bytes.
std::array<uint8_t, 20> Identity(const Costume& c);

using HeadPair = std::pair<uint16_t, uint16_t>;  // (part tpr, part cat) file numbers

// The distinct head part pairs of `character`'s retail records, in record order. Read from the image before any patch.
// Records m = 0 .. costumes::RecordCount(guest, character) - 1 of her block; a record whose pair is (0xFFFF, 0xFFFF) is
// skipped, and so is one whose body tpr `is_placeholder` (plan amendment C17); each remaining pair is listed once, at its
// first remaining record. is_placeholder(file): true when global file number `file`'s entry in the RETAIL archive (as on
// disk, never through an overlay) is an empty costume slot (16 bytes of 0x77). The caller binds it; an empty function
// counts every record.
std::vector<HeadPair> RetailHeads(const GuestBytes& guest, uint32_t character,
                                  const std::function<bool(uint32_t file)>& is_placeholder);

// A costume that passed every check, with its files held open (on Windows without write sharing, so they cannot change
// while the Loaded lives). part_tpr and part_cat are null unless the costume has its own head.
struct Checked {
  Costume costume;
  std::shared_ptr<const afs::Source> body_tpr, body_cat, part_tpr, part_cat;
};

// ---- Manifest format 2 (DOA2U outfits; docs/COSTUME_LIBRARY.md "Format 2"). Every file is a `file` line's File.
inline constexpr int kMaxUnderwear = 4;  // U: underwear bodies of one outfit (buttons A, X, Y, Start)
inline constexpr int kMaxRows = 16;      // R: entries of one outfit's parts list
inline constexpr int kLeon = 8;          // the character whose `none` row is NO_GLASSES

struct FilePair {
  File tpr, cat;
};

// One model's DOA2U runtime files (a `package` line), roles sorted by role name (byte order). roles is empty when no
// `package` line names the model.
struct PackageRef {
  File model;  // the model's tpr
  std::vector<std::pair<std::string, File>> roles;
};

// A `part` (or `whole`) line: a head part or whole-model variant of one character, shared by every outfit of its source that names it.
struct Part {
  int character = 0;
  std::string id;
  FilePair files;
  std::string row_name;  // 1-24 of A-Z 0-9 _ ('_' is drawn as a space)
  PackageRef package;    // model = files.tpr
  bool whole = false;    // true for `whole` lines: row supplies a full body+head model with no separate part
};

// One entry of an outfit's parts list (one row of its second list).
struct PartRef {
  enum class Kind : uint8_t { kPart, kNone, kRetail, kWhole };
  Kind kind = Kind::kNone;
  std::string id;        // kPart/kWhole: the part's id; else empty
  uint8_t retail = 0;    // kRetail: n of retail:<n>, an index into RetailHeads(character) as format 1's head
  FilePair files;        // kPart/kWhole: the part's files; else empty
  std::string row_name;  // kPart/kWhole: the part's; kNone: NO_GLASSES for kLeon, else ORIGINAL; kRetail: empty (Task 8)
};

struct Outfit {
  int character = 0;
  std::string label;
  int underwear = 0;                 // U, 1 to kMaxUnderwear
  std::vector<PartRef> parts;        // R = parts.size(), 1 to kMaxRows, in row order
  std::vector<FilePair> bodies;      // U, in underwear order (A, X, Y, Start); `body default` gives body 0's pair (or R when colour_rows)
  std::vector<PackageRef> packages;  // one per model: each body in body order, then each kPart row in row order
  std::string source;                // set by Load (logs only)
  std::array<uint8_t, 20> identity{};  // set by Load
  bool colour_rows = false;          // true for design-grouped doax2_suits: underwear = 1, bodies[r] pairs with parts[r]
};

// The records of an outfit: variant v = row * U + body (R2 Q1), v in [0, U * R).
struct RecordLook {
  int body = 0;
  int row = 0;
};
int RecordOf(const Outfit& o, int body, int row);
RecordLook LookOf(const Outfit& o, int v);

// SHA-1 over the text below (ASCII, each line ending in one LF, numbers in decimal without leading zeros, sha1 as the
// file's 40 lower-case hex digits). Reads only character, U, colour_rows, the bodies, the parts and the packages:
//   doa4-outfit-2
//   [colour-rows]                                      emitted iff o.colour_rows is true
//   character <c>
//   underwear <U>
//   rows <R>
//   body <tpr sha1> <cat sha1>                         bodies.size() lines, body order
//   row <tpr sha1> <cat sha1> | row none | row retail:<n>   R lines, row order
//   package <role>=<sha1> ... | package -              one per model, in `packages` order, roles sorted by role name
// All zero bytes when a sha1 is not 40 lower-case hex digits (outside the parser's contract).
std::array<uint8_t, 20> Identity(const Outfit& o);

// A format 2 outfit that passed every check, its files held open: one pair per body, one per row (null for none and
// retail rows), and every package role file. A file named twice is the same held source.
struct HeldPair {
  std::shared_ptr<const afs::Source> tpr, cat;
};
struct CheckedOutfit {
  Outfit outfit;  // source and identity set
  std::vector<HeldPair> bodies, parts;
  std::vector<std::shared_ptr<const afs::Source>> package_files;  // in packages order, roles in their order
};

struct Loaded {
  std::vector<Checked> costumes;     // D3's source order, then each source's manifest order; Order() sorts per character
  std::vector<std::string> skipped;  // "<source>/<label>: <why>" for a costume, "<source>: <why>" for a whole source
  std::vector<CheckedOutfit> outfits;  // format 2 sources, in D3's source order, then manifest order
};

struct ParseResult {
  std::vector<Costume> costumes;  // empty when error is set (nothing partial)
  std::string error;
  std::vector<Part> parts;      // format 2: every `part` line, in line order; empty when error is set
  std::vector<Outfit> outfits;  // format 2: every outfit, in line order (source empty, identity zero); empty on error
};

// D4. The library manifest (manifest.txt of a sub-folder of <user data>/costumes):
//   doa4-costumes 1
//   costume <char 0-24> <head: own|0-254> <label: 1-32 of A-Za-z0-9._-> <tpr file> <size> <sha1> <cat file> <size> <sha1>
//           [<part tpr file> <size> <sha1> <part cat file> <size> <sha1>]
// LF or CRLF, a UTF-8 BOM accepted, blank and '#' lines skipped, numbers decimal, file names suits::SafeFileName, sha1 40
// lower-case hex digits. The part fields are present exactly when head is own. The error is "line N: ..." for a line, or
// "empty manifest". Costumes come back with source empty and identity zero; a size is not bounded here (Load refuses one
// above afs::kEntryLimit - 1 by name). Characters 22 and 23 parse; Load refuses them.
// Format 2 (header "doa4-costumes 2"; the same words, comments, BOM and line ends) fills parts and outfits instead:
//   file <name> <size> <sha1>                                   each name once, before any line that names it
//   part <char> <part-id: a label, not "none"> <tpr> <cat> <row-name: 1-24 of A-Z0-9_>   before the outfits naming it
//   outfit <char> <label> <U: 1-4> <parts: 1-16 of part-id|none|retail:<0-254>, comma-separated>
//   body <tpr> <cat> | body default                             exactly U, right after their outfit
//   package <model tpr> <role>=<file> ...                       roles surface (required), arm-roll, chains,
//                                                               head-chains, grids, accessories, materials, eyes, neck,
//                                                               each once; one package per model, the model being the tpr
//                                                               of a body or part line of the text
// Any error skips the whole text ("line N: ..."; docs/COSTUME_LIBRARY.md quotes every one). Outfits come back with source
// empty and identity zero, retail rows unchecked against her head parts (Load checks them).
ParseResult ParseLibraryManifest(std::string_view text);

// A doax2-suits 1 manifest as library costumes: character, label = suit.Label(), source "doax2_suits", body tpr and cat =
// the suit's files, no part files. File numbers and own:N are ignored. head = the index of (part tpr, part cat) in
// heads(character); a suit with no part (kNoPart) gets head 0, accepted only when her list is empty (Tina). The first suit
// that cannot be mapped makes the error "<label>: not one of her head parts" or "<label>: names no head part, but she has
// K", with no costumes (Load maps suit by suit, so one refused suit leaves the others).
ParseResult FromSuitsManifest(const suits::Manifest& m, const std::function<std::vector<HeadPair>(uint32_t)>& heads);

// True iff `source` is the legacy DOAX2 swimsuits folder ("doax2_suits", exact byte compare).
bool IsDoax2SuitsSource(std::string_view source);

// Per-(character, design) Extra::key for a grouped DOAX2 swimsuit: "doax2_suits/c<character>/<design>".
std::string Doax2GroupKey(uint8_t character, std::string_view design);

// A source folder's name (one path component) as UTF-8 with '?' for each unpaired surrogate and each byte below 0x20 or
// 0x7F; never throws. Load names its sources with it; exposed for the host test.
std::string SourceName(const std::filesystem::path& name);

// D3. Reads the sources under `user_data`: the legacy folder doax2_suits (its doax2-suits 1 manifest) first, then each
// sub-folder of costumes that holds a manifest.txt, in bytewise order of the folder's UTF-8 name. A missing doax2_suits or
// costumes folder (or a plain file by that name) is no source and no skip. Checks each costume in this order, the first
// failure naming it: character (22 and 23 take none), head (an index below the size of heads(character), or 0 when that
// list is empty), each file's manifest size (below afs::kEntryLimit), then each file in the order body tpr, body cat, part
// tpr, part cat: suits::OpenChecked, then not shorter than 16 bytes and not an empty slot's bytes (16 of 0x77); then its
// identity (D5), which must not be all zero. Every file of a kept costume stays open in its Checked.
// A format 2 source's outfits go to Loaded::outfits, each refused whole by its first failing check (in order: character,
// retail rows against heads(character), model file sizes, model files as above, package role files by size and SHA-1,
// identity), "<source>/<label>: <why>". Each file of a source is opened and checked once, before its outfits, and that
// one held source serves every outfit naming it (a failed file refuses each outfit naming it, with the same reason).
Loaded Load(const std::filesystem::path& user_data, const std::function<std::vector<HeadPair>(uint32_t)>& heads);

}  // namespace doa4::library

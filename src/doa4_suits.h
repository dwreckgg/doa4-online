// The DOAX2 swimsuit import, read at start (spec sections 3 and 6). <user data>/doax2_suits holds
// manifest.txt and the converted files; LoadImport checks everything before the game sees any of
// it: the manifest, each suit against the game's tables (costumes::CheckSuit), each placeholder
// entry in the game's archives (16 bytes, every one 0x77; an extra suit, doa4_suits_extra.h, has
// none), each file's size and SHA-1. A suit that fails a check is left out with a reason; the
// others load. Checked files stay open without write sharing, so they cannot change under the game.
//
// Order: LoadImport reads the game's tables (through CheckSuit) as they stand, after the Extras boxes, so call it before
// costumes::Apply: Apply moves her record block, and her suits would then be checked against other records.
//
// A session (rules::SuitSession, read from the hand-off before guest code runs). kNone: nothing is read or applied, so two
// players without suits run today's session. kSame and kMixed: the costume tables come from the picks (doa4_suits_picks.h),
// not from a manifest, so both PCs build the same bytes; the overlays come from SessionFiles, the files this PC holds. A model
// whose files this PC lacks stays an empty slot (MarkEmptySlots), and the load guard sends it to the girl's first costume.
// What cannot be equal in kMixed: the guest reads the archives' TOCs through the overlays while it boots, before frame 0, so its
// per-file size tables hold the suits' sizes on a PC with the files and the placeholders' on one without (masking them, in kMixed only, is the mixed sessions' check).

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "doa4_afs_overlay.h"
#include "doa4_suit_pack.h"
#include "doa4_costumes.h"
#include "doa4_guest.h"
#include "doa4_suits_manifest.h"

namespace doa4::suits {

// An empty costume slot in the game's archives (dmy.bin): sixteen bytes, every one 0x77. In the
// real archives 68 of the 69 sixteen-byte entries are that; the 69th, chrone entry 0 (file 204),
// is 00 00 00 01 and zeros, real data, so the size alone does not make a slot empty.
inline constexpr uint64_t kPlaceholderSize = 16;
inline constexpr uint8_t kPlaceholderByte = 0x77;
inline constexpr uint64_t kManifestLimit = 1 << 20;

// The file checks LoadImport uses, shared with the costume library's loader (doa4_library.cpp).
// ReadSmallFile: the whole file into *out; false when it cannot be read or is over `limit` bytes.
bool ReadSmallFile(const std::filesystem::path& path, uint64_t limit, std::string* out);
// HashSource: the SHA-1 of every byte of `source`, as 40 lower-case hex digits; "" when a read fails.
std::string HashSource(const afs::Source& source);
// OpenChecked: f.name from `pack` when one is given and holds it (doa4_suit_pack.h), else
// folder / f.name opened with afs::FileSource::Open (on Windows: shared for reading only), then its size
// and SHA-1 compared with f's. Null and *why set on the first failure: "<name> is missing or in use",
// "<name> is N bytes, the manifest says M", "<name> does not match its checksum".
std::shared_ptr<const afs::Source> OpenChecked(const std::filesystem::path& folder, const SuitFile& f,
                                               std::string* why, const SuitPack* pack = nullptr);
// RunAll: fn(0) .. fn(n - 1), each once, on up to `workers` threads, the caller's own among them (0: one for each processor
// less one, at least 1 and at most 8; 1: the caller's thread alone, in order). It returns when every fn has returned. The
// first exception of an fn comes out of it, after the running ones have ended; the ones not yet started are left out. A thread
// the system refuses is done without.
void RunAll(size_t n, const std::function<void(size_t)>& fn, int workers = 0);
// OpenCheckedAll: OpenChecked for each of `files`, the answers in their order, the work on several threads (RunAll). A full
// import is 3.6 GiB to hash, which takes one thread 5 to 10 seconds, at every start and once for each of its two readers.
struct CheckedFile {
  std::shared_ptr<const afs::Source> source;  // null when the check failed
  std::string why;                            // then the reason, else empty
};
std::vector<CheckedFile> OpenCheckedAll(const std::filesystem::path& folder, const std::vector<SuitFile>& files,
                                        const SuitPack* pack = nullptr);

// What an entry of a game archive is, for a suit that wants to replace it.
enum class Slot {
  kEmpty,      // 16 bytes, every one kPlaceholderByte: an empty costume slot
  kWrongSize,  // not 16 bytes
  kHoldsData,  // 16 bytes that are not all kPlaceholderByte (or cannot be read: not provably empty)
};

// `entry` must be below toc.count. Reads the entry's bytes at its TOC offset, the offset the
// combined archive copies the original entries from. Also the costume library's "is a placeholder" test on the retail
// archives as on disk (ruling C36).
Slot ClassifySlot(const afs::Source& archive, const afs::Toc& toc, uint32_t entry);

struct LoadedSuit {
  Suit suit;
  std::shared_ptr<const afs::Source> tpr;
  std::shared_ptr<const afs::Source> cat;
};

struct ImportStatus {
  bool folder = false;               // the import folder exists
  std::filesystem::path path;
  std::string fingerprint;           // SHA-1 of the canonical manifest text (with file order and converter); empty without one
  std::vector<LoadedSuit> suits;     // passed every check, in manifest order
  std::vector<std::string> skipped;  // "<label>: <why>", one per suit left out
  std::string converter;             // the manifest's converter word, set as soon as the manifest parses; empty without one
  std::string problem;               // why nothing loaded, or empty
  std::string Summary() const;
  void Fail(const std::string& why);  // nothing loads: the problem is set, the suits dropped
};

// An extra suit (its body pair passes extra::IsExtraPair) has no slot in the game's archives: for it no archive is opened and
// no file table row is read, only its files' sizes and SHA-1s are checked. `suit_split_override` is forwarded to
// costumes::CheckSuit so vanilla lobbies accept overridden-girl suits (Kasumi, Kokoro, Lei Fang, Ayane, Christie, Hitomi) up to kSuitSplitOverrides
// without writing guest memory.
ImportStatus LoadImport(const std::filesystem::path& folder, const std::filesystem::path& game_root,
                        const GuestBytes& guest, bool suit_split_override = false);

// The combined archives the loaded suits need, by archive name, over the game folder's archives.
// An empty map and *error when one cannot be built (nothing partial); `error` must not be null.
// The game's archives are opened read-only and stay open for as long as the overlays live. Each
// entry about to be replaced is checked again on that open (still an empty slot: 16 bytes of
// kPlaceholderByte); if the archive changed since LoadImport, the error is
// "<archive> changed since the import was checked (entry E)".
// `extra_block` (this process installs the extra swimsuits' block, extra::BlockOn): chrone.afs always gets an overlay, with
// the block's extra::kFiles entries appended (a loaded extra suit's files at their number - extra::kFirst, the 16 x 0x77
// placeholder for every other) beside its replacements; an opened chrone.afs of another length is the error "chrone.afs has N
// entries, the extra swimsuits need 73". Without the block a loaded extra suit is the error "<label>: an extra swimsuit
// needs the extra block": its number is never looked up (a second file table may be the costume library's).
// `extra`, the parameter (not the extra swimsuits of doa4::suits::extra: the other start-up replacements, by archive name,
// which are the colour costumes' entries, doa4_colour_costumes Replacements, and the extras copies' chrtwo.afs entries,
// doa4_extras_copies Built::chrtwo) joins its archive's replacements without that check (they are real files, not empty
// slots); an archive with only `extra` entries gets an overlay too (avt.afs, chrtwo.afs: the overlay is archive-generic and
// keeps entry 0's offset). An entry named by both a suit and an `extra` builds nothing: "<archive> entry E is both the
// swimsuit <label> (tpr|cat) and another start-up replacement".
std::map<std::string, std::shared_ptr<const afs::Overlay>> BuildOverlays(
    const ImportStatus& status, const std::filesystem::path& game_root, const GuestBytes& guest,
    std::string* error, const std::map<std::string, std::vector<afs::Replacement>>& extra = {}, bool extra_block = false);

// Per archive, per replaced entry: "<label> (tpr)" / "<label> (cat)", for the first-read logs.
std::map<std::string, std::map<uint32_t, std::string>> EntryLabels(const ImportStatus& status,
                                                                   const GuestBytes& guest);

std::vector<Suit> SuitsOf(const ImportStatus& status);

// What the two players compare when connecting (Hello::suits): the SHA-1, in hex, of the suit lines (FormatSuitLine) of the
// suits this PC loaded that are picks, sorted, one after the other. "" when there are none. Two imports are the same when every
// pick either holds has the same numbers and the same files (name, size and SHA-1) in both. So a file changed or missing on one
// PC, which LoadImport leaves out, makes the imports different (the spec: a mixed session). The converter word, the manifest's
// order, comments and suits the picks do not list are not part of it: a session's tables do not read them. Same bytes, whatever
// wrote them.
std::string ImportChecksum(const ImportStatus& status);

// The loaded suits that are picks, in the import's order: the files a session may overlay on this PC.
std::vector<LoadedSuit> SessionFiles(const ImportStatus& status);

// The extra swimsuits this status holds: its suits whose body pair passes extra::IsExtraPair (a number past the game's table
// that is not such a pair is not one). AnyExtraSuit is BlockOn's `extra_suit_loaded` outside a session (a record run, a
// replay: X040 Task 10d); ExtraSuitsHeld is the "<n> of 24 held" of the match process's block line.
size_t ExtraSuitsHeld(const ImportStatus& status);
bool AnyExtraSuit(const ImportStatus& status);

// The load-request guard's empty-slot marks: sets state->empty_slot to every model (below
// state->records[c], at most 256) of every character whose body .tpr or body .cat is an empty
// costume slot (ClassifySlot: 16 bytes of kPlaceholderByte) in the archive AS THE GAME READS IT:
// the combined archive in `overlays` (by archive name) when that archive has one, else the game
// folder's own archive, opened read-only once with its TOC read once. Everything is judged on the
// FINAL tables: each character's model records are read through `guest` now (after
// costumes::Apply these are her appended copy), and `state` should be Apply's guard (its counts
// include the appended models). Earlier marks are cleared first. A body file with no location (not
// in a character archive) or an entry past the archive's end marks nothing. An archive that cannot
// be opened or whose TOC cannot be read marks nothing for its files; the result then names it
// ("chrone.afs: ..."), one note per archive joined with "; ". Returns "" when every archive
// that was needed was read.
std::string MarkEmptySlots(costumes::GuardState* state, const GuestBytes& guest,
                           const std::filesystem::path& game_root,
                           const std::map<std::string, std::shared_ptr<const afs::Overlay>>& overlays);

}  // namespace doa4::suits

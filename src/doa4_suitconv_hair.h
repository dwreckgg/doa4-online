// Suit converter (X040 Task 8): rule H3, Lei Fang's hair shapes (--port-hair-shapes unpacked/chr/00053_vleAA.cat on the 4
// Lei suits, the SuitFix rows with hair_shapes), a port of the frozen snapshot's hair_port.py (rebuild, _map_record, _link,
// doax2_cloths, _chain; snapshot physics_spike/scripts/hair_port.py). The reference body's SPARE_CHUNK (the hair cloths'
// body colliders that --hair-spares carries) is rebuilt from the DOAX2 head's own hair cloths, each record carried through
// the converter's retarget maps. ConvertSuit runs it at Level::kX040 only, inside stage "spares", as the transform of
// catx::WithSpares (convert.py:1905-1925: `with_spares(cloth_blob, ref.cat, report, transform=h3)`), so on the reference's
// spare bytes before the cloth is attached; a refusal fails the suit at stage "spares".
//
// Not ported (report text only): report, lines, descs, dropped, the `desc` strings.
// Numerics (census CENSUS.md rows 1, 13, 18, 20): _jac = chains::Jac (one definition, e = 0.01); np.argmax = num::NpArgmax
// (first index on ties); the capsule's column norms = sqrt(num::NpDotFused); norm(J, axis=0) = sqrt of num::NpSumAxis0 of
// the squares; the sphere radius is rad * mean(norm) (hair_port.py:93, NpMean1D), not chains' mean(rad * norm); every
// float32 write is num::PackF32 (struct.pack's overflow refusal). No CRT math. Pure C++.

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "doa4_suitconv_core.h"

namespace doa4::suitconv::hair {

using Vec3 = core::Vec3;
using RetargetFn = std::function<Vec3(const Vec3&)>;

// The prefix convert.py takes from the --port-hair-shapes path (convert.py:1923, basename.split('_', 1)[1].rsplit('.', 1)[0]
// of "00053_vleAA.cat"): the file is FixDiscEntries()[2], chr 53 (ReadSuitInputs checks the entry).
inline constexpr std::string_view kVleAAPrefix = "vleAA";

// rebuild's context: maps[did] (map_of resolves the map, KeyError when absent), body.joint[did], node_of, o4_of(bone).
struct Context {
  std::function<RetargetFn(int64_t did)> map_of;
  std::function<Vec3(int64_t did)> joint;
  std::map<int64_t, int64_t> node_of;
  std::function<Vec3(int64_t bone)> o4_of;
};

// convert.py's node_of (H3 block): for each ROLE entry (here in the given map's order), bone = code - 0x9000; the first
// did per bone in hair_port.ARM + (0,); then `assert node_of.get(0) == 0` ("('rule H3: DOAX2 chest node', {...})").
std::map<int64_t, int64_t> NodeOf(const std::map<int64_t, int64_t>& role);
// o4_of's channel: the first of (0x9000 + bone,) + CHANNEL_ALIAS[code] present in chan2id (its id); StopIteration when none.
int64_t O4Channel(const core::PyDict<int64_t, int64_t>& chan2id, int64_t bone);

// _map_record after did, f, o2 and o4 are resolved: the record re-expressed through f (nullopt for a type not in (1, 2, 4)).
std::optional<std::vector<uint8_t>> MapRecord(std::span<const uint8_t> rec, const RetargetFn& f, const Vec3& o2,
                                              const Vec3& o4);
// _link(recs, first_group_link): the chain bytes with next / ordinal / group links rewritten.
enum class Kind { kHead, kChest, kPlane, kArm };
using KindRec = std::pair<std::vector<uint8_t>, Kind>;
std::vector<uint8_t> Link(const std::vector<KindRec>& recs, bool first_group_link);
// doax2_cloths(cat): {cloth name: [record bytes]} of the FIRST "MULTI_CLOTH" in the file (bytes.find); a repeated name
// keeps its last cloth (dict assignment).
std::map<std::string, std::vector<std::vector<uint8_t>>> Doax2Cloths(std::span<const uint8_t> cat);
// rebuild(spare, x2_cat, prefix, maps, node_of, body, o4_of, report): the rebuilt SPARE_CHUNK.
std::vector<uint8_t> RebuildSpares(std::span<const uint8_t> spare, std::span<const uint8_t> x2_cat, std::string_view prefix,
                                   const Context& ctx);

// Expand Kasumi's bare-back ref SPARE_CHUNK (kas00) to cover a sailor collar and lower shirt back (matching retail
// kas01's 5th lower-back bone-0 ellipsoid + enlarged upper-back collar ellipsoid and culling sphere). Works on Kokoro's
// hak00 chunk and on Lei Fang's rebuilt one as well: the first ellipsoid on the spine grows, the shoulders' stay.
std::vector<uint8_t> ExpandSailorBackSpares(std::span<const uint8_t> spare);

// Expand the centered upper-chest bone-0 ellipsoid in rebuilt Lei Fang SPARE_CHUNK forward in +Z so front hair strands
// clear a high tank-top neckline trim (vle_tk_d) without clipping or flickering in character select.
std::vector<uint8_t> ExpandFrontChestSpares(std::span<const uint8_t> spare);

}  // namespace doa4::suitconv::hair

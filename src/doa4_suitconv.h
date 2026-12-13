// Suit converter (Plan 2): one suit through the converter. ConvertSuit runs convert.main's order of calls for one suit
// and one recipe level (the oracle harness's LEVELS: L0 is geometry only; L1 adds the bust, L2 the waist, L3 the hands,
// M1 the rest of the physics: the cloth, the spares and the head physics; X040 every M1 stage plus the 0.4.0 fixes'
// passes, per the suit's SuitFix row: the wrist, neck, chains and hair modules).
//
// The work runs under num::RunUnderConvertEnv (the converter's floating-point environment); the cancel token is
// looked at between stages; everything thrown inside (ConvertError, InputChanged, std::bad_alloc, any exception) is
// caught at this boundary and returned as a ConvertFailure naming the stage. With a Trace the stage trace v1 is
// written line by line (doa4_suitconv_trace.h); with a null Trace nothing is formatted. Pure C++ plus the SHA-1 of
// the trace (gamefiles::Sha1Hex) and the input reads of ReadSuitInputs (doa4_suitconv_inputs.h).

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "doa4_suitconv_recipe.h"
#include "doa4_suitconv_trace.h"

namespace doa4::suitconv {

class InputSet;

enum class Level { kL0, kL1, kL2, kL3, kM1, kX040, kX041, kX042, kX043, kX044 };
// The converter's `>= kL1/kL2/kL3/kM1/kX040/kX041/kX042/kX043` gates give each higher level every lower level's stages.
static_assert(Level::kX044 > Level::kX043 && Level::kX043 > Level::kX042 && Level::kX042 > Level::kX041 &&
              Level::kX041 > Level::kX040 && Level::kX040 > Level::kM1);

using Bytes = std::shared_ptr<const std::vector<uint8_t>>;

// The entries one suit reads. The gen pair is null unless the suit has gen_cloth. neck_head_tpr (X040 Task 6) is the DOA4
// head part the neck cover reads (FixGameEntries() kasAA or ayaAA), null unless the suit's SuitFix row has a neck head; a
// kX040 conversion of such a suit without it fails at stage "neck_copy". head_fit_doax2_tpr / head_fit_doa4_tpr (X040
// Task 7b) are rule H2's two heads (FixDiscEntries() vksAA / vcrAA, FixGameEntries() kasAA / criAA),
// null unless the suit's SuitFix row has a head_fit; a kX040 conversion of such a suit without them fails at stage
// "head_fit". kVks's DOA4 head is read again for H2 (the same entry as its neck_head_tpr): no member is shared.
// hair_x2_cat (X040 Task 8) is rule H3's DOAX2 head .cat (FixDiscEntries()[2], chr 53 vleAA.cat), null unless the suit's
// SuitFix row has hair_shapes; a kX040 conversion of such a suit without it fails at stage "spares". Below kX040 it is
// never read. sheet_ref_tpr / sheet_ref_cat / sheet_coeff_cat (X042 Stage 2) are the DOA4 chrtwo.afs retail-sheet
// references: LeiRefTpr/LeiRefCat/AyaCoeffCat on retail_sheet_lei (vle_sk_h c0), and AyaRefTpr/AyaRefCat on
// retail_sheet_ayane (vay_sk_d c0, with sheet_coeff_cat null); null on all other suits and unused below kX042.
struct SuitInputs {
  Bytes body_tpr, body_cat, suit_tpr, suit_cat, ref_tpr, ref_cat, hand_tpr, hand_cat, waist_tpr, waist_cat,
      gen_donor_cat, gen_bend_cat;
  Bytes neck_head_tpr;
  Bytes head_fit_doax2_tpr, head_fit_doa4_tpr;
  Bytes hair_x2_cat;
  Bytes sheet_ref_tpr, sheet_ref_cat, sheet_coeff_cat;
};

struct SuitOutput {
  std::vector<uint8_t> tpr, cat;
};

struct ConvertFailure {
  std::string stage, what;
};

// Converts one suit at `level`. Returns the two files, or nullopt with *failure (when failure is not null) set.
// cancel and trace may be null.
std::optional<SuitOutput> ConvertSuit(const SuitRecipe& suit, const GirlRecipe& girl, const SuitInputs& in, Level level,
                                      const CancelToken* cancel, Trace* trace, ConvertFailure* failure);

// The girl named `girl` ("vks", ...), or null.
const GirlRecipe* FindGirl(std::string_view girl);

// Reads (and re-checks) the entries the suit needs: the body pair from chr.afs at body_index / +1, the suit pair from
// its archive at tpr_index / +1, the reference and hand pairs from the girl, the waist pair from WaistTemplate, and the
// gen pair (GenDonor, GenBend) only when the suit has gen_cloth. Throws InputChanged as InputSet::Read does, and
// ConvertError when the recipe tables have no disc entry for an index the suit or girl names.
SuitInputs ReadSuitInputs(InputSet& set, const SuitRecipe& suit, const GirlRecipe& girl);

}  // namespace doa4::suitconv

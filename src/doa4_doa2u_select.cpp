// The DOA2U select-screen decode (DOA2U phase 2 plan, Task 7). See doa4_doa2u_select.h.
#include "doa4_doa2u_select.h"

#include <algorithm>
#include <string_view>

#include "doa4_costume_lists.h"

namespace doa4::doa2u_select {

namespace {

// Per character, (first model, Dims). Written by SetOutfits/ClearOutfits at start-up only, read by the hooks afterwards.
std::array<std::vector<std::pair<int, Dims>>, costumes::kCharCount> g_outfits;
bool g_any = false;
Players g_players{};
RemoteDimsFn g_remote_dims;
RemoteAnyFn g_remote_any;

bool IsPreviewSite(uint32_t lr) {
  return lr == kPreviewLookup || lr == kPreviewCancelLookup || lr == kPreviewTeamLookup || lr == kPreviewInitLookup;
}

char AsciiLower(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string_view Basename(std::string_view path) {
  const size_t slash = path.find_last_of("/\\");
  return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

bool StartsWithLabelDashCaseInsensitive(std::string_view filename, std::string_view label) {
  if (label.empty() || filename.size() <= label.size()) return false;
  for (size_t i = 0; i < label.size(); ++i) {
    if (AsciiLower(filename[i]) != AsciiLower(label[i])) return false;
  }
  return filename[label.size()] == '-';
}

}  // namespace

bool IsConfirmSite(uint32_t lr) {
  return std::find(kConfirmSites.begin(), kConfirmSites.end(), lr) != kConfirmSites.end();
}

std::optional<int> ConfirmButton(uint32_t pressed) {
  for (size_t i = 0; i < kButtonBit.size(); ++i) {
    if (pressed & kButtonBit[i]) return int(i);
  }
  return std::nullopt;
}

int Underwear(uint32_t pressed, int U) {
  const std::optional<int> button = ConfirmButton(pressed);
  if (!button || *button >= U) return 0;
  return *button;
}

int Fold(int row, int underwear, int U) { return row * U + underwear; }

void SetOutfits(int character, std::vector<std::pair<int, Dims>> by_first_model) {
  if (character < 0 || character >= int(costumes::kCharCount)) return;
  g_outfits[size_t(character)] = std::move(by_first_model);
  g_any = false;
  for (const auto& v : g_outfits) g_any = g_any || !v.empty();
}

void ClearOutfits() {
  for (auto& v : g_outfits) v.clear();
  g_any = false;
}

bool AnyOutfits() { return g_any; }

const Dims* DimsOf(int character, int first_model) {
  if (character < 0 || character >= int(costumes::kCharCount)) return nullptr;
  for (const auto& [model, dims] : g_outfits[size_t(character)]) {
    if (model == first_model) return &dims;
  }
  return nullptr;
}

std::optional<int> ModelForVariant(const GuestBytes& guest, int character, int costume, int variant) {
  if (character < 0 || character >= int(costumes::kCharCount) || costume < 0) return std::nullopt;
  const costume_lists::Tables t = costume_lists::Read(guest, uint32_t(character));
  if (uint32_t(costume) >= t.maximum || t.list == 0 || t.variants == 0) return std::nullopt;
  uint32_t index = 0;
  for (uint32_t i = 0; i < uint32_t(costume); ++i) index += guest.Read(t.variants + i);
  const uint32_t var_count = guest.Read(t.variants + uint32_t(costume));
  const int clamped =
      (variant <= 0 || var_count == 0u) ? 0 : (uint32_t(variant) >= var_count ? int(var_count) - 1 : variant);
  index += uint32_t(clamped);
  if (index >= t.length) return std::nullopt;
  return int(guest.Read(t.list + index));
}

std::optional<int> Variant0Model(const GuestBytes& guest, int character, int costume) {
  return ModelForVariant(guest, character, costume, 0);
}

const Dims* DimsAt(const GuestBytes& guest, int character, int costume) {
  if (!g_any) return nullptr;
  const std::optional<int> model = Variant0Model(guest, character, costume);
  return model ? DimsOf(character, *model) : nullptr;
}

void SetRemoteDimsProvider(RemoteDimsFn dims_fn, RemoteAnyFn any_fn) {
  g_remote_dims = std::move(dims_fn);
  g_remote_any = std::move(any_fn);
}

void ClearRemoteDimsProvider() {
  g_remote_dims = nullptr;
  g_remote_any = nullptr;
}

bool AnyOutfitsOrRemote() { return g_any || (g_remote_any && g_remote_any()); }

std::optional<Dims> DimsForPlayer(const GuestBytes& guest, int player, int character, int costume) {
  DimsQuery q;
  if (g_remote_dims) q = g_remote_dims(player, character, costume);
  if (!q.handled) {
    const Dims* local = DimsAt(guest, character, costume);
    q.dims = local ? std::optional<Dims>(*local) : std::nullopt;
  }
  if (q.by_number && q.dims) q.dims->mirror_variants = false;
  return q.dims;
}

int DefaultRow(const Dims& dims) {
  return (dims.default_row >= 0 && dims.default_row < dims.rows) ? dims.default_row : 0;
}

int DefaultRowForOutfit(const library::Outfit& outfit) {
  if (outfit.parts.size() <= 1) return 0;
  const size_t rows = std::min<size_t>(outfit.parts.size(), size_t(library::kMaxRows));
  if (outfit.character == library::kLeon) {
    for (size_t i = 0; i < rows; ++i) {
      const library::PartRef& p = outfit.parts[i];
      if (p.kind == library::PartRef::Kind::kPart &&
          StartsWithLabelDashCaseInsensitive(Basename(p.files.tpr.name), outfit.label)) {
        return int(i);
      }
    }
    for (size_t i = 0; i < rows; ++i) {
      if (outfit.parts[i].kind == library::PartRef::Kind::kNone) return int(i);
    }
  }
  return 0;
}

DimsByCharacter DimsFromApply(const std::vector<costumes::Applied>& applied, const std::vector<size_t>& applied_rows,
                              const std::vector<library::Entry>& list) {
  DimsByCharacter out;
  for (size_t j = 0; j < applied.size() && j < applied_rows.size(); ++j) {
    const size_t k = applied_rows[j];
    if (k >= list.size() || !list[k].outfit) continue;
    const library::Outfit& o = *list[k].outfit;
    const Dims dims{o.underwear, int(o.parts.size()), DefaultRowForOutfit(o), o.colour_rows && o.parts.size() > 1};
    if (dims.underwear <= 1 && dims.rows <= 1) continue;
    out[applied[j].character].push_back({int(applied[j].model), dims});
  }
  return out;
}

Players& LivePlayers() { return g_players; }

int PlayerIndex(uint32_t select_struct) {
  if (select_struct < kStructBase) return -1;
  const uint32_t offset = select_struct - kStructBase;
  if (offset % kStructStride != 0 || offset / kStructStride >= uint32_t(kPlayers)) return -1;
  return int(offset / kStructStride);
}

std::optional<int> ConfirmVariant(uint32_t lr, int r5, const Dims* dims) {
  if (!IsConfirmSite(lr) || dims == nullptr || dims->rows != 1) return std::nullopt;
  const int button = (r5 >= 0 && r5 <= 3) ? r5 : 2;  // r5 4-9: Lei's Y + held sites, Y
  return Fold(0, Underwear(kButtonBit[size_t(button)], dims->underwear), dims->underwear);
}

std::optional<int> CommitDecision(Players& players, int player, uint32_t lr, int r5, const Dims* dims, int character,
                                  int costume) {
  const std::optional<int> variant = ConfirmVariant(lr, r5, dims);
  if (player >= 0 && player < kPlayers) {
    Player& p = players[size_t(player)];
    p.open = false;
    p.committed_character = dims != nullptr ? character : -1;
    p.committed_costume = dims != nullptr ? costume : -1;
    p.committed_variant = dims != nullptr ? variant.value_or(r5) : -1;
  }
  return variant;
}

bool AllRowsTaken(int rows, uint32_t taken_mask) {
  if (rows <= 0) return true;
  if (rows >= 32) return taken_mask == 0xFFFFFFFFu;
  const uint32_t all_bits = (1u << uint32_t(rows)) - 1u;
  return (taken_mask & all_bits) == all_bits;
}

int FirstUntakenRow(int rows, uint32_t taken_mask, int start) {
  if (rows <= 0) return -1;
  const int s = ((start % rows) + rows) % rows;
  for (int i = 0; i < rows; ++i) {
    const int r = (s + i) % rows;
    if (r >= 32 || (taken_mask & (1u << uint32_t(r))) == 0u) return r;
  }
  return -1;
}

bool JudgedByColour(const std::optional<Dims>& dims) { return dims && dims->mirror_variants && dims->rows > 1; }

bool VariantColourTaken(const std::optional<Dims>& dims, int variant, uint32_t taken_mask) {
  if (!JudgedByColour(dims) || variant < 0) return false;
  const int row = variant / std::max(1, dims->underwear);
  return row < 32 && row < dims->rows && (taken_mask & (1u << uint32_t(row))) != 0u;
}

int StepUntakenRow(int cursor, int step, int rows, uint32_t taken_mask) {
  if (rows <= 0) return -1;
  const int cur = ((cursor % rows) + rows) % rows;
  if (step == 0) {
    if (cur >= 32 || (taken_mask & (1u << uint32_t(cur))) == 0u) return cur;
    return FirstUntakenRow(rows, taken_mask, cur);
  }
  const int dir = step > 0 ? 1 : -1;
  const int mag = step > 0 ? step : -step;
  int r = ((cur + dir * (mag % rows)) % rows + rows) % rows;
  for (int i = 0; i < rows; ++i) {
    if (r >= 32 || (taken_mask & (1u << uint32_t(r))) == 0u) return r;
    r = ((r + dir) % rows + rows) % rows;
  }
  return -1;
}

SelectStep OnSelect(Players& players, const SelectFrame& frame, const std::function<bool()>& direction_step,
                    const std::function<void()>& original, const std::function<void()>& opened) {
  if (frame.player < 0 || frame.player >= kPlayers) {
    original();
    return SelectStep::kOriginal;
  }
  Player& p = players[size_t(frame.player)];
  if (p.open) return SelectStep::kConsumed;
  if (frame.dims != nullptr && frame.dims->rows > 1 && ConfirmButton(frame.pressed) && !direction_step()) {
    const uint32_t mask = frame.dims->mirror_variants ? frame.taken_rows : 0u;
    const int first_row = FirstUntakenRow(frame.dims->rows, mask, DefaultRow(*frame.dims));
    if (first_row < 0) return SelectStep::kConsumed;
    p = Player{true, first_row, Underwear(frame.pressed, frame.dims->underwear), frame.costume};
    opened();
    return SelectStep::kOpened;
  }
  original();
  return SelectStep::kOriginal;
}

ListStep OnOpenList(Player& p, int step, uint32_t pressed, const Dims* dims, const std::function<void(uint32_t)>& sound,
                    const std::function<void()>& preview, const std::function<void(int)>& commit,
                    uint32_t taken_rows) {
  if (!p.open) return ListStep::kNothing;
  if (dims == nullptr || dims->rows <= 1) {
    p.open = false;
    return ListStep::kDropped;
  }
  const int R = dims->rows;
  const uint32_t mask = dims->mirror_variants ? taken_rows : 0u;
  if (mask != 0u) {
    if (AllRowsTaken(R, mask)) {
      p.open = false;
      sound(kCloseSound);
      preview();
      return ListStep::kClosed;
    }
    if (p.cursor < 0 || p.cursor >= R || (p.cursor < 32 && (mask & (1u << uint32_t(p.cursor))) != 0u)) {
      const int next = FirstUntakenRow(R, mask, p.cursor >= 0 ? p.cursor : 0);
      if (next < 0) {
        p.open = false;
        sound(kCloseSound);
        preview();
        return ListStep::kClosed;
      }
      p.cursor = next;
      preview();
      if (step == 0 && !(pressed & kBack)) return ListStep::kMoved;
    }
  }
  if (step != 0) {
    const int next = mask != 0u ? StepUntakenRow(p.cursor, step, R, mask) : (((p.cursor + step) % R + R) % R);
    if (next < 0 || next == p.cursor) return ListStep::kNothing;
    p.cursor = next;
    sound(kMoveSound);
    preview();
    return ListStep::kMoved;
  }
  if (pressed & kA) {
    commit(Fold(p.cursor, p.underwear, dims->underwear));
    sound(kConfirmSound);
    return ListStep::kCommitted;
  }
  if (pressed & kBack) {
    p.open = false;
    sound(kCloseSound);
    preview();
    return ListStep::kClosed;
  }
  return ListStep::kNothing;
}

void ResetPlayer(Players& players, int player) {
  if (player >= 0 && player < kPlayers) players[size_t(player)] = Player{};
}

int PreviewVariant(const Player& player, const Dims& dims) {
  return player.open ? Fold(player.cursor, player.underwear, dims.underwear)
                     : Fold(DefaultRow(dims), 0, dims.underwear);
}

std::optional<int> PreviewSubstitute(uint32_t lr, const Player* player, int character, int costume, const Dims* dims,
                                     uint32_t taken_rows) {
  if (!IsPreviewSite(lr) || player == nullptr || dims == nullptr) return std::nullopt;
  if (player->open) {
    if (player->costume != costume) return std::nullopt;
    return PreviewVariant(*player, *dims);
  }
  if (player->committed_costume >= 0 && player->committed_character == character &&
      player->committed_costume == costume && player->committed_variant >= 0) {
    return player->committed_variant;
  }
  if (dims->mirror_variants && dims->rows > 1 && taken_rows != 0u) {
    const int first = FirstUntakenRow(dims->rows, taken_rows, DefaultRow(*dims));
    if (first >= 0) return Fold(first, 0, dims->underwear);
  }
  const int def = DefaultRow(*dims);
  if (def > 0) return Fold(def, 0, dims->underwear);
  return std::nullopt;
}

}  // namespace doa4::doa2u_select

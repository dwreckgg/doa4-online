// PC SETTINGS as a page of the game's OPTIONS screen. See doa4_pc_settings.h.

#include "doa4_pc_settings.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <map>

#include "doa4_xpr_paletted.h"

namespace doa4::pc_settings {
namespace {

std::vector<Page> g_pages;
Row g_more;
std::atomic<bool> g_installed{false};
uint32_t g_widget = 0, g_values = 0;
std::map<std::string, uint32_t> g_texts;  // text -> its UTF-16BE string in guest memory (written once, at Install)

// Navigation (game thread only).
int g_shown = -1;                 // -1: the category list
std::vector<int> g_choice;        // the shown page's rows' choices (read from get() on entering the page)
std::array<std::atomic<uint32_t>, 8> g_row_help{};  // the row's help in each language (guest addresses)

// The category row's help, ja en fr de it es zh-TW ko. Every character of the ja, zh and ko lines is in the game's own
// strings of that language (so in its font); fr, de, it and es use only accents the game's strings of that language use.
const std::array<std::u16string, 8> kRowHelp = {
    u"このＰＣのグラフィック、サウンド、ゲー"
    u"ムの設定を変更します。",
    u"Display, graphics, audio and game settings for this PC.",
    u"Paramètres d’affichage, graphiques, audio et de jeu de ce PC.",
    u"Anzeige-, Grafik-, Audio- und Spieleinstellungen für diesen PC.",
    u"Impostazioni di schermo, grafica, audio e gioco di questo PC.",
    u"Ajustes de pantalla, gráficos, audio y juego de este PC.",
    u"變更這台PC的畫面、音效和遊戲設定。",
    u"이 PC의 화면, 사운드, 게임 설정을 변경합니다.",
};

struct Record {
  uint16_t x0, y0, x1, y1, sheet, image;
  bool operator==(const Record&) const = default;
};
// The game's category records this relies on: the English label rows and their glowing copies (the cells the label goes
// under), GAME SETTINGS and CONTROLLER in English and PARAMETRES in French (the letters it is cut from).
struct KnownRecord {
  uint32_t index;
  Record record;
};
constexpr std::array<KnownRecord, 8> kKnown = {{
    {0x0f, {197, 0, 512, 46, 14, 4}},     // GAME SETTINGS
    {0x12, {197, 138, 512, 184, 14, 4}},  // CONTROLLER
    {0x15, {197, 276, 512, 322, 14, 4}},  // EXIT
    {0x16, {197, 0, 512, 46, 14, 9}},     // the same three, glowing
    {0x19, {197, 138, 512, 184, 14, 9}},
    {0x1c, {197, 276, 512, 322, 14, 9}},
    {0x1d, {197, 0, 512, 46, 14, 8}},     // PARAMETRES DU JEU
    {0x24, {197, 0, 512, 46, 14, 13}},    // glowing
}};
constexpr Record kPcLabelRecord = {uint16_t(kCellX), uint16_t(kCellY), uint16_t(kCellX + kCellWidth),
                                   uint16_t(kCellY + kCellHeight), uint16_t(kOptionsSheet), 4};
constexpr Record kPcGlowRecord = {uint16_t(kCellX), uint16_t(kCellY), uint16_t(kCellX + kCellWidth),
                                  uint16_t(kCellY + kCellHeight), uint16_t(kOptionsSheet), 9};

Record ReadRecord(const GuestBytes& guest, uint32_t table, uint32_t index) {
  uint16_t w[6];
  for (uint32_t i = 0; i < 6; ++i) {
    const uint32_t at = table + kRecordSize * index + 2 * i;
    w[i] = uint16_t(uint16_t(guest.Read(at)) << 8 | guest.Read(at + 1));
  }
  return Record{w[0], w[1], w[2], w[3], w[4], w[5]};
}

void WriteRecord(const GuestBytes& guest, uint32_t table, uint32_t index, const Record& r) {
  const uint16_t w[6] = {r.x0, r.y0, r.x1, r.y1, r.sheet, r.image};
  for (uint32_t i = 0; i < 6; ++i) {
    const uint32_t at = table + kRecordSize * index + 2 * i;
    guest.Write(at, uint8_t(w[i] >> 8));
    guest.Write(at + 1, uint8_t(w[i]));
  }
}

uint32_t TextOf(const std::string& s) {
  const auto it = g_texts.find(s);
  return it == g_texts.end() ? 0 : it->second;
}

void Write32(const GuestBytes& guest, uint32_t address, uint32_t value) {
  for (int i = 0; i < 4; ++i) guest.Write(address + i, uint8_t(value >> (24 - 8 * i)));
}
void Write16(const GuestBytes& guest, uint32_t address, uint32_t value) {
  guest.Write(address, uint8_t(value >> 8));
  guest.Write(address + 1, uint8_t(value));
}

bool HasMore() { return !g_more.label.empty(); }

const Row* RowOf(uint32_t row) {
  if (g_shown < 0 || size_t(g_shown) >= g_pages.size()) return nullptr;
  const std::vector<Row>& rows = g_pages[size_t(g_shown)].rows;
  return row < rows.size() ? &rows[row] : nullptr;
}

int Clamp(int v, size_t n) { return n == 0 ? 0 : std::clamp(v, 0, int(n) - 1); }

void ReadChoices() {
  g_choice.clear();
  if (g_shown < 0) return;
  for (const Row& r : g_pages[size_t(g_shown)].rows) g_choice.push_back(r.get ? Clamp(r.get(), r.choices.size()) : 0);
}

}  // namespace

std::u16string Utf16(const std::string& text) {
  std::u16string out;
  for (size_t i = 0; i < text.size();) {
    const uint8_t c = uint8_t(text[i]);
    uint32_t cp = c;
    size_t n = 1;
    if (c >= 0xF0 && i + 3 < text.size()) {
      cp = (c & 0x07u) << 18 | (uint8_t(text[i + 1]) & 0x3Fu) << 12 | (uint8_t(text[i + 2]) & 0x3Fu) << 6 |
           (uint8_t(text[i + 3]) & 0x3Fu);
      n = 4;
    } else if (c >= 0xE0 && i + 2 < text.size()) {
      cp = (c & 0x0Fu) << 12 | (uint8_t(text[i + 1]) & 0x3Fu) << 6 | (uint8_t(text[i + 2]) & 0x3Fu);
      n = 3;
    } else if (c >= 0xC0 && i + 1 < text.size()) {
      cp = (c & 0x1Fu) << 6 | (uint8_t(text[i + 1]) & 0x3Fu);
      n = 2;
    }
    if (cp >= 0x10000) {
      cp -= 0x10000;
      out.push_back(char16_t(0xD800 + (cp >> 10)));
      out.push_back(char16_t(0xDC00 + (cp & 0x3FF)));
    } else {
      out.push_back(char16_t(cp));
    }
    i += n;
  }
  return out;
}

void SetPages(std::vector<Page> pages) {
  for (Page& p : pages) {
    if (p.rows.size() > kMaxRows) p.rows.resize(kMaxRows);
  }
  if (pages.size() > kMaxRows - 1) pages.resize(kMaxRows - 1);
  g_pages = std::move(pages);
}

void SetMoreRow(Row row) { g_more = std::move(row); }

uint32_t RowSprite(uint32_t base, uint32_t row, bool glow) {
  if (row == kPcRow) return glow ? kPcGlow : kPcLabel;
  if (row == kExitRow) return base + kPcRow;
  return base + row;
}

std::u16string RowHelpText(uint32_t language) { return kRowHelp[language < kRowHelp.size() ? language : 1]; }

// ---- The art ----

namespace {

using namespace doa4::xpr;

constexpr uint32_t kImageSize = 512;
// A piece of a label: columns x0 .. x1 of rows y0 .. y0 + kCellHeight of image `image`, put at column x of the image's
// 8th cell. word_start: the column before x0 is empty (the piece is the first letter of its word).
struct Piece {
  uint32_t image, y0, x0, x1, x;
  bool word_start;
};
// Each letter is cut where its stroke ends (the next letter's starts in the column after it); the glowing copies' pieces
// start 4 columns sooner, the glow's width. P of PARAMETRES (French, image 8 / 13), C of CONTROLLER, the space and
// SETTINGS of GAME SETTINGS (English, image 4 / 9), one column apart as the game's own letters.
constexpr std::array<Piece, 3> kLabelPieces = {
    {{8, 0, 236, 250, 333, true}, {4, 138, 332, 348, 348, true}, {4, 0, 364, 512, 364, false}}};
constexpr std::array<Piece, 3> kGlowPieces = {
    {{13, 0, 232, 250, 329, true}, {9, 138, 328, 348, 344, true}, {9, 0, 364, 512, 364, false}}};

// A cut letter can carry a few pixels of its neighbour (the foot of PARAMETRES' A beside the P): specks of the label
// smaller than this, apart from the letters, are dropped.
constexpr uint32_t kSpeck = 16;
// The game's glow, measured on its own labels: the letters grown by a pixel, blurred (Gaussian, sigma 1.6) and made
// 2.5 times as opaque, in one blue. Remade so from the composed label, the glow has no seams where the cut letters'
// glows met their old neighbours'; within a pixel of a letter the glowing pieces' own (shaded) pixels stay.
constexpr float kGlowSigma = 1.6f, kGlowGain = 2.5f;
constexpr int kGlowRadius = 6;
constexpr Rgba kGlowBlue{118, 128, 253, 255};

using Cell = std::vector<uint8_t>;  // kCellWidth x kCellHeight palette indices
size_t At(uint32_t x, uint32_t y) { return size_t(y) * kCellWidth + x; }

// The pieces in `target`'s 8th cell, as indices of its palette.
std::string Cut(const std::vector<uint8_t>& xpr, const Paletted& dst, uint32_t target, Nearest* nearest,
                const std::array<Piece, 3>& pieces, Cell* cell) {
  if (!Clear(dst, kCellX, kCellY, kCellWidth, kCellHeight)) return "image " + std::to_string(target) + "'s 8th cell is not empty";
  cell->assign(size_t(kCellWidth) * kCellHeight, uint8_t(nearest->clear()));
  for (const Piece& piece : pieces) {
    std::string why;
    std::optional<Paletted> src = piece.image == target ? dst : ReadPaletted(xpr, 2 * piece.image, kImageSize, kImageSize, &why);
    if (!src) return "image " + std::to_string(piece.image) + ": " + why;
    if (Clear(*src, piece.x0, piece.y0, piece.x1 - piece.x0, kCellHeight) ||
        (piece.word_start && !Clear(*src, piece.x0 - 1, piece.y0, 1, kCellHeight))) {
      return "image " + std::to_string(piece.image) + " does not hold the letters at columns " + std::to_string(piece.x0) +
             "-" + std::to_string(piece.x1) + " this build knows";
    }
    for (uint32_t y = 0; y < kCellHeight; ++y) {
      for (uint32_t x = piece.x0; x < piece.x1; ++x) {
        const uint8_t i = src->index[size_t(piece.y0 + y) * kImageSize + x];
        const Rgba& c = src->palette[i];
        const uint8_t v = piece.image == target ? i : nearest->Pick(c.r * c.a / 255, c.g * c.a / 255, c.b * c.a / 255, c.a);
        uint8_t& out = (*cell)[At(piece.x + x - piece.x0 - kCellX, y)];
        if (dst.palette[v].a > dst.palette[out].a) out = v;  // where two pieces' glows meet, the brighter
      }
    }
  }
  return {};
}

void DropSpecks(const Paletted& dst, int clear, Cell* cell) {
  std::vector<uint8_t> seen(cell->size(), 0);
  std::vector<std::pair<uint32_t, uint32_t>> part, stack;
  for (uint32_t y0 = 0; y0 < kCellHeight; ++y0) {
    for (uint32_t x0 = 0; x0 < kCellWidth; ++x0) {
      if (seen[At(x0, y0)] || dst.palette[(*cell)[At(x0, y0)]].a == 0) continue;
      part.clear();
      stack.assign(1, {x0, y0});
      seen[At(x0, y0)] = 1;
      while (!stack.empty()) {
        const auto [x, y] = stack.back();
        stack.pop_back();
        part.push_back({x, y});
        for (int dy = -1; dy <= 1; ++dy) {
          for (int dx = -1; dx <= 1; ++dx) {
            const int nx = int(x) + dx, ny = int(y) + dy;
            if (nx < 0 || ny < 0 || nx >= int(kCellWidth) || ny >= int(kCellHeight)) continue;
            const size_t n = At(uint32_t(nx), uint32_t(ny));
            if (seen[n] || dst.palette[(*cell)[n]].a == 0) continue;
            seen[n] = 1;
            stack.push_back({uint32_t(nx), uint32_t(ny)});
          }
        }
      }
      if (part.size() < kSpeck) {
        for (const auto& [x, y] : part) (*cell)[At(x, y)] = uint8_t(clear);
      }
    }
  }
}

// The glow of `label` (indices of `label_palette`), keeping `glow`'s own pixels within a pixel of a letter.
void Glow(const Cell& label, const std::array<Rgba, 256>& label_palette, const Paletted& dst, Nearest* nearest, Cell* glow) {
  const int w = int(kCellWidth), h = int(kCellHeight);
  std::vector<float> grown(label.size(), 0.0f), pass(label.size(), 0.0f), blur(label.size(), 0.0f);
  std::vector<uint8_t> by_letter(label.size(), 0);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
          const int nx = x + dx, ny = y + dy;
          if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
          const uint8_t a = label_palette[label[At(uint32_t(nx), uint32_t(ny))]].a;
          grown[At(uint32_t(x), uint32_t(y))] = std::max(grown[At(uint32_t(x), uint32_t(y))], a / 255.0f);
          if (a != 0) by_letter[At(uint32_t(x), uint32_t(y))] = 1;
        }
      }
    }
  }
  std::array<float, 2 * kGlowRadius + 1> kernel{};
  float sum = 0.0f;
  for (int k = -kGlowRadius; k <= kGlowRadius; ++k) sum += kernel[size_t(k + kGlowRadius)] = std::exp(-0.5f * k * k / (kGlowSigma * kGlowSigma));
  for (float& k : kernel) k /= sum;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      float v = 0.0f;
      for (int k = -kGlowRadius; k <= kGlowRadius; ++k) {
        if (x + k >= 0 && x + k < w) v += kernel[size_t(k + kGlowRadius)] * grown[At(uint32_t(x + k), uint32_t(y))];
      }
      pass[At(uint32_t(x), uint32_t(y))] = v;
    }
  }
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      float v = 0.0f;
      for (int k = -kGlowRadius; k <= kGlowRadius; ++k) {
        if (y + k >= 0 && y + k < h) v += kernel[size_t(k + kGlowRadius)] * pass[At(uint32_t(x), uint32_t(y + k))];
      }
      blur[At(uint32_t(x), uint32_t(y))] = v;
    }
  }
  for (size_t i = 0; i < glow->size(); ++i) {
    const int a = int(std::lround(std::clamp(blur[i] * kGlowGain, 0.0f, 1.0f) * 255.0f));
    if (by_letter[i] && dst.palette[(*glow)[i]].a == 255) continue;  // the glowing letter itself, with its shading
    (*glow)[i] = nearest->Pick(kGlowBlue.r * a / 255, kGlowBlue.g * a / 255, kGlowBlue.b * a / 255, a);
  }
}

void Write(std::vector<uint8_t>* xpr, const Paletted& dst, const Cell& cell) {
  for (uint32_t y = 0; y < kCellHeight; ++y) {
    for (uint32_t x = 0; x < kCellWidth; ++x) WriteIndex(xpr, dst, kCellX + x, kCellY + y, cell[At(x, y)]);
  }
}

class OverlayAsSource final : public afs::Source {
 public:
  explicit OverlayAsSource(std::shared_ptr<const afs::Overlay> overlay) : overlay_(std::move(overlay)) {}
  uint64_t size() const override { return overlay_->size(); }
  bool Read(uint64_t offset, void* dst, size_t n) const override { return overlay_->Read(offset, dst, n); }

 private:
  std::shared_ptr<const afs::Overlay> overlay_;
};

}  // namespace

std::string ComposeLabel(std::vector<uint8_t>* xpr) {
  constexpr uint32_t kLabel = 4, kGlow = 9;
  std::string why;
  const std::optional<Paletted> label = ReadPaletted(*xpr, 2 * kLabel, kImageSize, kImageSize, &why);
  if (!label) return "image " + std::to_string(kLabel) + ": " + why;
  const std::optional<Paletted> glow = ReadPaletted(*xpr, 2 * kGlow, kImageSize, kImageSize, &why);
  if (!glow) return "image " + std::to_string(kGlow) + ": " + why;
  Nearest label_nearest(label->palette), glow_nearest(glow->palette);
  if (label_nearest.clear() < 0) return "image " + std::to_string(kLabel) + "'s palette has no clear entry";
  if (glow_nearest.clear() < 0) return "image " + std::to_string(kGlow) + "'s palette has no clear entry";
  Cell label_cell, glow_cell;
  if (why = Cut(*xpr, *label, kLabel, &label_nearest, kLabelPieces, &label_cell); !why.empty()) return why;
  if (why = Cut(*xpr, *glow, kGlow, &glow_nearest, kGlowPieces, &glow_cell); !why.empty()) return why;
  DropSpecks(*label, label_nearest.clear(), &label_cell);
  Glow(label_cell, label->palette, *glow, &glow_nearest, &glow_cell);
  Write(xpr, *label, label_cell);  // both images or neither: nothing is written before here
  Write(xpr, *glow, glow_cell);
  return {};
}

std::shared_ptr<const afs::Overlay> BuildArtFrom(std::shared_ptr<const afs::Source> spr, std::string* error) {
  error->clear();
  if (!spr) {
    *error = std::string("cannot open ") + kSprArchive + " in the game folder";
    return nullptr;
  }
  std::string why;
  const std::optional<afs::Toc> toc = afs::ReadToc(*spr, &why);
  if (!toc) {
    *error = std::string(kSprArchive) + ": " + why;
    return nullptr;
  }
  if (toc->count <= kSprOptions) {
    *error = std::string(kSprArchive) + " has only " + std::to_string(toc->count) + " entries";
    return nullptr;
  }
  const std::string name = std::string(kSprArchive) + " entry " + std::to_string(kSprOptions);
  std::vector<uint8_t> bytes(toc->sizes[kSprOptions]);
  if (!spr->Read(toc->offsets[kSprOptions], bytes.data(), bytes.size())) {
    *error = name + ": cannot be read";
    return nullptr;
  }
  if (why = ComposeLabel(&bytes); !why.empty()) {
    *error = name + ": " + why;
    return nullptr;
  }
  std::vector<afs::Replacement> replacements;
  replacements.push_back(afs::Replacement{kSprOptions, std::make_shared<afs::MemorySource>(std::move(bytes))});
  return afs::Overlay::Build(std::move(spr), std::move(replacements), error);
}

std::shared_ptr<const afs::Overlay> BuildArt(const std::filesystem::path& game_root, std::shared_ptr<const afs::Overlay> over,
                                             std::string* error) {
  std::shared_ptr<const afs::Source> spr;
  if (over) {
    spr = std::make_shared<OverlayAsSource>(std::move(over));
  } else {
    spr = afs::FileSource::Open(game_root / kSprArchive);
  }
  return BuildArtFrom(std::move(spr), error);
}

// ---- The guest ----

std::string CheckGuest(const GuestBytes& guest) {
  for (uint32_t k = 0; k < 5; ++k) {
    if (guest.ReadBe32(kDrawers + 20 * kPcPage + 4 * k) != 0) return "page 7 of OPTIONS already has drawers";
  }
  const uint32_t want[5] = {kPage8Enter, kPage8Enter, kPage8Draw, kPage8Draw, kPage8Draw};
  for (uint32_t k = 0; k < 5; ++k) {
    if (guest.ReadBe32(kDrawers + 20 * kSettingsPage8 + 4 * k) != want[k]) return "page 8's drawers are not as measured";
  }
  if (guest.ReadBe32(kPage8Widget) != kSettingsPage8) return "page 8's widget is not as measured";
  if (guest.ReadBe32(kSheetPointers + 4 * kOptionsSheet) != kOptionsTable) {
    return "sheet 14's sprite table is not where this build knows it (another change came first?)";
  }
  for (const KnownRecord& k : kKnown) {
    if (ReadRecord(guest, kOptionsTable, k.index) != k.record) {
      return "sheet 14's record " + std::to_string(k.index) + " is not the one this build knows";
    }
  }
  return {};
}

std::string Install(const GuestBytes& guest, const AllocFn& alloc) {
  if (g_installed.load(std::memory_order_acquire)) return "already installed";
  if (g_pages.empty()) return "no settings to show";
  if (std::string why = CheckGuest(guest); !why.empty()) return why;
  // Every text once.
  std::vector<std::string> texts;
  const auto add = [&](const std::string& s) {
    if (!s.empty() && std::find(texts.begin(), texts.end(), s) == texts.end()) texts.push_back(s);
  };
  for (const Page& p : g_pages) {
    add(p.name);
    add(p.help);
    for (const Row& r : p.rows) {
      add(r.label);
      add(r.help);
      for (const std::string& c : r.choices) add(c);
    }
  }
  add(g_more.label);
  add(g_more.help);
  uint32_t bytes = 0;
  for (const std::string& s : texts) bytes += 2 * uint32_t(Utf16(s).size() + 1);
  const uint32_t text = alloc(bytes);
  const uint32_t widget = alloc(kWidgetSize);
  const uint32_t values = alloc(2 * kMaxRows + 4);  // the values, then the scratch half
  const uint32_t table = alloc((kOptionsRecords + 2) * kRecordSize);
  uint32_t help_bytes = 0;
  for (const std::u16string& h : kRowHelp) help_bytes += 2 * uint32_t(h.size() + 1);
  const uint32_t help = alloc(help_bytes);
  if (!text || !widget || !values || !table || !help) return "no guest memory for PC SETTINGS";
  g_texts.clear();
  uint32_t at = text;
  for (const std::string& s : texts) {
    g_texts[s] = at;
    for (const char16_t c : Utf16(s)) {
      Write16(guest, at, c);
      at += 2;
    }
    Write16(guest, at, 0);
    at += 2;
  }
  for (uint32_t i = 0; i < kWidgetSize; ++i) guest.Write(widget + i, guest.Read(kPage8Widget + i));
  Write32(guest, widget, kPcPage);
  Write32(guest, widget + 16, 0);
  for (uint32_t i = 0; i < 2 * kMaxRows + 4; ++i) guest.Write(values + i, 0);
  g_widget = widget;
  g_values = values;
  uint32_t help_at = help;
  for (size_t l = 0; l < kRowHelp.size(); ++l) {
    g_row_help[l].store(help_at, std::memory_order_relaxed);
    for (const char16_t c : kRowHelp[l]) {
      Write16(guest, help_at, c);
      help_at += 2;
    }
    Write16(guest, help_at, 0);
    help_at += 2;
  }
  // Sheet 14's records byte for byte, then the label's two; the pointer word once the table is complete.
  for (uint32_t i = 0; i < kOptionsRecords * kRecordSize; ++i) guest.Write(table + i, guest.Read(kOptionsTable + i));
  WriteRecord(guest, table, kOptionsRecords, kPcLabelRecord);
  WriteRecord(guest, table, kOptionsRecords + 1, kPcGlowRecord);
  Write32(guest, kSheetPointers + 4 * kOptionsSheet, table);
  // Page 7's drawers last: page 8's functions, which the hooks send to page 7's drawing while page 7 is shown.
  const uint32_t drawers[5] = {kPage8Enter, kPage8Enter, kPage8Draw, kPage8Draw, kPage8Draw};
  for (uint32_t k = 0; k < 5; ++k) Write32(guest, kDrawers + 20 * kPcPage + 4 * k, drawers[k]);
  g_installed.store(true, std::memory_order_release);
  return {};
}

bool Installed() { return g_installed.load(std::memory_order_acquire); }

void ResetForTest() {
  g_installed.store(false, std::memory_order_release);
  g_widget = g_values = 0;
  g_texts.clear();
  ResetNav();
}

uint32_t Widget() { return Installed() ? g_widget : 0; }
uint32_t Values() { return Installed() ? g_values : 0; }
uint32_t Scratch() { return Installed() ? g_values + 2 * kMaxRows : 0; }

uint32_t RowHelpString(const GuestBytes& guest, uint32_t language) {
  if (!Installed()) return 0;
  uint32_t lang = language & 0xFF;
  // As sub_82388170: 255 = the game's language, the byte at 0x82FCC7AF once the profile pointer at 0x83035CC8 is set.
  if (lang == 255) lang = guest.ReadBe32(0x83035CC8) != 0 ? guest.Read(0x82FCC7AF) : 1;
  if (lang >= g_row_help.size()) lang = 1;
  return g_row_help[lang].load(std::memory_order_relaxed);
}

bool Open(const GuestBytes& guest) { return Installed() && guest.ReadBe32(kPage) == kPcPage; }

bool DrawsPage7(const GuestBytes& guest) {
  if (!Installed()) return false;
  const uint32_t page = guest.ReadBe32(kPage), drawn = guest.ReadBe32(kDrawnPage);
  if (page == kSettingsPage8 || drawn == kSettingsPage8) return false;
  return page == kPcPage || drawn == kPcPage;
}

uint32_t RowCount() {
  if (g_shown < 0) return uint32_t(g_pages.size()) + (HasMore() ? 1 : 0);
  return uint32_t(g_pages[size_t(g_shown)].rows.size());
}

uint32_t ValueMask() {
  if (g_shown < 0) return 0;
  uint32_t mask = 0;
  const std::vector<Row>& rows = g_pages[size_t(g_shown)].rows;
  for (size_t r = 0; r < rows.size(); ++r) {
    if (!rows[r].choices.empty()) mask |= 1u << r;
  }
  return mask;
}

uint32_t LabelText(uint32_t row) {
  if (g_shown < 0) {
    if (row < g_pages.size()) return TextOf(g_pages[row].name);
    if (row == g_pages.size() && HasMore()) return TextOf(g_more.label);
    return 0;
  }
  const Row* r = RowOf(row);
  return r ? TextOf(r->label) : 0;
}

uint32_t ValueText(uint32_t encoded) {
  const Row* r = RowOf(encoded >> 8);
  const uint32_t choice = encoded & 0xFF;
  return r && choice < r->choices.size() ? TextOf(r->choices[choice]) : 0;
}

uint32_t HelpText(uint32_t row) {
  if (g_shown < 0) {
    if (row < g_pages.size()) return TextOf(g_pages[row].help);
    if (row == g_pages.size() && HasMore()) return TextOf(g_more.help);
    return 0;
  }
  const Row* r = RowOf(row);
  return r ? TextOf(r->help) : 0;
}

void WriteValues(const GuestBytes& guest) {
  if (!Installed()) return;
  uint32_t k = 0;
  if (g_shown >= 0) {
    const std::vector<Row>& rows = g_pages[size_t(g_shown)].rows;
    for (size_t r = 0; r < rows.size() && k < kMaxRows; ++r) {
      if (rows[r].choices.empty()) continue;
      const int choice = r < g_choice.size() ? g_choice[r] : 0;
      Write16(guest, g_values + 2 * k++, uint32_t(r) << 8 | uint32_t(choice & 0xFF));
    }
  }
  for (; k < kMaxRows; ++k) Write16(guest, g_values + 2 * k, 0);
}

uint32_t Choices(uint32_t row) {
  const Row* r = RowOf(row);
  return r ? uint32_t(r->choices.size()) : 0;
}

uint32_t Current(uint32_t row) { return row < g_choice.size() ? uint32_t(g_choice[row]) : 0; }

int Shown() { return g_shown; }

void ResetNav() {
  g_shown = -1;
  g_choice.clear();
}

Result Step(const Input& in) {
  Result out;
  out.cursor = in.cursor;
  if (g_shown < 0) {
    if (in.back) {
      out.outcome = Outcome::kLeaveToCategories;
      return out;
    }
    if (!in.confirm) return out;
    if (in.cursor < g_pages.size()) {
      g_shown = int(in.cursor);
      ReadChoices();
      out.outcome = Outcome::kEnterPage;
      out.cursor = 0;
    } else if (in.cursor == g_pages.size() && HasMore()) {
      if (g_more.act) g_more.act();
      out.outcome = Outcome::kAction;
    }
    return out;
  }
  if (in.back) {
    out.cursor = uint32_t(g_shown);
    g_shown = -1;
    g_choice.clear();
    out.outcome = Outcome::kLeavePage;
    return out;
  }
  const Row* r = RowOf(in.cursor);
  if (!r) return out;
  if (r->choices.empty()) {
    if (in.confirm && r->act) {
      r->act();
      out.outcome = Outcome::kAction;
    }
    return out;
  }
  if (in.value && in.cursor < g_choice.size()) {
    const int v = Clamp(int(*in.value), r->choices.size());
    if (v != g_choice[in.cursor]) {
      g_choice[in.cursor] = v;
      if (r->set) r->set(v);
    }
  }
  return out;
}

}  // namespace doa4::pc_settings

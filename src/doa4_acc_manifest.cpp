#include "doa4_acc_manifest.h"

#include "doa4_suits_manifest.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <set>
#include <utility>
#include <vector>

namespace doa4::acc {
namespace {

constexpr const char* kCategoryNames[] = {"head", "eyes", "feet"};

const char* CategoryName(Category cat) {
  const size_t idx = static_cast<size_t>(cat);
  return idx < std::size(kCategoryNames) ? kCategoryNames[idx] : "?";
}

bool ParseCategory(std::string_view token, Category* out) {
  for (size_t i = 0; i < std::size(kCategoryNames); ++i) {
    if (token == kCategoryNames[i]) {
      *out = static_cast<Category>(i);
      return true;
    }
  }
  return false;
}

uint8_t MaxLocalId(Category cat) {
  switch (cat) {
    case Category::kHead: return 80;
    case Category::kEyes: return 36;
    case Category::kFeet: return 18;
  }
  return 0;
}

uint8_t MaxDesignId(Category cat) {
  switch (cat) {
    case Category::kHead: return 33;
    case Category::kEyes: return 15;
    case Category::kFeet: return 11;
  }
  return 0;
}

bool IsConverterWord(std::string_view s) {
  if (s.empty() || s.size() > 32) return false;
  for (unsigned char c : s) {
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    c == '.' || c == '_' || c == '-';
    if (!ok) return false;
  }
  return true;
}

bool IsLowerSha1(std::string_view s) {
  if (s.size() != 40) return false;
  for (unsigned char c : s) {
    const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    if (!ok) return false;
  }
  return true;
}

template <typename T>
bool ParseRangeUInt(std::string_view tok, T min_val, T max_val, T* out) {
  if (tok.empty()) return false;
  for (unsigned char c : tok) {
    if (c < '0' || c > '9') return false;
  }
  T val = 0;
  const char* end = tok.data() + tok.size();
  auto [ptr, ec] = std::from_chars(tok.data(), end, val, 10);
  if (ec != std::errc{} || ptr != end) return false;
  if (val < min_val || val > max_val) return false;
  *out = val;
  return true;
}

std::vector<std::string_view> SplitFields(std::string_view line) {
  std::vector<std::string_view> out;
  size_t pos = 0;
  while (pos < line.size()) {
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
    if (pos >= line.size()) break;
    const size_t start = pos;
    while (pos < line.size() && line[pos] != ' ' && line[pos] != '\t') ++pos;
    out.push_back(line.substr(start, pos - start));
  }
  return out;
}

std::string FormatAccLine(const AccManifestEntry& e) {
  std::string out = "acc ";
  out += CategoryName(e.category);
  out += ' ';
  out += std::to_string(e.local_id);
  out += ' ';
  out += std::to_string(e.design_id);
  out += ' ';
  out += std::to_string(e.color_id);
  out += ' ';
  out += (e.knockoff_eligible ? '1' : '0');
  out += ' ';
  out += e.chunk_file;
  out += ' ';
  out += std::to_string(e.size);
  out += ' ';
  out += e.sha1;
  out += '\n';
  return out;
}

// Pure-C++ RFC 3174 SHA-1 for POSIX-portable AccessoriesChecksum (zero SDK / CNG dependency).
class Sha1 {
 public:
  void Update(const void* data, size_t len) {
    const auto* p = static_cast<const uint8_t*>(data);
    total_bits_ += static_cast<uint64_t>(len) * 8u;
    while (len > 0) {
      const size_t take = std::min(len, size_t{64} - buf_used_);
      std::copy_n(p, take, buf_.data() + buf_used_);
      buf_used_ += take;
      p += take;
      len -= take;
      if (buf_used_ == 64) {
        Compress(buf_.data());
        buf_used_ = 0;
      }
    }
  }

  std::string FinalHex() {
    buf_[buf_used_++] = 0x80;
    if (buf_used_ > 56) {
      std::fill(buf_.begin() + buf_used_, buf_.end(), uint8_t{0});
      Compress(buf_.data());
      buf_used_ = 0;
    }
    std::fill(buf_.begin() + buf_used_, buf_.begin() + 56, uint8_t{0});
    for (int i = 0; i < 8; ++i) {
      buf_[56 + i] = static_cast<uint8_t>((total_bits_ >> ((7 - i) * 8)) & 0xFFu);
    }
    Compress(buf_.data());

    static constexpr char kHex[] = "0123456789abcdef";
    std::string hex(40, '0');
    for (size_t i = 0; i < 5; ++i) {
      const uint32_t w = h_[i];
      for (int nib = 0; nib < 8; ++nib) {
        hex[i * 8 + static_cast<size_t>(nib)] = kHex[(w >> ((7 - nib) * 4)) & 0xFu];
      }
    }
    return hex;
  }

 private:
  static constexpr uint32_t Rol(uint32_t v, int bits) { return (v << bits) | (v >> (32 - bits)); }

  void Compress(const uint8_t* block) {
    uint32_t w[80];
    for (int i = 0; i < 16; ++i) {
      const int o = i * 4;
      w[i] = (uint32_t{block[o]} << 24) | (uint32_t{block[o + 1]} << 16) |
             (uint32_t{block[o + 2]} << 8) | uint32_t{block[o + 3]};
    }
    for (int i = 16; i < 80; ++i) {
      w[i] = Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }

    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4];
    for (int i = 0; i < 80; ++i) {
      uint32_t f = 0, k = 0;
      if (i < 20) {
        f = (b & c) | ((~b) & d);
        k = 0x5A827999u;
      } else if (i < 40) {
        f = b ^ c ^ d;
        k = 0x6ED9EBA1u;
      } else if (i < 60) {
        f = (b & c) | (b & d) | (c & d);
        k = 0x8F1BBCDCu;
      } else {
        f = b ^ c ^ d;
        k = 0xCA62C1D6u;
      }
      const uint32_t temp = Rol(a, 5) + f + e + k + w[i];
      e = d;
      d = c;
      c = Rol(b, 30);
      b = a;
      a = temp;
    }
    h_[0] += a;
    h_[1] += b;
    h_[2] += c;
    h_[3] += d;
    h_[4] += e;
  }

  uint32_t h_[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
  std::array<uint8_t, 64> buf_{};
  size_t buf_used_ = 0;
  uint64_t total_bits_ = 0;
};

AccParseResult FailLine(size_t line_no, std::string_view msg) {
  return {std::nullopt, "line " + std::to_string(line_no) + ": " + std::string(msg)};
}

}  // namespace

AccParseResult ParseAccManifest(std::string_view text) {
  if (text.size() >= 3 && static_cast<uint8_t>(text[0]) == 0xEF &&
      static_cast<uint8_t>(text[1]) == 0xBB && static_cast<uint8_t>(text[2]) == 0xBF) {
    text.remove_prefix(3);
  }

  bool saw_header = false;
  bool saw_converter = false;
  AccManifest out;
  std::set<std::pair<uint8_t, uint8_t>> seen_keys;

  size_t line_no = 0;
  size_t pos = 0;
  while (pos < text.size()) {
    ++line_no;
    const size_t nl = text.find('\n', pos);
    std::string_view raw = (nl == std::string_view::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
    pos = (nl == std::string_view::npos) ? text.size() : nl + 1;
    if (!raw.empty() && raw.back() == '\r') raw.remove_suffix(1);

    const auto fields = SplitFields(raw);
    if (fields.empty() || fields[0].front() == '#') continue;

    if (!saw_header) {
      if (fields.size() != 2 || fields[0] != "doax2-accessories" || fields[1] != "1") {
        return FailLine(line_no, "expected header 'doax2-accessories 1'");
      }
      saw_header = true;
      continue;
    }

    if (fields[0] == "converter") {
      if (saw_converter) return FailLine(line_no, "duplicate 'converter' line");
      if (fields.size() != 2 || !IsConverterWord(fields[1])) {
        return FailLine(line_no, "invalid 'converter' line");
      }
      out.converter = std::string(fields[1]);
      saw_converter = true;
      continue;
    }

    if (fields[0] != "acc") {
      return FailLine(line_no, "unknown record '" + std::string(fields[0]) + "'");
    }
    if (!saw_converter) {
      return FailLine(line_no, "'acc' entry before 'converter' line");
    }
    if (fields.size() != 9) {
      return FailLine(line_no, "expected 9 fields on 'acc' line");
    }

    AccManifestEntry entry;
    if (!ParseCategory(fields[1], &entry.category)) {
      return FailLine(line_no, "invalid accessory category '" + std::string(fields[1]) + "'");
    }
    if (!ParseRangeUInt<uint8_t>(fields[2], 1, MaxLocalId(entry.category), &entry.local_id)) {
      return FailLine(line_no, "invalid accessory local_id");
    }
    if (!ParseRangeUInt<uint8_t>(fields[3], 1, MaxDesignId(entry.category), &entry.design_id)) {
      return FailLine(line_no, "invalid accessory design_id");
    }
    if (!ParseRangeUInt<uint8_t>(fields[4], 1, MaxLocalId(entry.category), &entry.color_id)) {
      return FailLine(line_no, "invalid accessory color_id");
    }
    if (fields[5] == "1") {
      entry.knockoff_eligible = true;
    } else if (fields[5] == "0") {
      entry.knockoff_eligible = false;
    } else {
      return FailLine(line_no, "knockoff flag must be 0 or 1");
    }
    if (!suits::SafeFileName(fields[6])) {
      return FailLine(line_no, "unsafe chunk_file '" + std::string(fields[6]) + "'");
    }
    entry.chunk_file = std::string(fields[6]);
    if (!ParseRangeUInt<uint64_t>(fields[7], 1, UINT64_MAX, &entry.size)) {
      return FailLine(line_no, "invalid accessory byte size");
    }
    if (!IsLowerSha1(fields[8])) {
      return FailLine(line_no, "invalid accessory sha1");
    }
    entry.sha1 = std::string(fields[8]);

    if (!seen_keys.emplace(static_cast<uint8_t>(entry.category), entry.local_id).second) {
      return FailLine(line_no, "duplicate accessory (category, local_id)");
    }
    out.items.push_back(std::move(entry));
  }

  if (!saw_header) return {std::nullopt, "missing header 'doax2-accessories 1'"};
  if (!saw_converter) return {std::nullopt, "missing 'converter' line"};
  return {std::move(out), {}};
}

std::string FormatAccManifest(const AccManifest& m) {
  std::string out = "doax2-accessories 1\nconverter ";
  out += m.converter;
  out += '\n';
  for (const AccManifestEntry& e : m.items) {
    out += FormatAccLine(e);
  }
  return out;
}

std::string AccessoriesChecksum(const AccManifest& m) {
  if (m.items.empty()) return {};
  std::vector<std::string> lines;
  lines.reserve(m.items.size());
  for (const AccManifestEntry& e : m.items) {
    lines.push_back(FormatAccLine(e));
  }
  std::sort(lines.begin(), lines.end());

  Sha1 hasher;
  for (const std::string& line : lines) {
    hasher.Update(line.data(), line.size());
  }
  return hasher.FinalHex();
}

}  // namespace doa4::acc

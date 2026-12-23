// The DOA3 one-pick import's disc extract. See doa4_doa3_import_disc.h.

#include "doa4_doa3_import_disc.h"

#include <algorithm>
#include <fstream>
#include <optional>
#include <string_view>
#include <system_error>
#include <vector>

#include "doa4_utf8.h"

namespace doa4::doa3_import {

namespace fs = std::filesystem;

namespace {

char Lower(char c) { return (c >= 'A' && c <= 'Z') ? char(c - 'A' + 'a') : c; }

std::string LowerCopy(std::string_view s) {
  std::string out(s);
  for (char& c : out) c = Lower(c);
  return out;
}

bool SameNoCase(std::string_view a, std::string_view b) { return LowerCopy(a) == LowerCopy(b); }

// The last '/'-separated part of a disc path, and the folder before it ("" for the root).
std::string_view BaseName(std::string_view path) {
  const size_t slash = path.rfind('/');
  return slash == std::string_view::npos ? path : path.substr(slash + 1);
}
std::string_view Folder(std::string_view path) {
  const size_t slash = path.rfind('/');
  return slash == std::string_view::npos ? std::string_view() : path.substr(0, slash);
}

// The folder's parts with case folded: the key of a depth-first walk sorted by name, a folder before what it holds.
std::vector<std::string> WalkKey(std::string_view folder) {
  std::vector<std::string> parts;
  size_t start = 0;
  while (!folder.empty() && start <= folder.size()) {
    const size_t slash = folder.find('/', start);
    parts.push_back(LowerCopy(folder.substr(start, slash == std::string_view::npos ? slash : slash - start)));
    if (slash == std::string_view::npos) break;
    start = slash + 1;
  }
  return parts;
}

// The "files by name" walk: every file entry whose own name is `name` (ASCII case ignored), at any depth.
std::vector<const xdvdfs::Entry*> FilesNamed(const xdvdfs::Volume& volume, std::string_view name) {
  std::vector<const xdvdfs::Entry*> out;
  for (const auto& e : volume.entries) {
    if (!e.folder && SameNoCase(BaseName(e.path), name)) out.push_back(&e);
  }
  return out;
}

// The file `name` directly in `folder` (ASCII case ignored), or null.
const xdvdfs::Entry* FileIn(const xdvdfs::Volume& volume, std::string_view folder, std::string_view name) {
  const std::string path = folder.empty() ? std::string(name) : std::string(folder) + "/" + std::string(name);
  return xdvdfs::FindFile(volume, path);
}

struct KeptAfsEntry {
  uint32_t index = 0;
  uint64_t src_offset = 0;
  uint64_t dst_offset = 0;
  uint32_t size = 0;
};

struct SelectiveAfsPlan {
  std::vector<uint8_t> header_block;
  std::vector<KeptAfsEntry> kept;
  uint64_t total_size = 0;
};

struct Planned {
  const xdvdfs::Entry* entry;
  std::string name;  // the name it gets in the target (the importer's spelling)
  std::optional<SelectiveAfsPlan> selective;
  uint64_t output_size() const { return selective ? selective->total_size : entry->size; }
};

uint32_t ReadU32LE(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

void WriteU32LE(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v & 0xFFu);
  p[1] = uint8_t((v >> 8) & 0xFFu);
  p[2] = uint8_t((v >> 16) & 0xFFu);
  p[3] = uint8_t((v >> 24) & 0xFFu);
}

uint64_t Align2048(uint64_t v) { return (v + 2047u) & ~uint64_t(2047u); }

bool IsDoa3CostumeAsset(std::string_view raw_path) {
  static constexpr std::string_view kPrefixes[] = {
      "aya", "bas", "bay", "gen", "gok", "hik", "jan", "kas", "kor",
      "kte", "lei", "nin", "ryu", "sam", "sui", "tin", "zac",
  };
  const size_t slash = raw_path.find_last_of("/\\");
  const std::string_view name = (slash == std::string_view::npos) ? raw_path : raw_path.substr(slash + 1);
  const size_t dot = name.rfind('.');
  if (dot == std::string_view::npos || dot < 4) return false;
  const std::string ext = LowerCopy(name.substr(dot + 1));
  if (ext != "xpr" && ext != "cat") return false;
  const std::string stem = LowerCopy(name.substr(0, dot));
  const std::string_view pfx(stem.data(), 3);
  bool known = false;
  for (std::string_view k : kPrefixes) {
    if (pfx == k) {
      known = true;
      break;
    }
  }
  if (!known) return false;
  for (size_t i = 3; i < stem.size(); ++i) {
    if (stem[i] < '0' || stem[i] > '9') return false;
  }
  return true;
}

// Parse DOA3's 1174-entry path table at VA 0x3001E0 directly from Default.xbe bytes.
std::optional<std::vector<std::string>> TryReadDoa3XbePathTable(const std::vector<uint8_t>& xbe, uint32_t count) {
  if (xbe.size() < 0x124u || xbe[0] != 'X' || xbe[1] != 'B' || xbe[2] != 'E' || xbe[3] != 'H') {
    return std::nullopt;
  }
  const uint32_t base = ReadU32LE(xbe.data() + 0x104u);
  const uint32_t sec_cnt = ReadU32LE(xbe.data() + 0x11Cu);
  const uint32_t sec_tbl_va = ReadU32LE(xbe.data() + 0x120u);
  if (sec_tbl_va < base || sec_cnt == 0 || sec_cnt > 1024u) return std::nullopt;
  const uint64_t sec_tbl_off = uint64_t(sec_tbl_va - base);
  if (sec_tbl_off + uint64_t(sec_cnt) * 56u > xbe.size()) return std::nullopt;

  struct Sec {
    uint32_t va;
    uint32_t raddr;
    uint32_t rsize;
  };
  std::vector<Sec> secs;
  secs.reserve(sec_cnt);
  for (uint32_t i = 0; i < sec_cnt; ++i) {
    const uint8_t* p = xbe.data() + sec_tbl_off + size_t(i) * 56u;
    const uint32_t va = ReadU32LE(p + 4);
    const uint32_t raddr = ReadU32LE(p + 12);
    const uint32_t rsize = ReadU32LE(p + 16);
    if (rsize == 0) continue;
    if (uint64_t(raddr) + uint64_t(rsize) > xbe.size()) return std::nullopt;
    secs.push_back(Sec{va, raddr, rsize});
  }
  auto va_to_span = [&](uint32_t va, uint64_t* off, uint64_t* end) -> bool {
    for (const Sec& s : secs) {
      if (va >= s.va && uint64_t(va - s.va) < s.rsize) {
        *off = uint64_t(s.raddr) + uint64_t(va - s.va);
        *end = uint64_t(s.raddr) + uint64_t(s.rsize);
        return true;
      }
    }
    return false;
  };

  constexpr uint32_t kTableVa = 0x3001E0u;
  uint64_t tbl_off = 0, tbl_end = 0;
  if (!va_to_span(kTableVa, &tbl_off, &tbl_end) || tbl_off + uint64_t(count) * 4u > tbl_end) {
    return std::nullopt;
  }
  std::vector<std::string> paths;
  paths.reserve(count);
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t ptr_va = ReadU32LE(xbe.data() + tbl_off + size_t(i) * 4u);
    uint64_t str_off = 0, str_end = 0;
    if (!va_to_span(ptr_va, &str_off, &str_end)) return std::nullopt;
    uint64_t p = str_off;
    while (p < str_end && xbe[size_t(p)] != 0) ++p;
    if (p == str_end) return std::nullopt;
    paths.emplace_back(reinterpret_cast<const char*>(xbe.data() + str_off), size_t(p - str_off));
  }
  return paths;
}

std::optional<SelectiveAfsPlan> TryPlanSelectiveDoa3Afs(xdvdfs::Source& source, const xdvdfs::Entry& afs_entry,
                                                        const xdvdfs::Entry& xbe_entry) {
  constexpr uint32_t kDoa3EntryCount = 1174u;
  if (afs_entry.size < 8u + kDoa3EntryCount * 8u || xbe_entry.size < 0x124u || xbe_entry.size > (32u << 20)) {
    return std::nullopt;
  }
  uint8_t hdr[8];
  if (!source.Read(afs_entry.offset, hdr, sizeof(hdr))) return std::nullopt;
  if (hdr[0] != 'A' || hdr[1] != 'F' || hdr[2] != 'S' || hdr[3] != '\0') return std::nullopt;
  const uint32_t count = ReadU32LE(hdr + 4);
  if (count != kDoa3EntryCount) return std::nullopt;

  std::vector<uint8_t> xbe(static_cast<size_t>(xbe_entry.size));
  if (!source.Read(xbe_entry.offset, xbe.data(), xbe.size())) return std::nullopt;
  const std::optional<std::vector<std::string>> paths = TryReadDoa3XbePathTable(xbe, count);
  if (!paths || paths->size() != count) return std::nullopt;

  std::vector<uint8_t> toc(static_cast<size_t>(count) * 8u);
  if (!source.Read(afs_entry.offset + 8u, toc.data(), toc.size())) return std::nullopt;

  const uint64_t header_end = Align2048(8u + uint64_t(count + 1) * 8u);
  SelectiveAfsPlan plan;
  plan.header_block.assign(size_t(header_end), 0);
  plan.header_block[0] = 'A';
  plan.header_block[1] = 'F';
  plan.header_block[2] = 'S';
  plan.header_block[3] = '\0';
  WriteU32LE(plan.header_block.data() + 4, count);

  uint64_t cursor = header_end;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t orig_off = ReadU32LE(toc.data() + size_t(i) * 8u);
    const uint32_t orig_sz = ReadU32LE(toc.data() + size_t(i) * 8u + 4u);
    if (orig_sz == 0 || !IsDoa3CostumeAsset((*paths)[i])) continue;
    if (uint64_t(orig_off) < header_end || uint64_t(orig_off) + uint64_t(orig_sz) > afs_entry.size) return std::nullopt;
    if (cursor > 0xFFFFFFFFull) return std::nullopt;
    WriteU32LE(plan.header_block.data() + 8u + size_t(i) * 8u, uint32_t(cursor));
    WriteU32LE(plan.header_block.data() + 8u + size_t(i) * 8u + 4u, orig_sz);
    plan.kept.push_back(KeptAfsEntry{i, orig_off, cursor, orig_sz});
    cursor = Align2048(cursor + orig_sz);
  }
  if (plan.kept.empty() || cursor >= afs_entry.size) return std::nullopt;
  plan.total_size = cursor;
  return plan;
}

DiscResult Result(DiscResult::Outcome outcome, std::string detail) { return {outcome, std::move(detail)}; }

std::string ErrorText(const std::error_code& ec) { return ec ? " (" + ec.message() + ")" : std::string(); }

// The whole of a small file ("" when it cannot be read).
std::string ReadSmall(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::string();
  std::string text(4096, '\0');
  in.read(text.data(), std::streamsize(text.size()));
  text.resize(size_t(in.gcount()));
  return text;
}

// A file of ours in the target (a regular file or a link): removed; a folder there is left for the write to refuse.
bool RemoveOurs(const fs::path& path, std::error_code* ec) {
  const fs::file_status st = fs::symlink_status(path, *ec);
  if (!fs::is_regular_file(st) && !fs::is_symlink(st)) {
    ec->clear();
    return true;
  }
  return fs::remove(path, *ec) && !*ec;
}

DiscResult Extract(xdvdfs::Source& source, const std::string& image_name, const std::string& stamp_line,
                   const fs::path& target_dir, const std::function<bool()>& cancelled,
                   const std::function<void(uint64_t, uint64_t)>& progress, uint64_t chunk);

}  // namespace

DiscResult ExtractDoa3Files(const fs::path& image, const fs::path& target_dir, std::function<bool()> cancelled,
                            std::function<void(uint64_t, uint64_t)> progress, uint64_t chunk) {
  xdvdfs::FileSource source;
  if (!source.Open(image)) return Result(DiscResult::kReadError, Utf8(image) + ": the disc image cannot be opened");
  std::error_code abs_ec;
  const fs::path absolute = fs::absolute(image, abs_ec);
  std::error_code time_ec;
  const auto ticks = fs::last_write_time(image, time_ec).time_since_epoch().count();
  const std::string stamp = Utf8(abs_ec || absolute.empty() ? image : absolute) + "\t" +
                            std::to_string(source.size()) + "\t" +
                            std::to_string(time_ec ? 0 : static_cast<long long>(ticks)) + "\n";
  return Extract(source, Utf8(image), stamp, target_dir, cancelled, progress, chunk);
}

DiscResult ExtractDoa3FilesFrom(xdvdfs::Source& source, const std::string& image_name, const fs::path& target_dir,
                                std::function<bool()> cancelled, std::function<void(uint64_t, uint64_t)> progress,
                                uint64_t chunk) {
  const std::string stamp = image_name + "\t" + std::to_string(source.size()) + "\t0\n";
  return Extract(source, image_name, stamp, target_dir, cancelled, progress, chunk);
}

namespace {

// What the extract writes: the two files found on the disc, loadfile.afs with its selective plan when it has one.
struct DiscPlan {
  std::optional<xdvdfs::Volume> volume;  // holds the entries `files` points to
  std::vector<Planned> files;
  uint64_t bytes() const {
    uint64_t total = 0;
    for (const Planned& p : files) total += p.output_size();
    return total;
  }
};

// kOk, or why there is nothing to extract (kNotDoa3, kReadError). Reads the disc's tables and Default.xbe, writes
// nothing.
DiscResult PlanDisc(xdvdfs::Source& source, const std::string& image_name, DiscPlan* out) {
  xdvdfs::Error error = xdvdfs::Error::kNone;
  std::optional<xdvdfs::Volume>& volume = out->volume;
  volume = xdvdfs::ReadVolume(source, &error);
  if (!volume) {
    if (error == xdvdfs::Error::kNotXbox) return Result(DiscResult::kNotDoa3, image_name + ": not an Xbox disc image");
    return Result(DiscResult::kReadError, image_name + ": the disc's file tables cannot be read (damaged)");
  }

  // The afs folder: of the folders holding loadfile.afs, the first in a depth-first walk sorted by name.
  const std::vector<const xdvdfs::Entry*> afss = FilesNamed(*volume, "loadfile.afs");
  if (afss.empty()) return Result(DiscResult::kNotDoa3, image_name + ": no loadfile.afs on this disc");
  const xdvdfs::Entry* afs = *std::min_element(afss.begin(), afss.end(), [](const auto* a, const auto* b) {
    return WalkKey(Folder(a->path)) < WalkKey(Folder(b->path));
  });
  const std::string folder(Folder(afs->path));
  const std::string shown = folder.empty() ? std::string("the disc's root") : folder;

  std::vector<Planned>& plan = out->files;
  plan = {{afs, "loadfile.afs"}};
  const xdvdfs::Entry* xbe = FileIn(*volume, folder, "Default.xbe");
  if (!xbe && !folder.empty()) xbe = FileIn(*volume, "", "Default.xbe");
  if (!xbe) {
    return Result(DiscResult::kNotDoa3,
                  folder.empty() ? (image_name + ": Default.xbe is not in the disc's root")
                                 : (image_name + ": Default.xbe is in neither " + shown + " nor the disc's root"));
  }
  plan.push_back({xbe, "Default.xbe"});
  plan[0].selective = TryPlanSelectiveDoa3Afs(source, *afs, *xbe);
  return Result(DiscResult::kOk, {});
}

}  // namespace

std::optional<uint64_t> Doa3ExtractBytes(const fs::path& image) {
  xdvdfs::FileSource source;
  if (!source.Open(image)) return std::nullopt;
  DiscPlan plan;
  switch (PlanDisc(source, Utf8(image), &plan).outcome) {
    case DiscResult::kOk:
      return plan.bytes();
    case DiscResult::kNotDoa3:
      return 0;
    default:
      return std::nullopt;
  }
}

namespace {

DiscResult Extract(xdvdfs::Source& source, const std::string& image_name, const std::string& stamp_line,
                   const fs::path& target_dir, const std::function<bool()>& cancelled,
                   const std::function<void(uint64_t, uint64_t)>& progress, uint64_t chunk) {
  if (chunk == 0) chunk = kDiscChunk;
  DiscPlan disc;
  if (DiscResult planned = PlanDisc(source, image_name, &disc); planned.outcome != DiscResult::kOk) return planned;
  const std::vector<Planned>& plan = disc.files;

  const fs::path out = target_dir / "DOA3";
  std::error_code ec;
  fs::create_directories(out, ec);
  if (ec || !fs::is_directory(out, ec)) {
    return Result(DiscResult::kNoWriteAccess, Utf8(out) + ": the folder cannot be made" + ErrorText(ec));
  }

  // The source stamp: files are kept only from this same image. A stamp that is missing or names another image (or
  // this image changed) removes every name the extract writes, and this image's stamp is written before any copy, so a
  // retry after a cancel or a failure keeps the files that were finished.
  const fs::path stamp_path = out / "source.txt";
  const bool same_source = ReadSmall(stamp_path) == stamp_line;
  if (!same_source) {
    for (const char* name : {"loadfile.afs", "Default.xbe"}) {
      for (const fs::path& p : {out / name, out / (std::string(name) + ".part")}) {
        if (!RemoveOurs(p, &ec)) {
          return Result(DiscResult::kNoWriteAccess, Utf8(p) + ": left by another disc image; cannot be removed" +
                                                        ErrorText(ec));
        }
      }
    }
    const fs::path temp = out / "source.txt.tmp";
    {
      std::ofstream file(temp, std::ios::binary | std::ios::trunc);
      file.write(stamp_line.data(), std::streamsize(stamp_line.size()));
      file.close();
      if (!file) ec = std::make_error_code(std::errc::io_error);
    }
    if (!ec) fs::rename(temp, stamp_path, ec);
    if (ec) {
      std::error_code ignored;
      fs::remove(temp, ignored);
      return Result(DiscResult::kNoWriteAccess, Utf8(stamp_path) + ": cannot be written" + ErrorText(ec));
    }
  }

  const uint64_t total = disc.bytes();
  uint64_t done = 0;
  std::vector<char> buffer(size_t(std::min<uint64_t>(chunk, std::max<uint64_t>(total, 1))));  // no more than needed
  static const char kZeroPad[2048] = {};
  for (const Planned& p : plan) {
    const fs::path final_path = out / p.name;
    const uint64_t want_size = p.output_size();
    std::error_code size_ec;
    if (same_source && fs::is_regular_file(final_path, size_ec) && fs::file_size(final_path, size_ec) == want_size &&
        !size_ec) {
      done += want_size;  // kept: a file this image's extract already finished, at the expected size
      if (progress) progress(done, total);
      continue;
    }
    const fs::path part = out / (p.name + ".part");
    std::ofstream file(part, std::ios::binary | std::ios::trunc);
    if (!file) return Result(DiscResult::kNoWriteAccess, Utf8(part) + ": the file cannot be created");
    if (p.selective) {
      const SelectiveAfsPlan& sel = *p.selective;
      if (cancelled && cancelled()) return Result(DiscResult::kCancelled, Utf8(final_path) + ": cancelled while copying");
      file.write(reinterpret_cast<const char*>(sel.header_block.data()), std::streamsize(sel.header_block.size()));
      if (!file) return Result(DiscResult::kNoWriteAccess, Utf8(part) + ": the file cannot be written");
      done += sel.header_block.size();
      if (progress) progress(done, total);

      for (const KeptAfsEntry& ke : sel.kept) {
        for (uint64_t at = 0; at < ke.size;) {
          if (cancelled && cancelled()) {
            return Result(DiscResult::kCancelled, Utf8(final_path) + ": cancelled while copying");
          }
          const size_t n = size_t(std::min<uint64_t>(buffer.size(), ke.size - at));
          if (!source.Read(p.entry->offset + ke.src_offset + at, buffer.data(), n)) {
            return Result(DiscResult::kReadError, image_name + ": " + p.entry->path + " cannot be read");
          }
          file.write(buffer.data(), std::streamsize(n));
          if (!file) return Result(DiscResult::kNoWriteAccess, Utf8(part) + ": the file cannot be written");
          at += n;
          done += n;
          if (progress) progress(done, total);
        }
        const size_t pad = size_t(Align2048(ke.size) - ke.size);
        if (pad > 0) {
          file.write(kZeroPad, std::streamsize(pad));
          if (!file) return Result(DiscResult::kNoWriteAccess, Utf8(part) + ": the file cannot be written");
          done += pad;
          if (progress) progress(done, total);
        }
      }
    } else {
      for (uint64_t at = 0; at < p.entry->size;) {
        if (cancelled && cancelled()) return Result(DiscResult::kCancelled, Utf8(final_path) + ": cancelled while copying");
        const size_t n = size_t(std::min<uint64_t>(buffer.size(), p.entry->size - at));
        if (!source.Read(p.entry->offset + at, buffer.data(), n)) {
          return Result(DiscResult::kReadError, image_name + ": " + p.entry->path + " cannot be read");
        }
        file.write(buffer.data(), std::streamsize(n));
        if (!file) return Result(DiscResult::kNoWriteAccess, Utf8(part) + ": the file cannot be written");
        at += n;
        done += n;
        if (progress) progress(done, total);
      }
    }
    file.close();
    if (!file) return Result(DiscResult::kNoWriteAccess, Utf8(part) + ": the file cannot be written");
    if (want_size == 0 && progress) progress(done, total);
    std::error_code rename_ec;
    fs::rename(part, final_path, rename_ec);
    if (rename_ec) {
      return Result(DiscResult::kNoWriteAccess,
                    Utf8(part) + ": cannot be renamed to " + p.name + ErrorText(rename_ec));
    }
  }
  return Result(DiscResult::kOk, Utf8(out));
}

}  // namespace

}  // namespace doa4::doa3_import

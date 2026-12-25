// The retail proof's fight hash (rp_hash.h). No SDK: tests/host/rp_hash_host_test.cpp builds this file with rp_switch.cpp
// and rp_answers.cpp; the hash is xxHash's XXH3 (header only), the hash np_session.cpp HashRows uses.
#include "rp_hash.h"
#if defined(DOA4_ROLLBACK)
#include <rex/types.h>
#endif
#include "rollback/rb_announce.h"

#include <atomic>
#include <cstring>
#include <exception>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <sstream>
#include <thread>

#ifdef _WIN32
#include <share.h>
#endif

#ifndef XXH_INLINE_ALL
#define XXH_INLINE_ALL
#endif
#include <xxhash.h>

namespace doa4::rp::hash {
namespace {

uint8_t U8(Memory& m, uint32_t a) {
  uint8_t b = 0;
  m.Read(a, &b, 1);
  return b;
}
uint16_t U16(Memory& m, uint32_t a) {
  uint8_t b[2] = {};
  m.Read(a, b, 2);
  return uint16_t(b[0] << 8 | b[1]);
}
uint32_t U32(Memory& m, uint32_t a) {
  uint8_t b[4] = {};
  m.Read(a, b, 4);
  return uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3];
}

std::string Hex16(uint64_t v) {
  char b[17];
  std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(v));
  return b;
}
std::string Hex8(uint32_t v) {
  char b[9];
  std::snprintf(b, sizeof b, "%08x", v);
  return b;
}
std::string HexBytes(const uint8_t* p, size_t n) {
  static const char kHex[] = "0123456789abcdef";
  std::string s;
  s.reserve(n * 2);
  for (size_t i = 0; i < n; ++i) s += kHex[p[i] >> 4], s += kHex[p[i] & 0xF];
  return s;
}
std::string Dec(uint64_t v) { return std::to_string(v); }

}  // namespace

uint64_t RegionHash(const uint8_t* bytes, size_t length) { return XXH3_64bits(bytes, length); }

uint64_t TotalHash(const uint64_t hashes[3]) {
  uint8_t be[24];
  for (int k = 0; k < 3; ++k) {
    for (int i = 0; i < 8; ++i) be[k * 8 + i] = uint8_t(hashes[k] >> (56 - 8 * i));
  }
  return RegionHash(be, sizeof be);
}

Config ConfigFrom(const Switch& s, bool retail_allowed) {
  Config c;
  // a refused switch is kOff; the look-around fix round (A1): and only with the call log opened (rp_log.cpp AtStart)
  // Task 12: kOnline as kOn (h lines on; retail_allowed is then rpo.log opened)
  c.retail = (s.mode == Mode::kOn || s.mode == Mode::kOnline) && retail_allowed;
  c.session = s.hash_session;
  c.diag = s.diag;
  if (!c.session) c.poke_frame = s.poke_frame;  // the equality control never pokes
  if (c.retail && !c.session) c.desync_frame = s.rpo_sim_desync;
  return c;
}

Writer::Writer(Config config, Sink* sink) : config_(config), sink_(sink) {}

void Writer::Put(const std::string& line) { sink_->FileLine(line); }

void Writer::PutBetween(const std::string& line, bool flush_now) {
  if (!between_started_) {
    between_started_ = true;
    sink_->BetweenLine("rp_between version=1 regions=side0,side1 side0=" + Hex8(kSide0) + " side1=" + Hex8(kSide1) +
                       " bytes=" + Dec(kSideLength) + "\n");
    ++between_unflushed_;
  }
  sink_->BetweenLine(line);
  if (flush_now || ++between_unflushed_ >= kBetweenFlushLines) {
    sink_->BetweenFlush();
    between_unflushed_ = 0;
  }
}

bool Writer::WriteH(uint32_t frame, const Regions& r, const std::string& keys, std::vector<std::string>* logs) {
  if (h_in_match_ > 0 && frame <= last_frame_) {  // the format: (match, frame) strictly ascending within a file
    ++dropped_;  // every one, past the log's limit too: the match-end line's dropped= key
    if (not_after_logged_ < kNotAfterLogLimit) {
      ++not_after_logged_;
      logs->push_back("[doa4][RP] hash: match " + Dec(match_) + " frame " + Dec(frame) + " not after frame " +
                      Dec(last_frame_) + ": not written");
    }
    return false;
  }
  if (!started_) {
    started_ = true;
    Put("regions side0 side1 gen\n");
  }
  Put("h " + Dec(match_) + " " + Dec(frame) + " " + Hex16(r.total) + " " + Hex16(r.hash[0]) + " " + Hex16(r.hash[1]) +
      " " + Hex16(r.hash[2]) + keys + "\n");
  if (config_.diag) {
    Put("raw " + Dec(match_) + " " + Dec(frame) + " " + HexBytes(r.side0, kSideLength) + " " +
        HexBytes(r.side1, kSideLength) + "\n");
  }
  ++h_in_match_;
  ++h_since_end_;
  last_frame_ = frame;
  return true;
}

namespace {
// The wall contact word of a side record's copy: 1 for any address, 0 stays 0 (kWallContactOffset).
void WallContactAsFlag(uint8_t* side) {
  uint8_t* word = side + kWallContactOffset;
  const bool set = (word[0] | word[1] | word[2] | word[3]) != 0;
  std::memset(word, 0, 4);
  word[3] = set ? 1 : 0;
}
// The three regions' bytes as memory holds them now, and their hashes.
template <typename R>
void ReadRegions(Memory& m, R* r, bool mask_model = false) {
  m.Read(kSide0, r->side0, kSideLength);
  m.Read(kSide1, r->side1, kSideLength);
  std::vector<uint8_t> gen(kGeneratorLength);
  m.Read(kGenerator, gen.data(), kGeneratorLength);
  uint8_t s0[kSideLength], s1[kSideLength];
  std::memcpy(s0, r->side0, kSideLength);
  std::memcpy(s1, r->side1, kSideLength);
  WallContactAsFlag(s0);
  WallContactAsFlag(s1);
  const uint64_t with_model[2] = {RegionHash(s0, kSideLength), RegionHash(s1, kSideLength)};
  s0[kModelOffset] = 0;
  s1[kModelOffset] = 0;
  r->bare[0] = RegionHash(s0, kSideLength);
  r->bare[1] = RegionHash(s1, kSideLength);
  r->hash[0] = mask_model ? r->bare[0] : with_model[0];
  r->hash[1] = mask_model ? r->bare[1] : with_model[1];
  r->hash[2] = RegionHash(gen.data(), gen.size());
  r->total = TotalHash(r->hash);
}
// The gate keys every h line carries (R110 (4), R113).
std::string GateKeys(Memory& m) {
  return " nm0=" + Dec(U32(m, kNetmatch)) + " g1=" + Dec(U32(m, kGate1Word) & 1u) + " g2=" + Hex8(U32(m, kGate2Word));
}
}  // namespace

void Writer::OnReseed(uint32_t state, uint32_t seed, uint32_t return_address, Memory& memory, uint32_t session_frame,
                      uint32_t thread, bool mask_model) {
  if (state != kGenerator || !config_.retail || config_.session) return;
  if (return_address != kFightSite) {
    // The between record's seed line: every other site's seeding of the gameplay generator, at the call (before the
    // original function), whatever the site (an unknown third one included).
    if (!config_.diag) return;
    std::lock_guard<std::mutex> lock(mutex_);
    char tid[16];
    std::snprintf(tid, sizeof tid, "0x%x", thread);  // as the diag thread lines' {:#x} (0 prints 0x0)
    PutBetween("seed " + Dec(match_) + " f=" + Dec(session_frame) + " ra=" + Hex8(return_address) +
                   " nm0=" + Dec(U32(memory, kNetmatch)) + " nmf=" + Dec(U32(memory, kNetmatchFrame)) +
                   " seed=" + Hex8(seed) + " tid=" + tid + "\n",
               true);
    return;
  }
  std::vector<std::string> logs;
  std::vector<Row> rows;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    ++fight_steps_;  // the between record's steps= (every fight-site seeding, written or not)
    // Before the original function: the generator as frame N-1's draws left it (R110 (2)).
    Regions r;
    ReadRegions(memory, &r, mask_model);
    const uint32_t frame = U32(memory, kNetmatchFrame);
    const uint64_t match_id =  // for the rows only: no read without a sink
        row_sink_ ? uint64_t(U32(memory, kNetmatchId)) << 32 | U32(memory, kNetmatchId + 4) : 0;
    if (rollback_buffering_) {
      PendingH p;
      p.r = r;
      p.match_id = match_id;
      p.gate_keys = GateKeys(memory);
      p.mode = U8(memory, kModeByte);
      p.seed = seed;
      p.delay = U32(memory, kNetmatchDelay);
      pending_h_[frame] = std::move(p);
    } else {
      const bool first = h_in_match_ == 0;
      std::string keys = GateKeys(memory);
      if (first) keys += " mode=" + Dec(U8(memory, kModeByte)) + " seed=" + Hex8(seed);
      const uint16_t life_now = uint16_t(r.side0[kLifeOffset] << 8 | r.side0[kLifeOffset + 1]);
      if (WriteH(frame, r, keys, &logs)) {
        rows.push_back({match_id, frame, r.bare[0], r.bare[1], r.hash[2]});
        if (first) logs.push_back("[doa4][RP] delay " + Dec(U32(memory, kNetmatchDelay)));
        if (report_next_) {
          report_next_ = false;
          logs.push_back("[doa4][RP] poke: next hashed frame " + Dec(frame) + " reads " + Dec(life_now));
        }
        if (config_.poke_frame && !poked_ && match_ == 1 && frame == *config_.poke_frame) {
          // After the line's hashes: XOR bit 0 of side record 0's life (u16, big-endian), once.
          const uint16_t now = U16(memory, kSide0 + kLifeOffset);
          const uint16_t poked = uint16_t(now ^ 1u);
          const uint8_t be[2] = {uint8_t(poked >> 8), uint8_t(poked)};
          memory.Write(kSide0 + kLifeOffset, be, 2);
          poked_ = true;
          report_next_ = true;
          logs.push_back("[doa4][RP] poke: match 1 frame " + Dec(frame) + " side0 life " + Dec(now) + " -> " +
                         Dec(poked));
        }
      }
    }
    if (config_.desync_frame != 0 && frame == config_.desync_frame) {  // part of the frame: a rollback plays it again
      const uint8_t low = U8(memory, kSide0 + kLifeOffset + 1) ^ 1u;
      memory.Write(kSide0 + kLifeOffset + 1, &low, 1);
      logs.push_back("[doa4][RP] test: side 0's life changed at frame " + Dec(frame));
    }
  }
  for (const std::string& l : logs) sink_->GameLog(l);
  if (row_sink_) {
    for (const Row& row : rows) row_sink_(row);
  }
}

void Writer::FlushLocked(uint32_t max_frame, bool flush_all, std::vector<std::string>* logs, std::vector<Row>* rows) {
  auto it = pending_h_.begin();
  while (it != pending_h_.end() && (flush_all || it->first <= max_frame)) {
    const uint32_t frame = it->first;
    const PendingH& p = it->second;
    const bool first = h_in_match_ == 0;
    std::string keys = p.gate_keys;
    if (first) keys += " mode=" + Dec(p.mode) + " seed=" + Hex8(p.seed);
    if (WriteH(frame, p.r, keys, logs)) {
      if (rows && frame <= max_frame) rows->push_back({p.match_id, frame, p.r.bare[0], p.r.bare[1], p.r.hash[2]});
      if (first) logs->push_back("[doa4][RP] delay " + Dec(p.delay));
    }
    it = pending_h_.erase(it);
  }
  if (pending_end_ && (flush_all || pending_end_->trigger_frame <= max_frame)) {
    if (h_since_end_ > 0) {
      ++round_;
      h_since_end_ = 0;
      Put("end " + Dec(match_) + " " + Dec(round_) + " winner=" + Dec(pending_end_->winner) + " life=" +
          Dec(pending_end_->life0) + "," + Dec(pending_end_->life1) + " timer=" + Dec(pending_end_->timer) +
          " rounds=" + Dec(pending_end_->rounds) + "\n");
    }
    pending_end_.reset();
  }
}

void Writer::SetRollbackBuffering(bool enabled) {
  std::vector<std::string> logs;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!enabled && rollback_buffering_) {
      FlushLocked(0, /*flush_all=*/true, &logs, nullptr);
    }
    rollback_buffering_ = enabled;
  }
  for (const std::string& l : logs) sink_->GameLog(l);
}

void Writer::DiscardAfter(uint32_t cut_tick) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto it = pending_h_.upper_bound(cut_tick);
  pending_h_.erase(it, pending_h_.end());
  if (pending_end_ && pending_end_->trigger_frame > cut_tick) {
    pending_end_.reset();
    seen_round_ = true;
  }
}

void Writer::FlushConfirmed(uint32_t confirmed_tick) {
  std::vector<std::string> logs;
  std::vector<Row> rows;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    FlushLocked(confirmed_tick, /*flush_all=*/false, &logs, &rows);
  }
  for (const std::string& l : logs) sink_->GameLog(l);
  if (row_sink_) {
    for (const Row& row : rows) row_sink_(row);
  }
}

void Writer::OnSessionFrame(uint32_t session_frame, Memory& memory) {
  if (!config_.session) return;
  std::vector<std::string> logs;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (U8(memory, kFightStateByte) != 2) return;
    Regions r;
    ReadRegions(memory, &r);
    std::string keys = GateKeys(memory);
    if (h_in_match_ == 0) keys += " mode=" + Dec(U8(memory, kModeByte)) + " src=session";
    WriteH(session_frame, r, keys, &logs);
  }
  for (const std::string& l : logs) sink_->GameLog(l);
}

void Writer::FlushBetween() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!Between() || between_unflushed_ == 0) return;  // the record off, or nothing held since the last flush
  sink_->BetweenFlush();
  between_unflushed_ = 0;
}

void Writer::OnFrame(Memory& memory, uint32_t session_frame) {
  std::vector<std::string> logs;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    const uint8_t state = U8(memory, kFightStateByte);
    // The netmatch word, read once: this one value serves the fr line's nm0= and last= and rule 6 below (a second read
    // could see another value and give a last=1 line without the match-end line, or the reverse).
    const uint32_t netmatch = U32(memory, kNetmatch);
    if (Between()) {
      // The between record's fr line, before this step changes the match's counts: every frame with the netmatch word
      // non-zero, except a frame of a round being fought that the hash covers: fight state byte 2, this match already has
      // an h line, and the fight was stepped exactly once since the previous frame step (steps=1); and once more, marked
      // last=1, on the first frame that sees the word at 0 after non-zero (the frame rule 6 decides the match-end line on).
      const bool last = netmatch == 0 && seen_netmatch_;
      const bool fought = state == 2 && h_in_match_ > 0 && fight_steps_ == 1;
      if (last || (netmatch != 0 && !fought)) {
        uint8_t side0[kSideLength], side1[kSideLength];
        memory.Read(kSide0, side0, kSideLength);
        memory.Read(kSide1, side1, kSideLength);
        PutBetween("fr " + Dec(match_) + " f=" + Dec(session_frame) + " nm0=" + Dec(netmatch) +
                       " nmf=" + Dec(U32(memory, kNetmatchFrame)) + " fs=" + Dec(state) + " steps=" + Dec(fight_steps_) +
                       " h=" + (h_in_match_ > 0 ? Dec(last_frame_) : std::string("-")) + " last=" + (last ? "1" : "0") +
                       " side0=" + HexBytes(side0, kSideLength) + " side1=" + HexBytes(side1, kSideLength) + "\n",
                   last);
      }
    }
    fight_steps_ = 0;
    // Rule 5: the round's end, the first frame that sees the fight state at 3 after 2.
    if (state == 2) {
      seen_round_ = true;
    } else if (state == 3 && seen_round_) {
      seen_round_ = false;
      if (rollback_buffering_) {
        PendingEnd pe;
        pe.trigger_frame = U32(memory, kNetmatchFrame);
        pe.winner = U8(memory, kRoundWinnerByte);
        pe.life0 = U16(memory, kSide0 + kLifeOffset);
        pe.life1 = U16(memory, kSide1 + kLifeOffset);
        pe.timer = U16(memory, kRoundTimer);
        pe.rounds = U8(memory, kRoundCountByte);
        pending_end_ = pe;
      } else if (h_since_end_ > 0) {
        ++round_;
        h_since_end_ = 0;
        Put("end " + Dec(match_) + " " + Dec(round_) + " winner=" + Dec(U8(memory, kRoundWinnerByte)) + " life=" +
            Dec(U16(memory, kSide0 + kLifeOffset)) + "," + Dec(U16(memory, kSide1 + kLifeOffset)) +
            " timer=" + Dec(U16(memory, kRoundTimer)) + " rounds=" + Dec(U8(memory, kRoundCountByte)) + "\n");
      }
    }
    // Rule 6: the match's end, the first frame that sees netmatch +0 at 0 after non-zero (the word as read above).
    if (netmatch != 0) {
      seen_netmatch_ = true;
    } else if (seen_netmatch_) {
      seen_netmatch_ = false;
      if (rollback_buffering_) {
        FlushLocked(0, /*flush_all=*/true, &logs, nullptr);
      }
      if (h_in_match_ > 0) {
        const uint8_t won0 = U8(memory, kSide0 + kWonOffset), won1 = U8(memory, kSide1 + kWonOffset);
        const uint8_t towin = U8(memory, kRoundsToWin);
        const bool w0 = won0 >= towin, w1 = won1 >= towin;
        const int winner = (w0 && !w1) ? 0 : (w1 && !w0) ? 1 : 2;
        Put("match-end " + Dec(match_) + " winner=" + Dec(winner) + " frames=" + Dec(U32(memory, kNetmatchFrame)) +
            " won=" + Dec(won0) + "," + Dec(won1) + " towin=" + Dec(towin) + " cand=" +
            Dec(U8(memory, kMatchWinnerCandidate)) + " dropped=" + Dec(dropped_) + "\n");
        dropped_ = 0;
        if (match_ == 1 && config_.poke_frame && !poked_) {
          logs.push_back("[doa4][RP] poke: frame " + Dec(*config_.poke_frame) + " was not hashed");
        }
        ++match_;
        round_ = 0;
        h_in_match_ = 0;
        h_since_end_ = 0;
        report_next_ = false;
      }
    }
  }
  for (const std::string& l : logs) sink_->GameLog(l);
}

// ---- BaseMemory, FileSink ----

void BaseMemory::Read(uint32_t address, uint8_t* out, uint32_t length) { std::memcpy(out, base_ + address, length); }
void BaseMemory::Write(uint32_t address, const uint8_t* bytes, uint32_t length) {
  DOA4_RB_ANNOUNCE(base_ + address, length);
  std::memcpy(base_ + address, bytes, length);
}

FileSink::FileSink(std::string np_dir, std::function<void(std::string_view)> log, std::filesystem::path file)
    : np_dir_(std::move(np_dir)), log_(std::move(log)), online_file_(std::move(file)) {}

void FileSink::OpenNow() {
  if (!file_ && !tried_) FileLine({});  // the open of the first line, with nothing written
}

std::filesystem::path FileFor(const Switch& s, const std::string& np_dir, const std::filesystem::path& user_data) {
  // As FileLine builds it from np_dir: the variable's bytes in the process code page (a value that is not a path
  // gives an empty result here; FileLine then names it)
  if (!np_dir.empty()) {
    try {
      return std::filesystem::path(np_dir) / "rp_fight_hash.txt";
    } catch (const std::exception&) {
      return {};
    }
  }
  if (s.mode == Mode::kOnline && !user_data.empty()) return user_data / "online" / "rp_fight_hash.txt";
  return {};
}

FileSink::~FileSink() {
  if (file_) std::fclose(file_);
  BetweenFlush();  // the held between lines (fewer than 60, none of them a last line)
  if (between_) std::fclose(between_);
}

void FileSink::FileLine(std::string_view line) {
  if (!file_) {
    if (tried_) return;
    tried_ = true;
    std::string why;
    if (np_dir_.empty() && !online_file_.empty()) {
      // Preserve the previous non-empty online fight-hash log across relaunches so a quick restart after a desync
      // does not wipe the divergence frame. An empty file (0 bytes, e.g. a launch with no fight) leaves .prev intact.
      std::error_code ec;
      const auto prev_size = std::filesystem::file_size(online_file_, ec);
      if (!ec && prev_size > 0) {
        const std::filesystem::path prev = online_file_.parent_path() / "rp_fight_hash.prev.txt";
        std::filesystem::remove(prev, ec);
        ec.clear();
        std::filesystem::rename(online_file_, prev, ec);
      }
      // Task 12 (kOnline without DOA4_NP_DIR): <user data>/online/rp_fight_hash.txt, shared for reading as below
#ifdef _WIN32
      file_ = _wfsopen(online_file_.c_str(), L"wb", _SH_DENYWR);
#else
      file_ = std::fopen(online_file_.c_str(), "wb");
#endif
      if (!file_) {
        const std::u8string u8 = online_file_.u8string();
        why = Printable(std::string(u8.begin(), u8.end())) + ": the file cannot be created";
      }
    } else if (np_dir_.empty()) {
      why = "DOA4_NP_DIR not set";
    } else {
      try {
        // As rp_log.cpp builds live_calls.log's path: the variable's bytes in the process code page.
        const std::filesystem::path path = std::filesystem::path(np_dir_) / "rp_fight_hash.txt";
#ifdef _WIN32
        // Shared for reading (a tool may read the file while the game runs), not for writing.
        file_ = _wfsopen(path.c_str(), L"wb", _SH_DENYWR);
#else
        file_ = std::fopen(path.c_str(), "wb");
#endif
        if (!file_) why = "DOA4_NP_DIR=" + Printable(np_dir_) + ": the file cannot be created";
      } catch (const std::exception&) {
        file_ = nullptr;
        why = "DOA4_NP_DIR=" + Printable(np_dir_) + " is not a path";
      }
    }
    if (!file_) {
      GameLog("[doa4][RP] rp_fight_hash.txt not opened: " + why);
      return;
    }
  }
  // One fwrite of the whole line into the empty buffer, then one flush: the line reaches the file whole in one write.
  std::fwrite(line.data(), 1, line.size(), file_);
  std::fflush(file_);
}

void FileSink::GameLog(std::string_view text) {
  if (log_) log_(text);
}

void FileSink::BetweenLine(std::string_view line) {
  if (!between_) {
    if (between_tried_) return;
    between_tried_ = true;
    std::string why;
    if (np_dir_.empty()) {
      why = "DOA4_NP_DIR not set";
    } else {
      try {
        const std::filesystem::path path = std::filesystem::path(np_dir_) / "rp_between.txt";
#ifdef _WIN32
        between_ = _wfsopen(path.c_str(), L"wb", _SH_DENYWR);
#else
        between_ = std::fopen(path.c_str(), "wb");
#endif
        if (!between_) why = "DOA4_NP_DIR=" + Printable(np_dir_) + ": the file cannot be created";
      } catch (const std::exception&) {
        between_ = nullptr;
        why = "DOA4_NP_DIR=" + Printable(np_dir_) + " is not a path";
      }
    }
    if (!between_) {
      GameLog("[doa4][RP] rp_between.txt not opened: " + why);
      return;
    }
    // No stdio buffer: BetweenFlush hands the held whole lines to one fwrite, which is then one write of the file.
    std::setvbuf(between_, nullptr, _IONBF, 0);
  }
  between_held_.append(line.data(), line.size());
}

void FileSink::BetweenFlush() {
  if (!between_ || between_held_.empty()) return;
  std::fwrite(between_held_.data(), 1, between_held_.size(), between_);
  std::fflush(between_);
  between_held_.clear();
}

// ---- The game's side ----
namespace {
std::atomic<uint32_t> g_reseed_site{0};  // kFightSite when OnReseed is armed, else 0 (no return address is 0)
std::atomic<Writer*> g_writer{nullptr};
std::atomic<bool> g_reseed_any{false};  // the between record: every return address reaches the Writer
// The look-around fix round (B6): the Writer, its sink and the frames callback are made by `new` in Start and never
// deleted in the game: a guest thread (OnReseed) or the frame step may still reach them through g_writer while the
// process exits, after static destruction has begun (rp_live.cpp St() leaks its State for the same reason, R121 M5).
// Only StopForTest deletes them (host tests, no other thread running). So the sink's destructor never runs in the game:
// the between record's held lines are written at the session's quit (FlushBetween), not at exit.
std::function<uint32_t()>* g_frames = nullptr;  // the session frame (live_calls.log's f=), set by Start before guest code
FileSink* g_sink = nullptr;
Writer* g_owned = nullptr;

uint32_t SessionFrame() { return g_frames && *g_frames ? (*g_frames)() : 0; }

// This thread's number as the C++ runtime prints it (the OS thread id on Windows), as rp_live.cpp's diag thread lines.
uint32_t ThreadNumber() {
  thread_local const uint32_t n = [] {
    std::ostringstream text;
    text << std::this_thread::get_id();
    return uint32_t(std::strtoul(text.str().c_str(), nullptr, 10));
  }();
  return n;
}
}  // namespace

void Start(const Switch& s, std::string np_dir, std::function<void(std::string_view)> log,
           std::function<uint32_t()> frames, bool retail_allowed, const std::filesystem::path& user_data) {
  const Config c = ConfigFrom(s, retail_allowed);
  // the look-around fix round (A1): one game-log line in every mode, so a copy whose call log was refused says so
  if (log) {
    log(std::string("[doa4][RP] fight hash: retail ") + (c.retail ? "on" : "off") + " session " +
        (c.session ? "on" : "off"));
  }
  if (!c.retail && !c.session) return;  // both off: nothing is made, nothing is armed
  // B6: never deleted in the game (see g_owned)
  g_frames = new std::function<uint32_t()>(std::move(frames));
  // Task 12: under kOnline without DOA4_NP_DIR the file is FileFor's <user data>/online/rp_fight_hash.txt
  const std::filesystem::path online_file = np_dir.empty() ? FileFor(s, np_dir, user_data) : std::filesystem::path();
  g_sink = new FileSink(std::move(np_dir), std::move(log), online_file);
  if (s.mode == Mode::kOnline) g_sink->OpenNow();  // one start, one file: truncated now, not at the first line
  g_owned = new Writer(c, g_sink);
  g_writer.store(g_owned, std::memory_order_release);
  if (c.retail && !c.session) g_reseed_site.store(kFightSite, std::memory_order_release);
  if (c.retail && !c.session && c.diag) g_reseed_any.store(true, std::memory_order_release);
}

void OnReseed(uint32_t state, uint32_t seed, uint32_t return_address, uint8_t* base, bool mask_model) {
  // One comparison and out for any other return address, unless the between record is on (diagnostics only).
  if (return_address != g_reseed_site.load(std::memory_order_relaxed) &&
      !g_reseed_any.load(std::memory_order_relaxed))
    return;
  BaseMemory memory(base);
  const bool fight = return_address == kFightSite;
  g_writer.load(std::memory_order_acquire)
      ->OnReseed(state, seed, return_address, memory, fight ? 0 : SessionFrame(), fight ? 0 : ThreadNumber(),
                 mask_model);
}

void OnFrame(uint8_t* base) {
  Writer* w = g_writer.load(std::memory_order_acquire);
  if (!w) return;
  BaseMemory memory(base);
  w->OnFrame(memory, w->Between() ? SessionFrame() : 0);  // the session frame is printed on fr lines only
}

void FlushBetween() {
  Writer* w = g_writer.load(std::memory_order_acquire);
  if (!w) return;
  w->FlushBetween();
}

void OnSessionFrame(uint32_t session_frame, uint8_t* base) {
  Writer* w = g_writer.load(std::memory_order_acquire);
  if (!w) return;
  BaseMemory memory(base);
  w->OnSessionFrame(session_frame, memory);
}

void SetRollbackBuffering(bool enabled) {
  Writer* w = g_writer.load(std::memory_order_acquire);
  if (w) w->SetRollbackBuffering(enabled);
}

void DiscardAfter(uint32_t cut_tick) {
  Writer* w = g_writer.load(std::memory_order_acquire);
  if (w) w->DiscardAfter(cut_tick);
}

void FlushConfirmed(uint32_t confirmed_tick) {
  Writer* w = g_writer.load(std::memory_order_acquire);
  if (w) w->FlushConfirmed(confirmed_tick);
}

void SetRowSink(std::function<void(const Row&)> sink) {
  Writer* w = g_writer.load(std::memory_order_acquire);
  if (w) w->SetRowSink(std::move(sink));
}

void StopForTest() {
  g_reseed_site.store(0);
  g_reseed_any.store(false);
  g_writer.store(nullptr);
  // host tests only (no other thread running): the one place they are deleted; the sink's destructor writes the held
  // between lines and closes the files
  delete g_owned;
  g_owned = nullptr;
  delete g_sink;
  g_sink = nullptr;
  delete g_frames;
  g_frames = nullptr;
}

}  // namespace doa4::rp::hash

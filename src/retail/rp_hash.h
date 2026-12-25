// The retail online proof's fight hash (Task 8; plan "Files the copies write", ruling R116's format file
// notes/plans/2026-11-12-doa4-retail-online-proof/rp-fight-hash-format.md, rulings R109, R110 and R113).
//
// Each copy writes <DOA4_NP_DIR>/rp_fight_hash.txt: a first line `regions side0 side1 gen`, then
//   h <match> <frame> <total> <side0> <side1> <gen> nm0=<n> g1=<0|1> g2=<8 hex> [mode=<n> seed=<8 hex> | mode=<n> src=session]
//   raw <match> <frame> <240 hex of side0> <240 hex of side1>          (DOA4_RP_DIAG=1 only, after each h line)
//   end <match> <round> winner=<n> life=<a>,<b> timer=<n> rounds=<n>
//   match-end <match> winner=<0|1|2> frames=<n> won=<a>,<b> towin=<n> cand=<n> dropped=<n>
// (dropped: re-seeds not written by the ascending guard since the last match-end line or the file's start)
// and the game's log gets `[doa4][RP] fight hash: retail on|off session on|off` (Start, once; the look-around fix round,
// A1), `[doa4][RP] delay <n>` (a retail match's first h line), the poke's three lines and, at most once,
// `[doa4][RP] rp_fight_hash.txt not opened: <why>`, and at most 20 times `[doa4][RP] hash: match <m> frame <f> not after
// frame <l>: not written`.
//
// Where the h line is taken:
// - a retail match (DOA4_RP=on or, from real online Task 12, DOA4_RP=online; DOA4_RP_HASH_SESSION unset): in the hook
//   of sub_82334C60, BEFORE the original function,
//   when the generator is kGenerator and the return address is kFightSite (recomp.9.cpp:66444-66446; the other two
//   seedings of the same generator, kSetupSite and kStartSite, write nothing). <frame> is the netmatch frame.
// - the equality control (DOA4_RP_HASH_SESSION=1, whatever DOA4_RP is): from our own session's frame hook, right after the
//   session's own digest row (np_session.cpp HashRows: the state entering session frame f, which both peers' checksums
//   compare), once per session frame while the fight state byte is 2; <frame> is the session frame. OnReseed writes
//   nothing then, and nothing is poked.
// The end step (end and match-end lines) runs from rp::OnFrame, the frame hook's step, in both cases.
//
// The between record (rp11a; rulings R138 (3), R142 (4), R143): with the retail mode (DOA4_RP=on, no
// DOA4_RP_HASH_SESSION) AND DOA4_RP_DIAG=1, the same Writer, under the same mutex, writes <DOA4_NP_DIR>/rp_between.txt,
// the frames the hash does not cover. Created at its first line; whole lines held and written in one write every
// kBetweenFlushLines lines, after every seed line, after every last=1 line and at the session's quit (FlushBetween, from
// np_session.cpp's Quit). The look-around fix round (B6): the writer and its sink are never destroyed in the game (a
// guest thread may reach them while the process exits), so nothing is written at exit; a copy that exits, is killed
// (the driver's ending, the shutdown watchdog's TerminateProcess) or crashes loses the lines held since the last flush:
// at most 59, the newest.
//   rp_between version=1 regions=side0,side1 side0=83033b40 side1=83033bdc bytes=120      the first line, once
//   seed <match> f=<session frame> ra=<8 hex> nm0=<n> nmf=<n> seed=<8 hex> tid=0x<hex>
//       every seeding of kGenerator whose return address is not kFightSite, in the hook, before the original function
//   fr <match> f=<session frame> nm0=<n> nmf=<n> fs=<n> steps=<n> h=<n|-> last=<0|1> side0=<240 hex> side1=<240 hex>
//       from the frame step (before the game's frame function): every frame with the netmatch word non-zero, except a
//       frame of a round being fought that the hash covers: fight state byte 2, this match already has an h line, and the
//       fight was stepped exactly once since the previous frame step (steps=1); and last=1 on the first frame that sees
//       the netmatch word at 0 after non-zero (the frame the match-end line is decided on)
// An fr line at f=N is written before frame N's game function, so its steps= and its side records show what frame N-1
// did and left; a seed line at f=N happened during frame N.
// f = intro_skip::Frames() (live_calls.log's f=), nm0/nmf = netmatch +0/+64, fs = the fight state byte, steps = fight-site
// seedings since the previous frame step (written as an h line or not), h = the netmatch frame of this match's last h line,
// tid = the calling thread's number as rp_live.cpp's "diag thread" lines print it. With DOA4_RP_DIAG unset: no file, no
// line, no extra read of guest memory; rp_fight_hash.txt is unchanged in every mode.
//
// The rows (SetRowSink): every h line that is written of a confirmed frame is also handed to the row sink, for the in-match
// desync check (rpo_desync.h). A frame rollback may still replay is never handed over: neither while it is buffered nor
// when the buffer is emptied unconfirmed (buffering switched off, the match's end).
//
// Writer decides everything that is written, from bytes a Memory hands it, into a Sink: the host test
// (tests/host/rp_hash_host_test.cpp) drives it with fakes. The game-facing functions at the end of this file hand it guest
// memory, the file and the game's log. Nothing here needs the SDK.
#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rp_switch.h"

namespace doa4::rp::hash {

// The regions, in the order of the `regions` line (each hashed on its own, XXH3_64bits): plain bytes, but of a side
// record's wall contact word only whether it is set.
inline constexpr uint32_t kSide0 = 0x83033B40;     // side record 0 (stride 156, sub_823CCF10)
inline constexpr uint32_t kSide1 = 0x83033BDC;     // side record 1
inline constexpr uint32_t kSideLength = 0x78;
inline constexpr uint32_t kGenerator = 0x833F7600;  // the gameplay Mersenne Twister: 624 words, +2496 next, +2500 left
inline constexpr uint32_t kGeneratorLength = 2504;

// Return addresses of the three seedings of kGenerator (recomp.9.cpp:66444-66446, recomp.19.cpp:27111-27151,
// recomp.68.cpp:33154-33171): only the fight scene's re-seed writes a line.
inline constexpr uint32_t kFightSite = 0x82403F4C;
inline constexpr uint32_t kSetupSite = 0x82521608;
inline constexpr uint32_t kStartSite = 0x82A38764;

inline constexpr uint32_t kNetmatch = 0x830C1CB0;  // +0 state word (u32), +64 frame (u32), +14612 delay (u32)
inline constexpr uint32_t kNetmatchId = kNetmatch + 8;  // u64
inline constexpr uint32_t kNetmatchFrame = kNetmatch + 64;
inline constexpr uint32_t kNetmatchDelay = kNetmatch + 14612;
inline constexpr uint32_t kGate1Word = 0x830C1B70;  // u32; the fight handler tests its bit 0 (lwz, clrlwi 31)
inline constexpr uint32_t kGate2Word = 0x831A5F9C;  // u32 (sub_823E8378)
inline constexpr uint32_t kModeByte = 0x83035CC0;   // u8
inline constexpr uint32_t kFightStateByte = 0x830ACF85;  // u8: 2 a round being fought, 3 the round is over
inline constexpr uint32_t kRoundWinnerByte = 0x830ACFB9;  // u8: the round's winning side; stays 0 on a drawn round (R128 (3)), so read the rounds from the marks (sub_823E3460)
inline constexpr uint32_t kRoundCountByte = 0x830ACFBA;   // u8
inline constexpr uint32_t kMatchWinnerCandidate = 0x830ACF84 + 52;  // u8, a candidate only (R113)
// u16: the round's frame counter (lis r10,-31989; lhz r11,-12252(r10), recomp.8.cpp:56824-56826: 0x830B0000 - 0x2FDC)
inline constexpr uint32_t kRoundTimer = 0x830AD024;
inline constexpr uint32_t kRoundsToWin = 0x82FCC8E3;  // u8
inline constexpr uint32_t kModelOffset = 2;           // u8 local model index in a side record (differs across peers under custom_sync)
inline constexpr uint32_t kLifeOffset = 0x24;         // u16 in a side record
// u32 in a side record: 0, or the address of the wall section the fighter touches, inside the loaded stage file. Two copies
// can hold that file at different addresses. The game tests the word against 0 and hands it on, nothing else.
inline constexpr uint32_t kWallContactOffset = 0x74;
inline constexpr uint32_t kWonOffset = 3;             // u8 in a side record

inline constexpr int kNotAfterLogLimit = 20;

// Guest memory as the writer sees it: bytes as guest memory holds them (big-endian words).
class Memory {
 public:
  virtual ~Memory() = default;
  virtual void Read(uint32_t address, uint8_t* out, uint32_t length) = 0;
  virtual void Write(uint32_t address, const uint8_t* bytes, uint32_t length) = 0;
};

// Where the writer's output goes. FileLine gets one whole line ending in LF; the first call creates the file.
class Sink {
 public:
  virtual ~Sink() = default;
  virtual void FileLine(std::string_view line) = 0;
  virtual void GameLog(std::string_view text) = 0;  // one line of the game's log, "[doa4][RP] ..."
  // The between record (rp_between.txt, diagnostics only): one whole line ending in LF, held until BetweenFlush; the
  // first call creates the file. BetweenFlush writes every held line in one write.
  virtual void BetweenLine(std::string_view line) = 0;
  virtual void BetweenFlush() = 0;
};

// A confirmed fight frame, for the desync check. The wall contact counts as set or not, as on the h line. The local model
// index is left out of the side hashes always (not only under custom_sync, as on the h line): it may differ between two
// copies that play the same fight.
struct Row {
  uint64_t match_id = 0;  // netmatch +8
  uint32_t frame = 0;     // netmatch +64
  uint64_t side0 = 0, side1 = 0, gen = 0;
};

struct Config {
  bool retail = false;    // DOA4_RP=on (or online, Task 12): h lines from OnReseed
  bool session = false;   // DOA4_RP_HASH_SESSION=1: h lines from OnSessionFrame instead, none from OnReseed
  bool diag = false;      // DOA4_RP_DIAG=1: a raw line after each h line
  std::optional<uint32_t> poke_frame;  // retail only
  uint32_t desync_frame = 0;  // DOA4_RPO_SIM_DESYNC: side 0's life changes at this frame of every match, 0 = never
};

// From the process's switch: retail = DOA4_RP=on (a refused switch is off) and, from the look-around fix round (A1),
// `retail_allowed` (rp_log.cpp AtStart: the call log opened; a copy whose log is refused runs as the base build, so it
// arms nothing and pokes nothing), session = DOA4_RP_HASH_SESSION=1 (not changed by retail_allowed). The poke is
// dropped in the session mode (the equality control never pokes). Real online Task 12: DOA4_RP=online counts as `on`
// here (h lines on; `retail_allowed` is then rpo.log opened); its switch carries no poke and no diag.
Config ConfigFrom(const Switch& s, bool retail_allowed);

// Real online Task 12: the hash file. Pure. <np_dir>/rp_fight_hash.txt when np_dir is set (as before, every mode);
// else, under kOnline only, <user_data>/online/rp_fight_hash.txt (empty when user_data is); else empty (no file).
std::filesystem::path FileFor(const Switch& s, const std::string& np_dir, const std::filesystem::path& user_data);

class Writer {
 public:
  Writer(Config config, Sink* sink);
  // True when anything can be written (retail or session); the game makes no Writer otherwise.
  bool Enabled() const { return config_.retail || config_.session; }
  // The hook of sub_82334C60, before the original function. Reads nothing unless the three keys match, or, for the
  // between record, the generator and the retail mode match with diagnostics on. `session_frame` (the count
  // live_calls.log prints as f=) and `thread` (the calling thread's number) are printed on seed lines only.
  void OnReseed(uint32_t state, uint32_t seed, uint32_t return_address, Memory& memory, uint32_t session_frame = 0,
                uint32_t thread = 0, bool mask_model = false);
  // The frame hook's step: the end and match-end lines, and with diagnostics the between record's fr line.
  void OnFrame(Memory& memory, uint32_t session_frame = 0);
  // Our session's frame hook, at the session's own digest point: the equality control's h line.
  void OnSessionFrame(uint32_t session_frame, Memory& memory);
  // The session's quit: writes the between record's held lines, under the lock. With the record off or nothing held it
  // does nothing (no flush, no file).
  void FlushBetween();
  // The between record is on: the retail mode (DOA4_RP=on, no DOA4_RP_HASH_SESSION) with DOA4_RP_DIAG=1.
  bool Between() const { return config_.retail && !config_.session && config_.diag; }
  // Rollback-aware buffering: buffer speculative h / end lines until confirmed_tick, discarding rolled-back rows.
  void SetRollbackBuffering(bool enabled);
  void DiscardAfter(uint32_t cut_tick);
  void FlushConfirmed(uint32_t confirmed_tick);
  // Called for each Row, on the thread that wrote its h line, after the Writer's lock is let go. Set once, before the
  // first frame; empty = none.
  void SetRowSink(std::function<void(const Row&)> sink) { row_sink_ = std::move(sink); }

 private:
  struct Regions {
    uint8_t side0[kSideLength];
    uint8_t side1[kSideLength];
    uint64_t hash[3];
    uint64_t total;
    uint64_t bare[2];  // the sides' hashes without the local model index (Row)
  };
  struct PendingH {
    Regions r;
    uint64_t match_id = 0;
    std::string gate_keys;
    uint8_t mode = 0;
    uint32_t seed = 0;
    uint32_t delay = 0;
  };
  struct PendingEnd {
    uint32_t trigger_frame = 0;
    uint8_t winner = 0;
    uint16_t life0 = 0;
    uint16_t life1 = 0;
    uint16_t timer = 0;
    uint8_t rounds = 0;
  };
  // Under the lock: writes an h line (and its raw line) for (match_, frame); false if it was not written.
  bool WriteH(uint32_t frame, const Regions& r, const std::string& keys, std::vector<std::string>* logs);
  // `rows` gets the confirmed ones (frame <= max_frame), never one that only flush_all writes.
  void FlushLocked(uint32_t max_frame, bool flush_all, std::vector<std::string>* logs, std::vector<Row>* rows);
  void Put(const std::string& line);
  // Under the lock: one between line (the header first, once); flushed when `flush_now` or kBetweenFlushLines are held.
  void PutBetween(const std::string& line, bool flush_now);

  const Config config_;
  Sink* const sink_;
  std::function<void(const Row&)> row_sink_;
  std::mutex mutex_;
  uint32_t match_ = 1;
  uint32_t round_ = 0;           // end lines written in this match
  uint64_t h_in_match_ = 0;      // h lines since the last match-end line or the file's start
  uint64_t h_since_end_ = 0;     // h lines since the last end or match-end line or the file's start
  uint32_t last_frame_ = 0;      // the last h line's frame in this match (valid when h_in_match_ > 0)
  bool started_ = false;         // the regions line is written
  bool seen_round_ = false;      // the fight state byte was seen at 2 and not yet at 3
  bool seen_netmatch_ = false;   // netmatch +0 was seen non-zero and not yet at 0
  bool poked_ = false;
  bool report_next_ = false;     // the next h line logs what the poked word reads
  int not_after_logged_ = 0;
  uint64_t dropped_ = 0;         // re-seeds not written since the last match-end line or the file's start
  uint32_t fight_steps_ = 0;     // fight-site seedings of kGenerator since the last frame step (retail mode)
  bool between_started_ = false;    // the between record's header is written
  uint32_t between_unflushed_ = 0;  // between lines since the last BetweenFlush
  bool rollback_buffering_ = false;
  std::map<uint32_t, PendingH> pending_h_;
  std::optional<PendingEnd> pending_end_;
};

inline constexpr uint32_t kBetweenFlushLines = 60;

// The bytes a region hashes into: XXH3_64bits, the hash np_session.cpp HashRows uses for its digest regions.
uint64_t RegionHash(const uint8_t* bytes, size_t length);
// <total>: RegionHash over the three hashes, each as 8 big-endian bytes, in the regions line's order.
uint64_t TotalHash(const uint64_t hashes[3]);

// Guest memory at `base` (guest address 0), as the game hands it to hooks.
class BaseMemory final : public Memory {
 public:
  explicit BaseMemory(uint8_t* base) : base_(base) {}
  void Read(uint32_t address, uint8_t* out, uint32_t length) override;
  void Write(uint32_t address, const uint8_t* bytes, uint32_t length) override;

 private:
  uint8_t* base_;
};

// The file <np_dir>/rp_fight_hash.txt, created at the first line (never before) and flushed after every line, so each
// line reaches the file whole in one write; the game's log through `log`. A file that cannot be created logs one line
// `[doa4][RP] rp_fight_hash.txt not opened: <why>` and drops every line. Real online Task 12: a non-empty `file` (the
// online file of FileFor, np_dir empty) is the hash file instead; OpenNow creates (truncates) it at once.
class FileSink final : public Sink {
 public:
  FileSink(std::string np_dir, std::function<void(std::string_view)> log, std::filesystem::path file = {});
  ~FileSink() override;
  void OpenNow();  // Task 12: the file's open, made now instead of at the first line (kOnline: one start, one file)
  void FileLine(std::string_view line) override;
  void GameLog(std::string_view text) override;
  void BetweenLine(std::string_view line) override;
  void BetweenFlush() override;

 private:
  std::string np_dir_;
  std::function<void(std::string_view)> log_;
  std::filesystem::path online_file_;  // Task 12: the hash file when np_dir is empty (kOnline), else empty
  std::FILE* file_ = nullptr;
  bool tried_ = false;
  std::FILE* between_ = nullptr;  // rp_between.txt, unbuffered: BetweenFlush's one fwrite is one write
  bool between_tried_ = false;
  std::string between_held_;      // whole lines since the last BetweenFlush
};

// ---- The game's side (np_det.cpp, np_session.cpp, rp_log.cpp) ----
// Start: once, from rp::AtStart, before guest code, in every mode (for `log` and `on` after the call log's open attempt,
// with `retail_allowed` = the log opened). Writes one game-log line `[doa4][RP] fight hash: retail on|off session
// on|off` (ConfigFrom(s, retail_allowed)'s two fields), then makes the process's Writer only when that config is
// enabled; arms OnReseed only for the retail mode. `np_dir` is DOA4_NP_DIR as given; `log` writes one game-log line.
// Real online Task 12: `user_data` (the app's UserData(); rp::AtStart passes it) gives the file FileFor names; under
// kOnline the file is truncated here, at program start, when a Writer is made (one start, one file), instead of at its
// first line.
void Start(const Switch& s, std::string np_dir, std::function<void(std::string_view)> log,
           std::function<uint32_t()> frames, bool retail_allowed, const std::filesystem::path& user_data = {});
// The hook of sub_82334C60 calls this first. Unarmed (every mode but the retail one) or any other return address: one
// comparison and out, no read; with the between record on (retail and DOA4_RP_DIAG=1) every return address reaches the
// Writer, and a site other than the fight's also reads the session frame and the calling thread's number.
void OnReseed(uint32_t state, uint32_t seed, uint32_t return_address, uint8_t* base, bool mask_model = false);
// rp::OnFrame calls this every frame hook; no Writer: out at once, no read. The frames callback is asked only with the
// between record on.
void OnFrame(uint8_t* base);
// np_session.cpp's Quit calls this beside rp::FlushLog: the between record's held lines are written (Writer::FlushBetween);
// no Writer, the record off or nothing held: nothing, and no file is created.
void FlushBetween();
// The session's frame hook calls this; no Writer, or not the session mode: out at once, no read.
void OnSessionFrame(uint32_t session_frame, uint8_t* base);
// Rollback buffering controls for RPO lobby rollback (no-op if no Writer is active).
void SetRollbackBuffering(bool enabled);
void DiscardAfter(uint32_t cut_tick);
void FlushConfirmed(uint32_t confirmed_tick);
// Writer::SetRowSink of the process's Writer, once, before the first fight frame (no-op if no Writer is active).
void SetRowSink(std::function<void(const Row&)> sink);
// Host tests only: undoes Start (no Writer, OnReseed unarmed) and deletes what Start made (the only place it is deleted;
// the sink's destructor writes the held between lines). No other thread may be in the hash's functions then.
void StopForTest();

}  // namespace doa4::rp::hash

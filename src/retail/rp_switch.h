// The retail online proof's switch (notes/plans/2026-11-12-doa4-retail-online-proof-plan1.md, "The switch").
//
// A throwaway proof: can the game's own DOA ONLINE mode (Xbox Live) run on this build? The switch is read once at start
// from the environment:
//   DOA4_RP               unset: the base build. `log`: every Xbox Live call the game makes is logged to
//                         live_calls.log and, once that file is open, the DOA ONLINE block (doa4_online_item_block.h)
//                         is lifted; nothing is answered. `on`: `log` plus the stand-in (Task 5; in Task 2 `on`
//                         behaves as `log`). A log that cannot be opened is a refusal: the block stays, no hook is set.
//   DOA4_RP_INDEX         1 or 2: this copy (required with `on`)
//   DOA4_RP_NAME          A-Z and 0-9, 1 to 15 characters: this copy's name (required with `on`)
//   DOA4_RP_DIR           an existing folder this process can create a file in: the meeting place and stats store
//                         shared by both copies (required with `on`)
//   DOA4_RP_PING          1 to 999: the ping in ms the game is told (default 10)
//   DOA4_RP_POKE          a fight frame number: Task 8's difference control (default none: no value)
// Numbers are canonical decimal: digits only, no leading zero (the single digit 0 where zero is allowed).
//   DOA4_RP_STATS         keep or empty: `empty` answers every stats read with "no rows" (default keep): the store
//                         reads every stats view as none, so the read's reply is as with no store (Task 11). The
//                         switch empties the READS only: the stats write (stats_write) still merges into the store.
//   DOA4_RP_HASH_SESSION  unset or 1: Task 8's equality control. Read on its own, whatever DOA4_RP is.
//   DOA4_RP_DIAG          unset or 1: the diagnostics of Task 5 (rp_live.h). Read with `log` and `on`.
//   DOA4_RP_ANSWERS       a file of answers to skip or add (rp_answers.h), read with `on` only. A file that cannot be read
//                         or does not parse refuses the switch, the problem naming the file and the line.
// INDEX, NAME, DIR, PING, POKE, STATS and ANSWERS are read only with `on`, DIAG with `log` or `on`; otherwise they are
// ignored.
//
// Real online, milestone 1 (plan Task 12, rulings R76-R77): `DOA4_RP=online` is the DOA ONLINE mode on the real server
// (rpo_live.h). It needs neither DOA4_RP_INDEX nor DOA4_RP_DIR: the proof's own variables (INDEX, NAME, DIR, PING,
// POKE, STATS, ANSWERS, DIAG) are ignored under it (Switch::ignored names each that was set; AtStart logs one line
// each), DOA4_RP_HASH_SESSION keeps its meaning, and these are read under `online` only:
//   DOA4_RPO_SERVER       host:port. host: an IPv4 address (four decimal numbers 0 to 255, no leading zero; a value of
//                         digits and dots only is read as one) or a name (letters, digits, '-' and '.', labels of 1 to
//                         63, no label starting or ending with '-', at most 253 bytes); port 1 to 65535. Unset: the
//                         built-in rpo_config.h kServerHost / kServerPort. The built-in host is empty in the default
//                         build (no server: the start is offline with no connection attempt); the two-PC test build
//                         (DOA4_RPO_TEST_BUILD) and the release build (DOA4_RPO_RELEASE) have the droplet's DNS
//                         name, with its key (ruling R283; release plan Task 1).
//   DOA4_RPO_KEY          64 hex digits (either case): the server's Ed25519 public key. Unset: kServerKey. A server
//                         (given or built in) whose key is missing or all zero is a problem (review C1: the zero
//                         key means "no key").
//   DOA4_RPO_UDP_PORT     1024 to 65535 (default 7240): the carrier's UDP port (Task 13 on).
//   DOA4_RPO_ALLOW_PRIVATE, DOA4_RPO_BLOCK_DIRECT   unset or 1 (Tasks 13 on).
//   DOA4_RPO_SIM, DOA4_RPO_SIM_SEED   match-wait Task 5: the room carrier's network simulator ("delay_ms,jitter_ms,
//                         loss_pct"; a seed 0 to 999999999); never read in the release build (DOA4_RPO_RELEASE).
//   DOA4_RPO_SIM_DROP_END_ACKS   unset or 1 (match-wait Task 8b, a test switch): this copy loses the first end
//                         acknowledgement it sends at each match end (rpo_match.h EndAckDropper); never read in the
//                         release build either.
//   DOA4_RPO_SIM_REFUSE_LOADS   "every,tries" (a test switch): this copy's every-th rollback has its first `tries` load
//                         attempts refused (rpo_rollback.h LoadRefuser); tries 0 loses its savestate instead. every 1 to
//                         999, tries 0 to 999; never read in the release build either.
//   DOA4_RPO_SIM_DESYNC   a fight tick, 1 to 999999999 (a test switch): this copy changes one bit of side 0's life at that
//                         tick of every match, so it no longer plays the same fight as the others (rpo_desync.h finds it);
//                         never read in the release build either.
// `off` is kOff in every build. In a build with the DOA4_RPO_TEST_BUILD or the DOA4_RPO_RELEASE define an unset
// DOA4_RP is `online` (plan D22; release plan Task 1); in the default build (neither) an unset DOA4_RP is kOff.
//
// Any invalid or
// missing value gives a refused switch: kOff with every value at its default (except hash_session, which a valid
// DOA4_RP_HASH_SESSION=1 keeps) and `problem` naming each variable at fault; the game logs one line and runs as the
// base build.
//
// Parse and Get compile without the SDK (tests/host/rp_switch_host_test.cpp builds rp_switch.cpp alone); the game's log
// lines and the Live-call log live in rp_log.cpp.
//
// The Live-call log folds repeated calls (rp_fold.h): the first two of a streak are written, later ones are counted and
// summarised every 600 frames, when the streak ends, and at FlushLog. FlushLog runs every 600 game frames from the
// frame hook that runs in every process (OnFrame, np_session.cpp's hook of sub_824F4498), with or without a record
// session and after a session's quit, and once more where a record session quits (np_session.cpp Quit) and, from the
// look-around fix round (LR8), at the app's OnShutdown after doa4::np::Shutdown. A copy that is killed loses at most the
// last 600 frames' counts of each live streak (the lines written before are on disk: each write is flushed).
//
// Diagnostic lines (DOA4_RP_DIAG=1, rp_live.h) go through the same log and the same fold, so they carry the same
// "<seq> f=<frame> " prefix and are flushed when written.
#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "rp_answers.h"

namespace doa4::rp {

enum class Mode { kOff, kLog, kOn, kOnline };

struct Switch {
  Mode mode = Mode::kOff;
  int index = 0;                         // 1 or 2 with kOn, else 0
  std::string name;                      // with kOn, else empty
  std::string dir;                       // with kOn, else empty
  int ping_ms = 10;
  std::optional<uint32_t> poke_frame;    // none: no value
  bool stats_empty = false;
  bool hash_session = false;
  bool diag = false;                     // DOA4_RP_DIAG=1, with kLog or kOn
  std::string answers_file;              // DOA4_RP_ANSWERS as given, with kOn; empty: none
  Answers answers;                       // the file's answers (empty without a file)
  // kOnline only (else at these defaults, never read from the environment):
  std::string rpo_host;                  // DOA4_RPO_SERVER's host, else rpo_config.h kServerHost
  uint16_t rpo_port = 0;                 // DOA4_RPO_SERVER's port, else kServerPort
  bool rpo_server_given = false;         // DOA4_RPO_SERVER was set
  std::array<uint8_t, 32> rpo_key{};     // DOA4_RPO_KEY, else kServerKey
  bool rpo_key_given = false;            // DOA4_RPO_KEY was set
  uint16_t rpo_udp_port = 7240;          // DOA4_RPO_UDP_PORT
  bool rpo_allow_private = false;        // DOA4_RPO_ALLOW_PRIVATE=1
  bool rpo_block_direct = false;         // DOA4_RPO_BLOCK_DIRECT=1
  // Match-wait plan Task 5 (rulings MW-13, P5-1): the room carrier's network simulator, a test switch read only where
  // ParseOnline's allow_sim is true (never in the release build): DOA4_RPO_SIM "delay_ms,jitter_ms,loss_pct" (empty =
  // none) and DOA4_RPO_SIM_SEED 0-999999999 (default 1, the carrier's own).
  std::string rpo_sim;
  uint32_t rpo_sim_seed = 1;
  bool rpo_sim_drop_end_acks = false;    // DOA4_RPO_SIM_DROP_END_ACKS=1 (match-wait Task 8b; read as the two above)
  uint32_t rpo_sim_refuse_every = 0;     // DOA4_RPO_SIM_REFUSE_LOADS=every,tries (read as the three above); 0: none
  uint32_t rpo_sim_refuse_tries = 0;
  uint32_t rpo_sim_desync = 0;           // DOA4_RPO_SIM_DESYNC=tick (read as the four above); 0: none
  std::vector<std::string> ignored;      // the proof's variables set beside `online` (not read), in a fixed order
  std::string problem;                   // empty when valid
};

// `env` returns a variable's value, or "" when it is unset (an empty value counts as unset). Never throws on a value:
// a DOA4_RP_DIR that cannot be turned into a path (bytes that are not UTF-8) is refused like any other bad value.
Switch Parse(const std::function<std::string(const char*)>& env);

// Parse's kOnline part (declared for the host test): the DOA4_RPO_* variables into `s`, a problem line each into
// `problems`. With allow_sim false, `env` is never called for DOA4_RPO_SIM, DOA4_RPO_SIM_SEED, DOA4_RPO_SIM_DROP_END_ACKS,
// DOA4_RPO_SIM_REFUSE_LOADS or DOA4_RPO_SIM_DESYNC; Parse passes false in the release build (DOA4_RPO_RELEASE) and true otherwise.
void ParseOnline(const std::function<std::string(const char*)>& env, Switch& s, std::vector<std::string>& problems, bool allow_sim);

// A value as a problem text shows it: printable ASCII as it is, every other byte as \xHH (so a log line is ASCII).
std::string Printable(std::string_view value);

// The process's switch: Parse over the real environment, once.
const Switch& Get();

// The game build only (rp_log.cpp): prints the start-up lines (the audio_mute value, a refusal, the mode) and, with
// kLog or kOn, opens live_calls.log and installs the SDK's Live-call log hook. Called once, before any guest code runs.
// kOnline (Task 12): in a session process (`session_process`, a hand-off was read) one refusal line and the base build;
// else <user_data>/online/rpo.log (cut to its last 1 MB, rpo_live.h CutLog) in place of live_calls.log, opened for
// append, then the hooks as under kOn (rp_live.h Install); a log that cannot be opened: one line, the base build.
// `user_data` is the app's UserData() (the player's root, also in a session process).
void AtStart(const std::filesystem::path& user_data, bool session_process);

// The game build only (rp_log.cpp), kOnline: called once from the app's OnPostSetup right after SetUpSuits(): when
// rpo_live.h RunsAtPostSetup says so (kOnline, not a session process, rpo.log open), rpo::live::AtPostSetup (the
// identity, the bounded sign-in) with the start's lines into the game log and rpo.log, then the lifted line when the
// block is lifted. Before any guest code runs.
void OnlineStart(const std::filesystem::path& user_data, bool session_process);

// The game build only (rp_log.cpp): true once AtStart has opened live_calls.log, which lifts the DOA ONLINE block.
// kOnline: true once rpo.log is open AND the start answers (rpo_live.h LiftedFor: an online or offline start; never in
// a start that refused, in a session process, or before OnlineStart).
bool Lifted();

// The game build only (rp_log.cpp): writes the fold's pending counts (nothing when the log is not open; a second call
// with nothing reported since writes nothing).
void FlushLog();

// The game build only (rp_log.cpp): one line of the port's own (a diagnostic) through the log and its fold, written as
// "<seq> f=<game frame> <text>" (nothing when the log is not open).
void LogLine(std::string_view text);

// The game build only (rp_log.cpp): the frame hook's step, every game frame in every process (np_session.cpp's hook of
// sub_824F4498, after the frame count): first the fight hash's end step (rp_hash.h: end and match-end lines), which runs
// without DOA4_RP too (the equality control, DOA4_RP_HASH_SESSION=1) and does nothing without a writer; then, only once
// live_calls.log is open, FlushLog every 600 frames and the stand-in's frame step (rp_live.h).
void OnFrame(uint8_t* base);

}  // namespace doa4::rp

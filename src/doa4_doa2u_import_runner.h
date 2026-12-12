// The DOA2U one-pick import: the child-process runner (one-pick plan Task 3, spec 4.2). The game runs the Python
// importer in the background through ChildJob (hidden, below-normal priority, inside a Job Object that ends the whole
// tree), and reads its "@" progress lines from the log file with LogTail and ParseAtLine. The code is generic: an exe,
// its arguments, a working folder and a log. ParseAtLine, QuoteArg, BuildCommandLine and LogTail build everywhere;
// ChildJob runs on Windows only (elsewhere Start returns null with the error "unsupported").

#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace doa4::doa2u_import {

// One "@" line of the importer (constraints "The @ lines"; fields are separated by one space, and the text field runs
// to the end of the line, kept byte for byte):
//   @phase <word>              kPhase,    a = the word
//   @progress <done> <total>   kProgress, done and total (decimal, at most 9 digits each)
//   @result <ready|failed> <report path or ->   kResult, a = ready or failed, b = the path (never empty)
//   @refused <code> <text>     kRefused,  a = the code, b = the text (may be empty)
// A word or code is one or more of a-z, 0-9 and '-'; its value is not checked against today's list, so a newer
// importer's phase or refusal code still parses. Any other line that starts with '@' (an unknown @word, a torn line,
// a wrong field count, an extra space between fixed fields) is kOther, with a = the text after '@' up to the first
// space and b = the rest after that space. A line that does not start with '@' (a plain log line, a Python traceback)
// is nullopt. One trailing CR is removed first (the importer's stderr lines end in CRLF).
struct AtLine {
  enum Kind { kPhase, kProgress, kResult, kRefused, kOther } kind = kOther;
  std::string a, b;
  int done = 0, total = 0;
};
std::optional<AtLine> ParseAtLine(std::string_view utf8_line);

// One argument quoted by the CommandLineToArgvW rules for the arguments after the program name: returned as it is
// when it is not empty and holds no space, tab, newline, vertical tab or '"'; otherwise in quotes, with each run of
// backslashes doubled before a '"' or the closing quote and each '"' escaped.
std::wstring QuoteArg(std::wstring_view arg);

// The whole command line: argv[0] (the program) in plain quotes with no backslash escaping, since CommandLineToArgvW
// reads the program name by its own rule (up to the next '"'); every later element through QuoteArg; one space
// between. An argv[0] that holds '"' cannot be written by that rule and is refused: the result is an empty string.
// An empty argv gives an empty string too.
std::wstring BuildCommandLine(const std::vector<std::wstring>& argv);

// Reads the lines a child appends to a log file. Every read opens the file again with read, write and delete sharing
// (the child keeps writing), starts where the last read stopped (offset 0 the first time), and returns whole lines
// only: without the LF and with one trailing CR removed. A torn last line (no LF yet) is kept for the next call. A
// file that does not exist yet gives no lines and is not an error.
class LogTail {
 public:
  explicit LogTail(std::filesystem::path path);
  std::vector<std::string> ReadNewLines();

 private:
  std::filesystem::path path_;
  std::uint64_t offset_ = 0;
  std::string partial_;
};

// The exit code every process of a killed job ends with (STATUS_CONTROL_C_EXIT).
inline constexpr unsigned kKilledExitCode = 0xC000013A;

// A child process tree inside a Job Object (Windows). Start creates the log with CREATE_NEW (on a clash it takes
// <stem>-2<ext> ... <stem>-99<ext>; log_path() is the name actually created, so a reader never sees an earlier run's
// lines), starts `exe` with `args` in `cwd` with CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS | CREATE_SUSPENDED,
// stdout and stderr on the log, stdin on the NUL device, and only those two handles inherited
// (PROC_THREAD_ATTRIBUTE_HANDLE_LIST); it assigns the process to a job with KILL_ON_JOB_CLOSE, then resumes it.
// Kill ends the whole tree (TerminateJobObject with kKilledExitCode); so does the destructor, by closing the job.
class ChildJob {
 public:
  // Null on failure, with the reason in *error (when error is not null). When reject_cfg is true on Windows, a child
  // created with Control Flow Guard (CFG) enabled is terminated while still suspended and refused (Unicorn's longjmp
  // fast-fails with 0xC0000409 under CFG).
  static std::unique_ptr<ChildJob> Start(const std::filesystem::path& exe, const std::vector<std::wstring>& args,
                                         const std::filesystem::path& cwd, const std::filesystem::path& log,
                                         std::string* error, bool reject_cfg = false);
  ~ChildJob();
  ChildJob(const ChildJob&) = delete;
  ChildJob& operator=(const ChildJob&) = delete;

  // Whether the started process itself (not its children) still runs. This is the authority: exit_code() is -1
  // while it runs, and a process that ended with the code 0xFFFFFFFF also reads as -1.
  bool running() const;
  int exit_code() const;
  // Ends every process in the job. Does nothing when the job has no process left (finished or already killed).
  void Kill();
  // The number of processes still in the job (the whole tree), or -1 when it cannot be read. Termination is
  // asynchronous: after Kill, wait for 0 before judging the tree gone.
  int active_processes() const;
  const std::filesystem::path& log_path() const;

 private:
  ChildJob() = default;
  void* job_ = nullptr;      // HANDLE
  void* process_ = nullptr;  // HANDLE
  std::filesystem::path log_path_;
};

}  // namespace doa4::doa2u_import

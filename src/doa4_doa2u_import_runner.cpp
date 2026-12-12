// The DOA2U one-pick import's child-process runner. See doa4_doa2u_import_runner.h.

#include "doa4_doa2u_import_runner.h"

#include <cstdio>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fstream>
#endif

namespace doa4::doa2u_import {

namespace {

// A word or code of the @ grammar: one or more of a-z, 0-9 and '-'.
bool IsWord(std::string_view s) {
  if (s.empty()) return false;
  for (char c : s) {
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
  }
  return true;
}

// A count of @progress: 1 to 9 decimal digits.
bool ParseCount(std::string_view s, int* out) {
  if (s.empty() || s.size() > 9) return false;
  int v = 0;
  for (char c : s) {
    if (c < '0' || c > '9') return false;
    v = v * 10 + (c - '0');
  }
  *out = v;
  return true;
}

}  // namespace

std::optional<AtLine> ParseAtLine(std::string_view line) {
  if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
  if (line.empty() || line.front() != '@') return std::nullopt;
  line.remove_prefix(1);
  const size_t sp = line.find(' ');
  const std::string_view word = line.substr(0, sp);
  const std::string_view rest = sp == std::string_view::npos ? std::string_view() : line.substr(sp + 1);
  AtLine out{AtLine::kOther, std::string(word), std::string(rest)};
  if (sp == std::string_view::npos) return out;  // no field

  if (word == "phase") {
    if (IsWord(rest)) out = AtLine{AtLine::kPhase, std::string(rest), {}};
  } else if (word == "progress") {
    const size_t sp2 = rest.find(' ');
    int done = 0, total = 0;
    if (sp2 != std::string_view::npos && ParseCount(rest.substr(0, sp2), &done) &&
        ParseCount(rest.substr(sp2 + 1), &total)) {
      out = AtLine{AtLine::kProgress, {}, {}, done, total};
    }
  } else if (word == "result" || word == "refused") {
    const size_t sp2 = rest.find(' ');
    if (sp2 != std::string_view::npos) {
      const std::string_view first = rest.substr(0, sp2);
      const std::string_view text = rest.substr(sp2 + 1);
      if (word == "result" && (first == "ready" || first == "failed") && !text.empty()) {
        out = AtLine{AtLine::kResult, std::string(first), std::string(text)};
      } else if (word == "refused" && IsWord(first)) {
        out = AtLine{AtLine::kRefused, std::string(first), std::string(text)};
      }
    }
  }
  return out;
}

std::wstring QuoteArg(std::wstring_view arg) {
  if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring_view::npos) return std::wstring(arg);
  std::wstring out = L"\"";
  size_t backslashes = 0;
  for (wchar_t c : arg) {
    if (c == L'\\') {
      ++backslashes;
      continue;
    }
    if (c == L'"') {
      out.append(backslashes * 2 + 1, L'\\');
    } else {
      out.append(backslashes, L'\\');
    }
    backslashes = 0;
    out.push_back(c);
  }
  out.append(backslashes * 2, L'\\');
  out.push_back(L'"');
  return out;
}

std::wstring BuildCommandLine(const std::vector<std::wstring>& argv) {
  if (argv.empty() || argv[0].find(L'"') != std::wstring::npos) return std::wstring();
  std::wstring out = L"\"" + argv[0] + L"\"";
  for (size_t i = 1; i < argv.size(); ++i) {
    out.push_back(L' ');
    out += QuoteArg(argv[i]);
  }
  return out;
}

LogTail::LogTail(std::filesystem::path path) : path_(std::move(path)) {}

std::vector<std::string> LogTail::ReadNewLines() {
  std::string fresh;
#if defined(_WIN32)
  HANDLE f = CreateFileW(path_.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return {};
  LARGE_INTEGER at;
  at.QuadPart = static_cast<LONGLONG>(offset_);
  if (SetFilePointerEx(f, at, nullptr, FILE_BEGIN)) {
    char buf[65536];
    DWORD got = 0;
    while (ReadFile(f, buf, sizeof(buf), &got, nullptr) && got != 0) fresh.append(buf, got);
  }
  CloseHandle(f);
#else
  std::ifstream f(path_, std::ios::binary);
  if (!f) return {};
  f.seekg(static_cast<std::streamoff>(offset_));
  if (f) {
    char buf[65536];
    while (f.read(buf, sizeof(buf)) || f.gcount() > 0) fresh.append(buf, static_cast<size_t>(f.gcount()));
  }
#endif
  offset_ += fresh.size();
  partial_ += fresh;
  std::vector<std::string> lines;
  size_t start = 0;
  for (size_t lf = partial_.find('\n'); lf != std::string::npos; lf = partial_.find('\n', start)) {
    size_t end = lf;
    if (end > start && partial_[end - 1] == '\r') --end;
    lines.emplace_back(partial_, start, end - start);
    start = lf + 1;
  }
  partial_.erase(0, start);
  return lines;
}

const std::filesystem::path& ChildJob::log_path() const { return log_path_; }

#if defined(_WIN32)

namespace {

std::string Utf8(const std::filesystem::path& p) {
  const std::u8string s = p.u8string();
  return std::string(s.begin(), s.end());
}

std::string WinError(const char* what, DWORD code) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), " (Windows error %lu)", static_cast<unsigned long>(code));
  return std::string(what) + buf;
}

void Close(HANDLE& h) {
  if (h != nullptr && h != INVALID_HANDLE_VALUE) CloseHandle(h);
  h = nullptr;
}

// Creates the log with CREATE_NEW, taking <stem>-2<ext> ... <stem>-99<ext> on a clash. The handle is inheritable.
HANDLE CreateLog(const std::filesystem::path& log, std::filesystem::path* created, std::string* error) {
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  std::filesystem::path name = log;
  for (int n = 1; n <= 99; ++n) {
    if (n > 1) {
      name = log;
      name.replace_filename(log.stem().wstring() + L"-" + std::to_wstring(n) + log.extension().wstring());
    }
    HANDLE h = CreateFileW(name.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &sa,
                           CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
      *created = name;
      return h;
    }
    const DWORD code = GetLastError();
    if (code != ERROR_FILE_EXISTS) {
      *error = WinError(("cannot create the log " + Utf8(name)).c_str(), code);
      return INVALID_HANDLE_VALUE;
    }
  }
  *error = "the log names " + Utf8(log) + " to " + Utf8(name) + " all exist";
  return INVALID_HANDLE_VALUE;
}

}  // namespace

std::unique_ptr<ChildJob> ChildJob::Start(const std::filesystem::path& exe, const std::vector<std::wstring>& args,
                                          const std::filesystem::path& cwd, const std::filesystem::path& log,
                                          std::string* error, bool reject_cfg) {
  std::string scratch;
  std::string& err = error != nullptr ? *error : scratch;
  std::vector<std::wstring> argv;
  argv.reserve(args.size() + 1);
  argv.push_back(exe.wstring());
  argv.insert(argv.end(), args.begin(), args.end());
  std::wstring cmdline = BuildCommandLine(argv);
  if (cmdline.empty()) {
    err = "the program path holds a quote, which a command line cannot carry: " + Utf8(exe);
    return nullptr;
  }

  std::unique_ptr<ChildJob> job(new ChildJob());
  HANDLE log_h = CreateLog(log, &job->log_path_, &err);
  if (log_h == INVALID_HANDLE_VALUE) return nullptr;
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE nul_h = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
  if (nul_h == INVALID_HANDLE_VALUE) {
    err = WinError("cannot open the NUL device", GetLastError());
    Close(log_h);
    return nullptr;
  }

  HANDLE job_h = CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
  limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (job_h == nullptr ||
      !SetInformationJobObject(job_h, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
    err = WinError("cannot create the job object", GetLastError());
    Close(job_h);
    Close(nul_h);
    Close(log_h);
    return nullptr;
  }
  job->job_ = job_h;  // closed by the destructor from here on

  // Only the log and NUL handles are inherited.
  HANDLE inherit[2] = {log_h, nul_h};
  SIZE_T attr_size = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
  std::vector<unsigned char> attr_buf(attr_size);
  auto* attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
  if (!InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size)) {
    err = WinError("cannot set up the inherited handles", GetLastError());
    Close(nul_h);
    Close(log_h);
    return nullptr;
  }
  if (!UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof(inherit), nullptr,
                                 nullptr)) {
    err = WinError("cannot set up the inherited handles", GetLastError());
    DeleteProcThreadAttributeList(attrs);
    Close(nul_h);
    Close(log_h);
    return nullptr;
  }

  STARTUPINFOEXW si{};
  si.StartupInfo.cb = sizeof(si);
  si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  si.StartupInfo.hStdInput = nul_h;
  si.StartupInfo.hStdOutput = log_h;
  si.StartupInfo.hStdError = log_h;
  si.lpAttributeList = attrs;
  PROCESS_INFORMATION pi{};
  const std::wstring dir = cwd.wstring();
  const BOOL started =
      CreateProcessW(exe.c_str(), cmdline.data(), nullptr, nullptr, TRUE,
                     CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
                     nullptr, dir.empty() ? nullptr : dir.c_str(), &si.StartupInfo, &pi);
  const DWORD start_error = GetLastError();
  DeleteProcThreadAttributeList(attrs);
  Close(nul_h);
  Close(log_h);
  if (!started) {
    err = WinError(("cannot start " + Utf8(exe)).c_str(), start_error);
    return nullptr;
  }
  if (reject_cfg) {
    PROCESS_MITIGATION_CONTROL_FLOW_GUARD_POLICY cfg{};
    if (GetProcessMitigationPolicy(pi.hProcess, ProcessControlFlowGuardPolicy, &cfg, sizeof(cfg)) &&
        cfg.EnableControlFlowGuard) {
      err = "Windows Control Flow Guard (CFG) is enabled for " + Utf8(exe) +
            ", which conflicts with the importer's emulator; turn CFG off for this python.exe in Windows Security "
            "(Exploit protection -> Program settings)";
      TerminateProcess(pi.hProcess, kKilledExitCode);
      CloseHandle(pi.hThread);
      CloseHandle(pi.hProcess);
      return nullptr;
    }
  }
  if (!AssignProcessToJobObject(job_h, pi.hProcess)) {
    err = WinError("cannot put the child in its job object", GetLastError());
    TerminateProcess(pi.hProcess, kKilledExitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return nullptr;
  }
  if (ResumeThread(pi.hThread) == static_cast<DWORD>(-1)) {
    err = WinError("cannot resume the child", GetLastError());
    TerminateJobObject(job_h, kKilledExitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return nullptr;  // the destructor closes the job
  }
  job->process_ = pi.hProcess;
  CloseHandle(pi.hThread);
  return job;
}

ChildJob::~ChildJob() {
  if (process_ != nullptr) CloseHandle(process_);
  if (job_ != nullptr) CloseHandle(job_);  // KILL_ON_JOB_CLOSE: ends the whole tree
}

bool ChildJob::running() const { return process_ != nullptr && WaitForSingleObject(process_, 0) == WAIT_TIMEOUT; }

int ChildJob::exit_code() const {
  DWORD code = 0;
  if (process_ == nullptr || running() || !GetExitCodeProcess(process_, &code)) return -1;
  return static_cast<int>(code);
}

void ChildJob::Kill() {
  if (job_ != nullptr && active_processes() != 0) TerminateJobObject(job_, kKilledExitCode);
}

int ChildJob::active_processes() const {
  JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
  if (job_ == nullptr ||
      !QueryInformationJobObject(job_, JobObjectBasicAccountingInformation, &info, sizeof(info), nullptr)) {
    return -1;
  }
  return static_cast<int>(info.ActiveProcesses);
}

#else  // not Windows

std::unique_ptr<ChildJob> ChildJob::Start(const std::filesystem::path&, const std::vector<std::wstring>&,
                                          const std::filesystem::path&, const std::filesystem::path&,
                                          std::string* error, bool) {
  if (error != nullptr) *error = "unsupported";
  return nullptr;
}
ChildJob::~ChildJob() = default;
bool ChildJob::running() const { return false; }
int ChildJob::exit_code() const { return -1; }
void ChildJob::Kill() {}
int ChildJob::active_processes() const { return -1; }

#endif

}  // namespace doa4::doa2u_import

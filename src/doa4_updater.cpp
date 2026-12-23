// Check for Updates. See doa4_updater.h.

#include "doa4_updater.h"

#if defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <span>

#include "doa4_sha256.h"

extern char** environ;
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>
#include <sstream>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "doa4_durable.h"
#include "doa4_launcher.h"
#include "doa4_utf8.h"
#include "net/np_rules.h"

#ifdef DOA4_UPDATER_HOST_TEST
// tests/host/run_updater_test.bat and run_updater_refusal_test.bat: the release identity CMake gives the game target, as
// a stand-in (updater_host_test never calls GameEnv; updater_refusal_host_test calls GameEnv() and reads only its
// may_install and launcher, so neither uses them)
#define DOA4_RELEASE_TAG "dev"
#define DOA4_RELEASE_REPO "none/none"
#define DOA4_RELEASE_CHANNEL "alpha"
#endif
#if !defined(DOA4_RELEASE_TAG) || !defined(DOA4_RELEASE_REPO) || !defined(DOA4_RELEASE_CHANNEL)
#error "doa4_updater.cpp needs DOA4_RELEASE_TAG, DOA4_RELEASE_REPO and DOA4_RELEASE_CHANNEL (CMakeLists.txt)"
#endif

namespace fs = std::filesystem;

namespace doa4::updater {

namespace {

std::mutex g_mu;  // the four strings, g_busy and g_old_files
bool g_busy = false;
std::string g_message;
std::string g_installed;  // the tag swapped in by this process ("" = none yet): RestartPending
std::string g_offered;    // the tag offered to a self-built game ("" = none): OfferPending
bool g_old_files = false;  // CleanUpAtStart found .old files: TitleReached
std::atomic<bool> g_cancel{false};  // Shutdown: nothing more is downloaded or swapped
// Held from the may_swap question to the end of the swap, so that Shutdown can wait for a swap in progress.
std::timed_mutex g_swap_mu;

void SetMessage(const Request& request, const std::string& text) {
  {
    std::lock_guard<std::mutex> lock(g_mu);
    g_message = text;
  }
  if (request.log) request.log("[doa4][UPDATE] " + text);
}

#if defined(_WIN32)
std::string ErrorText(DWORD e) { return "error " + std::to_string(e); }
uint32_t LastError() { return GetLastError(); }
void SetLast(uint32_t e) { SetLastError(e); }
#else
std::string ErrorText(int e) { return "error " + std::to_string(e); }
uint32_t LastError() { return uint32_t(errno); }
void SetLast(uint32_t e) { errno = int(e); }
#endif

// Renames that never replace (false when `to` exists) and that replace in one step; LastError() says why one failed.
bool RenameNoReplace(const fs::path& from, const fs::path& to) {
#if defined(_WIN32)
  const bool ok = MoveFileExW(from.c_str(), to.c_str(), 0) != 0;
#else
  const bool ok = renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0;
#endif
  if (ok) durable::Step("rename", to);
  return ok;
}
bool RenameReplace(const fs::path& from, const fs::path& to) {
#if defined(_WIN32)
  const bool ok = MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
  const bool ok = std::rename(from.c_str(), to.c_str()) == 0;
#endif
  if (ok) durable::Step("rename", to);
  return ok;
}

std::string SizeText(uint64_t bytes) {
  return bytes % (uint64_t(1) << 20) == 0 ? std::to_string(bytes >> 20) + " MB" : std::to_string(bytes) + " bytes";
}

#if defined(_WIN32)
bool IsMissing(const fs::path& p) {
  if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return false;
  const DWORD e = GetLastError();
  return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND;
}

std::wstring Widen(std::string_view s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring w(size_t(n > 0 ? n : 0), L'\0');
  if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
  return w;
}

std::string AsciiOf(std::wstring_view w) {  // host names: anything outside ASCII becomes '?' (HostAllowed refuses it)
  std::string s;
  for (wchar_t ch : w) s += (ch > 0 && ch < 128) ? char(ch) : '?';
  return s;
}

// An https URL's host, or "" when `url` is not https.
std::string HttpsHost(const std::wstring& url, std::wstring* path) {
  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof uc;
  uc.dwSchemeLength = DWORD(-1);
  uc.dwHostNameLength = DWORD(-1);
  uc.dwUrlPathLength = DWORD(-1);
  uc.dwExtraInfoLength = DWORD(-1);
  if (!WinHttpCrackUrl(url.c_str(), DWORD(url.size()), 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) return {};
  if (path) {
    path->assign(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.lpszExtraInfo) path->append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
  }
  return AsciiOf(std::wstring_view(uc.lpszHostName, uc.dwHostNameLength));
}
#else
bool IsMissing(const fs::path& p) {
  struct stat st;
  return lstat(p.c_str(), &st) != 0 && (errno == ENOENT || errno == ENOTDIR);
}
#endif

#if defined(_WIN32)
// GameEnv's GET: WinHTTP over the system proxy (DOA2U's HttpGet) with review M-3's rules: https only, redirects only
// from HTTPS to HTTPS, the asked-for host and the final host must pass HostAllowed, only a 200 answer, and the bytes
// received must equal Content-Length when the server sends one.
bool WinHttpGet(const std::string& url_text, bool api, const Sink& sink, std::string* error) {
  const std::wstring url = Widen(url_text);
  std::wstring path;
  const std::string host = HttpsHost(url, &path);
  if (host.empty()) {
    *error = "not an https address";
    return false;
  }
  if (!HostAllowed(host)) {
    *error = "not a GitHub address (" + host + ")";
    return false;
  }
  bool ok = false;
  HINTERNET s = WinHttpOpen(L"DOA4-netplay-updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
  if (s) {
    WinHttpSetTimeouts(s, 30000, 30000, 30000, 60000);
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;  // the default, set explicitly (M-3)
    WinHttpSetOption(s, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof policy);
  }
  HINTERNET c = s ? WinHttpConnect(s, Widen(host).c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
  HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                       WINHTTP_FLAG_SECURE)
                  : nullptr;
  const wchar_t* headers = api ? L"Accept: application/vnd.github+json\r\n" : WINHTTP_NO_ADDITIONAL_HEADERS;
  if (!r) {
    *error = "cannot open a connection (" + ErrorText(GetLastError()) + ")";
  } else if (!WinHttpSendRequest(r, headers, api ? DWORD(-1L) : 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
             !WinHttpReceiveResponse(r, nullptr)) {
    *error = "no answer (" + ErrorText(GetLastError()) + ")";
  } else {
    // where the redirects ended (WINHTTP_OPTION_URL: the final URL)
    DWORD len = 0;
    WinHttpQueryOption(r, WINHTTP_OPTION_URL, nullptr, &len);
    std::wstring final_url(len / sizeof(wchar_t) + 1, L'\0');
    std::string final_host;
    if (len && WinHttpQueryOption(r, WINHTTP_OPTION_URL, final_url.data(), &len)) {
      final_url.resize(len / sizeof(wchar_t));
      final_host = HttpsHost(final_url, nullptr);
    }
    DWORD status = 0, sz = sizeof status;
    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status,
                        &sz, WINHTTP_NO_HEADER_INDEX);
    wchar_t cl[32] = {};
    DWORD cl_size = sizeof cl;
    const bool have_length = WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, cl,
                                                 &cl_size, WINHTTP_NO_HEADER_INDEX) != 0;
    const uint64_t want = have_length ? _wcstoui64(cl, nullptr, 10) : 0;
    if (final_host.empty() || !HostAllowed(final_host)) {
      *error = "redirected to a host that is not GitHub's (" + (final_host.empty() ? std::string("?") : final_host) + ")";
    } else if (status != 200) {
      *error = "HTTP " + std::to_string(status);
    } else {
      std::vector<char> buf(1 << 16);
      uint64_t got = 0;
      ok = true;
      for (;;) {
        DWORD n = 0;
        if (!WinHttpReadData(r, buf.data(), DWORD(buf.size()), &n)) {
          *error = "the transfer broke off (" + ErrorText(GetLastError()) + ")";
          ok = false;
          break;
        }
        if (n == 0) break;
        got += n;
        if (!sink(buf.data(), n)) {
          *error = "stopped";
          ok = false;
          break;
        }
      }
      if (ok && have_length && got != want) {
        *error = "the transfer ended early (" + std::to_string(got) + " of " + std::to_string(want) + " bytes)";
        ok = false;
      }
    }
  }
  if (r) WinHttpCloseHandle(r);
  if (c) WinHttpCloseHandle(c);
  if (s) WinHttpCloseHandle(s);
  return ok;
}
#else
// Moves a CLOEXEC descriptor to >= 3 if it landed on 0/1/2 so dup2 into 0/1/2 + closefrom(3) can never collide.
int EnsureFdAboveStd(int fd) {
  if (fd < 0 || fd >= 3) return fd;
  const int moved = fcntl(fd, F_DUPFD_CLOEXEC, 3);
  close(fd);
  return moved;
}

// HTTPS GET on Linux via system `curl` (posix_spawnp, no shell, zero extra .so ABI deps).
// Follows up to 5 redirects manually (--max-redirs 0 --include) so HostAllowed and HTTPS-only are enforced BEFORE
// connecting to any redirected host, passes -q first to ignore ~/.curlrc, skips 1xx and proxy CONNECT header blocks,
// validates HTTP 200 and Content-Length, and polls the pipe so Shutdown (g_cancel) terminates curl promptly.
bool LinuxHttpGet(const std::string& url_text, bool api, const Sink& sink, std::string* error) {
  constexpr int kMaxRedirects = 5;
  constexpr size_t kMaxHeaderBytes = 65536;
  std::string current_url = url_text;
  for (int hop = 0; hop <= kMaxRedirects; ++hop) {
    if (g_cancel.load()) {
      *error = "stopped";
      return false;
    }
    const std::string host = ParseHttpsHost(current_url);
    if (host.empty()) {
      *error = hop == 0 ? "not an https address" : "redirected to a non-https address";
      return false;
    }
    if (!HostAllowed(host)) {
      *error = (hop == 0 ? "not a GitHub address (" : "redirected to a host that is not GitHub's (") + host + ")";
      return false;
    }
    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    if (pipe2(out_pipe, O_CLOEXEC) != 0) {
      *error = "pipe2 failed (" + ErrorText(errno) + ")";
      return false;
    }
    if (pipe2(err_pipe, O_CLOEXEC) != 0) {
      close(out_pipe[0]);
      close(out_pipe[1]);
      *error = "pipe2 failed (" + ErrorText(errno) + ")";
      return false;
    }
    out_pipe[1] = EnsureFdAboveStd(out_pipe[1]);
    err_pipe[1] = EnsureFdAboveStd(err_pipe[1]);
    if (out_pipe[1] < 0 || err_pipe[1] < 0) {
      close(out_pipe[0]);
      if (out_pipe[1] >= 0) close(out_pipe[1]);
      close(err_pipe[0]);
      if (err_pipe[1] >= 0) close(err_pipe[1]);
      *error = "fcntl failed (" + ErrorText(errno) + ")";
      return false;
    }

    std::vector<std::string> arg_strings = BuildLinuxCurlArgs(current_url, api, hop);
    std::vector<char*> argv;
    argv.reserve(arg_strings.size() + 1);
    for (std::string& s : arg_strings) argv.push_back(s.data());
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, out_pipe[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, err_pipe[1], STDERR_FILENO);
    posix_spawn_file_actions_addclosefrom_np(&actions, 3);

    pid_t pid = -1;
    const int spawn_err = posix_spawnp(&pid, "curl", &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(out_pipe[1]);
    close(err_pipe[1]);
    if (spawn_err != 0) {
      close(out_pipe[0]);
      close(err_pipe[0]);
      *error = spawn_err == ENOENT ? std::string("curl is not installed")
                                   : ("posix_spawnp failed (" + std::string(std::strerror(spawn_err)) + ")");
      return false;
    }

    bool parsing_headers = true;
    bool have_head = false;
    bool redirected = false;
    bool bad_status = false;
    bool header_error = false;
    bool sink_ok = true;
    bool cancelled = false;
    std::string header_err_text;
    HttpHead head;
    std::string hdr_buf;
    uint64_t got = 0;
    char buf[16384];

    for (;;) {
      if (g_cancel.load()) {
        cancelled = true;
        kill(pid, SIGTERM);
        break;
      }
      pollfd pfd{out_pipe[0], POLLIN, 0};
      const int pr = poll(&pfd, 1, 200);
      if (pr == 0) continue;
      if (pr < 0) {
        if (errno == EINTR) continue;
        sink_ok = false;
        kill(pid, SIGTERM);
        break;
      }
      const ssize_t n = read(out_pipe[0], buf, sizeof(buf));
      if (n == 0) break;
      if (n < 0) {
        if (errno == EINTR) continue;
        sink_ok = false;
        kill(pid, SIGTERM);
        break;
      }
      if (parsing_headers) {
        hdr_buf.append(buf, size_t(n));
        bool stop_read = false;
        while (parsing_headers) {
          const size_t crlf = hdr_buf.find("\r\n\r\n");
          const size_t lf = hdr_buf.find("\n\n");
          size_t sep = std::string::npos;
          size_t sep_len = 0;
          if (crlf != std::string::npos && (lf == std::string::npos || crlf < lf)) {
            sep = crlf;
            sep_len = 4;
          } else if (lf != std::string::npos) {
            sep = lf;
            sep_len = 2;
          }
          if (sep == std::string::npos) {
            if (hdr_buf.size() > kMaxHeaderBytes) {
              header_error = true;
              header_err_text = "response headers too large";
              kill(pid, SIGTERM);
              stop_read = true;
            }
            break;
          }
          HttpHead parsed;
          if (!ParseHttpResponseHead(std::string_view(hdr_buf.data(), sep), &parsed)) {
            header_error = true;
            header_err_text = "malformed HTTP response";
            kill(pid, SIGTERM);
            stop_read = true;
            break;
          }
          hdr_buf.erase(0, sep + sep_len);
          if (parsed.proxy_connect || (parsed.status >= 100 && parsed.status < 200)) continue;
          head = std::move(parsed);
          have_head = true;
          parsing_headers = false;
          if (head.status == 301 || head.status == 302 || head.status == 303 || head.status == 307 ||
              head.status == 308) {
            redirected = true;
            kill(pid, SIGTERM);
            stop_read = true;
            break;
          }
          if (head.status != 200) {
            bad_status = true;
            kill(pid, SIGTERM);
            stop_read = true;
            break;
          }
          if (!hdr_buf.empty()) {
            got += hdr_buf.size();
            if (!sink(hdr_buf.data(), hdr_buf.size())) {
              sink_ok = false;
              kill(pid, SIGTERM);
              stop_read = true;
            }
            hdr_buf.clear();
          }
        }
        if (stop_read) break;
      } else {
        got += size_t(n);
        if (!sink(buf, size_t(n))) {
          sink_ok = false;
          kill(pid, SIGTERM);
          break;
        }
      }
    }
    close(out_pipe[0]);
    std::string err_text;
    if (!redirected && !bad_status && !header_error && sink_ok && !cancelled) {
      for (;;) {
        const ssize_t n = read(err_pipe[0], buf, sizeof(buf));
        if (n > 0 && err_text.size() < 512) err_text.append(buf, std::min(size_t(n), 512 - err_text.size()));
        else if (n == 0) break;
        else if (n < 0 && errno != EINTR) break;
      }
    }
    close(err_pipe[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}

    if (cancelled || !sink_ok) {
      *error = "stopped";
      return false;
    }
    if (header_error) {
      *error = header_err_text;
      return false;
    }
    if (redirected) {
      if (head.location.empty()) {
        *error = "redirect without Location header";
        return false;
      }
      if (hop == kMaxRedirects) {
        *error = "too many redirects";
        return false;
      }
      current_url = head.location;
      continue;
    }
    if (bad_status) {
      *error = "HTTP " + std::to_string(head.status);
      return false;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
      while (!err_text.empty() && (err_text.back() == '\n' || err_text.back() == '\r')) err_text.pop_back();
      if (WIFEXITED(status) && WEXITSTATUS(status) == 127) {
        *error = "curl is not installed";
      } else {
        *error = err_text.empty()
                     ? ("curl exited with status " + std::to_string(WIFEXITED(status) ? WEXITSTATUS(status) : -1))
                     : err_text;
      }
      return false;
    }
    if (!have_head) {
      *error = "no HTTP response";
      return false;
    }
    if (head.has_content_length && got != head.content_length) {
      *error = "the transfer ended early (" + std::to_string(got) + " of " + std::to_string(head.content_length) +
               " bytes)";
      return false;
    }
    return true;
  }
  *error = "too many redirects";
  return false;
}

bool LinuxExtractTar(const fs::path& archive, const fs::path& dest_dir, std::string* error) {
  int err_pipe[2] = {-1, -1};
  if (pipe2(err_pipe, O_CLOEXEC) != 0) {
    if (error) *error = "pipe2 failed (" + ErrorText(errno) + ")";
    return false;
  }
  err_pipe[1] = EnsureFdAboveStd(err_pipe[1]);
  if (err_pipe[1] < 0) {
    close(err_pipe[0]);
    if (error) *error = "fcntl failed (" + ErrorText(errno) + ")";
    return false;
  }

  std::vector<std::string> arg_strings = {
      "tar", "--force-local", "-xzf", archive.string(), "-C", dest_dir.string(), "--no-same-owner",
  };
  std::vector<char*> argv;
  argv.reserve(arg_strings.size() + 1);
  for (std::string& s : arg_strings) argv.push_back(s.data());
  argv.push_back(nullptr);

  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
  posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_adddup2(&actions, err_pipe[1], STDERR_FILENO);
  posix_spawn_file_actions_addclosefrom_np(&actions, 3);

  pid_t pid = -1;
  const int spawn_err = posix_spawnp(&pid, "tar", &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  close(err_pipe[1]);
  if (spawn_err != 0) {
    close(err_pipe[0]);
    if (error) {
      *error = spawn_err == ENOENT ? std::string("tar is not installed")
                                   : ("posix_spawnp failed (" + std::string(std::strerror(spawn_err)) + ")");
    }
    return false;
  }

  std::string err_text;
  char buf[4096];
  for (;;) {
    const ssize_t n = read(err_pipe[0], buf, sizeof(buf));
    if (n > 0 && err_text.size() < 512) err_text.append(buf, std::min(size_t(n), 512 - err_text.size()));
    else if (n == 0) break;
    else if (n < 0 && errno != EINTR) break;
  }
  close(err_pipe[0]);
  int status = 0;
  while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    while (!err_text.empty() && (err_text.back() == '\n' || err_text.back() == '\r')) err_text.pop_back();
    if (error) {
      if (WIFEXITED(status) && WEXITSTATUS(status) == 127) {
        *error = "tar is not installed";
      } else {
        *error = err_text.empty()
                     ? ("tar exited with status " + std::to_string(WIFEXITED(status) ? WEXITSTATUS(status) : -1))
                     : err_text;
      }
    }
    return false;
  }
  return true;
}
#endif

// Downloads `url` into the new file `path` (it must not exist), at most `cap` bytes; a copy of the bytes goes to `copy`
// when not null. The file is flushed before it is closed.
bool Download(const Env& env, const std::string& url, const fs::path& path, uint64_t cap, std::string* copy,
              std::string* error) {
#if defined(_WIN32)
  HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) {
    *error = "cannot create it (" + ErrorText(GetLastError()) + ")";
    return false;
  }
#else
  const int f = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0755);  // the exe is among the files
  if (f < 0) {
    *error = "cannot create it (" + ErrorText(errno) + ")";
    return false;
  }
#endif
  uint64_t got = 0;
  bool over = false, write_failed = false, cancelled = false;
  std::string get_error;
  const bool ok = env.get && env.get(url, false, [&](const char* data, size_t n) {
    if (g_cancel.load()) {
      cancelled = true;
      return false;
    }
    if (got + n > cap) {
      over = true;
      return false;
    }
#if defined(_WIN32)
    DWORD wrote = 0;
    if (!WriteFile(f, data, DWORD(n), &wrote, nullptr) || wrote != n) {
#else
    if (write(f, data, n) != ssize_t(n)) {
#endif
      write_failed = true;
      return false;
    }
    got += n;
    if (copy) copy->append(data, n);
    return true;
  }, &get_error);
#if defined(_WIN32)
  const bool flushed = FlushFileBuffers(f) != 0;
  const bool closed = CloseHandle(f) != 0;
#else
  const bool flushed = fsync(f) == 0;
  const bool closed = close(f) == 0;
#endif
  if (cancelled) {
    *error = "the game is closing";
  } else if (over) {
    *error = "larger than " + SizeText(cap);
  } else if (write_failed || (ok && (!flushed || !closed))) {
    *error = "cannot write it";
  } else if (!ok) {
    *error = get_error.empty() ? std::string("failed") : get_error;
  } else {
    return true;
  }
  return false;
}

}  // namespace

// ---- the decision ----

Choice Choose(std::string_view json, std::string_view channel, std::string_view current, Platform platform) {
  Choice c;
  np::rules::ReleasePick pick;
  if (platform == Platform::kLinux) {
    std::vector<std::string_view> required = {kLinuxSumsName};
    if (!np::rules::PickRelease(json, channel, required, &pick)) {
      c.message = "No " + std::string(channel) + " release found yet";
      return c;
    }
    const std::string tar_name = "DOA4-" + pick.tag + "-Linux-x64.tar.gz";
    if (pick.all_asset_urls.find(tar_name) == pick.all_asset_urls.end()) {
      c.message = "No " + std::string(channel) + " Linux release archive found yet";
      return c;
    }
  } else {
    // Windows: accept both archive releases (DOA4-<tag>-Windows-x64.zip + SHA256SUMS-windows.txt, v0.4.25+)
    // and legacy loose-asset releases (dead_or_alive_4.exe + rexapp.dll + SHA256SUMS.txt), preferring archive on equal tag.
    std::vector<std::string_view> zip_req = {kWindowsSumsName};
    std::vector<std::string_view> loose_req;
    for (const char* f : kRequiredAssets) loose_req.push_back(f);
    np::rules::ReleasePick zip_pick, loose_pick;
    const bool have_zip_sums = np::rules::PickRelease(json, channel, zip_req, &zip_pick);
    const bool have_zip =
        have_zip_sums && zip_pick.all_asset_urls.find("DOA4-" + zip_pick.tag + "-Windows-x64.zip") !=
                             zip_pick.all_asset_urls.end();
    const bool have_loose = np::rules::PickRelease(json, channel, loose_req, &loose_pick);
    if (have_zip && (!have_loose || np::rules::CompareVersions(zip_pick.tag, loose_pick.tag) >= 0)) {
      pick = std::move(zip_pick);
    } else if (have_loose) {
      pick = std::move(loose_pick);
    } else {
      c.message = have_zip_sums ? ("No " + std::string(channel) + " Windows release archive found yet")
                                : ("No " + std::string(channel) + " release found yet");
      return c;
    }
  }
  c.tag = pick.tag;
  c.replaces_dev = np::rules::IsDevBuild(current);
  if (!c.replaces_dev && np::rules::CompareVersions(pick.tag, current) <= 0) {
    c.message = "Already on the latest " + std::string(channel) + " release (" + std::string(current) + ")";
    return c;
  }
  c.update = true;
  c.urls = std::move(pick.all_asset_urls);
  c.message = "Downloading " + c.tag + "...";
  return c;
}

std::string UpdatedText(std::string_view tag, bool replaces_dev) {
  return "Updated to " + std::string(tag) + (replaces_dev ? " (your self-built files are kept as .dev)" : "") +
         ". Restart the game to use it.";
}

std::string OfferText(std::string_view tag) {
  return "Release " + std::string(tag) + " replaces your self-built game. Press again to install.";
}

// ---- the file steps ----

Sums ParseSums(std::string_view text) {
  Sums s;
  if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
  size_t pos = 0;
  while (pos < text.size()) {
    size_t end = text.find('\n', pos);
    if (end == std::string_view::npos) end = text.size();
    std::string_view line = text.substr(pos, end - pos);
    pos = end + 1;
    while (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    // "<64 hex> <' ' or '*'><name>"
    if (line.size() < 67 || line[64] != ' ' || (line[65] != ' ' && line[65] != '*')) continue;
    std::string hex;
    bool ok = true;
    for (size_t i = 0; i < 64 && ok; ++i) {
      const char ch = line[i];
      if (ch >= '0' && ch <= '9') hex += ch;
      else if (ch >= 'a' && ch <= 'f') hex += ch;
      else if (ch >= 'A' && ch <= 'F') hex += char(ch - 'A' + 'a');
      else ok = false;
    }
    if (!ok) continue;
    const std::string name(line.substr(66));
    if (s.count.find(name) == s.count.end()) s.order.push_back(name);
    s.hex[name] = hex;
    ++s.count[name];
  }
  return s;
}

namespace {

std::string LowerAscii(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (char ch : s) out += (ch >= 'A' && ch <= 'Z') ? char(ch - 'A' + 'a') : ch;
  return out;
}

std::string ValidateManifest(const Sums& sums, std::vector<std::string>* out_files, Platform platform) {
  out_files->clear();
  const char* reqs[2] = {
      platform == Platform::kLinux ? "dead_or_alive_4" : "dead_or_alive_4.exe",
      platform == Platform::kLinux ? "librexapp.so" : "rexapp.dll",
  };
  for (const char* req : reqs) {
    const auto n = sums.count.find(req);
    if (n == sums.count.end()) return std::string(req) + " has no line in SHA256SUMS.txt: nothing was changed";
    if (n->second != 1)
      return std::string(req) + " has " + std::to_string(n->second) + " lines in SHA256SUMS.txt: nothing was changed";
  }
  if (sums.order.size() > kMaxManifestFiles)
    return "SHA256SUMS.txt lists too many files (" + std::to_string(sums.order.size()) + "): nothing was changed";
  std::set<std::string> seen_lower;
  for (const std::string& f : sums.order) {
    const bool valid = platform == Platform::kLinux ? ValidLinuxUpdateFileName(f) : ValidUpdateFileName(f);
    if (!valid) return f + " is not an allowed release file in SHA256SUMS.txt: nothing was changed";
    const auto n = sums.count.find(f);
    if (n == sums.count.end() || n->second != 1)
      return f + " has " + std::to_string(n == sums.count.end() ? 0 : n->second) +
             " lines in SHA256SUMS.txt: nothing was changed";
    const std::string low = LowerAscii(f);
    if (!seen_lower.insert(low).second)
      return f + " appears twice (ignoring case) in SHA256SUMS.txt: nothing was changed";
    out_files->push_back(f);
  }
  return "";
}

}  // namespace

bool ValidUpdateFileName(std::string_view name) {
  if (name.size() < 5 || name.size() > 128) return false;
  if (name.front() == '.') return false;
  for (unsigned char ch : name) {
    if (ch < 0x20 || ch >= 0x7F) return false;
    if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' ||
        ch == '|')
      return false;
  }
  if (name.find("..") != std::string_view::npos) return false;
  const std::string low = LowerAscii(name.substr(name.size() - 4));
  return low == ".exe" || low == ".dll";
}

bool ValidLinuxUpdateFileName(std::string_view name) {
  if (name.empty() || name.size() > 128) return false;
  if (name.front() == '.') return false;
  for (unsigned char ch : name) {
    if (ch < 0x20 || ch >= 0x7F) return false;
    if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' ||
        ch == '|')
      return false;
  }
  if (name.find("..") != std::string_view::npos) return false;
  if (name == "dead_or_alive_4" || name == "dead_or_alive_4_rb") return true;
  if (name.find(".so") == std::string_view::npos) return false;
  for (std::string_view prefix : {"librex", "libSDL3", "libTracyClient", "libc++", "libunwind"}) {
    if (name.size() >= prefix.size() && name.compare(0, prefix.size(), prefix) == 0) return true;
  }
  return false;
}

std::string ParseHttpsHost(std::string_view url) {
  if (url.size() <= 8) return {};
  if (LowerAscii(url.substr(0, 8)) != "https://") return {};
  const std::string_view rest = url.substr(8);
  const size_t auth_end = rest.find_first_of("/?#");
  const std::string_view authority = auth_end == std::string_view::npos ? rest : rest.substr(0, auth_end);
  if (authority.empty()) return {};
  for (unsigned char ch : authority) {
    if (ch <= 0x20 || ch >= 0x7F || ch == '@') return {};
  }
  const size_t colon = authority.find(':');
  std::string_view host = authority;
  if (colon != std::string_view::npos) {
    host = authority.substr(0, colon);
    const std::string_view port = authority.substr(colon + 1);
    if (port.empty() || port.size() > 5) return {};
    for (char ch : port) {
      if (ch < '0' || ch > '9') return {};
    }
  }
  if (host.empty()) return {};
  return std::string(host);
}

bool ParseHttpResponseHead(std::string_view head, HttpHead* out) {
  if (!out) return false;
  *out = HttpHead{};
  size_t pos = 0;
  size_t line_end = head.find('\n');
  if (line_end == std::string_view::npos) line_end = head.size();
  std::string_view status_line = head.substr(0, line_end);
  while (!status_line.empty() && status_line.back() == '\r') status_line.remove_suffix(1);
  if (status_line.size() < 10 || status_line.substr(0, 5) != "HTTP/") return false;
  size_t sp = status_line.find(' ');
  if (sp == std::string_view::npos || sp == 5) return false;
  while (sp < status_line.size() && status_line[sp] == ' ') ++sp;
  if (sp + 3 > status_line.size()) return false;
  int code = 0;
  for (size_t i = 0; i < 3; ++i) {
    const char ch = status_line[sp + i];
    if (ch < '0' || ch > '9') return false;
    code = code * 10 + (ch - '0');
  }
  if (sp + 3 < status_line.size() && status_line[sp + 3] != ' ') return false;
  out->status = code;
  const std::string_view reason = sp + 3 < status_line.size() ? status_line.substr(sp + 3) : std::string_view{};
  if (code == 200 && LowerAscii(reason).find("connection established") != std::string::npos) {
    out->proxy_connect = true;
  }
  pos = line_end < head.size() ? line_end + 1 : head.size();
  while (pos < head.size()) {
    size_t next = head.find('\n', pos);
    if (next == std::string_view::npos) next = head.size();
    std::string_view line = head.substr(pos, next - pos);
    pos = next < head.size() ? next + 1 : head.size();
    while (!line.empty() && line.back() == '\r') line.remove_suffix(1);
    if (line.empty()) continue;
    const size_t colon = line.find(':');
    if (colon == std::string_view::npos) continue;
    const std::string key = LowerAscii(line.substr(0, colon));
    std::string_view val = line.substr(colon + 1);
    while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) val.remove_prefix(1);
    while (!val.empty() && (val.back() == ' ' || val.back() == '\t')) val.remove_suffix(1);
    if (key == "location") {
      out->location.assign(val);
    } else if (key == "content-length") {
      if (val.empty()) return false;
      uint64_t len = 0;
      for (char ch : val) {
        if (ch < '0' || ch > '9') return false;
        const uint64_t digit = uint64_t(ch - '0');
        if (len > (UINT64_MAX - digit) / 10) return false;
        len = len * 10 + digit;
      }
      out->has_content_length = true;
      out->content_length = len;
    }
  }
  return true;
}

std::vector<std::string> BuildLinuxCurlArgs(const std::string& url, bool api, int hop) {
  // -q MUST be the first argument so curl ignores ~/.curlrc (e.g. location/compressed/verbose/output).
  std::vector<std::string> args = {
      "curl",
      "-q",
      "--silent",
      "--show-error",
      "--include",
      "--globoff",
      "--suppress-connect-headers",
      "--max-redirs",
      "0",
      "--proto",
      "=https",
      "--connect-timeout",
      "15",
      "--speed-limit",
      "1",
      "--speed-time",
      "60",
      "--max-time",
      "1800",
      "--user-agent",
      "DOA4-netplay-updater",
  };
  if (api && hop == 0) {
    args.push_back("-H");
    args.push_back("Accept: application/vnd.github+json");
  }
  args.push_back("--");
  args.push_back(url);
  return args;
}

std::string Sha256File(const fs::path& file, std::string* error) {
  auto fail = [&](const std::string& why) {
    if (error) *error = why;
    return std::string();
  };
#if !defined(_WIN32)
  std::ifstream in(file, std::ios::binary);
  if (!in) return fail("cannot open it (" + ErrorText(errno) + ")");
  doa4::Sha256Hasher hasher;
  std::vector<char> buf(1 << 16);
  while (in.read(buf.data(), std::streamsize(buf.size())) || in.gcount() > 0) {
    const auto n = size_t(in.gcount());
    hasher.Update(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(buf.data()), n));
  }
  if (in.bad()) return fail("cannot read it");
  const auto digest = hasher.Finish();
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out(64, '0');
  for (size_t i = 0; i < digest.size(); ++i) {
    out[2 * i] = kHex[digest[i] >> 4];
    out[2 * i + 1] = kHex[digest[i] & 0x0F];
  }
  return out;
#else
  HANDLE f = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  if (f == INVALID_HANDLE_VALUE) return fail("cannot open it (" + ErrorText(GetLastError()) + ")");
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  bool ok = BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) &&
            BCRYPT_SUCCESS(BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0));
  std::string why = ok ? "" : "no SHA-256 provider";
  std::vector<uint8_t> buf(1 << 16);
  while (ok) {
    DWORD got = 0;
    if (!ReadFile(f, buf.data(), DWORD(buf.size()), &got, nullptr)) {
      why = "cannot read it (" + ErrorText(GetLastError()) + ")";
      ok = false;
      break;
    }
    if (got == 0) break;
    ok = BCRYPT_SUCCESS(BCryptHashData(hash, buf.data(), got, 0));
    if (!ok) why = "hashing failed";
  }
  uint8_t digest[32] = {};
  if (ok && !BCRYPT_SUCCESS(BCryptFinishHash(hash, digest, sizeof digest, 0))) {
    ok = false;
    why = "hashing failed";
  }
  if (hash) BCryptDestroyHash(hash);
  if (alg) BCryptCloseAlgorithmProvider(alg, 0);
  CloseHandle(f);
  if (!ok) return fail(why);
  static const char kHex[] = "0123456789abcdef";
  std::string out;
  for (uint8_t b : digest) {
    out += kHex[b >> 4];
    out += kHex[b & 15];
  }
  return out;
#endif
}

bool HostAllowed(std::string_view host) {
  std::string h;
  for (char ch : host) h += (ch >= 'A' && ch <= 'Z') ? char(ch - 'A' + 'a') : ch;
  if (h == "github.com" || h == "api.github.com") return true;
  const std::string_view suffix = ".githubusercontent.com";
  if (h.size() <= suffix.size() || h.compare(h.size() - suffix.size(), suffix.size(), suffix) != 0) return false;
  for (size_t i = 0; i < h.size() - suffix.size(); ++i) {  // one label: letters, digits, '-'
    const char ch = h[i];
    if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-')) return false;
  }
  return true;
}

// Held while a copy of the game downloads, swaps or cleans up in `dir`, so that a second copy started from the same folder
// leaves the files alone. The system lets go of it when the process ends, however it ends.
namespace {

class FolderLock {
 public:
  explicit FolderLock(const fs::path& dir) {
#if defined(_WIN32)
    file_ = CreateFileW((dir / "update_new.lock").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    busy_ = file_ == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION;
#else
    file_ = open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    busy_ = file_ >= 0 && flock(file_, LOCK_EX | LOCK_NB) != 0 && errno == EWOULDBLOCK;
#endif
  }
  ~FolderLock() {
#if defined(_WIN32)
    if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
#else
    if (file_ >= 0) close(file_);
#endif
  }
  FolderLock(const FolderLock&) = delete;
  FolderLock& operator=(const FolderLock&) = delete;
  // Another copy has it. (A folder that cannot be written is not busy: what follows fails by itself and says why.)
  bool busy() const { return busy_; }

 private:
#if defined(_WIN32)
  HANDLE file_ = INVALID_HANDLE_VALUE;
#else
  int file_ = -1;
#endif
  bool busy_ = false;
};

}  // namespace

// ---- the swap of the files, and its repair at the next start ----
//
// A kill or a power cut may end it anywhere. So:
//   1. everything new is flushed to the disk, and update_swap.txt (beside the exe) says what was and what is to be;
//   2. every old file gets a second name (<f>.old, a hard link): the game's folder is still the old one;
//   3. each new file replaces the old one in ONE rename, the exe last. No name is ever empty, and the time in which old and
//      new files stand side by side is the time of these few renames;
//   4. the note is removed.
// CleanUpAtStart finds the note after a cut and finishes the swap, or undoes it from the kept files.
namespace {

constexpr const char* kSwapNote = "update_swap.txt";
constexpr const char* kSwapNoteHead = "doa4 swap 1";
constexpr const char* kOlderNoteHead = "doa4 swap 0";  // the repair of a swap by 0.4.46 or older (Swap::flushed false)
constexpr const char* kNothing = "-";
constexpr const char* kLost = "?";  // as SwapFile::was: there was a file, and nobody knows which
std::atomic<bool> g_no_links{false};  // SetNoHardLinksForTest
std::atomic<uint32_t> g_read_patience_ms{3000};  // SetReadPatienceForTest

// What stands at `p`: kNothing, "link:<target>", or the file's SHA-256. "" when it cannot be read.
std::string Identity(const fs::path& p) {
  if (IsMissing(p)) return kNothing;
  std::error_code ec;
  if (fs::is_symlink(fs::symlink_status(p, ec))) {
    const fs::path target = fs::read_symlink(p, ec);
    return ec ? std::string() : "link:" + Utf8(target);
  }
  return Sha256File(p, nullptr);
}

struct SwapFile {
  std::string name;
  std::string now;  // Identity of the new file
  std::string was;  // Identity of the installed file it replaces (kNothing: there was none)
  bool Same() const { return now == was; }
};

bool IsExe(const std::string& name) { return name == "dead_or_alive_4.exe" || name == "dead_or_alive_4"; }

struct Swap {
  fs::path dir;
  fs::path source;     // the folder with the new files
  std::string suffix;  // of the kept old files: ".old" or ".dev"
  std::vector<SwapFile> files;
  bool flushed = true;  // false: made by 0.4.46 or older, so a power cut may have left garbage under a new file's name

  fs::path Installed(size_t i) const { return dir / files[i].name; }
  fs::path New(size_t i) const { return source / files[i].name; }
  fs::path Kept(size_t i) const { return dir / (files[i].name + suffix); }
  // The order in which files change: as listed, the exe last. Until then the old exe starts, and it repairs the rest.
  std::vector<size_t> Order() const {
    std::vector<size_t> order, exe;
    for (size_t i = 0; i < files.size(); ++i) (IsExe(files[i].name) ? exe : order).push_back(i);
    order.insert(order.end(), exe.begin(), exe.end());
    return order;
  }
};

std::string WriteSwapNote(const Swap& s) {
  const fs::path rel = s.source.lexically_relative(s.dir);  // the game's folder may have moved when it is read
  const bool inside = !rel.empty() && *rel.begin() != "..";
  std::string text = std::string(s.flushed ? kSwapNoteHead : kOlderNoteHead) + "\n" + s.suffix + "\n" +
                     Utf8Generic(inside ? rel : s.source) + "\n";
  for (const SwapFile& f : s.files) text += f.now + "\t" + f.was + "\t" + f.name + "\n";
  return durable::WriteFile(s.dir / kSwapNote, text);
}

void RemoveSwapNote(const fs::path& dir) {
  (void)durable::Remove(dir / kSwapNote);  // when it stays all the same, the next start finds a finished swap
}

bool ParseSwapNote(const fs::path& dir, const std::string& text, Swap* s) {
  std::istringstream in(text);
  std::string head, source, line;
  if (!std::getline(in, head) || !std::getline(in, s->suffix) || !std::getline(in, source)) return false;
  if (head != kSwapNoteHead && head != kOlderNoteHead) return false;
  s->flushed = head == kSwapNoteHead;
  if (s->suffix != ".old" && s->suffix != ".dev") return false;
  s->dir = dir;
  s->source = dir / PathFromUtf8(source);  // an absolute path stays what it is
  s->files.clear();
  while (std::getline(in, line)) {
    const size_t a = line.find('\t');
    const size_t b = a == std::string::npos ? a : line.find('\t', a + 1);
    if (b == std::string::npos) return false;
    SwapFile f{line.substr(b + 1), line.substr(0, a), line.substr(a + 1, b - a - 1)};
    if (!ValidUpdateFileName(f.name) && !ValidLinuxUpdateFileName(f.name)) return false;
    s->files.push_back(std::move(f));
  }
  return !s->files.empty();
}

// A second name for the same file; false when the drive has no such thing (exFAT), or it failed.
bool SecondName(const fs::path& file, const fs::path& name) {
  if (g_no_links.load()) return false;
#if defined(_WIN32)
  const bool ok = CreateHardLinkW(name.c_str(), file.c_str(), nullptr) != 0;
#else
  const bool ok = linkat(AT_FDCWD, file.c_str(), AT_FDCWD, name.c_str(), 0) == 0;
#endif
  if (ok) durable::Step("keep", name);
  return ok;
}

// The new file takes the installed one's name. In one rename when the old file has its second name: a running exe or a
// loaded DLL can be replaced then. Where there is none, or Windows refuses it all the same, the old file is renamed away
// first, and its name is free for the moment between two renames.
bool PutNew(const Swap& s, size_t i) {
  const fs::path from = s.New(i), to = s.Installed(i);
  if (IsMissing(to)) return RenameNoReplace(from, to);
  const bool kept = !IsMissing(s.Kept(i));
  if (kept && RenameReplace(from, to)) return true;
  const fs::path away = kept ? s.source / (s.files[i].name + ".was") : s.Kept(i);
  std::error_code ec;
  if (kept) fs::remove(away, ec);
  if (!RenameNoReplace(to, away)) return false;
  if (RenameNoReplace(from, to)) return true;
  const auto why = LastError();
  RenameNoReplace(away, to);
  SetLast(why);
  return false;
}

// The kept old file takes its name back; the new one returns to the folder it came from.
bool PutBack(const Swap& s, size_t i) {
  const fs::path from = s.New(i), to = s.Installed(i), kept = s.Kept(i);
  const bool had = s.files[i].was != kNothing;
  if (IsMissing(to)) return !had || RenameNoReplace(kept, to);
  if (!had) return RenameNoReplace(to, from);
  if ((!IsMissing(from) || SecondName(to, from)) && RenameReplace(kept, to)) return true;
  const fs::path away = IsMissing(from) ? from : s.source / (s.files[i].name + ".now");
  std::error_code ec;
  if (away != from) fs::remove(away, ec);
  if (!RenameNoReplace(to, away)) return false;
  if (!RenameNoReplace(kept, to)) {
    const auto why = LastError();
    RenameNoReplace(away, to);
    SetLast(why);
    return false;
  }
  if (away != from) fs::remove(away, ec);
  return true;
}

// Steps 2 and 3 for every file that is not in place yet (`in_place`). On a failure what this call did is undone, newest
// first; *undone is false when that failed too. `fail_at` (tests only): 2i is keeping files[i], 2i+1 is placing it.
std::string RunSwap(const Swap& s, const std::vector<bool>& in_place, int fail_at, bool* undone) {
  *undone = true;
  const std::vector<size_t> order = s.Order();
  std::vector<bool> linked(s.files.size());
  std::vector<size_t> placed;
  std::string why;
  const auto test_switch = [&](size_t step, const std::string& what) {
    if (int(step) == fail_at) why = what + " failed (test switch, step " + std::to_string(step) + ")";
    return !why.empty();
  };
  for (size_t i = 0; i < s.files.size() && why.empty(); ++i) {
    const std::string& f = s.files[i].name;
    if (in_place[i]) continue;
    if (test_switch(2 * i, "renaming " + f + " to " + f + s.suffix)) break;
    if (IsMissing(s.Installed(i))) continue;  // nothing installed under this name: the new one is simply placed
    if (!IsMissing(s.Kept(i))) {              // review M-5: say what is in the way (CheckAndUpdate deleted unused .old)
      if (Identity(s.Kept(i)) == s.files[i].was) continue;  // the repair of a cut swap: already kept
      why = s.suffix == ".dev" ? f + ".dev (a self-built game kept by an earlier update) is in the way: move it out of the "
                                     "game's folder and try again"
                               : "an old copy of " + f + " is still in use: close other copies of the game and try again";
      break;
    }
    linked[i] = SecondName(s.Installed(i), s.Kept(i));
  }
  if (why.empty()) durable::FlushDir(s.dir);
  for (size_t k = 0; k < order.size() && why.empty(); ++k) {
    const size_t i = order[k];
    if (in_place[i]) continue;
    const std::string what = "putting the new " + s.files[i].name + " in place";
    if (test_switch(2 * i + 1, what)) break;
    if (!PutNew(s, i)) {
      why = what + " failed (" + ErrorText(LastError()) + ")";
      break;
    }
    placed.push_back(i);
  }
  if (why.empty()) {
    durable::FlushDir(s.dir);
    return "";
  }
  std::string stuck;
  for (auto it = placed.rbegin(); it != placed.rend(); ++it) {
    if (!PutBack(s, *it))
      stuck += (stuck.empty() ? "" : ", ") + s.files[*it].name + " (" + ErrorText(LastError()) + ")";
  }
  std::error_code ec;
  for (size_t i = 0; i < s.files.size(); ++i) {  // the second names of files that did not change
    if (linked[i] && !IsMissing(s.Installed(i)) && !IsMissing(s.Kept(i)) && Identity(s.Installed(i)) == s.files[i].was)
      fs::remove(s.Kept(i), ec);
  }
  *undone = stuck.empty();
  if (!stuck.empty())
    return why + "; putting back " + stuck + " failed too: close the game and start it again to repair it. If it does not "
                 "start, reinstall it from the GitHub Releases page";
  return why + ": everything was put back";
}

// Adds the intra-dir .so SONAME symlinks of `folder` (e.g. libSDL3.so -> libSDL3.so.0 -> libSDL3.so.0.2.0) whose chain
// resolves strictly within it to one of the verified regular .so files in `names`.
void AddLibraryLinks(const fs::path& folder, std::vector<std::string>* names) {
  const std::set<std::string> manifest_names(names->begin(), names->end());
  auto resolves_to_verified_lib = [&](const std::string& start_name) {
    std::set<std::string> visited;
    std::string cur = start_name;
    for (int hop = 0; hop < 4; ++hop) {
      if (!visited.insert(cur).second) return false;
      std::error_code st_ec;
      const fs::path target = fs::read_symlink(folder / cur, st_ec);
      if (st_ec || target.is_absolute() || target.has_parent_path()) return false;
      const std::string next = target.filename().string();
      if (next == "dead_or_alive_4" || next == "dead_or_alive_4_rb" || !ValidLinuxUpdateFileName(next)) return false;
      if (manifest_names.count(next) > 0) return true;
      const fs::file_status st = fs::symlink_status(folder / next, st_ec);
      if (st_ec || !fs::is_symlink(st)) return false;
      cur = next;
    }
    return false;
  };
  std::vector<std::string> symlinks;
  std::error_code sym_ec;
  for (fs::directory_iterator it(folder, sym_ec); !sym_ec && it != fs::directory_iterator(); it.increment(sym_ec)) {
    std::error_code st_ec;
    if (!fs::is_symlink(fs::symlink_status(it->path(), st_ec)) || st_ec) continue;
    const std::string name = it->path().filename().string();
    if (name == "dead_or_alive_4" || name == "dead_or_alive_4_rb" || manifest_names.count(name) > 0 ||
        !ValidLinuxUpdateFileName(name))
      continue;
    if (!resolves_to_verified_lib(name)) continue;
    symlinks.push_back(name);
  }
  std::sort(symlinks.begin(), symlinks.end());
  names->insert(names->end(), symlinks.begin(), symlinks.end());
}

}  // namespace

std::string VerifyAndSwap(const fs::path& dir, const fs::path& staging, std::string_view sha256sums, int fail_at,
                          std::string_view backup_suffix, Platform platform) {
  // 1. validate the manifest and check every file's SHA-256 before anything is renamed
  const Sums sums = ParseSums(sha256sums);
  std::vector<std::string> files;
  if (const std::string err = ValidateManifest(sums, &files, platform); !err.empty()) return err;
  for (const std::string& f : files) {
    if (platform == Platform::kLinux) {
      std::error_code st_ec;
      const fs::file_status st = fs::symlink_status(staging / f, st_ec);
      if (st_ec || fs::is_symlink(st) || !fs::is_regular_file(st))
        return "the downloaded " + f + " is not a regular file: nothing was changed";
    }
    std::string err;
    const std::string got = Sha256File(staging / f, &err);
    if (got.empty()) return "the downloaded " + f + " cannot be read (" + err + "): nothing was changed";
    const auto want = sums.hex.find(f);
    if (want == sums.hex.end() || got != want->second)
      return "the downloaded " + f + " does not match SHA256SUMS.txt (a broken download?): nothing was changed";
  }
#if !defined(_WIN32)
  if (platform == Platform::kLinux) {
    chmod((staging / "dead_or_alive_4").c_str(), 0755);
    std::error_code rb_ec;
    if (fs::is_regular_file(staging / "dead_or_alive_4_rb", rb_ec)) {
      chmod((staging / "dead_or_alive_4_rb").c_str(), 0755);
    }
  }
#endif
  // On Linux, also swap the .so SONAME symlinks between the verified libraries.
  std::vector<std::string> entries = files;
  if (platform == Platform::kLinux) AddLibraryLinks(staging, &entries);
  // 2. what is to change, and into what
  Swap s{dir, staging, std::string(backup_suffix), {}, true};
  std::vector<bool> same;
  for (const std::string& f : entries) {
    const auto listed = sums.hex.find(f);
    SwapFile e{f, listed != sums.hex.end() ? listed->second : Identity(staging / f), Identity(dir / f)};
    if (e.was.empty()) return "the installed " + f + " cannot be read: nothing was changed";
    same.push_back(e.Same());  // a file that did not change stays: the fewer renames, the shorter the swap
    s.files.push_back(std::move(e));
  }
  // 3. the new files are on the disk before the first of them counts
  durable::Patience patience;
  for (const std::string& f : files) {
    if (const std::string error = durable::FlushFile(staging / f, &patience); !error.empty())
      return "the new " + f + " could not be written to the disk (" + error + "): nothing was changed";
  }
  if (!IsMissing(staging / kSumsName)) (void)durable::FlushFile(staging / kSumsName, &patience);  // the repair reads it
  durable::FlushDir(staging);
  if (const std::string error = WriteSwapNote(s); !error.empty()) return error + ": nothing was changed";
  // 4. the swap itself
  bool undone = true;
  const std::string why = RunSwap(s, same, fail_at, &undone);
  if (undone) RemoveSwapNote(dir);  // else the next start repairs it
  return why;
}

void DeleteOldFiles(const fs::path& dir) {
  std::error_code ec;
  fs::directory_iterator it(dir, ec);
  for (; !ec && it != fs::directory_iterator(); it.increment(ec)) {
    std::error_code type_ec;
    const fs::file_status st = fs::symlink_status(it->path(), type_ec);  // never follow symlinks
    if (type_ec || fs::is_directory(st)) continue;
    const std::string fname = it->path().filename().string();
    if (fname.size() <= 4 || fname.compare(fname.size() - 4, 4, ".old") != 0) continue;
    const std::string base = fname.substr(0, fname.size() - 4);
    if (!ValidUpdateFileName(base) && !ValidLinuxUpdateFileName(base)) continue;
    if (IsMissing(dir / base)) continue;  // the .old may be the only copy left by an interrupted swap
#if defined(_WIN32)
    DeleteFileW(it->path().c_str());      // in use (an instance still running from it) or absent: left as it is
#else
    std::error_code rm_ec;
    fs::remove(it->path(), rm_ec);        // in use (an instance still running from it) or absent: left as it is
#endif
  }
}

// The game folder's own SHA256SUMS.txt (kept beside the files by the launcher and by the zip), if there is one, becomes
// the installed release's verified one. The retired launcher's damage check reads exactly that file (its release folder's
// SHA256SUMS.txt) and would otherwise find the new files "damaged" and reinstall the release it recorded. "" or why not.
static std::string RefreshFolderSums(const fs::path& dir, const std::string& sums) {
  std::error_code ec;
  const fs::path target = dir / kSumsName;
  if (!fs::exists(target, ec)) return {};  // never create one
  return durable::WriteFile(target, sums);
}

namespace {

// How long the repair waits, all files together, for one that cannot be read. A virus scanner lets go after a moment.
using Clock = std::chrono::steady_clock;
Clock::time_point ReadPatience() { return Clock::now() + std::chrono::milliseconds(g_read_patience_ms.load()); }

std::string PatientIdentity(const fs::path& p, Clock::time_point until) {
  for (;;) {
    std::string id = Identity(p);
    if (!id.empty() || Clock::now() >= until) return id;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
}

// The text of a file ("" when there is none). False when it is there and cannot be read.
bool PatientText(const fs::path& p, Clock::time_point until, std::string* text) {
  text->clear();
  for (;;) {
    std::error_code ec;
    if (IsMissing(p) || !fs::is_regular_file(fs::symlink_status(p, ec))) return true;
    std::ifstream in(p, std::ios::binary);
    if (in) {
      text->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
      if (!in.bad()) return true;
    }
    if (Clock::now() >= until) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
}

// The swap of 0.4.46 or older that was cut off after the new exe was in place (this process runs from it, so before that
// nothing of ours could run): it wrote no note, but its folder still holds the release's SHA256SUMS.txt, and the exe is no
// longer among the new files. It renamed file by file: each old one to <f>.old, then the new one into its place.
// *held: a file that this cannot be decided without, and that cannot be read.
bool FindOlderSwap(const fs::path& dir, Platform platform, Clock::time_point until, Swap* s, std::string* held) {
  const std::string exe = platform == Platform::kLinux ? "dead_or_alive_4" : "dead_or_alive_4.exe";
  const std::string app = platform == Platform::kLinux ? "librexapp.so" : "rexapp.dll";
  for (const fs::path& source : {dir / kStagingName / "unpacked", dir / kStagingName}) {
    std::string text;
    if (!PatientText(source / kSumsName, until, &text)) *held = kSumsName;
    const Sums sums = ParseSums(text);
    std::vector<std::string> names;
    if (!ValidateManifest(sums, &names, platform).empty() || !IsMissing(source / exe)) continue;
    const std::string running = PatientIdentity(dir / exe, until);
    if (running.empty()) *held = exe;
    if (running != sums.hex.find(exe)->second) continue;
    *s = Swap{dir, source, ".old", {}, false};
    if (platform == Platform::kLinux) AddLibraryLinks(source, &names);
    for (const std::string& f : names) {
      const auto listed = sums.hex.find(f);
      const std::string installed = PatientIdentity(dir / f, until), kept = PatientIdentity(dir / (f + ".old"), until);
      const std::string now = listed != sums.hex.end() ? listed->second : PatientIdentity(source / f, until);
      if (installed.empty() || kept.empty() || now.empty()) *held = f;
      // A file the game cannot run without was there before: no trace of it is left.
      const bool lost = installed == kNothing && kept == kNothing && (f == exe || f == app);
      s->files.push_back({f, now, lost ? kLost : kept != kNothing ? kept : installed});
    }
    return held->empty();
  }
  return false;
}

// The update that was cut off is over: its download goes, then its note. (In this order: without the note a download whose
// exe is gone looks like the swap of an older updater.)
void EndSwap(const fs::path& dir) {
  std::error_code ec;
  fs::remove_all(dir / kStagingName, ec);  // also an interrupted check's downloads (review M-2)
  RemoveSwapNote(dir);
}

// Ends an update that was cut off in the middle of its renames (doa4_updater.h, CleanUpAtStart). When it does not
// understand what it sees, it changes none of the game's files.
StartCleanUp RepairSwap(const fs::path& dir, Platform platform) {
  StartCleanUp r;
  const Clock::time_point until = ReadPatience();
  std::string held;
  const auto later = [&] {
    r.later = true;
    r.notes.push_back("An update was cut off, and " + held + " cannot be read now (another program may be using it): the "
                      "next start tries again.");
    return r;
  };
  Swap s;
  std::string note;
  if (!PatientText(dir / kSwapNote, until, &note)) held = kSwapNote;
  if (!held.empty()) return later();
  bool noted = ParseSwapNote(dir, note, &s);
  // The note may be from before: 0.4.46, put back by an undo that was cut off, does not know it, and may have been cut off
  // in an update of its own since then. The exe is neither of the note's two then, and the download tells what happened.
  const auto exe = std::find_if(s.files.begin(), s.files.end(), [](const SwapFile& f) { return IsExe(f.name); });
  if (noted && exe != s.files.end()) {
    const std::string running = PatientIdentity(dir / exe->name, until);
    if (!running.empty() && running != exe->now && running != exe->was) {
      Swap since;
      if (FindOlderSwap(dir, platform, until, &since, &held)) {
        s = std::move(since);
        noted = false;
      }
      if (!held.empty()) return later();
    }
  }
  if (!noted && !FindOlderSwap(dir, platform, until, &s, &held)) {
    if (!held.empty()) return later();
    EndSwap(dir);  // a note without sense says nothing
    return r;
  }

  const size_t n = s.files.size();
  std::vector<bool> is_new(n), is_old(n);
  bool can_finish = true, can_undo = true;  // what is missing for it is there and has its checksum
  bool by_hand = false;                     // a file that no cut of the swap can explain
  bool half_way = false;                    // a file that the swap still had to change
  std::string unsure;                       // a new or a kept file that cannot be read
  const auto look = [&] {
    can_finish = can_undo = true;
    by_hand = half_way = false;
    held.clear();
    unsure.clear();
    for (size_t i = 0; i < n; ++i) {
      const SwapFile& f = s.files[i];
      const std::string installed = PatientIdentity(s.Installed(i), until);
      if (installed.empty()) held = f.name;
      is_new[i] = installed == f.now;
      is_old[i] = installed == f.was;
      if (!is_new[i]) {
        const std::string staged = PatientIdentity(s.New(i), until);
        if (staged.empty()) unsure = f.name;
        can_finish = can_finish && staged == f.now;
        // A missing file whose new copy is in the download was never put in place; without one it was, and is lost since.
        if (installed == kNothing ? staged != kNothing : is_old[i]) half_way = true;
      }
      if (!is_old[i] && f.was != kNothing) {
        const std::string kept = PatientIdentity(s.Kept(i), until);
        if (kept.empty()) unsure = f.name + s.suffix;
        can_undo = can_undo && kept == f.was;
      }
      if (!is_new[i] && !is_old[i] && installed != kNothing) {
        // The new files were flushed before the first one was put in place, so this is not one of them, half written. An
        // older updater did not flush; but the exe it put in place was running when the note was made.
        (s.flushed || IsExe(f.name) ? by_hand : half_way) = true;
      }
    }
  };
  const auto all = [](const std::vector<bool>& v) { return std::find(v.begin(), v.end(), false) == v.end(); };
  look();
  if (!held.empty()) return later();
  std::string sums;
  (void)PatientText(s.source / kSumsName, until, &sums);
  if (!all(is_new) && !all(is_old)) {
    if (by_hand || !half_way) {
      r.notes.push_back(std::string(by_hand ? "An update was cut off, and the game's files were replaced by others since "
                                              "then. They stay as they are"
                                            : "The new version was installed, but a file of it is missing since then") +
                        ": if the game does not work, install it again from the GitHub Releases page.");
      EndSwap(dir);
      return r;
    }
    if (!noted) (void)WriteSwapNote(s);  // from here on a cut finds the note
    const bool had_way = can_finish || can_undo;
    std::string why;
    bool clean = true;
    if (can_finish) why = RunSwap(s, is_new, -1, &clean);
    if (!can_finish || !why.empty()) {
      look();
      if (held.empty() && can_undo) {
        std::error_code ec;
        fs::create_directories(s.source, ec);  // PutBack returns a new file to it
        for (const size_t i : s.Order()) {
          if (is_old[i] || PutBack(s, i)) continue;
          why += (why.empty() ? "" : "; ") + ("putting back " + s.files[i].name + " failed (" + ErrorText(LastError()) + ")");
          break;  // the exe is the last one: with a new file left beside it, an old exe would be the wrong one
        }
        durable::FlushDir(dir);
      }
    }
    look();
    if (!all(is_new) && !all(is_old)) {
      if (held.empty()) held = unsure;
      if (!held.empty()) return later();
      r.complete = false;
      r.notes.push_back(
          "An update was cut off and could not be repaired" + (why.empty() ? std::string() : " (" + why + ")") +
          ": the game's files are from two versions. " +
          (had_way ? "Close other programs that use the game's folder and start the game again. If this comes back, install "
                     "the game again from the GitHub Releases page."
                   : "Install the game again from the GitHub Releases page."));
      return r;
    }
    r.relaunch = true;
  }
  if (all(is_new)) {
    if (r.relaunch) r.notes.push_back("An update was cut off: the rest of it was installed.");
    if (!sums.empty()) (void)RefreshFolderSums(dir, sums);
  } else {
    r.notes.push_back("An update was cut off: the version before it is in place again. You can update again.");
    std::error_code ec;
    for (size_t i = 0; i < n; ++i) {  // second names of files that are in use again
      if (!s.files[i].Same() && !IsMissing(s.Kept(i)) && Identity(s.Kept(i)) == s.files[i].was) fs::remove(s.Kept(i), ec);
    }
  }
  EndSwap(dir);
  return r;
}

bool HasOldFiles(const fs::path& dir) {
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
    const std::string name = Utf8(it->path().filename());
    if (name.size() > 4 && name.compare(name.size() - 4, 4, ".old") == 0) return true;
  }
  return false;
}

}  // namespace

StartCleanUp CleanUpAtStart(const fs::path& dir, bool may_install, Platform platform) {
  StartCleanUp r;
  if (!may_install) return r;
  if (dir.empty() || !dir.is_absolute()) return r;
  if (!IsMissing(dir / kStagingName) || !IsMissing(dir / kSwapNote)) {
    const FolderLock lock(dir);
    if (lock.busy()) {
      r.notes.push_back("Another copy of the game is updating in this folder: its files are left alone.");
      return r;
    }
    r = RepairSwap(dir, platform);
  }
  const bool old_files = r.complete && !r.later && HasOldFiles(dir);
  std::lock_guard<std::mutex> lock(g_mu);
  g_old_files = old_files;
  return r;
}

void TitleReached(const fs::path& dir) {
  {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_old_files || !g_installed.empty()) return;
    g_old_files = false;
  }
  const FolderLock lock(dir);
  if (!lock.busy() && IsMissing(dir / kSwapNote)) DeleteOldFiles(dir);
}

bool StartTitleReached() {
  {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_old_files || !g_installed.empty()) return false;
  }
  try {
    std::thread([] {
      try {
        TitleReached(ExeDir());
      } catch (...) {  // the next title deletes them
      }
    }).detach();
  } catch (...) {
    return false;
  }
  return true;
}

void SetNoHardLinksForTest(bool on) { g_no_links.store(on); }
void SetReadPatienceForTest(uint32_t ms) { g_read_patience_ms.store(ms); }

#if !defined(_WIN32)
fs::path ExeDir() {
  std::error_code ec;
  const fs::path exe = fs::read_symlink("/proc/self/exe", ec);
  return ec ? fs::path() : exe.parent_path();
}
#else
fs::path ExeDir() {
  std::wstring buf(512, L'\0');
  for (;;) {
    const DWORD n = GetModuleFileNameW(nullptr, buf.data(), DWORD(buf.size()));
    if (n == 0) return {};
    if (n < buf.size()) {
      buf.resize(n);
      return fs::path(buf).parent_path();
    }
    if (buf.size() >= 32768) return {};
    buf.resize(buf.size() * 2);
  }
}
#endif

// ---- the check ----

Env GameEnv() {
  Env e;
#if defined(_WIN32)
  e.get = WinHttpGet;
#if !defined(DOA4_UPDATER_HOST_TEST) || defined(DOA4_UPDATER_WITH_ZIP)
  e.extract_zip = ExtractWindowsZip;
#endif
#else
  e.get = LinuxHttpGet;
  e.extract_tar = LinuxExtractTar;
#endif
  e.dir = ExeDir();
  e.repo = DOA4_RELEASE_REPO;
  e.channel = DOA4_RELEASE_CHANNEL;
  e.current = DOA4_RELEASE_TAG;
  e.launcher = launcher::Detected(std::getenv("RECOMPLAUNCHER"));  // issue #27: only "1" counts
  return e;
}

// The release list (one GET) and Choose, shared by CheckAndUpdate and CheckOnly; nothing else. false = the list did not
// arrive (r->message says why, r->found kFailed). true: *c is Choose's answer; r->tag, r->found and r->message are set from
// it (message: Choose's when there is nothing to update to).
static bool ListAndChoose(const Env& env, Choice* c, Result* r) {
  std::string json, err;
  const bool listed = env.get && env.get("https://api.github.com/repos/" + env.repo + "/releases?per_page=30", true,
                                         [&](const char* data, size_t n) {
                                           if (g_cancel.load() || json.size() + n > kMaxListBytes) return false;
                                           json.append(data, n);
                                           return true;
                                         },
                                         &err);
  if (!listed) {
    r->found = Found::kFailed;
    r->message = "Could not reach GitHub (" + (err.empty() ? std::string("no answer") : err) + ")";
    return false;
  }
  *c = Choose(json, env.channel, env.current, env.platform);
  r->tag = c->tag;
  // Choose: no pick -> tag "" (no release of the channel: failed); a pick not newer -> up to date; else newer
  r->found = c->update ? Found::kNewer : c->tag.empty() ? Found::kFailed : Found::kUpToDate;
  if (!c->update) r->message = c->message;
  return true;
}

Result CheckAndUpdate(const Request& request, const Env& env) {
  Result r;
  if (env.launcher) { r.message = launcher::kUpdatesText; return r; }  // issue #27: RecompLauncher updates the game
  if (!env.may_install) { r.message = kNoInstallText; return r; }
  {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_installed.empty()) {
      r.tag = g_installed;
      r.message = UpdatedText(g_installed, false);  // already swapped in by this process: nothing to download
      return r;
    }
  }
  if (g_cancel.load()) {
    r.message = "The update check was stopped: the game is closing";
    return r;
  }
  Choice c;
  if (!ListAndChoose(env, &c, &r)) return r;
  if (!c.update) return r;
  if (c.replaces_dev) {  // review I-2: a self-built game is replaced only on a second, confirming press
    bool confirmed = false;
    {
      std::lock_guard<std::mutex> lock(g_mu);
      confirmed = request.confirm && g_offered == c.tag;
      if (!confirmed) g_offered = c.tag;
    }
    if (!confirmed) {
      r.message = OfferText(c.tag);
      return r;
    }
  }
  SetMessage(request, c.message);
  const fs::path& dir = env.dir;
  if (dir.empty() || !dir.is_absolute()) {
    r.message = "Update to " + c.tag + " failed: the game's own folder could not be read";
    return r;
  }
  const FolderLock folder(dir);  // to the end: the download and the swap
  if (folder.busy()) {
    r.message = "Update to " + c.tag + " failed: another copy of the game is updating in this folder. Wait until it is "
                "done, then restart this one";
    return r;
  }
  const fs::path staging = dir / kStagingName;
  std::error_code ec;
  if (!IsMissing(staging) || !IsMissing(dir / kSwapNote)) {  // what the start left for later, or a swap that got stuck
    const StartCleanUp earlier = RepairSwap(dir, env.platform);
    if (!earlier.complete || earlier.later) {  // its .old files and its download may be the only way back
      r.message = "Update to " + c.tag + " failed: an earlier update was cut off and is not repaired yet. Close the game and "
                  "start it again. If this comes back, install the game from the GitHub Releases page";
      return r;
    }
  }
  fs::remove_all(staging, ec);  // a leftover of an interrupted check
  ec.clear();
  fs::create_directories(staging, ec);
  if (ec) {
    r.message = "Update to " + c.tag + " failed: cannot create " + std::string(kStagingName) + " beside the game (" +
                ec.message() + ")";
    return r;
  }
  auto fail = [&](const std::string& text) {
    fs::remove_all(staging, ec);
    r.message = "Update to " + c.tag + " failed: " + text;
    return r;
  };
  std::string sums;
  fs::path swap_src = staging;
  if (env.platform == Platform::kLinux) {
    const std::string tar_name = "DOA4-" + c.tag + "-Linux-x64.tar.gz";
    std::string outer_sums;
    {
      const auto url = c.urls.find(kLinuxSumsName);
      std::string why = url == c.urls.end() ? "no download address" : "";
      if (why.empty()) Download(env, url->second, staging / kLinuxSumsName, kMaxSumsBytes, &outer_sums, &why);
      if (!why.empty())
        return fail("could not download " + std::string(kLinuxSumsName) + " (" + why + "); nothing was changed");
    }
    const Sums parsed_outer = ParseSums(outer_sums);
    const auto cnt = parsed_outer.count.find(tar_name);
    const auto want_tar_hex = parsed_outer.hex.find(tar_name);
    if (cnt == parsed_outer.count.end() || cnt->second != 1 || want_tar_hex == parsed_outer.hex.end())
      return fail(tar_name + " has no valid line in " + std::string(kLinuxSumsName) + "; nothing was changed");
    {
      const auto url = c.urls.find(tar_name);
      std::string why = url == c.urls.end() ? "no download address" : "";
      if (why.empty()) Download(env, url->second, staging / tar_name, env.max_file_bytes, nullptr, &why);
      if (!why.empty()) return fail("could not download " + tar_name + " (" + why + "); nothing was changed");
    }
    {
      std::string sha_err;
      const std::string got_tar_hex = Sha256File(staging / tar_name, &sha_err);
      if (got_tar_hex.empty() || got_tar_hex != want_tar_hex->second)
        return fail("the downloaded " + tar_name + " does not match " + std::string(kLinuxSumsName) +
                    " (a broken download?); nothing was changed");
    }
    swap_src = staging / "unpacked";
    fs::create_directories(swap_src, ec);
    if (ec) return fail("cannot create unpack folder (" + ec.message() + "); nothing was changed");
    std::string tar_err;
    if (!env.extract_tar || !env.extract_tar(staging / tar_name, swap_src, &tar_err))
      return fail("could not unpack " + tar_name + " (" + (tar_err.empty() ? std::string("failed") : tar_err) +
                  "); nothing was changed");
    std::ifstream in_sums(swap_src / kSumsName, std::ios::binary);
    if (!in_sums) return fail("archive is missing " + std::string(kSumsName) + "; nothing was changed");
    sums.assign(std::istreambuf_iterator<char>(in_sums), std::istreambuf_iterator<char>());
    const Sums parsed = ParseSums(sums);
    std::vector<std::string> names;
    if (const std::string err = ValidateManifest(parsed, &names, Platform::kLinux); !err.empty()) return fail(err);
  } else {
    const std::string zip_name = "DOA4-" + c.tag + "-Windows-x64.zip";
    const bool use_zip = c.urls.find(kWindowsSumsName) != c.urls.end() && c.urls.find(zip_name) != c.urls.end();
    if (use_zip) {
      std::string outer_sums;
      {
        const auto url = c.urls.find(kWindowsSumsName);
        std::string why = url == c.urls.end() ? "no download address" : "";
        if (why.empty()) Download(env, url->second, staging / kWindowsSumsName, kMaxSumsBytes, &outer_sums, &why);
        if (!why.empty())
          return fail("could not download " + std::string(kWindowsSumsName) + " (" + why + "); nothing was changed");
      }
      const Sums parsed_outer = ParseSums(outer_sums);
      const auto cnt = parsed_outer.count.find(zip_name);
      const auto want_zip_hex = parsed_outer.hex.find(zip_name);
      if (cnt == parsed_outer.count.end() || cnt->second != 1 || want_zip_hex == parsed_outer.hex.end())
        return fail(zip_name + " has no valid line in " + std::string(kWindowsSumsName) + "; nothing was changed");
      {
        const auto url = c.urls.find(zip_name);
        std::string why = url == c.urls.end() ? "no download address" : "";
        if (why.empty()) Download(env, url->second, staging / zip_name, env.max_file_bytes, nullptr, &why);
        if (!why.empty()) return fail("could not download " + zip_name + " (" + why + "); nothing was changed");
      }
      {
        std::string sha_err;
        const std::string got_zip_hex = Sha256File(staging / zip_name, &sha_err);
        if (got_zip_hex.empty() || got_zip_hex != want_zip_hex->second)
          return fail("the downloaded " + zip_name + " does not match " + std::string(kWindowsSumsName) +
                      " (a broken download?); nothing was changed");
      }
      swap_src = staging / "unpacked";
      fs::create_directories(swap_src, ec);
      if (ec) return fail("cannot create unpack folder (" + ec.message() + "); nothing was changed");
      std::string zip_err;
      if (!env.extract_zip || !env.extract_zip(staging / zip_name, swap_src, &zip_err))
        return fail("could not unpack " + zip_name + " (" + (zip_err.empty() ? std::string("failed") : zip_err) +
                    "); nothing was changed");
      std::error_code sums_ec;
      const fs::path inner_sums_path = swap_src / kSumsName;
      const fs::file_status st = fs::symlink_status(inner_sums_path, sums_ec);
      if (sums_ec || fs::is_symlink(st) || !fs::is_regular_file(st))
        return fail("archive is missing " + std::string(kSumsName) + "; nothing was changed");
      const uintmax_t sums_size = fs::file_size(inner_sums_path, sums_ec);
      if (sums_ec || sums_size > kMaxSumsBytes)
        return fail(std::string(kSumsName) + " in archive is larger than " + SizeText(kMaxSumsBytes) +
                    "; nothing was changed");
      std::ifstream in_sums(inner_sums_path, std::ios::binary);
      if (!in_sums) return fail("archive is missing " + std::string(kSumsName) + "; nothing was changed");
      sums.assign(std::istreambuf_iterator<char>(in_sums), std::istreambuf_iterator<char>());
      const Sums parsed = ParseSums(sums);
      std::vector<std::string> names;
      if (const std::string err = ValidateManifest(parsed, &names, Platform::kWindows); !err.empty()) return fail(err);
    } else {
      // Legacy loose-asset release: download SHA256SUMS.txt first, then every validated .exe/.dll listed in it.
      {
        const auto url = c.urls.find(kSumsName);
        std::string why = url == c.urls.end() ? "no download address" : "";
        if (why.empty()) Download(env, url->second, staging / kSumsName, kMaxSumsBytes, &sums, &why);
        if (!why.empty())
          return fail("could not download " + std::string(kSumsName) + " (" + why + "); nothing was changed");
      }
      const Sums parsed = ParseSums(sums);
      std::vector<std::string> names;
      if (const std::string err = ValidateManifest(parsed, &names, Platform::kWindows); !err.empty()) return fail(err);
      for (const std::string& name : names) {
        const auto url = c.urls.find(name);
        std::string why = url == c.urls.end() ? "no download address" : "";
        if (why.empty()) Download(env, url->second, staging / name, env.max_file_bytes, nullptr, &why);
        if (!why.empty()) return fail("could not download " + name + " (" + why + "); nothing was changed");
      }
    }
  }
  std::string why;
  {
    std::unique_lock<std::timed_mutex> swap(g_swap_mu);  // Shutdown waits for this block (review M-1)
    if (g_cancel.load()) return fail("the game is closing; nothing was changed");
    if (request.may_swap && !request.may_swap())  // review I-1: still offline, no session?
      return fail("online play started during the download; nothing was changed");
    if (g_cancel.load()) return fail("the game is closing; nothing was changed");
    DeleteOldFiles(dir);  // of an earlier update; no swap is half way here (RepairSwap above), so nothing needs them
    why = VerifyAndSwap(dir, swap_src, sums, -1, c.replaces_dev ? ".dev" : ".old", env.platform);
    if (why.empty()) {
      std::lock_guard<std::mutex> lock(g_mu);
      g_installed = c.tag;
      g_offered.clear();
    }
    if (why.empty()) {  // a failure is only a WARN: the game files are already in place
      if (const std::string error = RefreshFolderSums(dir, sums); !error.empty() && request.log)
        request.log("[doa4][UPDATE] WARN: could not refresh " + std::string(kSumsName) + " in the game folder (" + error +
                    "); the files are updated");
    }
  }
  if (IsMissing(dir / kSwapNote)) fs::remove_all(staging, ec);  // the note is there: the next start repairs from it
  if (!why.empty()) {
    r.message = "Update to " + c.tag + " failed: " + why;
    return r;
  }
  r.ok = true;
  r.message = UpdatedText(c.tag, c.replaces_dev);
  return r;
}

Result CheckOnly(const Env& env) {
  Result r;
  if (env.launcher) { r.message = launcher::kUpdatesText; return r; }  // issue #27: nothing asked, found stays kFailed
  if (g_cancel.load()) {
    r.message = "The update check was stopped: the game is closing";
    return r;
  }
  Choice c;
  if (ListAndChoose(env, &c, &r) && c.update) r.message = "Release " + c.tag + " is available";
  return r;
}

bool StartCheckOnly(Env env, std::function<void(const Result&)> done) {
  if (g_cancel.load()) return false;
  try {
    std::thread([env = std::move(env), done = std::move(done)] {
      Result r;
      try {
        r = CheckOnly(env);
      } catch (...) {
        r = Result{};
        r.message = "The update check stopped unexpectedly";
      }
      try {  // R107: nothing reaches the app once Shutdown has begun
        if (done && !g_cancel.load()) done(r);
      } catch (...) {
      }
    }).detach();
  } catch (...) {
    return false;
  }
  return true;
}

// ---- one check at a time ----

bool Start(Request request, CheckFn check) {
  if (g_cancel.load()) return false;
  {
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_busy) return false;
    g_busy = true;
    g_message = "Checking for updates...";
  }
  try {
    std::thread([request = std::move(request), check = std::move(check)] {
      Result r;
      try {  // review M-1: nothing escapes this thread; Busy always clears
        if (request.log) request.log("[doa4][UPDATE] Checking for updates...");
        r = check ? check(request) : CheckAndUpdate(request, GameEnv());
      } catch (...) {
        r = Result{};
        r.message = "The update check stopped unexpectedly";
      }
      {
        std::lock_guard<std::mutex> lock(g_mu);
        g_message = r.message;
      }
      if (!g_cancel.load()) {  // R107: nothing reaches the app (its log, its notice) once Shutdown has begun
        try {
          if (request.log) request.log("[doa4][UPDATE] " + r.message);
        } catch (...) {
        }
        try {  // Task 15: the start-up notice's memory follows the button's answer
          if (request.done) request.done(r);
        } catch (...) {
        }
      }
      std::lock_guard<std::mutex> lock(g_mu);  // last: once Busy is false, the check has logged everything
      g_busy = false;
    }).detach();
  } catch (...) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_busy = false;
    g_message = "The update check could not start";
    return false;
  }
  return true;
}

void Refuse(std::string_view why) {
  std::lock_guard<std::mutex> lock(g_mu);
  if (!g_busy) g_message = std::string(why);
}

bool Busy() {
  std::lock_guard<std::mutex> lock(g_mu);
  return g_busy;
}

bool RestartPending() {
  std::lock_guard<std::mutex> lock(g_mu);
  return !g_installed.empty();
}

bool OfferPending() {
  std::lock_guard<std::mutex> lock(g_mu);
  return !g_offered.empty();
}

std::string Message() {
  std::lock_guard<std::mutex> lock(g_mu);
  return g_message;
}

void Shutdown(uint32_t max_wait_ms) {
  g_cancel.store(true);
  if (g_swap_mu.try_lock_for(std::chrono::milliseconds(max_wait_ms))) g_swap_mu.unlock();
}

bool Cancelling() { return g_cancel.load(); }

void ResetForTest() {
  std::lock_guard<std::mutex> lock(g_mu);
  g_installed.clear();
  g_offered.clear();
  g_message.clear();
  g_old_files = false;
  g_cancel.store(false);
}

}  // namespace doa4::updater

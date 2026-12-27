#include "adb_probe.h"
#include "keymapper/keymap_loader.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace dex_ui {

bool is_valid_serial(const std::string &s) {
    if (s.empty() || s.size() > 128 || s[0] == '-') {
        return false;
    }
    for (unsigned char c : s) {
        bool ok = (c >= '0' && c <= '9') ||
                  (c >= 'a' && c <= 'z') ||
                  (c >= 'A' && c <= 'Z') ||
                  c == '.' || c == '_' || c == '-' || c == ':';
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool is_valid_wifi_addr(const std::string &addr) {
    if (addr.empty() || addr.size() > 64 || addr[0] == '-') {
        return false;
    }
    size_t colon_count = 0;
    size_t colon_pos = std::string::npos;
    for (size_t i = 0; i < addr.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(addr[i]);
        bool ok = (c >= '0' && c <= '9') ||
                  (c >= 'a' && c <= 'z') ||
                  (c >= 'A' && c <= 'Z') ||
                  c == '.' || c == '_' || c == '-' || c == ':';
        if (!ok) {
            return false;
        }
        if (c == ':') {
            ++colon_count;
            colon_pos = i;
        }
    }
    if (colon_count > 1) {
        return false;
    }
    if (colon_count == 1) {
        if (colon_pos == 0 || colon_pos + 1 >= addr.size()) {
            return false;
        }
        unsigned long port = 0;
        for (size_t i = colon_pos + 1; i < addr.size(); ++i) {
            char c = addr[i];
            if (c < '0' || c > '9') {
                return false;
            }
            port = port * 10 + static_cast<unsigned long>(c - '0');
            if (port > 65535) {
                return false;
            }
        }
        if (port == 0) {
            return false;
        }
    }
    return true;
}

bool is_valid_pair_code(const std::string &code) {
    if (code.size() != 6) {
        return false;
    }
    for (char c : code) {
        if (c < '0' || c > '9') {
            return false;
        }
    }
    return true;
}

bool is_wifi_serial(const std::string &serial) {
    if (serial.find(':') != std::string::npos) {
        return true;
    }
    if (serial.find("adb-tls-connect") != std::string::npos) {
        return true;
    }
    if (serial.find("._adb._tcp") != std::string::npos ||
        serial.find("._tcp") != std::string::npos) {
        return true;
    }
    return false;
}

void trim_crlf(std::string &s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) {
        s.pop_back();
    }
}

void trim_ws(std::string &s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    if (start > 0) {
        s.erase(0, start);
    }
    trim_crlf(s);
}

#ifdef _WIN32
static std::wstring utf8_to_wide(const std::string &utf8) {
    if (utf8.empty()) return {};
    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                                   static_cast<int>(utf8.size()), nullptr, 0);
    if (wlen <= 0) return {};
    std::wstring out(static_cast<size_t>(wlen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(),
                        static_cast<int>(utf8.size()), out.data(), wlen);
    return out;
}

static std::wstring quote_win_arg(const std::wstring &arg) {
    if (arg.empty()) {
        return L"\"\"";
    }
    if (arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring out;
    out.push_back(L'"');
    size_t backslashes = 0;
    for (wchar_t ch : arg) {
        if (ch == L'\\') {
            ++backslashes;
        } else if (ch == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            out.push_back(ch);
            backslashes = 0;
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}
#endif

std::string run_adb_argv(const std::vector<std::string> &args,
                         uint32_t timeout_ms,
                         const std::atomic<bool> *cancel) {
    static constexpr size_t kMaxOutputBytes = 65536;
    std::string output;
    const auto start = std::chrono::steady_clock::now();

#ifdef _WIN32
    fs::path adb_path = dex_km::get_exe_dir_path() / L"adb.exe";
    std::error_code ec;
    std::wstring adb_exe = fs::exists(adb_path, ec) ? adb_path.wstring() : L"adb.exe";
    std::wstring cmdline = quote_win_arg(adb_exe);
    for (const auto &a : args) {
        cmdline.push_back(L' ');
        cmdline += quote_win_arg(utf8_to_wide(a));
    }

    SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE hRead = nullptr, hWrite = nullptr;
    if (CreatePipe(&hRead, &hWrite, &sa, 0)) {
        SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdOutput = hWrite;
        si.hStdError = hWrite;
        PROCESS_INFORMATION pi{};
        std::vector<wchar_t> mutable_cmd(cmdline.begin(), cmdline.end());
        mutable_cmd.push_back(L'\0');
        if (CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, TRUE,
                           CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            CloseHandle(hWrite);
            hWrite = nullptr;
            char buf[512];
            for (;;) {
                DWORD avail = 0;
                while (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                    DWORD to_read = std::min<DWORD>(avail, sizeof(buf));
                    DWORD n = 0;
                    if (!ReadFile(hRead, buf, to_read, &n, nullptr) || n == 0) {
                        break;
                    }
                    if (output.size() < kMaxOutputBytes) {
                        size_t take = std::min<size_t>(n, kMaxOutputBytes - output.size());
                        output.append(buf, take);
                    }
                }
                DWORD wait_rc = WaitForSingleObject(pi.hProcess, 25);
                if (wait_rc == WAIT_OBJECT_0) {
                    while (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
                        DWORD to_read = std::min<DWORD>(avail, sizeof(buf));
                        DWORD n = 0;
                        if (!ReadFile(hRead, buf, to_read, &n, nullptr) || n == 0) {
                            break;
                        }
                        if (output.size() < kMaxOutputBytes) {
                            size_t take = std::min<size_t>(n, kMaxOutputBytes - output.size());
                            output.append(buf, take);
                        }
                    }
                    break;
                }
                auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - start).count();
                if (elapsed >= static_cast<long long>(timeout_ms) || (cancel && cancel->load())) {
                    TerminateProcess(pi.hProcess, 1);
                    WaitForSingleObject(pi.hProcess, 200);
                    break;
                }
            }
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        }
        if (hWrite) CloseHandle(hWrite);
        CloseHandle(hRead);
    }
#else
    int pipefd[2] = {-1, -1};
    if (pipe(pipefd) != 0) {
        return output;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return output;
    }
    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            close(devnull);
        }
        std::vector<char *> c_argv;
        c_argv.reserve(args.size() + 2);
        c_argv.push_back(const_cast<char *>("adb"));
        for (const auto &a : args) {
            c_argv.push_back(const_cast<char *>(a.c_str()));
        }
        c_argv.push_back(nullptr);
        execvp("adb", c_argv.data());
        _exit(127);
    }

    close(pipefd[1]);
    int flags = fcntl(pipefd[0], F_GETFL, 0);
    if (flags >= 0) {
        fcntl(pipefd[0], F_SETFL, flags | O_NONBLOCK);
    }

    char buf[512];
    bool timed_out = false;
    bool eof = false;
    while (!eof) {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        if (elapsed >= static_cast<long long>(timeout_ms) || (cancel && cancel->load())) {
            timed_out = true;
            break;
        }
        int remaining = static_cast<int>(std::min<long long>(50, static_cast<long long>(timeout_ms) - elapsed));
        if (remaining < 1) remaining = 1;

        struct pollfd pfd{};
        pfd.fd = pipefd[0];
        pfd.events = POLLIN | POLLHUP;
        int rc = poll(&pfd, 1, remaining);
        if (rc > 0) {
            for (;;) {
                ssize_t n = read(pipefd[0], buf, sizeof(buf));
                if (n > 0) {
                    if (output.size() < kMaxOutputBytes) {
                        size_t take = std::min<size_t>(static_cast<size_t>(n), kMaxOutputBytes - output.size());
                        output.append(buf, take);
                    }
                } else if (n == 0) {
                    eof = true;
                    break;
                } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                } else if (errno == EINTR) {
                    continue;
                } else {
                    eof = true;
                    break;
                }
            }
        } else if (rc < 0 && errno != EINTR) {
            break;
        }
    }

    if (timed_out) {
        kill(pid, SIGKILL);
    }
    close(pipefd[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
#endif
    return output;
}

std::vector<AdbDeviceEntry> probe_adb_devices(
    std::unordered_map<std::string, DevicePropCache> &prop_cache,
    bool recheck_root,
    const std::atomic<bool> *cancel) {
    std::vector<AdbDeviceEntry> list;
    std::string output = run_adb_argv({"devices", "-l"}, 2500, cancel);
    if (cancel && cancel->load()) {
        return list;
    }

    std::unordered_map<std::string, bool> seen;
    std::istringstream iss(output);
    std::string line;
    while (std::getline(iss, line)) {
        if (cancel && cancel->load()) {
            break;
        }
        if (line.empty() || line.rfind("List of", 0) == 0 || line.rfind("*", 0) == 0) {
            continue;
        }
        std::istringstream ls(line);
        std::string serial, state;
        if (!(ls >> serial >> state) || state != "device" || !is_valid_serial(serial)) {
            continue;
        }
        seen[serial] = true;

        std::string model = serial;
        std::string tok;
        while (ls >> tok) {
            if (tok.rfind("model:", 0) == 0) {
                model = tok.substr(6);
                std::replace(model.begin(), model.end(), '_', '-');
                break;
            }
        }

        AdbDeviceEntry entry;
        entry.serial = serial;
        entry.model = model;
        entry.is_wifi = is_wifi_serial(serial);

        auto cit = prop_cache.find(serial);
        if (cit != prop_cache.end() && !recheck_root) {
            entry.android_ver = cit->second.android_ver;
            entry.manufacturer = cit->second.manufacturer;
            entry.sdk_int = cit->second.sdk_int;
            entry.has_root = cit->second.has_root;
        } else {
            std::string props = run_adb_argv(
                {"-s", serial, "shell",
                 "getprop ro.build.version.release; getprop ro.build.version.sdk; getprop ro.product.manufacturer; su -c id 2>/dev/null"},
                2500, cancel);
            std::istringstream piss(props);
            std::string rel, sdk_str, mfg;
            if (std::getline(piss, rel)) {
                trim_crlf(rel);
                entry.android_ver = rel;
            }
            if (std::getline(piss, sdk_str)) {
                trim_crlf(sdk_str);
                entry.sdk_int = std::atoi(sdk_str.c_str());
            }
            if (std::getline(piss, mfg)) {
                trim_crlf(mfg);
                entry.manufacturer = mfg;
            }
            entry.has_root = (props.find("uid=0(") != std::string::npos);
            prop_cache[serial] = DevicePropCache{
                entry.android_ver, entry.manufacturer, entry.sdk_int, entry.has_root
            };
        }

        list.push_back(entry);
    }

    for (auto it = prop_cache.begin(); it != prop_cache.end();) {
        if (seen.find(it->first) == seen.end()) {
            it = prop_cache.erase(it);
        } else {
            ++it;
        }
    }
    return list;
}

std::string parse_foreground_package(const std::string &dumpsys_output) {
    // Matches patterns like:
    //   mCurrentFocus=Window{... u0 com.mobile.legends/com.moba.unityplugin.MobaGameUnityActivity}
    //   topResumedActivity=ActivityRecord{... u0 com.tencent.ig/com.epicgames.ue4.SplashActivity t12}
    std::istringstream iss(dumpsys_output);
    std::string line;
    while (std::getline(iss, line)) {
        size_t pos = line.find(" u0 ");
        if (pos == std::string::npos) {
            pos = line.find(" u10 ");
            if (pos != std::string::npos) pos += 5;
        } else {
            pos += 4;
        }
        if (pos == std::string::npos || pos >= line.size()) continue;
        size_t slash = line.find('/', pos);
        if (slash == std::string::npos || slash <= pos) continue;
        std::string pkg = line.substr(pos, slash - pos);
        trim_ws(pkg);
        if (pkg.find('.') == std::string::npos || pkg.size() > 128) continue;
        bool valid = true;
        for (unsigned char c : pkg) {
            bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '.' || c == '_';
            if (!ok) {
                valid = false;
                break;
            }
        }
        if (valid) {
            return pkg;
        }
    }
    return {};
}

std::string probe_foreground_package(const std::string &serial,
                                     const std::atomic<bool> *cancel) {
    std::vector<std::string> args;
    if (!serial.empty() && is_valid_serial(serial)) {
        args.push_back("-s");
        args.push_back(serial);
    }
    args.push_back("shell");
    args.push_back("dumpsys window displays 2>/dev/null | grep -E 'mCurrentFocus|mFocusedApp' | head -n 4");
    std::string out = run_adb_argv(args, 1500, cancel);
    return parse_foreground_package(out);
}

} // namespace dex_ui

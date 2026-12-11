#pragma once
// Cross-platform helpers: UTF-8 environment variables, UTF-8 path file IO,
// atomic file replacement and console setup. All paths in this codebase are
// UTF-8 strings; on Windows they are converted to wide characters so that
// non-ASCII directories keep working.
#include <string>
#include <vector>
#include <atomic>
#include <cstdio>
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
#else
#include <sys/stat.h>
#endif

namespace platform {

// UTF-8 command line arguments (Windows: from the wide command line).
inline std::vector<std::string> args_utf8(int argc, char** argv) {
#ifdef _WIN32
    int n = 0;
    LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n);
    std::vector<std::string> out;
    if (w) {
        for (int i = 0; i < n; ++i) {
            int m = WideCharToMultiByte(CP_UTF8, 0, w[i], -1, nullptr, 0,
                nullptr, nullptr);
            if (m > 0) {
                std::string s(static_cast<size_t>(m), '\0');
                WideCharToMultiByte(CP_UTF8, 0, w[i], -1, s.data(), m,
                    nullptr, nullptr);
                s.resize(static_cast<size_t>(m - 1));
                out.push_back(s);
            }
        }
        LocalFree(w);
    }
    return out;
#else
    std::vector<std::string> out;
    for (int i = 0; i < argc; ++i) {
        out.push_back(argv[i]);
    }
    return out;
#endif
}

inline std::atomic<bool> stop_flag{false};
inline bool stop_requested() {
    return stop_flag.load();
}
inline void request_stop() {
    stop_flag = true;
}

inline double seconds() {
    return std::chrono::duration<double>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

#ifdef _WIN32

inline std::wstring to_wide(const std::string& utf8) {
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    std::wstring w(static_cast<size_t>(n > 0 ? n : 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, w.data(), n);
    w.resize(n > 0 ? static_cast<size_t>(n - 1) : 0);
    return w;
}

inline std::string env(const char* name, const std::string& fallback = "") {
    wchar_t wname[256];
    if (!MultiByteToWideChar(CP_UTF8, 0, name, -1, wname, 256)) {
        return fallback;
    }
    wchar_t wbuf[4096];
    DWORD n = GetEnvironmentVariableW(wname, wbuf, 4096);
    if (n == 0 || n >= 4096) {
        return fallback;
    }
    int m = WideCharToMultiByte(CP_UTF8, 0, wbuf, static_cast<int>(n),
        nullptr, 0, nullptr, nullptr);
    if (!m) {
        return fallback;
    }
    std::string out(static_cast<size_t>(m), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wbuf, static_cast<int>(n), out.data(), m,
        nullptr, nullptr);
    out.resize(static_cast<size_t>(m));
    return out;
}

inline std::ifstream ifstream_u8(const std::string& path) {
    return std::ifstream(to_wide(path).c_str(), std::ios::binary);
}

inline std::ofstream ofstream_u8(const std::string& path, std::ios::openmode mode) {
    return std::ofstream(to_wide(path).c_str(), mode);
}

inline void make_dir(const std::string& path) {
    CreateDirectoryW(to_wide(path).c_str(), nullptr);
}

inline bool rename_file(const std::string& from, const std::string& to) {
    return _wrename(to_wide(from).c_str(), to_wide(to).c_str()) == 0;
}

inline void remove_file(const std::string& path) {
    _wremove(to_wide(path).c_str());
}

inline void setup_console() {
    SetConsoleOutputCP(CP_UTF8);
}

// True when the process has a console attached (inherited, attached or
// freshly allocated). Windowless background starts have none.
inline bool has_console() {
    return GetConsoleWindow() != nullptr;
}

// Release builds link with /SUBSYSTEM:WINDOWS; attach to the console of the
// launching terminal (cmd / PowerShell) so output still shows up. Fails
// when there is no parent console (autostart, shortcuts).
inline bool attach_parent_console() {
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) {
        return false;
    }
    FILE* out = nullptr;
    FILE* err = nullptr;
    FILE* in = nullptr;
    freopen_s(&out, "CONOUT$", "w", stdout);
    freopen_s(&err, "CONOUT$", "w", stderr);
    freopen_s(&in, "CONIN$", "r", stdin);
    return true;
}

// Allocate a fresh console window: double-clicked CLI runs and the
// --console debug flag.
inline bool alloc_console() {
    if (!AllocConsole()) {
        return false;
    }
    FILE* out = nullptr;
    FILE* err = nullptr;
    FILE* in = nullptr;
    freopen_s(&out, "CONOUT$", "w", stdout);
    freopen_s(&err, "CONOUT$", "w", stderr);
    freopen_s(&in, "CONIN$", "r", stdin);
    return true;
}

#else

#include <unistd.h>

inline std::string env(const char* name, const std::string& fallback = "") {
    const char* v = std::getenv(name);
    return v && *v ? std::string(v) : fallback;
}

inline std::ifstream ifstream_u8(const std::string& path) {
    return std::ifstream(path, std::ios::binary);
}

inline std::ofstream ofstream_u8(const std::string& path, std::ios::openmode mode) {
    return std::ofstream(path, mode);
}

inline void make_dir(const std::string& path) {
    // 0755; the caller tolerates "already exists" failures.
    ::mkdir(path.c_str(), 0755);
}

inline bool rename_file(const std::string& from, const std::string& to) {
    return std::rename(from.c_str(), to.c_str()) == 0;
}

inline void remove_file(const std::string& path) {
    std::remove(path.c_str());
}

inline void setup_console() {
}

inline bool has_console() {
    return true;
}

#endif

// True when `path` exists (file or directory).
inline bool path_exists(const std::string& path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesW(to_wide(path).c_str());
    return attr != INVALID_FILE_ATTRIBUTES;
#else
    struct stat st;
    return ::stat(path.c_str(), &st) == 0;
#endif
}

// Directory of the running executable (UTF-8, no trailing separator);
// empty when unavailable (non-Linux).
inline std::string exe_dir() {
#ifdef _WIN32
    wchar_t wide[32768];
    DWORD n = GetModuleFileNameW(nullptr, wide, 32768);
    if (n == 0 || n >= 32768) {
        return {};
    }
    int m = WideCharToMultiByte(CP_UTF8, 0, wide, static_cast<int>(n),
        nullptr, 0, nullptr, nullptr);
    if (m <= 0) {
        return {};
    }
    std::string utf8(static_cast<size_t>(m), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, static_cast<int>(n), utf8.data(), m,
        nullptr, nullptr);
    auto back = utf8.rfind('\\');
    auto fwd = utf8.rfind('/');
    auto cut = back;
    if (fwd != std::string::npos && (cut == std::string::npos || fwd > cut)) {
        cut = fwd;
    }
    return cut == std::string::npos ? std::string() : utf8.substr(0, cut);
#else
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n <= 0) {
        return {};
    }
    buf[n] = '\0';
    std::string utf8(buf);
    auto cut = utf8.rfind('/');
    return cut == std::string::npos ? std::string() : utf8.substr(0, cut);
#endif
}

// Resolve a relative resource path for the installed layout: background
// starts run with an arbitrary working directory (e.g. System32), so a
// missing path is retried against the executable's own directory. Existing
// and absolute paths pass through untouched.
inline std::string locate(const std::string& path) {
    if (path.empty() || path_exists(path)) {
        return path;
    }
    std::string base = exe_dir();
    if (base.empty()) {
        return path;
    }
    std::string beside = base + "/" + path;
    if (path_exists(beside)) {
        return beside;
    }
    return path;
}

inline std::string read_file(const std::string& path) {
    std::ifstream in = ifstream_u8(path);
    if (!in) {
        throw std::runtime_error("cannot read " + path);
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

inline bool try_read_file(const std::string& path, std::string& out) {
    std::ifstream in = ifstream_u8(path);
    if (!in) {
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

// Write to "<path>.tmp" then atomically rename over the destination.
inline void write_file_atomic(const std::string& path, const std::string& data) {
    std::string tmp = path + ".tmp";
    {
        std::ofstream out = ofstream_u8(tmp, std::ios::binary | std::ios::trunc);
        if (!out) {
            return;
        }
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
    }
    if (!rename_file(tmp, path)) {
        remove_file(tmp);
    }
}

// Windowless background mode: route the C++ streams to a log file. Uses
// rdbuf redirection rather than freopen: a GUI-subsystem process without a
// console has inert CRT file handles and writing to a reopened stream
// fast-fails inside the CRT. std::cerr (unit-buffered) and std::endl
// flush through, so the log survives a hard process kill.
inline void redirect_stdio_to_file(const std::string& path) {
    static std::ofstream log = ofstream_u8(path, std::ios::app);
    if (!log) {
        return;
    }
    std::cout.rdbuf(log.rdbuf());
    std::cerr.rdbuf(log.rdbuf());
}

} // namespace platform

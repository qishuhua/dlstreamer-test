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

#else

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

#endif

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

} // namespace platform

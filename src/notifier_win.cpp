// feishu::sign / feishu::post — Windows implementation over WinHTTP + BCrypt.
#include "feishu.hpp"
#include "base64.hpp"
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <nlohmann/json.hpp>
#include <ctime>
#include <stdexcept>
#include <string>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")

namespace feishu {

std::string sign(const std::string& timestamp, const std::string& secret) {
    auto key = timestamp + "\n" + secret;
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::vector<BYTE> digest(32);
    NTSTATUS st = BCryptOpenAlgorithmProvider(&alg, L"SHA256", nullptr,
        BCRYPT_ALG_HANDLE_HMAC_FLAG);
    if (st != 0) {
        throw std::runtime_error("BCryptOpenAlgorithmProvider failed");
    }
    std::vector<BYTE> key_bytes(key.begin(), key.end());
    st = BCryptCreateHash(alg, &hash, nullptr, 0, key_bytes.data(),
        static_cast<ULONG>(key_bytes.size()), 0);
    if (st != 0) {
        BCryptCloseAlgorithmProvider(alg, 0);
        throw std::runtime_error("BCryptCreateHash failed");
    }
    st = BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0);
    BCryptDestroyHash(hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (st != 0) {
        throw std::runtime_error("BCryptFinishHash failed");
    }
    std::string raw(digest.begin(), digest.end());
    std::string out;
    util::base64_encode(raw, out);
    return out;
}

bool post(const std::string& url, const std::string& secret,
    const std::string& text) {
    nlohmann::json j = {{"msg_type", "text"}, {"content", {{"text", text}}}};
    if (!secret.empty()) {
        auto ts = std::to_string(std::time(nullptr));
        j["timestamp"] = ts;
        j["sign"] = sign(ts, secret);
    }
    auto body = j.dump();
    wchar_t wurl[2048];
    int n = MultiByteToWideChar(CP_UTF8, 0, url.c_str(), -1, wurl, 2048);
    if (!n) {
        return false;
    }
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = static_cast<DWORD>(-1);
    parts.dwUrlPathLength = static_cast<DWORD>(-1);
    parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(wurl, static_cast<DWORD>(n), 0, &parts)) {
        return false;
    }
    std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
    HINTERNET session = WinHttpOpen(L"face-alert",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        return false;
    }
    bool ok = false;
    std::string response;
    HINTERNET connect = nullptr;
    HINTERNET request = nullptr;
    do {
        connect = WinHttpConnect(session, host.c_str(),
            INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (!connect) {
            break;
        }
        request = WinHttpOpenRequest(connect, L"POST", path.c_str(), nullptr,
            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
            WINHTTP_FLAG_SECURE);
        if (!request) {
            break;
        }
        DWORD timeout = 7000;
        WinHttpSetOption(request, WINHTTP_OPTION_CONNECT_TIMEOUT, &timeout,
            sizeof(timeout));
        WinHttpSetOption(request, WINHTTP_OPTION_SEND_TIMEOUT, &timeout,
            sizeof(timeout));
        WinHttpSetOption(request, WINHTTP_OPTION_RECEIVE_TIMEOUT, &timeout,
            sizeof(timeout));
        const wchar_t* heads = L"Content-Type: application/json\r\n";
        if (!WinHttpSendRequest(request, heads,
            static_cast<DWORD>(wcslen(heads)), reinterpret_cast<LPVOID>(
            body.data()), static_cast<DWORD>(body.size()),
            static_cast<DWORD>(body.size()), 0)) {
            break;
        }
        if (!WinHttpReceiveResponse(request, nullptr)) {
            break;
        }
        DWORD status = 0;
        DWORD size = sizeof(status);
        WinHttpQueryHeaders(request,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
            WINHTTP_NO_HEADER_INDEX);
        if (status < 200 || status >= 300) {
            break;
        }
        char buffer[4096];
        DWORD read = 0;
        for (;;) {
            if (!WinHttpReadData(request, buffer, sizeof(buffer), &read) ||
                !read) {
                break;
            }
            if (response.size() + read <= 65536) {
                response.append(buffer, read);
            }
        }
        auto result = nlohmann::json::parse(response, nullptr, false);
        if (!result.is_object()) {
            break;
        }
        auto code = result.value("code",
            result.value("StatusCode", nlohmann::json(nullptr)));
        ok = code == 0 || code == "0";
    } while (false);
    if (request) {
        WinHttpCloseHandle(request);
    }
    if (connect) {
        WinHttpCloseHandle(connect);
    }
    WinHttpCloseHandle(session);
    return ok;
}

} // namespace feishu

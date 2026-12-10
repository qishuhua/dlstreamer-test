// feishu::sign / feishu::post — POSIX implementation over libcurl + OpenSSL.
#include "feishu.hpp"
#include <curl/curl.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <nlohmann/json.hpp>
#include <ctime>
#include <stdexcept>
#include <string>

namespace feishu {

std::string sign(const std::string& timestamp, const std::string& secret) {
    auto key = timestamp + "\n" + secret;
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned char encoded[2 * EVP_MAX_MD_SIZE];
    unsigned len = 0;
    if (!HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()),
        reinterpret_cast<const unsigned char*>(""), 0, digest, &len)) {
        throw std::runtime_error("HMAC failed");
    }
    int n = EVP_EncodeBlock(encoded, digest, len);
    return std::string(reinterpret_cast<char*>(encoded), n);
}

static size_t receive(char* ptr, size_t size, size_t n, void* data) {
    auto& s = *static_cast<std::string*>(data);
    const size_t bytes = size * n;
    if (s.size() + bytes > 65536) {
        return 0;
    }
    s.append(ptr, bytes);
    return bytes;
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
    CURL* curl = curl_easy_init();
    if (!curl) {
        return false;
    }
    auto* headers = curl_slist_append(nullptr, "Content-Type: application/json");
    std::string response;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE,
        static_cast<long>(body.size()));
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 3000L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, 7000L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    auto rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    if (rc != CURLE_OK || status < 200 || status >= 300) {
        return false;
    }
    auto result = nlohmann::json::parse(response, nullptr, false);
    if (!result.is_object()) {
        return false;
    }
    auto code = result.value("code",
        result.value("StatusCode", nlohmann::json(nullptr)));
    return code == 0 || code == "0";
}

} // namespace feishu

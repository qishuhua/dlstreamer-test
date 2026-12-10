#pragma once
// Settings persisted in <data_dir>/settings.db (table: config(k,v)) plus the
// monitor time window derived from them.
#include <nlohmann/json.hpp>
#include <sqlite3.h>
#include <ctime>
#include <string>

namespace settings {

inline nlohmann::json read(const std::string& data_dir) {
    nlohmann::json out = nlohmann::json::object();
    sqlite3* db = nullptr;
    auto path = data_dir + "/settings.db";
    if (sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        if (db) {
            sqlite3_close(db);
        }
        return out;
    }
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(db, "SELECT k,v FROM config", -1, &st, nullptr) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            auto* k = sqlite3_column_text(st, 0);
            auto* v = sqlite3_column_text(st, 1);
            if (k && v) {
                out[reinterpret_cast<const char*>(k)] = reinterpret_cast<const char*>(v);
            }
        }
        sqlite3_finalize(st);
    }
    sqlite3_close(db);
    return out;
}

inline int hhmm_to_minutes(const std::string& t) {
    if (t.size() != 5 || t[2] != ':') {
        return -1;
    }
    for (size_t i = 0; i < t.size(); ++i) {
        if (i != 2 && (t[i] < '0' || t[i] > '9')) {
            return -1;
        }
    }
    int h = std::stoi(t.substr(0, 2));
    int m = std::stoi(t.substr(3, 2));
    if (h > 23 || m > 59) {
        return -1;
    }
    return h * 60 + m;
}

// monitor_start/monitor_end are "HH:MM"; empty values mean always-on.
// A start later than end crosses midnight.
inline bool window_open(const nlohmann::json& cfg) {
    int s = hhmm_to_minutes(cfg.value("monitor_start", std::string()));
    int e = hhmm_to_minutes(cfg.value("monitor_end", std::string()));
    if (s < 0 || e < 0 || s == e) {
        return true;
    }
    std::time_t now = std::time(nullptr);
    std::tm lt{};
#ifdef _WIN32
    localtime_s(&lt, &now);
#else
    localtime_r(&now, &lt);
#endif
    int cur = lt.tm_hour * 60 + lt.tm_min;
    if (s < e) {
        return cur >= s && cur < e;
    }
    return cur >= s || cur < e;
}

} // namespace settings

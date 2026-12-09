#pragma once
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>
#include <string>

namespace face {
using Json = nlohmann::json;
struct Detection {
    double confidence;
};
inline std::vector<Detection> parse(const Json& j, double threshold) {
    std::vector<Detection> out;
    if (!j.is_object()) {
        throw std::runtime_error("invalid frame metadata");
    }
    auto visit = [&](auto&& self, const Json& frame) -> void {
        if (!frame.is_object()) {
            return;
        }
        if (frame.contains("streams") && frame["streams"].is_array()) {
            for (const auto& stream : frame["streams"]) {
                self(self, stream);
            }
        }
        if (!frame.contains("objects") || !frame["objects"].is_array()) {
            return;
        }
        for (const auto& o : frame["objects"]) {
            if (!o.is_object()) {
                continue;
            }
            const auto& d = o.contains("detection") && o["detection"].is_object() ? o["detection"] : o;
            const auto label = d.value("label", o.value("label", std::string("")));
            if (!label.empty() && label != "face") {
                continue;
            }
            if (d.contains("label_id") && d["label_id"].is_number_integer() && d["label_id"] == 0) {
                continue;
            }
            if (!d.contains("confidence") || !d["confidence"].is_number()) {
                continue;
            }
            const double score = d["confidence"].get<double>();
            if (std::isfinite(score) && score >= threshold && score <= 1) {
                out.push_back({score});
            }
        }
    };
    visit(visit, j);
    return out;
}
struct Event {
    unsigned count;
    double confidence;
};
class Presence {
    unsigned confirm_;
    unsigned streak_=0;
    double absence_;
    double cooldown_;
    bool active_=false;
    bool alerted_=false;
    std::optional<double> absent_;
    std::optional<double> last_alert_;
public:
    Presence(unsigned confirm, double absence, double cooldown)
        : confirm_(confirm), absence_(absence), cooldown_(cooldown) {}
    void disconnect() {
        streak_=0;
        absent_.reset();
    }
    std::optional<Event> update(const std::vector<Detection>& faces, double now) {
        if (faces.empty()) {
            streak_=0;
            if (active_) {
                if (!absent_) {
                    absent_=now;
                }
                if (now-*absent_ >= absence_) {
                    active_=false;
                    alerted_=false;
                    absent_.reset();
                }
            }
            return {};
        }
        absent_.reset();
        if (streak_<confirm_) {
            ++streak_;
        }
        if (!active_ && streak_>=confirm_) {
            active_=true;
            alerted_=false;
        }
        if (!active_ || alerted_ || (last_alert_ && now-*last_alert_<cooldown_)) {
            return {};
        }
        alerted_=true;
        last_alert_=now;
        double best=0;
        for (const auto& f : faces) {
            best=std::max(best,f.confidence);
        }
        return Event{static_cast<unsigned>(faces.size()),best};
    }
};
}

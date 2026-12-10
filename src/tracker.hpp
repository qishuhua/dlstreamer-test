#pragma once
// Minimal IoU tracker: keeps a stable id per face across frames so the
// annotation layer can label detections consistently.
#include <opencv2/opencv.hpp>
#include <algorithm>
#include <map>
#include <vector>

namespace app {

class Tracker {
    struct Track {
        int id;
        cv::Rect box;
        int lost;
    };

    std::vector<Track> tracks_;
    int next_ = 1;

    static double iou(const cv::Rect& a, const cv::Rect& b) {
        auto inter = (a & b).area();
        auto uni = a.area() + b.area() - inter;
        return uni > 0 ? static_cast<double>(inter) / uni : 0;
    }

public:
    std::map<int, cv::Rect> update(const std::vector<cv::Rect>& dets) {
        std::map<int, bool> used;
        for (auto& t : tracks_) {
            double best = 0.25;
            int best_j = -1;
            for (size_t j = 0; j < dets.size(); ++j) {
                if (used.count(static_cast<int>(j))) {
                    continue;
                }
                double v = iou(t.box, dets[j]);
                if (v > best) {
                    best = v;
                    best_j = static_cast<int>(j);
                }
            }
            if (best_j >= 0) {
                t.box = dets[static_cast<size_t>(best_j)];
                t.lost = 0;
                used[best_j] = true;
            } else if (++t.lost > 15) {
                t.id = -t.id;  // mark for removal
            }
        }
        tracks_.erase(std::remove_if(tracks_.begin(), tracks_.end(),
            [](const Track& t) { return t.id < 0; }), tracks_.end());

        std::map<int, cv::Rect> out;
        for (size_t j = 0; j < dets.size(); ++j) {
            if (used.count(static_cast<int>(j))) {
                continue;
            }
            tracks_.push_back({next_, dets[j], 0});
            out[next_] = dets[j];
            ++next_;
        }
        for (auto& t : tracks_) {
            out[t.id] = t.box;
        }
        return out;
    }
};

} // namespace app

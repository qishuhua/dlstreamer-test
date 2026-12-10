#pragma once
// Draws tracking boxes and recognized person names onto a frame copy.
#include <opencv2/opencv.hpp>
#include <map>
#include <string>
#include <vector>

namespace app {

inline cv::Mat annotate(
    const cv::Mat& frame,
    const std::map<int, cv::Rect>& faces,
    const std::map<std::string, std::vector<cv::Rect>>& people) {
    cv::Mat out = frame.clone();
    for (const auto& [id, box] : faces) {
        cv::rectangle(out, box, {0, 180, 255}, 2);
        cv::putText(out, "face " + std::to_string(id),
            {box.x, std::max(14, box.y - 4)},
            cv::FONT_HERSHEY_SIMPLEX, 0.45, {0, 180, 255}, 1);
    }
    for (const auto& [id, rects] : people) {
        for (const auto& box : rects) {
            cv::rectangle(out, box, {0, 220, 0}, 2);
            cv::putText(out, id, {box.x, std::max(14, box.y - 4)},
                cv::FONT_HERSHEY_SIMPLEX, 0.5, {0, 220, 0}, 2);
        }
    }
    return out;
}

} // namespace app

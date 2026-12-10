#pragma once
// Continuously grabs frames from an OpenCV capture and exposes only the
// newest one. The processing loop consumes fresh frames at its own pace;
// frames it cannot keep up with are dropped, which keeps latency bounded.
#include <opencv2/opencv.hpp>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace app {

class LatestFrame {
public:
    // Returns 1 when a fresh frame was swapped into `frame`, 0 on timeout
    // (retry later), -1 when the grabber hit end-of-stream with no frame.
    int wait(cv::Mat& frame, unsigned timeout_ms) {
        std::unique_lock<std::mutex> lock(mutex_);
        fresh_cv_.wait_for(lock, std::chrono::milliseconds(timeout_ms),
            [&] { return fresh_ || eof_; });
        if (eof_ && !fresh_) {
            return -1;
        }
        if (!fresh_) {
            return 0;
        }
        cv::swap(frame, latest_);
        fresh_ = false;
        return 1;
    }

    bool eof() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return eof_;
    }

    // Grab loop; runs until `running` turns false or the capture reports EOF.
    void grab_loop(cv::VideoCapture& cap, const std::atomic<bool>& running) {
        try {
            cv::Mat grabbed;
            while (running) {
                if (!cap.read(grabbed) || grabbed.empty()) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    eof_ = true;
                    fresh_cv_.notify_all();
                    return;
                }
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    cv::swap(latest_, grabbed);
                    fresh_ = true;
                }
                fresh_cv_.notify_all();
            }
        } catch (...) {
            std::lock_guard<std::mutex> lock(mutex_);
            eof_ = true;
            fresh_cv_.notify_all();
        }
    }

private:
    cv::Mat latest_;
    mutable std::mutex mutex_;
    std::condition_variable fresh_cv_;
    bool fresh_ = false;
    bool eof_ = false;
};

} // namespace app

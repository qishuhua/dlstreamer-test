#include "notifier.hpp"
#include "feishu.hpp"
#include <iostream>
#include <utility>

// Platform-free queue/retry logic; the actual HTTP POST lives in
// feishu::post (notifier_win.cpp / notifier_posix.cpp).
Notifier::Notifier(std::string url, std::string secret)
    : url_(std::move(url)), secret_(std::move(secret)) {
    if (!url_.empty()) {
        if (url_.rfind("https://", 0) != 0) {
            throw std::runtime_error("Webhook must use HTTPS");
        }
        worker_ = std::thread(&Notifier::run, this);
    }
}

Notifier::~Notifier() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        queue_.clear();
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void Notifier::submit(std::string text) {
    if (url_.empty()) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (queue_.size() >= 32) {
            std::cerr << "alert queue full; dropping event\n";
            return;
        }
        queue_.push_back(std::move(text));
    }
    cv_.notify_one();
}

void Notifier::run() {
    for (;;) {
        std::string text;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [&] { return stopping_ || !queue_.empty(); });
            if (stopping_) {
                return;
            }
            text = std::move(queue_.front());
            queue_.pop_front();
        }
        for (int i = 0; i < 3; ++i) {
            bool ok = false;
            try {
                ok = feishu::post(url_, secret_, text);
            } catch (const std::exception&) {
            }
            if (ok) {
                std::cerr << "Feishu alert sent\n";
                break;
            }
            std::cerr << "Feishu send failed, attempt " << i + 1 << "\n";
            if (i < 2) {
                std::unique_lock<std::mutex> lock(mutex_);
                if (cv_.wait_for(lock, std::chrono::seconds(1 << i),
                    [&] { return stopping_; })) {
                    return;
                }
            }
        }
    }
}

bool Notifier::send(const std::string& text) {
    return feishu::post(url_, secret_, text);
}

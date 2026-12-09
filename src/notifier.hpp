#pragma once
#include <string>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <deque>

class Notifier {
    std::string url_, secret_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<std::string> queue_;
    bool stopping_=false;
    std::thread worker_;
    void run();
    bool send(const std::string& text);
public:
    Notifier(std::string url, std::string secret);
    ~Notifier();
    void submit(std::string text);
};

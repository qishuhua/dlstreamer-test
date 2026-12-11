#pragma once
// The inference worker: RTSP capture with a latest-frame grabber thread,
// face detection / tracking / re-identification, alert policy and the MJPEG
// feed consumed by the web layer.
#include "annotate.hpp"
#include "capture.hpp"
#include "core.hpp"
#include "gallery.hpp"
#include "identity.hpp"
#include "infer.hpp"
#include "notifier.hpp"
#include "platform.hpp"
#include "settings.hpp"
#include "tracker.hpp"
#include <atomic>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <thread>

namespace worker {

// Latest annotated JPEG shared with the web layer's MJPEG stream.
struct JpegFeed {
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<unsigned char> jpeg;
    uint64_t seq = 0;

    void set(const std::vector<unsigned char>& bytes) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            jpeg = bytes;
            ++seq;
        }
        cv.notify_all();
    }

    // Blocks until a frame newer than `last` exists (or timeout); copies it
    // into `out` and returns the newest sequence number.
    uint64_t wait_newer(uint64_t last, std::vector<unsigned char>& out,
        unsigned timeout_ms) {
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait_for(lock, std::chrono::milliseconds(timeout_ms),
            [&] { return seq != last; });
        out = jpeg;
        return seq;
    }
};

struct Config {
    std::string uri;
    std::string camera_id;
    std::string name;
    app::InferConfig infer;
    std::string gallery;
    double absence = 3;
    double cooldown = 600;
    unsigned confirm = 2;
    double similarity = 0.65;
    double margin = 0.05;

    // Settings table wins over environment defaults.
    static Config load(const std::string& data_dir) {
        auto cfg = settings::read(data_dir);
        auto pick = [&cfg](const char* key, const char* env_name,
            const char* fallback) -> std::string {
            auto it = cfg.find(key);
            if (it != cfg.end() && it->is_string() &&
                !it->get<std::string>().empty()) {
                return it->get<std::string>();
            }
            return platform::env(env_name, fallback);
        };
        auto num = [&cfg](const char* key, const char* env_name,
            const char* fallback, double low, double high) -> double {
            auto it = cfg.find(key);
            std::string s = it != cfg.end() && it->is_string() &&
                    !it->get<std::string>().empty()
                ? it->get<std::string>()
                : platform::env(env_name, fallback);
            size_t n = 0;
            double v = std::stod(s, &n);
            if (n != s.size() || !std::isfinite(v) || v < low || v > high) {
                throw std::runtime_error(std::string("invalid ") + key);
            }
            return v;
        };
        Config c;
        c.uri = pick("rtsp_url", "RTSP_URL", "");
        c.camera_id = pick("camera_id", "CAMERA_ID", "camera-01");
        c.name = pick("camera_name", "CAMERA_NAME", "camera");
        c.infer.device = platform::env("INFERENCE_DEVICE", "GPU");
        c.infer.detect_model = platform::env("FACE_MODEL_PATH",
            platform::locate("models/face-detection-retail-0004.xml"));
        c.infer.reid_model = platform::env("FACE_REID_MODEL_PATH",
            platform::locate("models/face-reidentification-retail-0095.xml"));
        c.infer.threshold = num("detection_threshold", "DETECTION_THRESHOLD",
            "0.60", 0, 1);
        c.absence = num("rearm_absence", "REARM_ABSENCE_SECONDS", "3", 0, 3600);
        c.cooldown = num("alert_cooldown", "ALERT_COOLDOWN_SECONDS", "600", 0, 86400);
        c.confirm = static_cast<unsigned>(num("face_confirm_frames",
            "FACE_CONFIRM_FRAMES", "2", 1, 1000));
        c.gallery = data_dir + "/gallery.db";
        c.similarity = num("match_threshold", "MATCH_THRESHOLD", "0.65", 0, 1);
        c.margin = num("match_margin", "MATCH_MARGIN", "0.05", 0, 1);
        return c;
    }
};

inline std::string preview_path(const Config& c) {
    auto dir = c.gallery;
    auto p = dir.rfind('/');
    if (p == std::string::npos) {
        p = dir.rfind('\\');
    }
    auto base = p == std::string::npos ? std::string() : dir.substr(0, p);
    return base.empty() ? "preview.jpg" : base + "/preview.jpg";
}

// Supervises the worker thread: starts it while enabled and inside the
// monitor window, stops it otherwise. The generation counter lets the
// running thread observe "stop" without being joined.
class Controller {
public:
    Controller(std::string data_dir, JpegFeed& feed)
        : data_dir_(std::move(data_dir)), feed_(feed) {}

    ~Controller() {
        stop();
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;

    bool running() const {
        return running_;
    }

    void start() {
        if (running_) {
            return;
        }
        int my = ++gen_;
        if (thread_.joinable()) {
            thread_.detach();
        }
        running_ = true;
        thread_ = std::thread([this, my] { loop(my); });
    }

    void stop() {
        ++gen_;
    }

private:
    void loop(int my_gen) {
        try {
            double delay = 3;
            double last_preview = 0;
            std::map<std::string, face::Presence> states;
            while (running_ && !platform::stop_requested() && gen_.load() == my_gen) {
                auto cfg = settings::read(data_dir_);
                bool want = cfg.value("enabled", "0") == "1" &&
                    settings::window_open(cfg);
                if (!want) {
                    if (running_) {
                        std::cerr << "outside monitor window or disabled; "
                            << "pausing worker\n";
                    }
                    std::this_thread::sleep_for(std::chrono::seconds(2));
                    continue;
                }
                Config c;
                std::unique_ptr<app::Infer> infer;
                std::unique_ptr<Notifier> notifier;
                std::unique_ptr<identity::Database> db;
                std::unique_ptr<app::Tracker> tracker;
                try {
                    c = Config::load(data_dir_);
                    if (c.uri.empty()) {
                        std::cerr << "RTSP URL not configured\n";
                        std::this_thread::sleep_for(std::chrono::seconds(5));
                        continue;
                    }
                    infer = std::make_unique<app::Infer>(c.infer);
                    db = std::make_unique<identity::Database>(c.gallery);
                    notifier = std::make_unique<Notifier>(
                        cfg.value("webhook", ""), cfg.value("secret", ""));
                    tracker = std::make_unique<app::Tracker>();
                } catch (const std::exception& e) {
                    std::cerr << "worker init failed: " << e.what() << "\n";
                    std::this_thread::sleep_for(std::chrono::seconds(5));
                    continue;
                }

                auto started = platform::seconds();
                cv::VideoCapture cap(c.uri, cv::CAP_FFMPEG);
                if (!cap.isOpened()) {
                    std::cerr << "cannot open RTSP stream\n";
                } else {
                    std::cerr << "stream connected\n";
                    auto gallery = db->load();
                    app::LatestFrame latest;
                    std::thread grabber([&] {
                        latest.grab_loop(cap, running_);
                    });
                    try {
                        stream_loop(my_gen, c, *infer, *tracker, gallery,
                            states, *notifier, latest, feed_,
                            preview_path(c), last_preview);
                    } catch (const std::exception& e) {
                        std::cerr << "stream loop error: " << e.what() << "\n";
                    }
                    if (grabber.joinable()) {
                        grabber.join();
                    }
                    for (auto& state : states) {
                        state.second.disconnect();
                    }
                }
                if (!running_ || gen_.load() != my_gen ||
                    platform::stop_requested()) {
                    return;
                }
                if (platform::seconds() - started > 60) {
                    delay = 3;
                }
                std::cerr << "reconnecting in " << delay << " seconds\n";
                auto until = platform::seconds() + delay;
                while (running_ && gen_.load() == my_gen &&
                    !platform::stop_requested() &&
                    platform::seconds() < until) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                delay = std::min(delay * 2, 30.0);
            }
        } catch (const std::exception& e) {
            std::cerr << "worker thread error: " << e.what() << "\n";
        } catch (...) {
            std::cerr << "worker thread unknown error\n";
        }
    }

    // Processes the newest frames: detect -> match -> alert policy ->
    // annotate -> JPEG -> feed + periodic preview snapshot.
    void stream_loop(int my_gen, const Config& c, app::Infer& infer,
        app::Tracker& tracker, const identity::Gallery& gallery,
        std::map<std::string, face::Presence>& states, Notifier& notifier,
        app::LatestFrame& latest, JpegFeed& feed,
        const std::string& preview_file, double& last_preview) {
        cv::Mat frame;
        for (;;) {
            if (!running_ || gen_.load() != my_gen ||
                platform::stop_requested()) {
                return;
            }
            int got = latest.wait(frame, 20);
            if (got < 0) {
                std::cerr << "frame read failed\n";
                return;
            }
            if (got == 0) {
                continue;  // no new frame; stale frames are dropped by design
            }
            try {
                auto faces = infer.detect(frame);
                std::vector<cv::Rect> rects;
                rects.reserve(faces.size());
                for (auto& f : faces) {
                    rects.push_back(f.box);
                }
                auto boxes = tracker.update(rects);
                std::map<std::string, std::vector<cv::Rect>> matched_boxes;
                std::map<std::string, std::vector<face::Detection>> matched;
                for (auto& f : faces) {
                    auto m = identity::match(gallery,
                        infer.embed(frame, f.box), c.similarity, c.margin);
                    if (m) {
                        matched[m->id].push_back({m->score});
                        matched_boxes[m->id].push_back(f.box);
                    }
                }
                fire_alerts(gallery, states, matched, c, notifier);
                auto annotated = app::annotate(frame, boxes, matched_boxes);
                std::vector<unsigned char> jpeg;
                if (cv::imencode(".jpg", annotated, jpeg,
                    {cv::IMWRITE_JPEG_QUALITY, 85})) {
                    feed.set(jpeg);
                    auto now = platform::seconds();
                    if (now - last_preview >= 1.0) {
                        last_preview = now;
                        platform::write_file_atomic(preview_file,
                            std::string(jpeg.begin(), jpeg.end()));
                    }
                }
            } catch (const std::exception& e) {
                std::cerr << "frame error: " << e.what() << "\n";
            }
        }
    }

    static void fire_alerts(const identity::Gallery& gallery,
        std::map<std::string, face::Presence>& states,
        const std::map<std::string, std::vector<face::Detection>>& matched,
        const Config& c, Notifier& notifier) {
        for (const auto& person : gallery) {
            const auto& id = person.first;
            auto it = states.try_emplace(id, c.confirm, c.absence, c.cooldown).first;
            std::vector<face::Detection> empty;
            const auto& hits = matched.count(id) ? matched.at(id) : empty;
            if (auto event = it->second.update(hits, platform::seconds())) {
                auto now = std::time(nullptr);
                std::ostringstream msg;
                msg << "【下班提醒】" << person.second.name
                    << " 还在工位吗？请尽快下班休息！\n检测时间："
                    << std::put_time(std::localtime(&now), "%Y-%m-%d %H:%M:%S");
                std::cout << msg.str() << std::endl;
                notifier.submit(msg.str());
            }
        }
    }

    std::string data_dir_;
    JpegFeed& feed_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<int> gen_{0};
};

} // namespace worker

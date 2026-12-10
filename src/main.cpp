// face-alert service entry point: management web UI plus the inference
// worker, all in one process. Portable across Windows / Linux / macOS.
#include "annotate.hpp"
#include "base64.hpp"
#include "core.hpp"
#include "gallery.hpp"
#include "identity.hpp"
#include "infer.hpp"
#include "notifier.hpp"
#include "platform.hpp"
#include "tracker.hpp"
#include "web_service.hpp"
#include "worker.hpp"
#include <csignal>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

bool enroll_frame(app::Infer& infer, identity::Database& db,
    const std::string& id, const std::string& name, const cv::Mat& frame) {
    auto faces = infer.detect(frame);
    if (faces.size() != 1) {
        std::cerr << "Enrollment requires exactly one detected face "
            << "with a valid embedding\n";
        return false;
    }
    db.add(id, name, infer.embed(frame, faces.front().box));
    std::cout << "Enrolled " << id << std::endl;
    return true;
}

int run_cli(const std::vector<std::string>& args) {
    const std::string& command = args.at(1);
    std::string data_dir = platform::env("FACE_DATA_DIR", "data");
    auto cfg = worker::Config::load(data_dir);
    identity::Database db(cfg.gallery);

    if (command == "--list") {
        for (const auto& p : db.load()) {
            std::cout << p.first << "\t" << p.second.name << "\t"
                << p.second.templates.size() << "\n";
        }
        return 0;
    }
    if (command == "--remove") {
        if (args.size() != 3) {
            throw std::runtime_error("usage: --remove PERSON_ID");
        }
        db.remove(args.at(2));
        return 0;
    }
    if (command == "--enroll") {
        if (args.size() != 5) {
            throw std::runtime_error("usage: --enroll PERSON_ID NAME IMAGE");
        }
        auto frame = cv::imread(args.at(4), cv::IMREAD_COLOR);
        if (frame.empty()) {
            throw std::runtime_error("cannot read image file");
        }
        app::Infer infer{cfg.infer};
        return enroll_frame(infer, db, args.at(2), args.at(3), frame) ? 0 : 1;
    }
    throw std::runtime_error(
        "usage: --enroll PERSON_ID NAME IMAGE | --list | --remove PERSON_ID");
}

int run_service() {
    std::string data_dir = platform::env("FACE_DATA_DIR", "data");
    if (!data_dir.empty() && data_dir.back() != '/' && data_dir.back() != '\\') {
        data_dir += '/';
    }
    platform::make_dir(data_dir);

    worker::JpegFeed feed;
    worker::Controller worker_ctl(data_dir, feed);

    web::Options opt;
    opt.data_dir = data_dir;
    opt.web_dir = platform::env("FACE_WEB_DIR", "web");
    opt.host = platform::env("WEB_HOST", "0.0.0.0");
    opt.port = std::stoi(platform::env("WEB_PORT", "8080"));
    opt.wait_jpeg = [&feed](uint64_t last,
        std::vector<unsigned char>& out, unsigned timeout_ms) {
        return feed.wait_newer(last, out, timeout_ms);
    };

    web::WorkerControl hooks;
    hooks.running = [&] { return worker_ctl.running(); };
    hooks.start = [&] { worker_ctl.start(); };
    hooks.stop = [&] { worker_ctl.stop(); };
    hooks.enroll = [&data_dir](const std::string& id,
        const std::string& name, const std::string& bytes) {
        auto cfg = worker::Config::load(data_dir);
        identity::Database db(cfg.gallery);
        app::Infer infer{cfg.infer};
        std::vector<unsigned char> buf(bytes.begin(), bytes.end());
        auto frame = cv::imdecode(buf, cv::IMREAD_COLOR);
        if (!enroll_frame(infer, db, id, name, frame)) {
            throw std::runtime_error(
                "Enrollment requires exactly one detected face "
                "with a valid embedding");
        }
    };

    std::cerr << "management service starting on port " << opt.port << "\n";
    return web::serve(opt, hooks);
}

} // namespace

int main(int argc, char** argv) {
    platform::setup_console();
    auto args = platform::args_utf8(argc, argv);
    try {
        if (args.size() > 1) {
            return run_cli(args);
        }
        return run_service();
    } catch (const std::exception& e) {
        std::cerr << "fatal: " << e.what() << "\n";
        return 2;
    }
}

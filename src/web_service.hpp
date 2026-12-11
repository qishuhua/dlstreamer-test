#pragma once
#include <functional>
#include <string>
namespace web {
struct WorkerControl {
    std::function<bool()> running;      // inference worker alive
    std::function<void()> start;        // (re)start worker from current settings
    std::function<void()> stop;         // stop worker
    // run enrollment on raw image bytes (JPEG/PNG); throws std::runtime_error
    // with a user-facing message on failure. Bytes are passed in memory so no
    // temp file crosses the Windows ANSI/UTF-8 path boundary.
    std::function<void(const std::string& id,const std::string& name,const std::string& image_bytes)> enroll;
};
struct Options {
    std::string data_dir="data";        // settings.db / gallery.db / preview.jpg
    std::string web_dir="web";          // static assets; exe-relative when installed
    std::string host="0.0.0.0";
    int port=8080;
    std::string worker_binary;          // Linux: path to face-worker (spawn control)
    bool inline_enroll=false;           // Windows: enroll through the in-process Infer
    // Blocks until a frame newer than last_seq exists (or timeout_ms), copies
    // the annotated JPEG into out and returns the newest seq. Drives the live
    // MJPEG stream; unset on platforms without an in-process worker.
    std::function<uint64_t(uint64_t last_seq,std::vector<unsigned char>& out,unsigned timeout_ms)> wait_jpeg;
};
// Blocking; installs SIGINT/SIGTERM handlers that stop the server.
int serve(Options opt,WorkerControl hooks);
}

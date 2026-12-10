#pragma once
// Face detection and re-identification on OpenVINO. Inputs are BGR cv::Mat
// frames; preprocessing (resize + HWC->CHW + u8->f32) is done in OpenCV.
#include "core.hpp"
#include "identity.hpp"
#include <opencv2/opencv.hpp>
#include <openvino/openvino.hpp>
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace app {

struct InferConfig {
    std::string device = "CPU";
    std::string detect_model;
    std::string reid_model;
    double threshold = 0.6;
};

struct Face {
    cv::Rect box;
    double confidence;
};

inline cv::Rect clamp_rect(const cv::Rect& r, const cv::Mat& frame) {
    cv::Rect c = r & cv::Rect(0, 0, frame.cols, frame.rows);
    return c.width > 4 && c.height > 4 ? c : cv::Rect();
}

class Infer {
public:
    explicit Infer(const InferConfig& cfg) : threshold_(cfg.threshold) {
        std::string device = cfg.device;
        try {
            compile(cfg, device);
        } catch (const std::exception& e) {
            if (device == "CPU") {
                throw;
            }
            std::cerr << "device " << device << " unavailable ("
                      << e.what() << "), falling back to CPU\n";
            compile(cfg, "CPU");
        }
        det_ = det_model_.create_infer_request();
        reid_ = reid_model_.create_infer_request();
    }

    // SSD-style detection output [1,1,N,7] -> boxes in frame coordinates.
    std::vector<Face> detect(const cv::Mat& frame) {
        cv::Mat input;
        cv::resize(frame, input, cv::Size(300, 300), 0, 0, cv::INTER_LINEAR);
        std::vector<float> storage;
        det_.set_input_tensor(blob(input, storage));
        det_.infer();
        auto out = det_.get_output_tensor();
        auto shape = out.get_shape();
        const float* d = out.data<float>();
        std::vector<Face> faces;
        size_t rows = shape.size() == 4 ? shape[1] * shape[2] : 0;
        for (size_t i = 0; i < rows; ++i) {
            const float* e = d + i * 7;
            float conf = e[2];
            if (conf < threshold_) {
                continue;
            }
            cv::Rect box(
                static_cast<int>(e[3] * frame.cols),
                static_cast<int>(e[4] * frame.rows),
                static_cast<int>((e[5] - e[3]) * frame.cols),
                static_cast<int>((e[6] - e[4]) * frame.rows));
            box = clamp_rect(box, frame);
            if (!box.empty()) {
                faces.push_back({box, conf});
            }
        }
        return faces;
    }

    // 256-dim L2-normalized embedding for the face inside `box`.
    identity::Vector embed(const cv::Mat& frame, const cv::Rect& box) {
        cv::Mat crop = frame(box).clone();
        cv::resize(crop, crop, cv::Size(128, 128), 0, 0, cv::INTER_LINEAR);
        std::vector<float> storage;
        reid_.set_input_tensor(blob(crop, storage));
        reid_.infer();
        auto out = reid_.get_output_tensor();
        const float* d = out.data<float>();
        size_t n = out.get_size();
        identity::Vector v{};
        for (size_t i = 0; i < identity::dimension && i < n; ++i) {
            v[i] = d[i];
        }
        return identity::normalized(face::Json(v));
    }

private:
    void compile(const InferConfig& cfg, const std::string& device) {
        det_model_ = core_.compile_model(core_.read_model(cfg.detect_model), device);
        reid_model_ = core_.compile_model(core_.read_model(cfg.reid_model), device);
    }

    // BGR interleaved u8 Mat -> BGR planar f32 tensor (NCHW).
    static ov::Tensor blob(const cv::Mat& bgr, std::vector<float>& storage) {
        cv::Mat tmp;
        bgr.convertTo(tmp, CV_32F);
        const int h = tmp.rows;
        const int w = tmp.cols;
        storage.assign(static_cast<size_t>(3) * h * w, 0.f);
        for (int y = 0; y < h; ++y) {
            const float* row = tmp.ptr<float>(y);
            for (int x = 0; x < w; ++x) {
                const float* px = row + x * 3;
                storage[static_cast<size_t>(0) * h * w + y * w + x] = px[0];
                storage[static_cast<size_t>(1) * h * w + y * w + x] = px[1];
                storage[static_cast<size_t>(2) * h * w + y * w + x] = px[2];
            }
        }
        return ov::Tensor(ov::element::f32, {1, 3, static_cast<size_t>(h),
            static_cast<size_t>(w)}, storage.data());
    }

    ov::Core core_;
    ov::CompiledModel det_model_;
    ov::CompiledModel reid_model_;
    ov::InferRequest det_;
    ov::InferRequest reid_;
    double threshold_;
};

} // namespace app

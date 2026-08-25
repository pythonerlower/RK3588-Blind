#include "video/rga_preprocess.h"

#include <opencv2/core.hpp>

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>

namespace {

constexpr int32_t kSourceWidth = 640;
constexpr int32_t kSourceHeight = 480;
constexpr int32_t kModelSize = 640;
constexpr int32_t kNv12Rows = kSourceHeight * 3 / 2;
constexpr int32_t kIterations = 8;
constexpr uint8_t kNeutralYuv = 128U;
constexpr uint8_t kPaddingValue = 114U;
constexpr double kMaxBackendDifference = 3.0;

bool CheckPadding(const cv::Mat &rgb)
{
    if (rgb.type() != CV_8UC3 || rgb.rows != kModelSize || rgb.cols != kModelSize) {
        return false;
    }
    const cv::Vec3b expected(kPaddingValue, kPaddingValue, kPaddingValue);
    return rgb.at<cv::Vec3b>(0, 0) == expected &&
           rgb.at<cv::Vec3b>(kModelSize - 1, kModelSize - 1) == expected;
}

}  // namespace

int main()
{
    // 中性 NV12 能稳定验证格式转换，避免真实画面变化干扰 OpenCV/RGA 对比。
    cv::Mat nv12(kNv12Rows, kSourceWidth, CV_8UC1, cv::Scalar(kNeutralYuv));
    cv::Mat opencv_output;
    rk3588_blind::LetterboxTransform opencv_transform;
    std::string error;
    if (!rk3588_blind::PreprocessFrame(
            nv12, kModelSize, kModelSize, rk3588_blind::PreprocessBackend::kOpenCv,
            &opencv_output, &opencv_transform, &error)) {
        std::cerr << "[FAIL] OpenCV 基准预处理失败: " << error << std::endl;
        return 1;
    }

    for (int32_t iteration = 0; iteration < kIterations; ++iteration) {
        cv::Mat rga_output;
        rk3588_blind::LetterboxTransform rga_transform;
        error.clear();
        if (!rk3588_blind::PreprocessFrame(
                nv12, kModelSize, kModelSize, rk3588_blind::PreprocessBackend::kRga,
                &rga_output, &rga_transform, &error)) {
            std::cerr << "[FAIL] RGA 预处理失败: iteration=" << iteration
                      << ", detail=" << error << std::endl;
            return 1;
        }
        if (!CheckPadding(rga_output) || rga_transform.pad_top != 80 ||
            rga_transform.pad_bottom != 80 || rga_transform.pad_left != 0 ||
            rga_transform.pad_right != 0) {
            std::cerr << "[FAIL] RGA letterbox padding/元数据错误: iteration="
                      << iteration << std::endl;
            return 1;
        }
        cv::Mat difference;
        cv::absdiff(opencv_output, rga_output, difference);
        double max_difference = 0.0;
        cv::minMaxLoc(difference.reshape(1), nullptr, &max_difference);
        if (!std::isfinite(max_difference) || max_difference > kMaxBackendDifference) {
            std::cerr << "[FAIL] OpenCV/RGA 输出差异过大: iteration=" << iteration
                      << ", max_difference=" << max_difference << std::endl;
            return 1;
        }
    }

    std::cout << "[PASS] RGA NV12->RGB letterbox smoke: iterations="
              << kIterations << std::endl;
    return 0;
}

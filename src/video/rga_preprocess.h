#ifndef RK3588_BLIND_VIDEO_RGA_PREPROCESS_H
#define RK3588_BLIND_VIDEO_RGA_PREPROCESS_H

#include <opencv2/core.hpp>

#include <cstdint>
#include <string>

#include "video/letterbox.h"

namespace rk3588_blind {

enum class PreprocessBackend : uint8_t {
    kOpenCv = 0,
    kRga = 1,
};

const char *PreprocessBackendName(PreprocessBackend backend);
bool ParsePreprocessBackend(const std::string &value, PreprocessBackend *backend);

/*
 * 输入可为连续 CV_8UC3 BGR，或高为图像高度 3/2 的连续 CV_8UC1 NV12。
 * 输出统一为模型使用的 RGB letterbox 图像。
 *
 * RGA 路径使用同步提交：函数返回时硬件已经完成写入，调用方可立即把 output
 * 交给 RKNN。对象不保存帧级状态，可由不同线程并发调用；同一 cv::Mat 不得并发写。
 */
bool PreprocessFrame(const cv::Mat &bgr, int32_t model_width, int32_t model_height,
                     PreprocessBackend backend, cv::Mat *output,
                     LetterboxTransform *transform, std::string *error);

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_VIDEO_RGA_PREPROCESS_H

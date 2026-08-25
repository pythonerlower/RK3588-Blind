#include "video/rga_preprocess.h"

#include <opencv2/imgproc.hpp>
#include <rga/im2d.hpp>

#include <sstream>
#include <limits>

namespace rk3588_blind {

namespace {

constexpr uint8_t kLetterboxFill = 114U;
constexpr int32_t kRgbChannels = 3;

class ScopedRgaHandle {
public:
    explicit ScopedRgaHandle(rga_buffer_handle_t handle) : handle_(handle) {}
    ~ScopedRgaHandle()
    {
        if (handle_ != 0U) {
            releasebuffer_handle(handle_);
        }
    }
    ScopedRgaHandle(const ScopedRgaHandle &) = delete;
    ScopedRgaHandle &operator=(const ScopedRgaHandle &) = delete;
    rga_buffer_handle_t Get() const { return handle_; }

private:
    rga_buffer_handle_t handle_ = 0U;
};

bool IsNv12(const cv::Mat &input)
{
    return input.type() == CV_8UC1 && input.rows > 0 && input.rows % 3 == 0;
}

int32_t SourceHeight(const cv::Mat &input)
{
    return IsNv12(input) ? input.rows * 2 / 3 : input.rows;
}

bool ValidateInput(const cv::Mat &input, cv::Mat *output,
                   LetterboxTransform *transform, std::string *error)
{
    if (output == nullptr || transform == nullptr) {
        if (error != nullptr) {
            *error = "预处理输出参数为空";
        }
        return false;
    }
    if (input.empty() || (input.type() != CV_8UC3 && !IsNv12(input)) ||
        !input.isContinuous()) {
        if (error != nullptr) {
            *error = "预处理仅接受连续 CV_8UC3 BGR 或 CV_8UC1 NV12 图像";
        }
        return false;
    }
    return true;
}

bool OpenCvLetterbox(const cv::Mat &input, const LetterboxTransform &transform,
                     cv::Mat *output, std::string *error)
{
    cv::Mat resized_bgr;
    try {
        cv::Mat bgr;
        if (IsNv12(input)) {
            cv::cvtColor(input, bgr, cv::COLOR_YUV2BGR_NV12);
        } else {
            bgr = input;
        }
        cv::resize(bgr, resized_bgr,
                   cv::Size(transform.resized_width, transform.resized_height),
                   0.0, 0.0, cv::INTER_LINEAR);
        cv::Mat resized_rgb;
        cv::cvtColor(resized_bgr, resized_rgb, cv::COLOR_BGR2RGB);
        output->create(transform.dst_height, transform.dst_width, CV_8UC3);
        output->setTo(cv::Scalar(kLetterboxFill, kLetterboxFill, kLetterboxFill));
        resized_rgb.copyTo((*output)(cv::Rect(transform.pad_left, transform.pad_top,
                                               transform.resized_width,
                                               transform.resized_height)));
    } catch (const cv::Exception &exception) {
        if (error != nullptr) {
            *error = std::string("OpenCV letterbox 失败: ") + exception.what();
        }
        return false;
    }
    return true;
}

bool RgaLetterbox(const cv::Mat &input, const LetterboxTransform &transform,
                  cv::Mat *output, std::string *error)
{
    output->create(transform.dst_height, transform.dst_width, CV_8UC3);
    if (!output->isContinuous()) {
        if (error != nullptr) {
            *error = "RGA 输出缓冲不是连续内存";
        }
        return false;
    }
    // 官方 immakeBorder 要求四个边宽都 >= 2，而常见横屏 letterbox 的左右边为 0。
    // 因此只用 CPU 做线性常量填充，RGA 直接缩放并转换到目标 ROI；这也避免
    // RK3588 某些 BSP 上 RGA2 fill 对 DMA32 内存的额外限制。
    output->setTo(cv::Scalar(kLetterboxFill, kLetterboxFill, kLetterboxFill));
    const size_t source_bytes = input.total() * input.elemSize();
    const size_t destination_bytes = output->total() * output->elemSize();
    if (source_bytes > static_cast<size_t>(std::numeric_limits<int>::max()) ||
        destination_bytes > static_cast<size_t>(std::numeric_limits<int>::max())) {
        if (error != nullptr) {
            *error = "RGA 虚拟地址缓冲大小超过接口 int 上限";
        }
        return false;
    }

    // 复用 Rockchip resize_rect_demo 与 Aerial 的官方生命周期：
    // import 完整缓冲 → wrap handle → imcheck/improcess → 所有路径 release。
    ScopedRgaHandle source_handle(importbuffer_virtualaddr(
        const_cast<uint8_t *>(input.ptr<uint8_t>()), static_cast<int>(source_bytes)));
    ScopedRgaHandle destination_handle(importbuffer_virtualaddr(
        output->ptr<uint8_t>(), static_cast<int>(destination_bytes)));
    if (source_handle.Get() == 0U || destination_handle.Get() == 0U) {
        if (error != nullptr) {
            *error = std::string("RGA importbuffer_virtualaddr 失败: ") +
                     imStrError_t(IM_STATUS_FAILED);
        }
        return false;
    }

    const int32_t source_height = SourceHeight(input);
    const int32_t source_format = IsNv12(input) ? RK_FORMAT_YCbCr_420_SP
                                                 : RK_FORMAT_BGR_888;
    rga_buffer_t source = wrapbuffer_handle_t(
        source_handle.Get(), input.cols, source_height,
        input.cols, source_height, source_format);
    rga_buffer_t destination = wrapbuffer_handle_t(
        destination_handle.Get(), output->cols, output->rows,
        output->cols, output->rows, RK_FORMAT_RGB_888);
    const rga_buffer_t empty_buffer{};
    const im_rect empty_rect{};
    const im_rect destination_rect{transform.pad_left, transform.pad_top,
                                   transform.resized_width, transform.resized_height};
    IM_STATUS status = imcheck_t(source, destination, empty_buffer,
                                 empty_rect, destination_rect, empty_rect, 0);
    if (status != IM_STATUS_SUCCESS && status != IM_STATUS_NOERROR) {
        if (error != nullptr) {
            std::ostringstream stream;
            stream << "RGA 参数/硬件能力检查失败: status=" << status
                   << ", detail=" << imStrError(status);
            *error = stream.str();
        }
        return false;
    }
    status = improcess(source, destination, empty_buffer,
                       empty_rect, destination_rect, empty_rect, IM_SYNC);
    if (status != IM_STATUS_SUCCESS) {
        if (error != nullptr) {
            std::ostringstream stream;
            stream << "RGA resize/颜色转换/ROI 写入失败: status=" << status
                   << ", detail=" << imStrError(status);
            *error = stream.str();
        }
        return false;
    }

    if (output->channels() != kRgbChannels) {
        if (error != nullptr) {
            *error = "RGA 输出通道数异常";
        }
        return false;
    }
    return true;
}

}  // namespace

const char *PreprocessBackendName(PreprocessBackend backend)
{
    switch (backend) {
    case PreprocessBackend::kOpenCv:
        return "opencv";
    case PreprocessBackend::kRga:
        return "rga";
    }
    return "unknown";
}

bool ParsePreprocessBackend(const std::string &value, PreprocessBackend *backend)
{
    if (backend == nullptr) {
        return false;
    }
    if (value == "opencv") {
        *backend = PreprocessBackend::kOpenCv;
        return true;
    }
    if (value == "rga") {
        *backend = PreprocessBackend::kRga;
        return true;
    }
    return false;
}

bool PreprocessFrame(const cv::Mat &bgr, int32_t model_width, int32_t model_height,
                     PreprocessBackend backend, cv::Mat *output,
                     LetterboxTransform *transform, std::string *error)
{
    if (!ValidateInput(bgr, output, transform, error)) {
        return false;
    }
    if (!CalculateLetterbox(bgr.cols, SourceHeight(bgr), model_width, model_height,
                            transform, error)) {
        return false;
    }

    try {
        switch (backend) {
        case PreprocessBackend::kOpenCv:
            return OpenCvLetterbox(bgr, *transform, output, error);
        case PreprocessBackend::kRga:
            return RgaLetterbox(bgr, *transform, output, error);
        }
    } catch (const cv::Exception &exception) {
        if (error != nullptr) {
            *error = std::string("预处理缓冲操作失败: ") + exception.what();
        }
        return false;
    } catch (const std::exception &exception) {
        if (error != nullptr) {
            *error = std::string("预处理异常: ") + exception.what();
        }
        return false;
    }

    if (error != nullptr) {
        *error = "未知预处理后端";
    }
    return false;
}

}  // namespace rk3588_blind

#include "runtime/rknn_io_buffer.h"

#include <rga/im2d.hpp>

#include <cstring>
#include <limits>
#include <sstream>

namespace rk3588_blind {
namespace {

constexpr int32_t kRgbChannels = 3;
constexpr int32_t kNv12HeightNumerator = 3;
constexpr int32_t kNv12HeightDenominator = 2;
constexpr uint8_t kLetterboxFill = 114U;

class ScopedRgaHandle {
public:
    explicit ScopedRgaHandle(rga_buffer_handle_t handle) : handle_(handle) {}
    ~ScopedRgaHandle()
    {
        if (handle_ != 0U) releasebuffer_handle(handle_);
    }
    ScopedRgaHandle(const ScopedRgaHandle &) = delete;
    ScopedRgaHandle &operator=(const ScopedRgaHandle &) = delete;
    rga_buffer_handle_t Get() const { return handle_; }

private:
    rga_buffer_handle_t handle_ = 0U;
};

bool IsRgaSuccess(IM_STATUS status)
{
    return status == IM_STATUS_SUCCESS || status == IM_STATUS_NOERROR;
}

}  // namespace

RknnInputBuffer::~RknnInputBuffer()
{
    Reset();
}

bool RknnInputBuffer::Init(rknn_context context,
                           const rknn_tensor_attr &input_attr,
                           std::string *error)
{
    Reset();
    if (context == 0 || input_attr.n_dims != 4U || input_attr.n_elems == 0U) {
        if (error != nullptr) *error = "RKNN 输入 context 或 tensor 属性非法";
        return false;
    }

    uint32_t height = 0U;
    uint32_t width = 0U;
    uint32_t channels = 0U;
    if (input_attr.fmt == RKNN_TENSOR_NHWC) {
        height = input_attr.dims[1];
        width = input_attr.dims[2];
        channels = input_attr.dims[3];
    } else if (input_attr.fmt == RKNN_TENSOR_NCHW) {
        channels = input_attr.dims[1];
        height = input_attr.dims[2];
        width = input_attr.dims[3];
    } else {
        if (error != nullptr) *error = "RKNN 输入 tensor layout 不受支持";
        return false;
    }
    if (width == 0U || height == 0U || channels != static_cast<uint32_t>(kRgbChannels)) {
        if (error != nullptr) {
            std::ostringstream stream;
            stream << "RKNN 输入 shape 非 RGB 图像: width=" << width
                   << ", height=" << height << ", channels=" << channels;
            *error = stream.str();
        }
        return false;
    }

    bound_attr_ = input_attr;
    // 官方 zero-copy 示例要求外部图像按 UINT8/NHWC 提交，由 Runtime 融合量化转换。
    bound_attr_.type = RKNN_TENSOR_UINT8;
    bound_attr_.fmt = RKNN_TENSOR_NHWC;
    bound_attr_.pass_through = 0U;
    bound_attr_.h_stride = height;

    const uint32_t allocation_size = bound_attr_.size_with_stride != 0U
                                         ? bound_attr_.size_with_stride
                                         : bound_attr_.size;
    if (allocation_size == 0U) {
        if (error != nullptr) *error = "RKNN 输入 tensor buffer 大小为 0";
        return false;
    }
    rknn_tensor_mem *memory = rknn_create_mem(context, allocation_size);
    if (memory == nullptr || memory->fd < 0 || memory->virt_addr == nullptr ||
        memory->size < allocation_size) {
        if (memory != nullptr) rknn_destroy_mem(context, memory);
        if (error != nullptr) *error = "rknn_create_mem 未返回可用的 DMA buffer";
        return false;
    }
    // 输入内存会跨帧复用；padding 只需初始化一次，后续 RGA 始终只覆盖 ROI。
    // 初始化发生在任何设备访问之前，避免每帧 COLOR_FILL 在旧 BSP 上无法调度。
    std::memset(memory->virt_addr, kLetterboxFill, memory->size);
    const int ret = rknn_set_io_mem(context, memory, &bound_attr_);
    if (ret != RKNN_SUCC) {
        rknn_destroy_mem(context, memory);
        if (error != nullptr) {
            std::ostringstream stream;
            stream << "rknn_set_io_mem 绑定输入失败: ret=" << ret;
            *error = stream.str();
        }
        return false;
    }

    rga_buffer_handle_t destination_handle = importbuffer_fd(
        memory->fd, static_cast<int>(memory->size));
    if (destination_handle == 0U) {
        rknn_destroy_mem(context, memory);
        if (error != nullptr) {
            *error = "RGA import RKNN DMA 失败";
        }
        return false;
    }

    context_ = context;
    memory_ = memory;
    destination_handle_ = destination_handle;
    model_width_ = width;
    model_height_ = height;
    width_stride_ = bound_attr_.w_stride == 0U ? width : bound_attr_.w_stride;
    return true;
}

void RknnInputBuffer::Reset()
{
    if (destination_handle_ != 0U) {
        releasebuffer_handle(destination_handle_);
        destination_handle_ = 0U;
    }
    if (memory_ != nullptr) {
        if (context_ != 0) rknn_destroy_mem(context_, memory_);
        memory_ = nullptr;
    }
    context_ = 0;
    bound_attr_ = rknn_tensor_attr{};
    model_width_ = 0U;
    model_height_ = 0U;
    width_stride_ = 0U;
}

bool RknnInputBuffer::WriteNv12(const uint8_t *source, size_t source_bytes,
                                int32_t source_width, int32_t source_height,
                                const LetterboxTransform &transform,
                                std::string *error)
{
    if (memory_ == nullptr || source == nullptr || source_width <= 0 || source_height <= 0) {
        if (error != nullptr) *error = "zero-copy 输入 buffer 或 NV12 源无效";
        return false;
    }
    if ((source_width & 1) != 0 || (source_height & 1) != 0) {
        if (error != nullptr) *error = "NV12 宽高必须为偶数";
        return false;
    }
    const uint64_t expected_bytes = static_cast<uint64_t>(source_width) *
                                    static_cast<uint64_t>(source_height) *
                                    kNv12HeightNumerator / kNv12HeightDenominator;
    if (expected_bytes != source_bytes || source_bytes > static_cast<size_t>(std::numeric_limits<int>::max())) {
        if (error != nullptr) {
            std::ostringstream stream;
            stream << "NV12 buffer 大小不匹配: expected=" << expected_bytes
                   << ", actual=" << source_bytes;
            *error = stream.str();
        }
        return false;
    }
    if (transform.dst_width != static_cast<int32_t>(model_width_) ||
        transform.dst_height != static_cast<int32_t>(model_height_) ||
        transform.resized_width <= 0 || transform.resized_height <= 0) {
        if (error != nullptr) *error = "letterbox 参数与 RKNN 输入 shape 不一致";
        return false;
    }

    ScopedRgaHandle source_handle(importbuffer_virtualaddr(
        const_cast<uint8_t *>(source), static_cast<int>(source_bytes)));
    if (source_handle.Get() == 0U) {
        if (error != nullptr) *error = "RGA import NV12 虚拟地址失败";
        return false;
    }

    rga_buffer_t source_buffer = wrapbuffer_handle_t(
        source_handle.Get(), source_width, source_height,
        source_width, source_height, RK_FORMAT_YCbCr_420_SP);
    if (destination_handle_ == 0U) {
        if (error != nullptr) *error = "RGA 持久 handle 未初始化";
        return false;
    }
    rga_buffer_t destination_buffer = wrapbuffer_handle_t(
        destination_handle_, static_cast<int>(model_width_), static_cast<int>(model_height_),
        static_cast<int>(width_stride_), static_cast<int>(model_height_),
        RK_FORMAT_RGB_888);
    const rga_buffer_t empty_buffer{};
    const im_rect empty_rect{};
    const im_rect destination_rect{transform.pad_left, transform.pad_top,
                                   transform.resized_width, transform.resized_height};
    IM_STATUS status = imcheck_t(source_buffer, destination_buffer, empty_buffer,
                                 empty_rect, destination_rect, empty_rect, 0);
    if (!IsRgaSuccess(status)) {
        if (error != nullptr) {
            std::ostringstream stream;
            stream << "RGA zero-copy 参数检查失败: status=" << status
                   << ", detail=" << imStrError(status);
            *error = stream.str();
        }
        return false;
    }
    status = improcess(source_buffer, destination_buffer, empty_buffer,
                       empty_rect, destination_rect, empty_rect, IM_SYNC);
    if (!IsRgaSuccess(status)) {
        if (error != nullptr) {
            std::ostringstream stream;
            stream << "RGA 写入 RKNN DMA buffer 失败: status=" << status
                   << ", detail=" << imStrError(status);
            *error = stream.str();
        }
        return false;
    }
    return true;
}

}  // namespace rk3588_blind

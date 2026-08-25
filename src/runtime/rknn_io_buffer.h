#ifndef RK3588_BLIND_RUNTIME_RKNN_IO_BUFFER_H
#define RK3588_BLIND_RUNTIME_RKNN_IO_BUFFER_H

#include <cstddef>
#include <cstdint>
#include <string>

#include <rga/im2d.hpp>
#include "rknn_api.h"
#include "video/letterbox.h"

namespace rk3588_blind {

/*
 * 每个实例只绑定一个 RKNN context，并且只能由该 context 的 worker 线程访问。
 * 调用方必须在销毁 context 之前调用 Reset()；类本身不拥有 context。
 */
class RknnInputBuffer {
public:
    RknnInputBuffer() = default;
    ~RknnInputBuffer();

    RknnInputBuffer(const RknnInputBuffer &) = delete;
    RknnInputBuffer &operator=(const RknnInputBuffer &) = delete;

    bool Init(rknn_context context, const rknn_tensor_attr &input_attr,
              std::string *error);
    void Reset();

    /*
     * 将一帧连续 NV12 直接写入 RKNN 持久输入内存。
     * RGA 使用同步提交，成功返回后 NPU 才允许读取该 buffer。
     */
    bool WriteNv12(const uint8_t *source, size_t source_bytes,
                   int32_t source_width, int32_t source_height,
                   const LetterboxTransform &transform, std::string *error);

    bool IsReady() const { return memory_ != nullptr; }
    uint32_t Capacity() const { return memory_ == nullptr ? 0U : memory_->size; }
    uint32_t WidthStride() const { return width_stride_; }

private:
    rknn_context context_ = 0;
    rknn_tensor_mem *memory_ = nullptr;
    rga_buffer_handle_t destination_handle_ = 0U;
    rknn_tensor_attr bound_attr_{};
    uint32_t model_width_ = 0U;
    uint32_t model_height_ = 0U;
    uint32_t width_stride_ = 0U;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_RUNTIME_RKNN_IO_BUFFER_H

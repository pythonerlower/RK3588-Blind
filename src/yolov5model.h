#ifndef RK3588_BLIND_YOLOV5MODEL_H
#define RK3588_BLIND_YOLOV5MODEL_H

#include <cstdint>
#include <string>
#include <vector>

#include "rknn_api.h"
#include "runtime/io_mode.h"
#include "runtime/rknn_io_buffer.h"
#include "video/letterbox.h"

class Yolov5Model {
public:
    Yolov5Model() = default;
    ~Yolov5Model();

    Yolov5Model(const Yolov5Model &) = delete;
    Yolov5Model &operator=(const Yolov5Model &) = delete;

    /* 每个实例拥有一个 context；只允许所属 worker 线程调用推理接口。 */
    bool InitWithCoreId(const std::string &model_path, int32_t core_id,
                        rk3588_blind::RknnIoMode io_mode,
                        bool collect_performance = false);
    void Release();

    bool InferenceCopy(const void *input_data, size_t input_size,
                       std::vector<std::vector<int8_t>> *outputs);
    bool PrepareZeroCopyInput(const uint8_t *nv12_data, size_t nv12_size,
                              int32_t source_width, int32_t source_height,
                              const rk3588_blind::LetterboxTransform &transform,
                              std::string *error);
    bool InferencePrepared(std::vector<std::vector<int8_t>> *outputs);

    /*
     * 仅在 collect_performance=true 初始化且至少成功推理一次后调用。
     * RKNN 返回的字符串由 Runtime 持有，本接口立即复制，避免 context 释放后悬空。
     */
    bool QueryPerformance(std::string *detail, int64_t *run_duration_us,
                          std::string *error) const;

    int32_t GetInputWidth() const { return width_; }
    int32_t GetInputHeight() const { return height_; }
    int32_t GetInputChannel() const { return channel_; }
    int32_t GetCoreId() const { return core_id_; }
    bool IsCoreMaskBound() const { return core_mask_bound_; }
    const std::vector<rknn_tensor_attr> &GetOutputAtts() const { return output_atts_; }

private:
    bool QueryTensorAttributes();
    bool RunAndCollectOutputs(std::vector<std::vector<int8_t>> *outputs);

    rknn_context context_ = 0;
    int32_t core_id_ = -1;
    int32_t channel_ = 0;
    int32_t width_ = 0;
    int32_t height_ = 0;
    bool core_mask_bound_ = false;
    bool collect_performance_ = false;
    rknn_input_output_num io_num_{};
    std::vector<rknn_tensor_attr> input_atts_;
    std::vector<rknn_tensor_attr> output_atts_;
    rk3588_blind::RknnIoMode io_mode_ = rk3588_blind::RknnIoMode::kCopy;
    rk3588_blind::RknnInputBuffer input_buffer_;
};

#endif  // RK3588_BLIND_YOLOV5MODEL_H

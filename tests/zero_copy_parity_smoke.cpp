#include "runtime/io_mode.h"
#include "video/rga_preprocess.h"
#include "yolov5model.h"

#include <opencv2/core.hpp>

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr int32_t kSourceWidth = 640;
constexpr int32_t kSourceHeight = 480;
constexpr int32_t kNv12Rows = kSourceHeight * 3 / 2;
constexpr uint8_t kNeutralUv = 128U;

void MakeDeterministicNv12(cv::Mat *nv12)
{
    nv12->create(kNv12Rows, kSourceWidth, CV_8UC1);
    for (int32_t row = 0; row < kSourceHeight; ++row) {
        uint8_t *line = nv12->ptr<uint8_t>(row);
        for (int32_t column = 0; column < kSourceWidth; ++column) {
            line[column] = static_cast<uint8_t>(32 + (row + column) % 160);
        }
    }
    for (int32_t row = kSourceHeight; row < kNv12Rows; ++row) {
        std::fill(nv12->ptr<uint8_t>(row),
                  nv12->ptr<uint8_t>(row) + kSourceWidth, kNeutralUv);
    }
}

bool SameTensorContract(const std::vector<rknn_tensor_attr> &left,
                        const std::vector<rknn_tensor_attr> &right)
{
    if (left.size() != right.size()) return false;
    for (size_t index = 0U; index < left.size(); ++index) {
        if (left[index].n_dims != right[index].n_dims ||
            left[index].n_elems != right[index].n_elems ||
            left[index].size != right[index].size ||
            left[index].type != right[index].type ||
            left[index].fmt != right[index].fmt) {
            return false;
        }
        for (uint32_t dim = 0U; dim < left[index].n_dims; ++dim) {
            if (left[index].dims[dim] != right[index].dims[dim]) return false;
        }
    }
    return true;
}

}  // namespace

int main(int argc, char **argv)
{
    if (argc != 2 || argv[1] == nullptr || argv[1][0] == '\0') {
        std::cerr << "用法: " << argv[0] << " <model_path>" << std::endl;
        return 2;
    }

    Yolov5Model copy_model;
    Yolov5Model zero_copy_model;
    if (!copy_model.InitWithCoreId(argv[1], 0, rk3588_blind::RknnIoMode::kCopy) ||
        !zero_copy_model.InitWithCoreId(argv[1], 1,
                                        rk3588_blind::RknnIoMode::kZeroCopy)) {
        std::cerr << "[FAIL] copy/zero-copy 模型初始化失败" << std::endl;
        return 1;
    }
    if (!SameTensorContract(copy_model.GetOutputAtts(),
                            zero_copy_model.GetOutputAtts())) {
        std::cerr << "[FAIL] copy/zero-copy 输出 tensor shape/type 契约不一致" << std::endl;
        return 1;
    }

    cv::Mat nv12;
    MakeDeterministicNv12(&nv12);
    cv::Mat rgb;
    rk3588_blind::LetterboxTransform copy_transform;
    std::string error;
    if (!rk3588_blind::PreprocessFrame(
            nv12, copy_model.GetInputWidth(), copy_model.GetInputHeight(),
            rk3588_blind::PreprocessBackend::kRga, &rgb, &copy_transform, &error)) {
        std::cerr << "[FAIL] copy 基准 RGA 预处理失败: " << error << std::endl;
        return 1;
    }
    rk3588_blind::LetterboxTransform zero_transform;
    if (!rk3588_blind::CalculateLetterbox(
            kSourceWidth, kSourceHeight, zero_copy_model.GetInputWidth(),
            zero_copy_model.GetInputHeight(), &zero_transform, &error)) {
        std::cerr << "[FAIL] zero-copy letterbox 参数计算失败: " << error << std::endl;
        return 1;
    }
    if (copy_transform.pad_top != zero_transform.pad_top ||
        copy_transform.pad_bottom != zero_transform.pad_bottom ||
        copy_transform.resized_width != zero_transform.resized_width ||
        copy_transform.resized_height != zero_transform.resized_height) {
        std::cerr << "[FAIL] copy/zero-copy letterbox 几何契约不一致" << std::endl;
        return 1;
    }

    std::vector<std::vector<int8_t>> copy_outputs;
    std::vector<std::vector<int8_t>> zero_outputs;
    if (!copy_model.InferenceCopy(rgb.data, rgb.total() * rgb.elemSize(),
                                  &copy_outputs)) {
        std::cerr << "[FAIL] copy 基准推理失败" << std::endl;
        return 1;
    }
    if (!zero_copy_model.PrepareZeroCopyInput(
            nv12.data, nv12.total() * nv12.elemSize(), kSourceWidth,
            kSourceHeight, zero_transform, &error)) {
        std::cerr << "[FAIL] zero-copy 预处理失败: " << error << std::endl;
        return 1;
    }
    // 此处禁止在 RGA 与 NPU 之间读取 DMA virt_addr：旧 Runtime 无显式 cache
    // sync API，CPU 触碰映射可能破坏设备间所有权传递。输出 tensor 是最终契约。
    if (!zero_copy_model.InferencePrepared(&zero_outputs)) {
        std::cerr << "[FAIL] zero-copy 推理失败" << std::endl;
        return 1;
    }
    if (copy_outputs.size() != zero_outputs.size()) {
        std::cerr << "[FAIL] 输出 tensor 数量不一致: copy=" << copy_outputs.size()
                  << ", zero_copy=" << zero_outputs.size() << std::endl;
        return 1;
    }
    for (size_t index = 0U; index < copy_outputs.size(); ++index) {
        if (copy_outputs[index] != zero_outputs[index]) {
            size_t differences = 0U;
            const size_t count = std::min(copy_outputs[index].size(),
                                          zero_outputs[index].size());
            for (size_t offset = 0U; offset < count; ++offset) {
                if (copy_outputs[index][offset] != zero_outputs[index][offset]) {
                    ++differences;
                }
            }
            std::cerr << "[FAIL] 输出 tensor 数据不一致: index=" << index
                      << ", copy_bytes=" << copy_outputs[index].size()
                      << ", zero_copy_bytes=" << zero_outputs[index].size()
                      << ", differing_bytes=" << differences << std::endl;
            return 1;
        }
    }

    std::cout << "[PASS] copy/zero-copy tensor parity: tensors="
              << copy_outputs.size() << ", input=" << copy_model.GetInputWidth()
              << "x" << copy_model.GetInputHeight() << "x"
              << copy_model.GetInputChannel() << std::endl;
    return 0;
}

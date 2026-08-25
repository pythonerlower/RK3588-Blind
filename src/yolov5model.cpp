#include "yolov5model.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <new>

namespace {

constexpr int32_t kRk3588NpuCoreCount = 3;
constexpr uint32_t kMaxTensorCount = 64U;

rknn_core_mask CoreMaskForId(int32_t core_id)
{
    switch (core_id) {
    case 0: return RKNN_NPU_CORE_0;
    case 1: return RKNN_NPU_CORE_1;
    case 2: return RKNN_NPU_CORE_2;
    default: return RKNN_NPU_CORE_AUTO;
    }
}

const char *CoreMaskName(int32_t core_id)
{
    switch (core_id) {
    case 0: return "RKNN_NPU_CORE_0";
    case 1: return "RKNN_NPU_CORE_1";
    case 2: return "RKNN_NPU_CORE_2";
    default: return "RKNN_NPU_CORE_AUTO";
    }
}

bool LoadModel(const std::string &path, std::vector<uint8_t> *data)
{
    if (data == nullptr || path.empty()) return false;
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream) {
        std::cerr << "[ERROR] 打开 RKNN 模型失败: path=" << path << std::endl;
        return false;
    }
    const std::streamoff length = stream.tellg();
    if (length <= 0 || static_cast<uint64_t>(length) >
                           static_cast<uint64_t>(std::numeric_limits<uint32_t>::max())) {
        std::cerr << "[ERROR] RKNN 模型大小非法: path=" << path
                  << ", bytes=" << length << std::endl;
        return false;
    }
    try {
        data->resize(static_cast<size_t>(length));
    } catch (const std::bad_alloc &error) {
        std::cerr << "[ERROR] 分配模型缓冲失败: bytes=" << length
                  << ", detail=" << error.what() << std::endl;
        return false;
    }
    stream.seekg(0, std::ios::beg);
    if (!stream.read(reinterpret_cast<char *>(data->data()), length)) {
        std::cerr << "[ERROR] 读取 RKNN 模型失败: path=" << path
                  << ", bytes=" << length << std::endl;
        data->clear();
        return false;
    }
    return true;
}

}  // namespace

Yolov5Model::~Yolov5Model()
{
    Release();
}

bool Yolov5Model::InitWithCoreId(const std::string &model_path, int32_t core_id,
                                 rk3588_blind::RknnIoMode io_mode,
                                 bool collect_performance)
{
    Release();
    if (core_id < 0 || core_id >= kRk3588NpuCoreCount || model_path.empty()) {
        std::cerr << "[ERROR] RKNN 初始化参数非法: core_id=" << core_id
                  << ", model_path_empty=" << model_path.empty() << std::endl;
        return false;
    }

    std::vector<uint8_t> model_data;
    if (!LoadModel(model_path, &model_data)) return false;
    // 算子 profile 会改变 Runtime 执行开销，必须显式开启，生产默认路径保持关闭。
    const uint32_t init_flags = collect_performance
                                    ? RKNN_FLAG_COLLECT_PERF_MASK : 0U;
    int ret = rknn_init(&context_, model_data.data(),
                        static_cast<uint32_t>(model_data.size()), init_flags, nullptr);
    if (ret != RKNN_SUCC || context_ == 0) {
        std::cerr << "[ERROR] rknn_init 失败: core_id=" << core_id
                  << ", ret=" << ret << std::endl;
        Release();
        return false;
    }

    ret = rknn_set_core_mask(context_, CoreMaskForId(core_id));
    if (ret != RKNN_SUCC) {
        // Phase3 要验证固定核真实负载；降级 AUTO 会生成不可解释的伪成功结果。
        std::cerr << "[ERROR] NPU 核绑定失败，拒绝降级为 AUTO: core_id="
                  << core_id << ", ret=" << ret << std::endl;
        Release();
        return false;
    }
    core_id_ = core_id;
    core_mask_bound_ = true;
    collect_performance_ = collect_performance;
    io_mode_ = io_mode;

    rknn_sdk_version version{};
    ret = rknn_query(context_, RKNN_QUERY_SDK_VERSION, &version, sizeof(version));
    if (ret == RKNN_SUCC) {
        std::cout << "[INFO] RKNN worker 初始化: core_id=" << core_id
                  << ", core_mask=" << CoreMaskName(core_id)
                  << ", core_mask_bound=1"
                  << ", io_mode=" << rk3588_blind::RknnIoModeName(io_mode)
                  << ", collect_perf=" << (collect_performance_ ? 1 : 0)
                  << ", api=" << version.api_version
                  << ", driver=" << version.drv_version << std::endl;
    } else {
        std::cerr << "[WARN] 查询 RKNN 版本失败: core_id=" << core_id
                  << ", ret=" << ret << std::endl;
    }

    if (!QueryTensorAttributes()) {
        Release();
        return false;
    }
    if (io_mode_ == rk3588_blind::RknnIoMode::kZeroCopy) {
        std::string error;
        if (!input_buffer_.Init(context_, input_atts_.front(), &error)) {
            std::cerr << "[ERROR] 初始化 RKNN 持久输入内存失败: core_id="
                      << core_id << ", detail=" << error << std::endl;
            Release();
            return false;
        }
        std::cout << "[INFO] RKNN 持久输入内存就绪: core_id=" << core_id
                  << ", capacity=" << input_buffer_.Capacity()
                  << ", width_stride=" << input_buffer_.WidthStride() << std::endl;
    }
    return true;
}

bool Yolov5Model::QueryTensorAttributes()
{
    int ret = rknn_query(context_, RKNN_QUERY_IN_OUT_NUM, &io_num_, sizeof(io_num_));
    if (ret != RKNN_SUCC || io_num_.n_input != 1U || io_num_.n_output < 3U ||
        io_num_.n_output > kMaxTensorCount) {
        std::cerr << "[ERROR] RKNN tensor 数量异常: core_id=" << core_id_
                  << ", inputs=" << io_num_.n_input
                  << ", outputs=" << io_num_.n_output << ", ret=" << ret << std::endl;
        return false;
    }

    try {
        input_atts_.assign(io_num_.n_input, rknn_tensor_attr{});
        output_atts_.assign(io_num_.n_output, rknn_tensor_attr{});
    } catch (const std::bad_alloc &error) {
        std::cerr << "[ERROR] 分配 tensor 属性容器失败: detail=" << error.what() << std::endl;
        return false;
    }
    for (uint32_t index = 0U; index < io_num_.n_input; ++index) {
        input_atts_[index].index = index;
        ret = rknn_query(context_, RKNN_QUERY_INPUT_ATTR, &input_atts_[index],
                         sizeof(rknn_tensor_attr));
        if (ret != RKNN_SUCC) {
            std::cerr << "[ERROR] 查询输入 tensor 失败: index=" << index
                      << ", ret=" << ret << std::endl;
            return false;
        }
    }
    for (uint32_t index = 0U; index < io_num_.n_output; ++index) {
        output_atts_[index].index = index;
        ret = rknn_query(context_, RKNN_QUERY_OUTPUT_ATTR, &output_atts_[index],
                         sizeof(rknn_tensor_attr));
        if (ret != RKNN_SUCC) {
            std::cerr << "[ERROR] 查询输出 tensor 失败: index=" << index
                      << ", ret=" << ret << std::endl;
            return false;
        }
    }

    const rknn_tensor_attr &input = input_atts_.front();
    if (input.n_dims != 4U) {
        std::cerr << "[ERROR] 模型输入维度不是 4: n_dims=" << input.n_dims << std::endl;
        return false;
    }
    if (input.fmt == RKNN_TENSOR_NHWC) {
        height_ = static_cast<int32_t>(input.dims[1]);
        width_ = static_cast<int32_t>(input.dims[2]);
        channel_ = static_cast<int32_t>(input.dims[3]);
    } else if (input.fmt == RKNN_TENSOR_NCHW) {
        channel_ = static_cast<int32_t>(input.dims[1]);
        height_ = static_cast<int32_t>(input.dims[2]);
        width_ = static_cast<int32_t>(input.dims[3]);
    } else {
        std::cerr << "[ERROR] 模型输入 layout 不受支持: fmt=" << input.fmt << std::endl;
        return false;
    }
    if (width_ <= 0 || height_ <= 0 || channel_ != 3) {
        std::cerr << "[ERROR] 模型输入 shape 非 RGB 图像: "
                  << width_ << "x" << height_ << "x" << channel_ << std::endl;
        return false;
    }
    return true;
}

void Yolov5Model::Release()
{
    // tensor memory 必须先于所属 context 销毁，否则 Runtime 无法安全回收 DMA。
    input_buffer_.Reset();
    if (context_ != 0) {
        const int ret = rknn_destroy(context_);
        if (ret != RKNN_SUCC) {
            std::cerr << "[WARN] rknn_destroy 失败: core_id=" << core_id_
                      << ", ret=" << ret << std::endl;
        }
    }
    context_ = 0;
    core_id_ = -1;
    core_mask_bound_ = false;
    collect_performance_ = false;
    channel_ = 0;
    width_ = 0;
    height_ = 0;
    io_num_ = rknn_input_output_num{};
    input_atts_.clear();
    output_atts_.clear();
}

bool Yolov5Model::QueryPerformance(std::string *detail,
                                   int64_t *run_duration_us,
                                   std::string *error) const
{
    constexpr uint64_t kMaxProfileBytes = 16U * 1024U * 1024U;
    if (detail == nullptr || run_duration_us == nullptr) {
        if (error != nullptr) *error = "profile 输出参数为空";
        return false;
    }
    detail->clear();
    *run_duration_us = 0;
    if (context_ == 0 || !collect_performance_) {
        if (error != nullptr) *error = "RKNN context 未启用性能采集";
        return false;
    }

    rknn_perf_detail performance_detail{};
    int ret = rknn_query(context_, RKNN_QUERY_PERF_DETAIL,
                         &performance_detail, sizeof(performance_detail));
    if (ret != RKNN_SUCC || performance_detail.perf_data == nullptr ||
        performance_detail.data_len == 0U ||
        performance_detail.data_len > kMaxProfileBytes) {
        if (error != nullptr) {
            *error = "查询 RKNN 算子 profile 失败: ret=" + std::to_string(ret) +
                     ", bytes=" + std::to_string(performance_detail.data_len);
        }
        return false;
    }

    rknn_perf_run performance_run{};
    ret = rknn_query(context_, RKNN_QUERY_PERF_RUN,
                     &performance_run, sizeof(performance_run));
    if (ret != RKNN_SUCC || performance_run.run_duration <= 0) {
        if (error != nullptr) {
            *error = "查询 RKNN 单次运行耗时失败: ret=" + std::to_string(ret) +
                     ", duration_us=" + std::to_string(performance_run.run_duration);
        }
        return false;
    }

    try {
        detail->assign(performance_detail.perf_data,
                       static_cast<size_t>(performance_detail.data_len));
    } catch (const std::bad_alloc &exception) {
        if (error != nullptr) {
            *error = std::string("复制 RKNN profile 失败: ") + exception.what();
        }
        return false;
    }
    *run_duration_us = performance_run.run_duration;
    return true;
}

bool Yolov5Model::InferenceCopy(const void *input_data, size_t input_size,
                                std::vector<std::vector<int8_t>> *outputs)
{
    const uint64_t expected_size = static_cast<uint64_t>(width_) *
                                   static_cast<uint64_t>(height_) *
                                   static_cast<uint64_t>(channel_);
    if (io_mode_ != rk3588_blind::RknnIoMode::kCopy || context_ == 0 ||
        input_data == nullptr || outputs == nullptr || input_size != expected_size ||
        input_size > static_cast<size_t>(std::numeric_limits<uint32_t>::max())) {
        std::cerr << "[ERROR] copy 推理输入非法: core_id=" << core_id_
                  << ", expected=" << expected_size << ", actual=" << input_size
                  << ", mode=" << rk3588_blind::RknnIoModeName(io_mode_) << std::endl;
        return false;
    }
    rknn_input input{};
    input.index = 0U;
    input.buf = const_cast<void *>(input_data);
    input.size = static_cast<uint32_t>(input_size);
    input.pass_through = 0U;
    input.type = RKNN_TENSOR_UINT8;
    input.fmt = RKNN_TENSOR_NHWC;
    const int ret = rknn_inputs_set(context_, 1U, &input);
    if (ret != RKNN_SUCC) {
        std::cerr << "[ERROR] rknn_inputs_set 失败: core_id=" << core_id_
                  << ", ret=" << ret << std::endl;
        return false;
    }
    return RunAndCollectOutputs(outputs);
}

bool Yolov5Model::PrepareZeroCopyInput(
    const uint8_t *nv12_data, size_t nv12_size,
    int32_t source_width, int32_t source_height,
    const rk3588_blind::LetterboxTransform &transform, std::string *error)
{
    if (io_mode_ != rk3588_blind::RknnIoMode::kZeroCopy || !input_buffer_.IsReady()) {
        if (error != nullptr) *error = "当前 worker 未启用 zero-copy 输入";
        return false;
    }
    return input_buffer_.WriteNv12(nv12_data, nv12_size, source_width,
                                   source_height, transform, error);
}

bool Yolov5Model::InferencePrepared(std::vector<std::vector<int8_t>> *outputs)
{
    if (io_mode_ != rk3588_blind::RknnIoMode::kZeroCopy ||
        !input_buffer_.IsReady() || outputs == nullptr) {
        std::cerr << "[ERROR] zero-copy 推理状态非法: core_id=" << core_id_ << std::endl;
        return false;
    }
    return RunAndCollectOutputs(outputs);
}

bool Yolov5Model::RunAndCollectOutputs(
    std::vector<std::vector<int8_t>> *outputs)
{
    int ret = rknn_run(context_, nullptr);
    if (ret != RKNN_SUCC) {
        std::cerr << "[ERROR] rknn_run 失败: core_id=" << core_id_
                  << ", ret=" << ret << std::endl;
        return false;
    }

    std::vector<rknn_output> runtime_outputs;
    try {
        runtime_outputs.assign(io_num_.n_output, rknn_output{});
    } catch (const std::bad_alloc &error) {
        std::cerr << "[ERROR] 分配 RKNN output 描述符失败: detail="
                  << error.what() << std::endl;
        return false;
    }
    for (uint32_t index = 0U; index < io_num_.n_output; ++index) {
        runtime_outputs[index].index = index;
        runtime_outputs[index].want_float = 0U;
    }
    ret = rknn_outputs_get(context_, io_num_.n_output,
                           runtime_outputs.data(), nullptr);
    if (ret != RKNN_SUCC) {
        std::cerr << "[ERROR] rknn_outputs_get 失败: core_id=" << core_id_
                  << ", ret=" << ret << std::endl;
        return false;
    }

    bool copied = true;
    try {
        outputs->assign(io_num_.n_output, std::vector<int8_t>{});
        for (uint32_t index = 0U; index < io_num_.n_output; ++index) {
            const rknn_output &output = runtime_outputs[index];
            if (output.buf == nullptr || output.size == 0U) {
                copied = false;
                std::cerr << "[ERROR] RKNN 输出为空: core_id=" << core_id_
                          << ", index=" << index << std::endl;
                break;
            }
            const int8_t *begin = static_cast<const int8_t *>(output.buf);
            (*outputs)[index].assign(begin, begin + output.size);
        }
    } catch (const std::bad_alloc &error) {
        copied = false;
        std::cerr << "[ERROR] 复制 RKNN 输出失败: core_id=" << core_id_
                  << ", detail=" << error.what() << std::endl;
    }

    const int release_ret = rknn_outputs_release(
        context_, io_num_.n_output, runtime_outputs.data());
    if (release_ret != RKNN_SUCC) {
        std::cerr << "[ERROR] rknn_outputs_release 失败: core_id=" << core_id_
                  << ", ret=" << release_ret << std::endl;
        return false;
    }
    if (!copied) outputs->clear();
    return copied;
}

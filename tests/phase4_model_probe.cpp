#include "postprocess.h"
#include "video/rga_preprocess.h"
#include "yolov5model.h"

#include <opencv2/videoio.hpp>

#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <new>
#include <string>
#include <vector>

namespace {

constexpr int32_t kMinimumFrames = 1;
constexpr int32_t kMaximumFrames = 100;
constexpr int32_t kMaximumWarmupRuns = 100;
constexpr int32_t kMaximumDurationSeconds = 3600;
constexpr float kConfidenceThreshold = 0.25F;
constexpr float kNmsThreshold = 0.45F;

struct Options {
    std::string model_path;
    std::string input_video;
    std::string profile_output;
    int32_t frame_count = 20;
    int32_t warmup_runs = 3;
    int32_t duration_seconds = 5;
};

void PrintUsage(const char *program)
{
    std::cerr
        << "用法: " << program << " <model.rknn> --input-video PATH [选项]\n"
        << "  --frames N              固定样例帧数 1..100（默认 20）\n"
        << "  --warmup N              正式计时前预热次数 0..100（默认 3）\n"
        << "  --duration SECONDS      循环固定样例的计时秒数 0..3600；0 只跑一轮\n"
        << "  --profile-output PATH   显式启用 RKNN profile 并保存官方原始输出\n";
}

bool ParseInt32(const char *text, int32_t minimum, int32_t maximum,
                int32_t *value)
{
    if (text == nullptr || value == nullptr || *text == '\0') return false;
    errno = 0;
    char *end = nullptr;
    const long parsed = std::strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' ||
        parsed < minimum || parsed > maximum) {
        return false;
    }
    *value = static_cast<int32_t>(parsed);
    return true;
}

bool ParseArguments(int argc, char **argv, Options *options)
{
    if (options == nullptr || argc < 2) return false;
    options->model_path = argv[1];
    for (int index = 2; index < argc; ++index) {
        const std::string argument = argv[index];
        auto require_value = [&](const char *name) -> const char * {
            if (index + 1 >= argc) {
                std::cerr << "[ERROR] 参数缺少值: " << name << std::endl;
                return nullptr;
            }
            return argv[++index];
        };
        if (argument == "--input-video") {
            const char *value = require_value("--input-video");
            if (value == nullptr || *value == '\0') return false;
            options->input_video = value;
        } else if (argument == "--frames") {
            const char *value = require_value("--frames");
            if (!ParseInt32(value, kMinimumFrames, kMaximumFrames,
                            &options->frame_count)) {
                std::cerr << "[ERROR] --frames 必须是 1..100 的整数" << std::endl;
                return false;
            }
        } else if (argument == "--warmup") {
            const char *value = require_value("--warmup");
            if (!ParseInt32(value, 0, kMaximumWarmupRuns,
                            &options->warmup_runs)) {
                std::cerr << "[ERROR] --warmup 必须是 0..100 的整数" << std::endl;
                return false;
            }
        } else if (argument == "--duration") {
            const char *value = require_value("--duration");
            if (!ParseInt32(value, 0, kMaximumDurationSeconds,
                            &options->duration_seconds)) {
                std::cerr << "[ERROR] --duration 必须是 0..3600 的整数" << std::endl;
                return false;
            }
        } else if (argument == "--profile-output") {
            const char *value = require_value("--profile-output");
            if (value == nullptr || *value == '\0') return false;
            options->profile_output = value;
        } else if (argument == "--help" || argument == "-h") {
            PrintUsage(argv[0]);
            std::exit(0);
        } else {
            std::cerr << "[ERROR] 未知参数: " << argument << std::endl;
            return false;
        }
    }
    if (options->model_path.empty() || options->input_video.empty()) {
        std::cerr << "[ERROR] model 和 --input-video 都是必需参数" << std::endl;
        return false;
    }
    return true;
}

bool LoadFixedFrames(const Options &options, int32_t model_width,
                     int32_t model_height, std::vector<cv::Mat> *frames)
{
    if (frames == nullptr || model_width <= 0 || model_height <= 0) return false;
    cv::VideoCapture capture;
    if (!capture.open(options.input_video)) {
        std::cerr << "[ERROR] 打开固定样例视频失败: path="
                  << options.input_video << std::endl;
        return false;
    }
    try {
        frames->reserve(static_cast<size_t>(options.frame_count));
        while (frames->size() < static_cast<size_t>(options.frame_count)) {
            cv::Mat source;
            if (!capture.read(source)) break;
            if (source.empty() || source.type() != CV_8UC3 || !source.isContinuous()) {
                std::cerr << "[ERROR] 固定样例帧格式非法: index=" << frames->size()
                          << ", type=" << source.type() << std::endl;
                return false;
            }
            cv::Mat rgb;
            rk3588_blind::LetterboxTransform transform;
            std::string error;
            // 固定文件走 OpenCV，避免把 RGA 和摄像头波动混入 NPU 算子 A/B。
            if (!rk3588_blind::PreprocessFrame(
                    source, model_width, model_height,
                    rk3588_blind::PreprocessBackend::kOpenCv,
                    &rgb, &transform, &error)) {
                std::cerr << "[ERROR] 固定样例预处理失败: index=" << frames->size()
                          << ", detail=" << error << std::endl;
                return false;
            }
            frames->push_back(std::move(rgb));
        }
    } catch (const std::bad_alloc &exception) {
        std::cerr << "[ERROR] 缓存固定样例帧失败: detail="
                  << exception.what() << std::endl;
        return false;
    } catch (const cv::Exception &exception) {
        std::cerr << "[ERROR] 解码固定样例视频失败: detail="
                  << exception.what() << std::endl;
        return false;
    }
    if (frames->size() != static_cast<size_t>(options.frame_count)) {
        std::cerr << "[ERROR] 固定样例视频帧数不足: requested="
                  << options.frame_count << ", actual=" << frames->size() << std::endl;
        return false;
    }
    return true;
}

bool RunInference(Yolov5Model *model, const cv::Mat &frame,
                  std::vector<std::vector<int8_t>> *outputs,
                  double *elapsed_ms)
{
    if (model == nullptr || outputs == nullptr || elapsed_ms == nullptr ||
        frame.empty() || !frame.isContinuous()) {
        return false;
    }
    const auto started = std::chrono::steady_clock::now();
    const bool success = model->InferenceCopy(
        frame.ptr<uint8_t>(), frame.total() * frame.elemSize(), outputs);
    const auto finished = std::chrono::steady_clock::now();
    *elapsed_ms = std::chrono::duration<double, std::milli>(
        finished - started).count();
    return success;
}

bool DecodeDetections(const Yolov5Model &model,
                      const std::vector<std::vector<int8_t>> &outputs,
                      detect_result_group_t *group)
{
    const std::vector<rknn_tensor_attr> &attributes = model.GetOutputAtts();
    if (group == nullptr || outputs.size() < 3U || attributes.size() < 3U ||
        outputs[0].empty() || outputs[1].empty() || outputs[2].empty()) {
        return false;
    }
    std::vector<int32_t> zero_points;
    std::vector<float> scales;
    try {
        for (size_t index = 0U; index < 3U; ++index) {
            zero_points.push_back(attributes[index].zp);
            scales.push_back(attributes[index].scale);
        }
    } catch (const std::bad_alloc &) {
        return false;
    }
    const int result = post_process(
        const_cast<int8_t *>(outputs[0].data()),
        const_cast<int8_t *>(outputs[1].data()),
        const_cast<int8_t *>(outputs[2].data()),
        model.GetInputHeight(), model.GetInputWidth(),
        kConfidenceThreshold, kNmsThreshold, 1.0F, 1.0F,
        zero_points, scales, group);
    return result == 0 && group->count >= 0 && group->count <= OBJ_NUMB_MAX_SIZE;
}

std::string DetectionClassCounts(const detect_result_group_t &group)
{
    std::map<std::string, uint32_t> counts;
    for (int32_t index = 0; index < group.count; ++index) {
        const size_t length = strnlen(group.results[index].name, OBJ_NAME_MAX_SIZE);
        counts[std::string(group.results[index].name, length)] += 1U;
    }
    std::string result = counts.empty() ? "none" : "";
    for (const auto &entry : counts) {
        if (!result.empty()) result += ',';
        result += entry.first + ':' + std::to_string(entry.second);
    }
    return result;
}

bool WriteProfile(const std::string &path, const std::string &detail,
                  int64_t run_duration_us)
{
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream) {
        std::cerr << "[ERROR] 打开 profile 输出失败: path=" << path << std::endl;
        return false;
    }
    stream << "# RKNN_QUERY_PERF_RUN duration_us=" << run_duration_us << '\n';
    stream.write(detail.data(), static_cast<std::streamsize>(detail.size()));
    if (!stream) {
        std::cerr << "[ERROR] 写入 profile 失败: path=" << path
                  << ", bytes=" << detail.size() << std::endl;
        return false;
    }
    return true;
}

}  // namespace

int main(int argc, char **argv)
{
    Options options;
    if (!ParseArguments(argc, argv, &options)) {
        PrintUsage(argv[0]);
        return 2;
    }

    Yolov5Model model;
    const bool collect_profile = !options.profile_output.empty();
    if (!model.InitWithCoreId(options.model_path, 0,
                              rk3588_blind::RknnIoMode::kCopy,
                              collect_profile)) {
        return 1;
    }
    std::cout << "MODEL_CONTRACT input_width=" << model.GetInputWidth()
              << " input_height=" << model.GetInputHeight()
              << " input_channels=" << model.GetInputChannel()
              << " output_count=" << model.GetOutputAtts().size()
              << " collect_profile=" << (collect_profile ? 1 : 0) << std::endl;
    for (const rknn_tensor_attr &attribute : model.GetOutputAtts()) {
        const size_t name_length = strnlen(attribute.name, RKNN_MAX_NAME_LEN);
        std::cout << "OUTPUT_CONTRACT index=" << attribute.index
                  << " name=" << std::string(attribute.name, name_length)
                  << " dims=";
        for (uint32_t dimension = 0U; dimension < attribute.n_dims; ++dimension) {
            if (dimension != 0U) std::cout << 'x';
            std::cout << attribute.dims[dimension];
        }
        std::cout << " type=" << attribute.type
                  << " format=" << attribute.fmt
                  << " quant_type=" << attribute.qnt_type
                  << " zero_point=" << attribute.zp
                  << " scale=" << attribute.scale << std::endl;
    }
    std::vector<cv::Mat> frames;
    if (!LoadFixedFrames(options, model.GetInputWidth(), model.GetInputHeight(),
                         &frames)) {
        return 1;
    }

    std::vector<std::vector<int8_t>> outputs;
    double elapsed_ms = 0.0;
    for (int32_t index = 0; index < options.warmup_runs; ++index) {
        const cv::Mat &frame = frames[static_cast<size_t>(index) % frames.size()];
        if (!RunInference(&model, frame, &outputs, &elapsed_ms)) {
            std::cerr << "[ERROR] RKNN 预热失败: index=" << index << std::endl;
            return 1;
        }
    }

    // 每个固定样例只做一次 correctness，防止循环次数差异扭曲检测一致性。
    for (size_t index = 0U; index < frames.size(); ++index) {
        if (!RunInference(&model, frames[index], &outputs, &elapsed_ms)) return 1;
        detect_result_group_t detections{};
        if (!DecodeDetections(model, outputs, &detections)) {
            std::cerr << "[ERROR] YOLOv5 后处理失败: sample=" << index << std::endl;
            return 1;
        }
        std::cout << "DETECTION sample=" << index
                  << " total=" << detections.count
                  << " classes=" << DetectionClassCounts(detections) << std::endl;
    }

    const auto benchmark_started = std::chrono::steady_clock::now();
    uint64_t iterations = 0U;
    do {
        const size_t sample_index = static_cast<size_t>(iterations % frames.size());
        if (!RunInference(&model, frames[sample_index], &outputs, &elapsed_ms)) return 1;
        std::cout << std::fixed << std::setprecision(3)
                  << "PROBE_METRIC sample=" << sample_index
                  << " iteration=" << iterations
                  << " inference_ms=" << elapsed_ms << std::endl;
        ++iterations;
    } while (options.duration_seconds > 0 &&
             std::chrono::steady_clock::now() - benchmark_started <
                 std::chrono::seconds(options.duration_seconds));
    const double benchmark_seconds = std::chrono::duration<double>(
        std::chrono::steady_clock::now() - benchmark_started).count();

    if (collect_profile) {
        std::string detail;
        std::string error;
        int64_t run_duration_us = 0;
        if (!model.QueryPerformance(&detail, &run_duration_us, &error)) {
            std::cerr << "[ERROR] 获取 RKNN 官方 profile 失败: detail="
                      << error << std::endl;
            return 1;
        }
        if (!WriteProfile(options.profile_output, detail, run_duration_us)) return 1;
        std::cout << "PROFILE_SAVED path=" << options.profile_output
                  << " bytes=" << detail.size()
                  << " run_duration_us=" << run_duration_us << std::endl;
    }

    std::cout << std::fixed << std::setprecision(3)
              << "MODEL_SUMMARY fixed_frames=" << frames.size()
              << " iterations=" << iterations
              << " benchmark_seconds=" << benchmark_seconds
              << " failures=0 collect_profile=" << (collect_profile ? 1 : 0)
              << std::endl;
    deinitPostProcess();
    return 0;
}

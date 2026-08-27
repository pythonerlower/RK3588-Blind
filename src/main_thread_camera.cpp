#include <opencv2/opencv.hpp>
#include <opencv2/videoio.hpp>
#include <chrono>
#include <string>
#include <thread>
#include <iostream>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <vector>
#include <functional>
#include <chrono> //时间戳检测
#include <cstdlib> // for system command
#include <map>
#include <set> // Added for set
#include <algorithm> // Added for sort
#include "yolov5threadpool.h"
#include "postprocess.h"
#include "yolov5model.h"
#include <unordered_set> // 新增
#include <deque> // Added for deque
#include <cmath> // Added for abs
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstring>
#include <iomanip>
#include <limits>
#include <memory>
#include <new>
#include "video/rga_preprocess.h"
#include "video/camera_types.h"
#include "video/frame_pair_synchronizer.h"
#include "runtime/cpu_affinity.h"
#include "runtime/phase9_config.h"
#ifdef RK3588_BLIND_PHASE8_MEDIA
#include "media/media_service.h"
#endif
#ifdef RK3588_BLIND_PHASE6_AUDIO
#include "audio/audio_service.h"
#endif
#ifdef RK3588_BLIND_PHASE7_SAFETY
#include "safety/command_router.h"
#include "safety/safety_event_engine.h"
#endif

using namespace cv;
using namespace std;

// 添加标签翻译映射
const std::map<std::string, std::string> label_translations = {
    {"person", "人"},
    {"bicycle", "自行车"},
    {"car", "汽车"},
    {"motorcycle", "摩托车"},
    {"bus", "公交车"},
    {"traffic light", "红绿灯"},
    {"red light", "红灯"},
    {"green light", "绿灯"},
    {"fire hydrant", "消防栓"},
    {"stop sign", "停止标志"},
    {"parking meter", "停车计时器"},
    {"backpack", "背包"},
    {"umbrella", "雨伞"},
    {"bottle", "瓶子"},
    {"cup", "杯子"},
    {"chair", "椅子"},
    {"couch", "沙发"},
    {"bed", "床"},
    {"table", "桌子"},
    {"cell phone", "手机"},
};

// 添加已知物体的物理尺寸（单位：米）
const std::map<std::string, float> object_dimensions = {
    {"person", 1.7f},        // 人的平均身高
    {"bicycle", 1.7f},       // 自行车长度
    {"car", 4.5f},           // 汽车长度
    {"motorcycle", 2.1f},    // 摩托车长度
    {"bus", 12.0f},          // 公交车长度
    {"chair", 0.5f},         // 椅子高度
    {"table", 0.75f},        // 桌子高度
    {"bottle", 0.25f},       // 瓶子高度
    {"laptop", 0.4f},        // 笔记本电脑宽度
    {"cell phone", 0.15f},   // 手机长度
    {"tv", 1.2f},            // 电视对角线（近似）
    {"traffic light", 0.3f}, // 交通灯尺寸
    {"fire hydrant", 1.2f},  // 消防栓高度
    {"stop sign", 0.75f},    // 停止标志尺寸
    {"parking meter", 1.5f}, // 停车计时器高度
};

// 摄像头参数（需要根据实际OV13855摄像头调整）
struct CameraParams {
    float focal_length_px = 500.0f;   // 焦距（像素）- 调整为更合理的值
    float sensor_width_mm = 6.17f;    // 传感器宽度（毫米）
    float sensor_height_mm = 4.63f;   // 传感器高度（毫米）
    int image_width_px = 640;         // 图像宽度（像素）
    int image_height_px = 480;        // 图像高度（像素）
};

static CameraParams camera_params;

// 摄像头标定函数 - 使用已知物体自动计算焦距
bool calibrate_camera(float known_distance_m, float known_object_size_m, float object_pixels) {
    if (known_distance_m <= 0 || known_object_size_m <= 0 || object_pixels <= 0) {
        std::cerr << "Invalid calibration parameters" << std::endl;
        return false;
    }
    
    // 使用公式：focal_length = (object_pixels * known_distance) / known_object_size
    float new_focal_length = (object_pixels * known_distance_m) / known_object_size_m;
    
    std::cout << "\n=== Camera Calibration Results ===" << std::endl;
    std::cout << "  Known distance: " << known_distance_m << "m" << std::endl;
    std::cout << "  Known object size: " << known_object_size_m << "m" << std::endl;
    std::cout << "  Object pixels: " << object_pixels << "px" << std::endl;
    std::cout << "  Calculated focal length: " << new_focal_length << "px" << std::endl;
    
    // 验证标定结果
    float test_distance = (known_object_size_m * new_focal_length) / object_pixels;
    std::cout << "  Verification - calculated distance: " << test_distance << "m" << std::endl;
    std::cout << "  Error: " << std::abs(test_distance - known_distance_m) << "m" << std::endl;
    
    if (new_focal_length > 0 && new_focal_length < 10000) {
        camera_params.focal_length_px = new_focal_length;
        std::cout << "  Calibration successful!" << std::endl;
        return true;
    } else {
        std::cerr << "  Calibration failed: focal length out of reasonable range" << std::endl;
        return false;
    }
}

// 改进的距离计算函数 - 添加置信度权重和合理性检查
float calculate_distance(const detect_result_t* det_result, const CameraParams& params) {
    std::string object_name = det_result->name;
    
    // 查找物体的物理尺寸
    auto dim_it = object_dimensions.find(object_name);
    if (dim_it == object_dimensions.end()) {
        return -1.0f; // 未知物体，无法计算距离
    }
    
    float object_real_size = dim_it->second; // 物体的真实尺寸（米）
    
    // 计算检测框的像素尺寸
    float box_width_px = det_result->box.right - det_result->box.left;
    float box_height_px = det_result->box.bottom - det_result->box.top;
    
    // 使用较大的尺寸来计算距离（避免透视变形影响）
    float box_size_px = std::max(box_width_px, box_height_px);
    
    // 检查检测框尺寸的合理性
    if (box_size_px < 10.0f) {
        return -1.0f; // 检测框太小，可能不准确
    }
    
    // 使用焦距公式计算距离：距离 = (物体真实尺寸 × 焦距) / 物体像素尺寸
    float distance = (object_real_size * params.focal_length_px) / box_size_px;
    
    // 添加合理性检查 - 距离应该在合理范围内
    if (distance < 0.1f || distance > 50.0f) {
        // 如果距离不合理，尝试使用较小的检测框尺寸
        float smaller_box_size = std::min(box_width_px, box_height_px);
        if (smaller_box_size > 5.0f) {
            distance = (object_real_size * params.focal_length_px) / smaller_box_size;
        }
        
        // 如果仍然不合理，返回-1
        if (distance < 0.1f || distance > 50.0f) {
            return -1.0f;
        }
    }
    
    // 添加置信度权重 - 置信度越高，距离越可靠
    float confidence_weight = det_result->prop;
    if (confidence_weight < 0.5f) {
        distance *= (0.5f + confidence_weight); // 低置信度时增加距离估计
    }
    
    return distance;
}

// 获取标签的中文翻译
std::string get_label_translation(const std::string& label) {
    auto it = label_translations.find(label);
    return it != label_translations.end() ? it->second : label;
}
// 关键障碍物集合
const std::unordered_set<std::string> key_objects = {
    "person", "bicycle", "car", "motorcycle", "bus", "truck", "chair", "bench", "table", "bottle", "traffic light", "fire hydrant", 
    "stop sign", "parking meter", "laptop", "cell phone", 
};

// 交通灯颜色检测函数
std::string detect_traffic_light_color(const cv::Mat& img, const detect_result_t* det_result) {
    // 获取交通灯区域
    int x1 = det_result->box.left;
    int y1 = det_result->box.top;
    int x2 = det_result->box.right;
    int y2 = det_result->box.bottom;
    
    // 确保坐标在图像范围内
    x1 = std::max(0, x1);
    y1 = std::max(0, y1);
    x2 = std::min(img.cols - 1, x2);
    y2 = std::min(img.rows - 1, y2);
    
    if (x1 >= x2 || y1 >= y2) return "traffic light";
    
    cv::Mat roi = img(cv::Rect(x1, y1, x2 - x1, y2 - y1));
    
    // 转换到HSV颜色空间
    cv::Mat hsv;
    cv::cvtColor(roi, hsv, cv::COLOR_BGR2HSV);
    
    // 定义红色和绿色的HSV范围
    cv::Scalar red_lower1(0, 50, 50);
    cv::Scalar red_upper1(10, 255, 255);
    cv::Scalar red_lower2(170, 50, 50);
    cv::Scalar red_upper2(180, 255, 255);
    cv::Scalar green_lower(35, 50, 50);
    cv::Scalar green_upper(85, 255, 255);
    
    // 创建掩码
    cv::Mat red_mask1, red_mask2, green_mask;
    cv::inRange(hsv, red_lower1, red_upper1, red_mask1);
    cv::inRange(hsv, red_lower2, red_upper2, red_mask2);
    cv::inRange(hsv, green_lower, green_upper, green_mask);
    
    // 合并红色掩码
    cv::Mat red_mask;
    cv::bitwise_or(red_mask1, red_mask2, red_mask);
    
    // 计算像素数量
    int red_pixels = cv::countNonZero(red_mask);
    int green_pixels = cv::countNonZero(green_mask);
    int total_pixels = roi.rows * roi.cols;
    
    // 如果红色像素占比超过10%，认为是红灯
    if (red_pixels > total_pixels * 0.1) {
        return "red light";
    }
    // 如果绿色像素占比超过10%，认为是绿灯
    else if (green_pixels > total_pixels * 0.1) {
        return "green light";
    }
    
    return "traffic light";
}

// 播报时间记录
std::map<std::string, std::chrono::steady_clock::time_point> last_announce_time;
const int announce_interval_sec = 5; // 5秒内不重复播报
// 线程安全的视频帧队列
class VideoWriteQueue {
public:
    void push(Mat&& frame) {
        unique_lock<mutex> lock(mtx_);
        if (frames_.size() < max_queue_size_) {
            frames_.push(move(frame));
            lock.unlock();
            cond_.notify_one();
        }
    }

    Mat pop() {
        unique_lock<mutex> lock(mtx_);
        cond_.wait(lock, [this] { 
            return !frames_.empty() || stop_; 
        });
        if (stop_ && frames_.empty()) 
            return Mat();
        Mat frame = move(frames_.front());
        frames_.pop();
        return frame;
    }

    void stop() {
        {
            lock_guard<mutex> lock(mtx_);
            stop_ = true;
        }
        cond_.notify_all();
    }

    size_t size() const {
        lock_guard<mutex> lock(mtx_);
        return frames_.size();
    }

private:
    queue<Mat> frames_;
    mutable mutex mtx_;
    condition_variable cond_;
    atomic<bool> stop_{false};
    const size_t max_queue_size_ = 30;
};

// 语音输出队列
class AudioQueue {
public:
    void push(std::string&& text) {
        std::unique_lock<std::mutex> lock(mtx_);
        if (texts_.size() < max_queue_size_) {
            texts_.push(std::move(text));
            lock.unlock();
            cond_.notify_one();
        }
    }
    // 新增：清空队列
    void clear() {
        std::lock_guard<std::mutex> lock(mtx_);
        std::queue<std::string> empty;
        std::swap(texts_, empty);
    }

    std::string pop() {
        std::unique_lock<std::mutex> lock(mtx_);
        cond_.wait(lock, [this] { 
            return !texts_.empty() || stop_; 
        });
        if (stop_ && texts_.empty()) 
            return "";
        std::string text = std::move(texts_.front());
        texts_.pop();
        return text;
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lock(mtx_);
            stop_ = true;
        }
        cond_.notify_all();
    }

    size_t size() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return texts_.size();
    }

private:
    std::queue<std::string> texts_;
    mutable std::mutex mtx_;
    std::condition_variable cond_;
    std::atomic<bool> stop_{false};
    const size_t max_queue_size_ = 10;
};

static atomic<bool> end_reading(false);
int set_fps = 10;
Size frame_size;

static Yolov5ThreadPool* thread_pool = nullptr;
static VideoWriteQueue video_queue;
static AudioQueue audio_queue;
#ifdef RK3588_BLIND_PHASE6_AUDIO
// 只在 Phase6 目标中指向 main 栈上、生命周期受控的 AudioService；
// 推理 callback 可能来自 worker 线程，因此发布/撤销都使用原子指针。
static std::atomic<rk3588_blind::AudioService *> phase6_audio_service{nullptr};
#endif
#ifdef RK3588_BLIND_PHASE7_SAFETY
// SafetyEventEngine 只由串行化后的推理 callback 写入；SceneState 内部保护 ASR 并发读取。
static rk3588_blind::SceneState phase7_scene_state;
// Phase9 的 ROI/关键类别来自启动参数，必须在任何 worker 启动前完成构造。
static std::unique_ptr<rk3588_blind::SafetyEventEngine> phase7_safety_engine;
static std::atomic<uint64_t> phase7_safety_failures{0U};
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
// 两路 SceneState/Engine 互不共享可写状态；事件层再做有界时间窗融合。
static rk3588_blind::SceneState phase11_near_scene_state(
    16U, rk3588_blind::CameraRole::kNear);
static std::unique_ptr<rk3588_blind::SafetyEventEngine> phase11_near_safety_engine;
static std::unique_ptr<rk3588_blind::MultiCameraEventFusion> phase11_event_fusion;
#endif
#endif
// 单摄目标保持空指针；Phase11 才启用双路时间戳诊断。
static std::unique_ptr<rk3588_blind::FramePairSynchronizer> phase11_frame_sync;

#ifdef RK3588_BLIND_PHASE8_MEDIA
// Phase8 默认关闭非关键媒体旁路，必须通过 --record/--stream 显式启用。
static atomic<bool> enable_video_output(false);
#else
static atomic<bool> enable_video_output(true);
#endif
static string output_video_path = "./output.avi";

#ifdef RK3588_BLIND_PHASE8_MEDIA
static rk3588_blind::MediaConfig phase8_media_config;
static std::atomic<rk3588_blind::MediaService *> phase8_media_service{nullptr};
static std::atomic<uint64_t> phase8_media_copy_failures{0U};
#endif

static std::atomic<bool> enable_audio_output(true);
#ifdef RK3588_BLIND_PHASE6_AUDIO
static std::atomic<bool> enable_detection_audio_output(true);
#endif

struct RuntimeConfig {
    rk3588_blind::PreprocessBackend preprocess = rk3588_blind::PreprocessBackend::kRga;
    rk3588_blind::RknnIoMode io_mode = rk3588_blind::RknnIoMode::kZeroCopy;
    QueuePolicy queue_policy = QueuePolicy::kLatest;
    bool display = true;
    int32_t duration_seconds = 0;
    std::string camera_device = "/dev/video11";
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
    bool near_camera_enabled = true;
    std::string near_camera_device =
        "/dev/v4l/by-id/usb-DL-210722_Integrated_Camera-video-index0";
    bool dual_display = false;
    int32_t pair_window_ms = 33;
    int32_t pair_queue_size = 4;
    int32_t event_fusion_window_ms = 150;
    int32_t infer_fps_front = 30;
    int32_t infer_fps_near = 30;
    bool near_inference_enabled = true;
#endif
    std::string snapshot_path;
    float confidence_threshold = 0.25F;
    float nms_threshold = 0.45F;
#ifdef RK3588_BLIND_PHASE7_SAFETY
    rk3588_blind::SafetyEngineConfig safety;
#endif
#ifdef RK3588_BLIND_PHASE6_AUDIO
    bool audio_capture = false;
    std::string audio_input_device = "plughw:CARD=rockchipnau8822,DEV=0";
    std::string audio_output_device = "pulse";
    std::string vad_model_path;
    std::string asr_model_path;
    std::string asr_tokens_path;
    int32_t asr_threads = 2;
    rk3588_blind::MicGainMode mic_gain_mode = rk3588_blind::MicGainMode::kKeep;
    std::string tts_backend = "espeak";
    std::string tts_voice = "cmn";
    int32_t tts_volume = 150;
    uint32_t half_duplex_guard_ms = 250U;
#endif
};

static RuntimeConfig runtime_config;
static volatile std::sig_atomic_t signal_requested = 0;
static std::atomic<uint64_t> captured_frames{0U};
static std::atomic<uint64_t> submitted_frames{0U};
static std::atomic<uint64_t> processed_frames{0U};
static std::atomic<int64_t> capture_runtime_us{0};
static std::atomic<bool> snapshot_written{false};
static rk3588_blind::CameraAtomicCounters phase11_captured_by_camera;
static rk3588_blind::CameraAtomicCounters phase11_capture_failures;
static std::atomic<bool> phase11_near_available{false};
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
static std::mutex phase11_display_mutex;
static std::array<cv::Mat, rk3588_blind::kCameraRoleCount> phase11_display_frames;
#endif
// 旧业务回调包含距离滤波、播报去重和 HighGUI，这些对象不是线程安全的；
// 推理仍在三核并行，仅串行化短暂的后处理/展示阶段来消除数据竞争。
static std::mutex callback_mutex;

bool needs_annotated_frame()
{
    return runtime_config.display || enable_video_output ||
#if defined(RK3588_BLIND_PHASE6_AUDIO) && !defined(RK3588_BLIND_PHASE7_SAFETY)
           (enable_audio_output && enable_detection_audio_output) ||
#elif !defined(RK3588_BLIND_PHASE6_AUDIO)
           enable_audio_output ||
#endif
           !runtime_config.snapshot_path.empty();
}

void handle_termination_signal(int signal_number)
{
    // 信号处理函数只能写 sig_atomic_t，实际清理在普通线程上下文完成。
    signal_requested = signal_number;
}

bool restore_detection_boxes(detect_result_group_t *group,
                             const rk3588_blind::LetterboxTransform &transform)
{
    if (group == nullptr || group->count < 0 || group->count > OBJ_NUMB_MAX_SIZE ||
        !transform.IsValid()) {
        return false;
    }
    for (int32_t index = 0; index < group->count; ++index) {
        rk3588_blind::RectF model_rect;
        model_rect.left = static_cast<float>(group->results[index].box.left);
        model_rect.top = static_cast<float>(group->results[index].box.top);
        model_rect.right = static_cast<float>(group->results[index].box.right);
        model_rect.bottom = static_cast<float>(group->results[index].box.bottom);
        rk3588_blind::RectF source_rect;
        if (!rk3588_blind::RestoreRect(model_rect, transform, &source_rect)) {
            return false;
        }
        group->results[index].box.left = static_cast<int>(std::lround(source_rect.left));
        group->results[index].box.top = static_cast<int>(std::lround(source_rect.top));
        group->results[index].box.right = static_cast<int>(std::lround(source_rect.right));
        group->results[index].box.bottom = static_cast<int>(std::lround(source_rect.bottom));
    }
    return true;
}

#ifdef RK3588_BLIND_PHASE7_SAFETY
std::vector<rk3588_blind::SafetyDetection> BuildSafetyDetections(
    const detect_result_group_t &group,
    const rk3588_blind::LetterboxTransform &transform,
    const cv::Mat &source_image)
{
    std::vector<rk3588_blind::SafetyDetection> detections;
    if (group.count < 0 || group.count > OBJ_NUMB_MAX_SIZE || transform.src_width <= 0 ||
        transform.src_height <= 0) {
        return detections;
    }
    detections.reserve(static_cast<size_t>(group.count));
    for (int32_t index = 0; index < group.count; ++index) {
        const detect_result_t &raw = group.results[index];
        const char *name_end = std::find(raw.name, raw.name + OBJ_NAME_MAX_SIZE, '\0');
        rk3588_blind::SafetyDetection detection;
        detection.label.assign(raw.name, name_end);
        if (detection.label == "traffic light" && !source_image.empty()) {
            detection.label = detect_traffic_light_color(source_image, &raw);
        }
        detection.confidence = raw.prop;
        detection.left = static_cast<float>(raw.box.left) /
                         static_cast<float>(transform.src_width);
        detection.top = static_cast<float>(raw.box.top) /
                        static_cast<float>(transform.src_height);
        detection.right = static_cast<float>(raw.box.right) /
                          static_cast<float>(transform.src_width);
        detection.bottom = static_cast<float>(raw.box.bottom) /
                           static_cast<float>(transform.src_height);
        detections.push_back(std::move(detection));
    }
    return detections;
}
#endif

// 距离滤波和平滑处理
struct DistanceFilter {
    std::map<std::string, std::deque<float>> distance_history;
    std::map<std::string, float> filtered_distances;
    const size_t max_history_size = 5U;
    
    float get_filtered_distance(const std::string& object_name, float current_distance) {
        if (current_distance <= 0) return current_distance;
        
        auto& history = distance_history[object_name];
        history.push_back(current_distance);
        
        if (history.size() > max_history_size) {
            history.pop_front();
        }
        
        // 使用中值滤波去除异常值
        std::vector<float> sorted_distances(history.begin(), history.end());
        std::sort(sorted_distances.begin(), sorted_distances.end());
        
        float median_distance = sorted_distances[sorted_distances.size() / 2];
        
        // 如果当前距离与中值相差太大，使用中值
        if (std::abs(current_distance - median_distance) > median_distance * 0.3f) {
            current_distance = median_distance;
        }
        
        filtered_distances[object_name] = current_distance;
        return current_distance;
    }
    
    void clear_history(const std::string& object_name) {
        distance_history.erase(object_name);
        filtered_distances.erase(object_name);
    }
};

static DistanceFilter distance_filter;

// FPS计算
static float FPS[16];
static atomic<int> Fcnt(0);

// 实时FPS计算
static std::chrono::high_resolution_clock::time_point last_fps_time = std::chrono::high_resolution_clock::now();
static int frame_count = 0;
static float real_time_fps = 0.0f;

// 5秒统计打印
static double sum_capture = 0, sum_preprocess = 0, sum_infer = 0, sum_post = 0, sum_display = 0;
static int stat_count = 0;
static auto last_print_time = std::chrono::steady_clock::now();

void init_fps() {
    for(int i = 0; i < 16; i++) {
        FPS[i] = 0.0f;
    }
}

float update_fps(float frame_time_ms) {
    if(frame_time_ms > 0.0f) {
        int idx = Fcnt++ % 16;
        FPS[idx] = 1000.0f / frame_time_ms;
    }
    float avg_fps = 0.0f;
    for(int i = 0; i < 16; i++) {
        avg_fps += FPS[i];
    }
    return avg_fps / 16.0f;
}

// 计算实时FPS
float calculate_real_time_fps() {
    frame_count++;
    auto current_time = std::chrono::high_resolution_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(current_time - last_fps_time).count();
    
    if (elapsed >= 1000) { // 每秒更新一次
        real_time_fps = frame_count * 1000.0f / elapsed;
        frame_count = 0;
        last_fps_time = current_time;
    }
    
    return real_time_fps;
}

void draw_detection_results(Mat& img, const detect_result_group_t& detect_result_group,
                            rk3588_blind::CameraRole camera_role) {
    char text[256];
    for (int i = 0; i < detect_result_group.count; i++) {
        const detect_result_t* det_result = &detect_result_group.results[i];
        int x1 = det_result->box.left;
        int y1 = det_result->box.top;
        int x2 = det_result->box.right;
        int y2 = det_result->box.bottom;
        
        // 计算距离并应用滤波
        // NEAR 尚未独立标定，禁止复用 OV13855 焦距输出伪精确距离。
        float filtered_distance = -1.0F;
        if (camera_role == rk3588_blind::CameraRole::kFront) {
            const float raw_distance = calculate_distance(det_result, camera_params);
            filtered_distance = distance_filter.get_filtered_distance(det_result->name,
                                                                       raw_distance);
        }
        
        // 绘制检测框
        rectangle(img, Point(x1, y1), Point(x2, y2), Scalar(255, 0, 0), 2);
        
        // 准备标签文本（包含距离信息）
        std::string label_text;
        if (filtered_distance > 0) {
            if (filtered_distance < 1.0f) {
                sprintf(text, "%s %.1f%% %.1fcm", det_result->name, det_result->prop * 100, filtered_distance * 100);
            } else {
                sprintf(text, "%s %.1f%% %.1fm", det_result->name, det_result->prop * 100, filtered_distance);
            }
        } else {
            sprintf(text, "%s %.1f%%", det_result->name, det_result->prop * 100);
        }
        
        int baseLine = 0;
        Size label_size = getTextSize(text, FONT_HERSHEY_SIMPLEX, 0.5, 1, &baseLine);
        int x = x1;
        int y = y1 - label_size.height - baseLine;
        if (y < 0) y = 0;
        if (x + label_size.width > img.cols) x = img.cols - label_size.width;
        
        // 绘制标签背景
        rectangle(img, Rect(Point(x, y), Size(label_size.width, label_size.height + baseLine)), 
                 Scalar(255, 255, 255), -1);
        
        // 绘制标签文本
        putText(img, text, Point(x, y + label_size.height), 
               FONT_HERSHEY_SIMPLEX, 0.5, Scalar(0, 0, 0));
        
        // 在检测框下方显示距离信息（如果距离有效）
        if (filtered_distance > 0) {
            std::string distance_text;
            if (filtered_distance < 1.0f) {
                char dist_str[32];
                sprintf(dist_str, "%.1f", filtered_distance * 100);
                distance_text = "距离: " + std::string(dist_str) + "cm";
            } else {
                char dist_str[32];
                sprintf(dist_str, "%.1f", filtered_distance);
                distance_text = "距离: " + std::string(dist_str) + "m";
            }
            
            int dist_baseLine = 0;
            Size dist_label_size = getTextSize(distance_text, FONT_HERSHEY_SIMPLEX, 0.4, 1, &dist_baseLine);
            int dist_x = x1;
            int dist_y = y2 + dist_label_size.height + dist_baseLine;
            
            if (dist_y < img.rows) {
                // 绘制距离标签背景
                rectangle(img, Rect(Point(dist_x, dist_y - dist_label_size.height), 
                                  Size(dist_label_size.width, dist_label_size.height + dist_baseLine)), 
                         Scalar(0, 255, 0), -1);
                
                // 绘制距离文本
                putText(img, distance_text, Point(dist_x, dist_y), 
                       FONT_HERSHEY_SIMPLEX, 0.4, Scalar(0, 0, 0));
            }
        }
    }
}

// 视频编码线程
void video_writer_thread() {
    VideoWriter writer;
    bool writer_initialized = false;
    while (!end_reading || video_queue.size() > 0) {
        Mat frame = video_queue.pop();
        if (frame.empty()) continue;
        if (!writer_initialized && enable_video_output) {
            string gst_pipeline = "appsrc ! videoconvert ! video/x-raw,format=NV12"
                                 " ! mpph264enc ! h264parse ! matroskamux"
                                 " ! filesink location=" + output_video_path;
            if (!writer.open(gst_pipeline, 0, set_fps, frame.size(), true)) {
                cerr << "Failed to open GStreamer writer!" << endl;
                enable_video_output = false;
            } else {
                cout << "Using hardware accelerated video encoding" << endl;
                writer_initialized = true;
            }
        }
        if (writer_initialized) {
            writer.write(frame);
        }
    }
    if (writer.isOpened()) {
        writer.release();
    }
    cout << "Video writer thread exited" << endl;
}

// 语音输出线程函数
void audio_output_thread() {
    std::cout << "Audio output thread started" << std::endl;
    
    // 测试音频设备
    std::cout << "Testing audio device..." << std::endl;
    const int list_device_rc = system("aplay -l");
    if (list_device_rc != 0) {
        std::cerr << "[WARN] aplay -l failed: return_code=" << list_device_rc << std::endl;
    }
    
    // 检查可用的语音合成器
    bool has_espeak = (system("which espeak > /dev/null 2>&1") == 0);
    bool has_espeak_ng = (system("which espeak-ng > /dev/null 2>&1") == 0);
    
    std::string tts_cmd;
    if (has_espeak_ng) {
        std::cout << "Using espeak-ng for text-to-speech" << std::endl;
        tts_cmd = "espeak-ng";
    } else if (has_espeak) {
        std::cout << "Using espeak for text-to-speech" << std::endl;
        tts_cmd = "espeak";
    } else {
        std::cerr << "No text-to-speech engine found. Please install espeak or espeak-ng" << std::endl;
        return;
    }
    
    // zh指中文,s是语速,a是指音量
    std::string base_cmd = tts_cmd + " -v zh -s 175 -a 200 ";  // 保持高语速和音量

    while (!end_reading || audio_queue.size() > 0) {
        std::string text = audio_queue.pop();
        if (text.empty()) continue;
        
        // 尝试不同的命令组合
        std::vector<std::string> commands = {
            tts_cmd + " -v zh \"" + text + "\" --stdout | aplay -D plughw:1,0",
            tts_cmd + " -v zh \"" + text + "\" --stdout | aplay -D default",
            "/usr/bin/" + tts_cmd + " -v zh \"" + text + "\" --stdout | aplay",
            "/usr/local/bin/" + tts_cmd + " -v zh \"" + text + "\" --stdout | aplay"
        };
        
        bool success = false;
        for (const auto& cmd : commands) {
            std::cout << "Trying command: " << cmd << std::endl;
            int ret = system(cmd.c_str());
            if (ret == 0) {
                success = true;
                std::cout << "Command succeeded" << std::endl;
                break;
            } else {
                std::cerr << "Command failed with return code: " << ret << std::endl;
            }
        }
        
        if (!success) {
            std::cerr << "All audio output attempts failed" << std::endl;
        }
        
        // 添加适当的延迟，避免语音重叠
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    std::cout << "Audio output thread exited" << std::endl;
}

// 推理回调
void inference_callback(const InferenceTiming& timing,
                       const std::vector<std::vector<int8_t>>& outputs, cv::Mat origin_img,
                       int model_in_h, int model_in_w, float conf_thresh, float nms_thresh,
                       std::vector<int32_t> qnt_zps, std::vector<float> qnt_scales,
                       rk3588_blind::LetterboxTransform letterbox,
                       double capture_ms, double preprocess_ms) {
    std::lock_guard<std::mutex> callback_lock(callback_mutex);
    // zero-copy 的 RGA 在 worker 内执行，以 worker 记录为唯一可信耗时来源。
    preprocess_ms = timing.preprocess_ms;
    auto t_before_post = PipelineClock::now();

    // 1. 检查输出数量
    if (outputs.size() < 3) {
        std::cerr << "Error: model outputs less than 3 tensors!" << std::endl;
        return;
    }

    // 2. 后处理
    detect_result_group_t detect_result_group;
    int8_t* out0 = (int8_t*)outputs[0].data();
    int8_t* out1 = (int8_t*)outputs[1].data();
    int8_t* out2 = (int8_t*)outputs[2].data();
    // 先让官方后处理保持模型坐标，再按本帧 letterbox 参数做统一逆映射。
    // 这样避免把非等比缩放的 scale_w/scale_h 误用于带 padding 的输入。
    post_process(out0, out1, out2, model_in_h, model_in_w, conf_thresh, nms_thresh,
                 1.0F, 1.0F, qnt_zps, qnt_scales, &detect_result_group);
    if (!restore_detection_boxes(&detect_result_group, letterbox)) {
        std::cerr << "[ERROR] bbox letterbox 逆映射失败: frame_id="
                  << timing.frame_id << std::endl;
        return;
    }

    auto t_after_post = PipelineClock::now();

    // 3. 画框
    if (needs_annotated_frame()) {
        draw_detection_results(origin_img, detect_result_group, timing.camera_role);
    }

    // 4. FPS统计和显示
    float current_fps = calculate_real_time_fps();
    
    // 在图像上添加FPS信息
    if (runtime_config.display || enable_video_output || !runtime_config.snapshot_path.empty()) {
        cv::putText(origin_img, cv::format("FPS: %.1f", current_fps), cv::Point(10, 30),
                    cv::FONT_HERSHEY_SIMPLEX, 0.7, cv::Scalar(0, 255, 0), 2);
    
    // 添加检测到的目标数量
        cv::putText(origin_img, cv::format("Objects: %d", detect_result_group.count), cv::Point(10, 60),
                    cv::FONT_HERSHEY_SIMPLEX, 0.6, cv::Scalar(255, 255, 0), 2);
    
    // 添加距离精度信息和调试信息
    if ((runtime_config.display || enable_video_output || !runtime_config.snapshot_path.empty()) &&
        detect_result_group.count > 0) {
        cv::putText(origin_img, cv::format("Distance Precision: %.1f%%", 
                    detect_result_group.results[0].prop * 100), cv::Point(10, 90),
                    cv::FONT_HERSHEY_SIMPLEX, 0.5, cv::Scalar(0, 255, 255), 2);
        
        // 显示焦距信息用于调试
        if (timing.camera_role == rk3588_blind::CameraRole::kFront) {
            cv::putText(origin_img, cv::format("Focal: %.0fpx", camera_params.focal_length_px),
                        cv::Point(10, 120), cv::FONT_HERSHEY_SIMPLEX, 0.5,
                        cv::Scalar(255, 0, 255), 2);
        }
    }

    // 5. 显示
    }

    if (!runtime_config.snapshot_path.empty() &&
        !snapshot_written.exchange(true, std::memory_order_relaxed)) {
        try {
            if (!cv::imwrite(runtime_config.snapshot_path, origin_img)) {
                std::cerr << "[ERROR] 保存诊断快照失败: path="
                          << runtime_config.snapshot_path << std::endl;
            } else {
                std::cout << "[INFO] 已保存首帧诊断快照: path="
                          << runtime_config.snapshot_path
                          << ", detections=" << detect_result_group.count << std::endl;
            }
        } catch (const cv::Exception &error) {
            std::cerr << "[ERROR] 保存诊断快照异常: path="
                      << runtime_config.snapshot_path << ", detail=" << error.what() << std::endl;
        }
    }

    int key = -1;
    if (runtime_config.display) {
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
        if (runtime_config.dual_display) {
            std::lock_guard<std::mutex> display_lock(phase11_display_mutex);
            const size_t role = rk3588_blind::CameraRoleIndex(timing.camera_role);
            phase11_display_frames[role] = origin_img.clone();
            if (!phase11_display_frames[0].empty() && !phase11_display_frames[1].empty()) {
                // 为 1024x600 VNC 留出窗口边框，双路各 480x360，保证完整可见。
                constexpr int32_t kDualViewWidth = 480;
                constexpr int32_t kDualViewHeight = 360;
                cv::Mat front_view;
                cv::Mat near_view;
                cv::resize(phase11_display_frames[0], front_view,
                           cv::Size(kDualViewWidth, kDualViewHeight));
                cv::resize(phase11_display_frames[1], near_view,
                           cv::Size(kDualViewWidth, kDualViewHeight));
                cv::putText(front_view, "FRONT / OV13855", cv::Point(10, 336),
                            cv::FONT_HERSHEY_SIMPLEX, 0.7, cv::Scalar(0, 255, 0), 2);
                cv::putText(near_view, "NEAR / USB UVC", cv::Point(10, 336),
                            cv::FONT_HERSHEY_SIMPLEX, 0.7, cv::Scalar(0, 255, 0), 2);
                cv::Mat composite;
                cv::hconcat(front_view, near_view, composite);
                if (phase11_frame_sync) {
                    const rk3588_blind::FramePairStats sync_stats =
                        phase11_frame_sync->GetStats();
                    const std::string sync_text = cv::format(
                        "sync: delta=%.1f ms state=%s", sync_stats.last_delta_ms,
                        rk3588_blind::PairStateName(sync_stats.last_state));
                    cv::putText(composite, sync_text, cv::Point(300, 30),
                                cv::FONT_HERSHEY_SIMPLEX, 0.65,
                                cv::Scalar(0, 255, 255), 2);
                }
                cv::imshow("Phase11 Dual Camera", composite);
                static bool window_positioned = false;
                if (!window_positioned) {
                    cv::moveWindow("Phase11 Dual Camera", 20, 60);
                    window_positioned = true;
                }
                key = cv::waitKey(1);
            }
        } else if (timing.camera_role == rk3588_blind::CameraRole::kFront) {
            cv::imshow("YOLOv5 Object Detection", origin_img);
            key = cv::waitKey(1);
        }
#else
        cv::imshow("YOLOv5 Object Detection", origin_img);
        key = cv::waitKey(1);
#endif
        if (key == 27) end_reading = true;
    }
    
    // 摄像头标定功能
    if ((key == 'c' || key == 'C') &&
        timing.camera_role == rk3588_blind::CameraRole::kFront) {
        if (detect_result_group.count > 0) {
            const detect_result_t* det_result = &detect_result_group.results[0];
            float object_pixels = std::max(det_result->box.right - det_result->box.left,
                                         det_result->box.bottom - det_result->box.top);
            
            std::cout << "\n=== Manual Calibration ===" << std::endl;
            std::cout << "Detected object: " << det_result->name << std::endl;
            std::cout << "Object pixels: " << object_pixels << "px" << std::endl;
            std::cout << "Please input known distance (meters): ";
            
            float known_distance;
            std::cin >> known_distance;
            
            auto dim_it = object_dimensions.find(det_result->name);
            if (dim_it != object_dimensions.end()) {
                float known_size = dim_it->second;
                if (calibrate_camera(known_distance, known_size, object_pixels)) {
                    std::cout << "Camera calibrated successfully!" << std::endl;
                    // 清空距离历史，重新开始滤波
                    distance_filter.clear_history(det_result->name);
                }
            } else {
                std::cout << "Unknown object type for calibration" << std::endl;
            }
            std::cout << "========================\n" << std::endl;
        }
    }
    
    // 快速焦距调整功能
    if ((key == 'f' || key == 'F') &&
        timing.camera_role == rk3588_blind::CameraRole::kFront) {
        std::cout << "\n=== Quick Focal Length Adjustment ===" << std::endl;
        std::cout << "Current focal length: " << camera_params.focal_length_px << "px" << std::endl;
        std::cout << "Enter new focal length (pixels): ";
        
        float new_focal;
        std::cin >> new_focal;
        
        if (new_focal > 0 && new_focal < 10000) {
            camera_params.focal_length_px = new_focal;
            std::cout << "Focal length updated to: " << new_focal << "px" << std::endl;
            // 清空所有距离历史
            for (const auto& det : detect_result_group.results) {
                distance_filter.clear_history(det.name);
            }
        } else {
            std::cout << "Invalid focal length value" << std::endl;
        }
        std::cout << "=====================================\n" << std::endl;
    }

    auto t_after_display = PipelineClock::now();

   // 6. 生成语音提示和检测信息
    std::string detection_info;
#ifdef RK3588_BLIND_PHASE7_SAFETY
    {
        const auto safety_started = PipelineClock::now();
        rk3588_blind::SceneState *scene_state = &phase7_scene_state;
        rk3588_blind::SafetyEventEngine *safety_engine = phase7_safety_engine.get();
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
        if (timing.camera_role == rk3588_blind::CameraRole::kNear) {
            scene_state = &phase11_near_scene_state;
            safety_engine = phase11_near_safety_engine.get();
        }
#endif
        rk3588_blind::SafetyEvaluation evaluation;
        std::string safety_error;
        const std::vector<rk3588_blind::SafetyDetection> safety_detections =
            BuildSafetyDetections(detect_result_group, letterbox, origin_img);
        if (safety_engine == nullptr ||
            !safety_engine->Evaluate(safety_detections, safety_started,
                                     &evaluation, &safety_error)) {
            phase7_safety_failures.fetch_add(1U, std::memory_order_relaxed);
            std::cerr << "[ERROR] SAFETY_EVALUATION frame_id=" << timing.frame_id
                      << " camera_role=" << rk3588_blind::CameraRoleName(timing.camera_role)
                      << " detail=" << (safety_engine != nullptr ? safety_error
                                                                  : "engine is not initialized")
                      << std::endl;
        } else {
            detection_info = scene_state->Snapshot().latest_summary;
            if (evaluation.event_emitted) {
                rk3588_blind::SafetyEvent event_to_speak = evaluation.event;
                bool event_ready = true;
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
                if (phase11_event_fusion) {
                    rk3588_blind::MultiCameraFusionResult fusion_result;
                    std::string fusion_error;
                    if (!phase11_event_fusion->Submit(evaluation.event, &fusion_result,
                                                      &fusion_error)) {
                        phase7_safety_failures.fetch_add(1U, std::memory_order_relaxed);
                        std::cerr << "[ERROR] EVENT_FUSION camera_role="
                                  << rk3588_blind::CameraRoleName(timing.camera_role)
                                  << " detail=" << fusion_error << std::endl;
                        event_ready = false;
                    } else if (!fusion_result.emitted) {
                        event_ready = false;
                    } else {
                        event_to_speak = std::move(fusion_result.event);
                    }
                }
#endif
                const double event_latency_ms = std::chrono::duration<double, std::milli>(
                    safety_started - timing.capture_timestamp).count();
                bool accepted = false;
                rk3588_blind::AudioService *service =
                    phase6_audio_service.load(std::memory_order_acquire);
                if (event_ready && enable_audio_output && enable_detection_audio_output &&
                    service != nullptr) {
                    const int32_t priority =
                        event_to_speak.level == rk3588_blind::SafetyLevel::kDanger
                            ? rk3588_blind::kAudioPriorityDanger
                            : rk3588_blind::kAudioPriorityNormal;
                    accepted = service->Speak(event_to_speak.announcement, priority,
                                              event_to_speak.detected_at);
                    if (accepted) {
                        scene_state->RecordAnnouncement(event_to_speak.announcement);
                    }
                }
                std::cout << std::fixed << std::setprecision(3)
                          << "SAFETY_EVENT sequence=" << event_to_speak.sequence
                          << " camera_role=" << rk3588_blind::CameraRoleName(timing.camera_role)
                          << " source_camera="
                          << rk3588_blind::CameraRoleName(event_to_speak.source_camera)
                          << " fused=" << (event_to_speak.fused ? 1 : 0)
                          << " level=" << rk3588_blind::SafetyLevelName(event_to_speak.level)
                          << " label=" << event_to_speak.label
                          << " event_latency_ms=" << event_latency_ms
                          << " suppressed=" << (event_ready ? 0 : 1)
                          << " tts_accepted=" << (accepted ? 1 : 0) << std::endl;
                if (event_ready && enable_audio_output && enable_detection_audio_output &&
                    !accepted) {
                    std::cerr << "[WARN] Phase7 安全事件 TTS 消息未接受: sequence="
                              << event_to_speak.sequence << std::endl;
                }
            }
        }
    }
#else
    if (detect_result_group.count > 0 && enable_audio_output
#ifdef RK3588_BLIND_PHASE6_AUDIO
        && enable_detection_audio_output
#endif
    ) {
        std::map<std::string, int> object_counts;
        std::vector<std::pair<std::string, float>> sorted_detections;
        
        // 收集所有检测结果并按置信度排序
        for (int i = 0; i < detect_result_group.count; i++) {
            const detect_result_t* det_result = &detect_result_group.results[i];
            std::string object_name = det_result->name;
            
            // 如果是交通灯，检测颜色
            if (object_name == "traffic light") {
                object_name = detect_traffic_light_color(origin_img, det_result);
            }
            
            sorted_detections.push_back({object_name, det_result->prop});
            object_counts[object_name]++;
        }
        
        // 按置信度排序
        std::sort(sorted_detections.begin(), sorted_detections.end(),
                 [](const auto& a, const auto& b) { return a.second > b.second; });
        
        // 只处理前5个最高置信度的检测结果
        std::string audio_text = "检测到";
        bool first = true;
        std::unordered_set<std::string> processed_objects;
        auto now = std::chrono::steady_clock::now();
        
        for (const auto& det : sorted_detections) {
            if (processed_objects.size() >= 5) break;
            if (processed_objects.find(det.first) != processed_objects.end()) continue;
            
            // 检查播报间隔
            auto it = last_announce_time.find(det.first);
            if (it != last_announce_time.end()) {
                auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - it->second).count();
                if (elapsed < announce_interval_sec) continue;
            }
            
            std::string translated_name = get_label_translation(det.first);
            if (translated_name == det.first) continue;
            
            if (!first) {
                audio_text += "，";
            }
            
            // 查找对应的检测结果以获取距离信息
            float min_distance = -1.0f;
            for (int i = 0; i < detect_result_group.count; i++) {
                const detect_result_t* det_result = &detect_result_group.results[i];
                if (det_result->name == det.first) {
                    float raw_distance = calculate_distance(det_result, camera_params);
                    float filtered_distance = distance_filter.get_filtered_distance(det_result->name, raw_distance);
                    if (filtered_distance > 0 && (min_distance < 0 || filtered_distance < min_distance)) {
                        min_distance = filtered_distance;
                    }
                }
            }
            
            audio_text += std::to_string(object_counts[det.first]) + "个" + translated_name;
            
            // 添加距离信息到语音播报
            if (min_distance > 0) {
                if (min_distance < 1.0f) {
                    // 保留一位小数，避免转换为整数
                    char dist_str[32];
                    sprintf(dist_str, "%.1f", min_distance * 100);
                    std::string distance_text = std::string(dist_str);
                    // 将小数点替换为"点"字
                    size_t dot_pos = distance_text.find('.');
                    if (dot_pos != std::string::npos) {
                        distance_text.replace(dot_pos, 1, "点");
                    }
                    audio_text += "距离" + distance_text + "厘米";
                } else {
                    // 保留一位小数
                    char dist_str[32];
                    sprintf(dist_str, "%.1f", min_distance);
                    std::string distance_text = std::string(dist_str);
                    // 将小数点替换为"点"字
                    size_t dot_pos = distance_text.find('.');
                    if (dot_pos != std::string::npos) {
                        distance_text.replace(dot_pos, 1, "点");
                    }
                    audio_text += "距离" + distance_text + "米";
                }
            }
            
            processed_objects.insert(det.first);
            last_announce_time[det.first] = now;
            first = false;
        }
        
        if (!audio_text.empty() && audio_text != "检测到") {
            detection_info = audio_text;
#ifdef RK3588_BLIND_PHASE6_AUDIO
            rk3588_blind::AudioService *service =
                phase6_audio_service.load(std::memory_order_acquire);
            if (service == nullptr || !service->Speak(std::move(audio_text))) {
                std::cerr << "[WARN] Phase6 TTS 消息未接受" << std::endl;
            }
#else
            // Phase5 可恢复基线只保留最新播报内容。
            audio_queue.clear();
            audio_queue.push(std::move(audio_text));
#endif
        }
    }
#endif

    // 7. 写视频
    if (enable_video_output) {
        video_queue.push(std::move(origin_img));
    }

    // 8. 耗时统计
    const auto now = PipelineClock::now();
    const double t_display = std::chrono::duration<double, std::milli>(t_after_display - t_after_post).count();
    const double t_queue = std::chrono::duration<double, std::milli>(
        timing.worker_start_timestamp - timing.submitted_timestamp).count();
    const double t_infer = std::chrono::duration<double, std::milli>(timing.result_timestamp - timing.inference_start_timestamp).count();
    const double t_post = std::chrono::duration<double, std::milli>(t_after_post - t_before_post).count();
    const double frame_age = std::chrono::duration<double, std::milli>(now - timing.capture_timestamp).count();
    const double end_to_end = capture_ms + frame_age;
    const ThreadPoolStats pool_stats = thread_pool != nullptr ? thread_pool->GetStats() : ThreadPoolStats{};

    processed_frames.fetch_add(1U, std::memory_order_relaxed);
    std::cout << std::fixed << std::setprecision(3)
              << "METRIC frame_id=" << timing.frame_id
              << " camera_id=" << timing.camera_id
              << " camera_role=" << rk3588_blind::CameraRoleName(timing.camera_role)
              << " host_pts_ns=" << timing.host_pts_ns
              << " driver_pts_ns=" << timing.driver_pts_ns
              << " worker_id=" << timing.worker_id
              << " core_id=" << timing.core_id
              << " cpu_id=" << timing.cpu_id
              << " capture_ms=" << capture_ms
              << " preprocess_ms=" << preprocess_ms
              << " input_copy_ms=" << timing.input_copy_ms
              << " preprocess_submit_ms=" << (preprocess_ms + timing.input_copy_ms)
              << " copied_bytes=" << timing.copied_bytes
              << " queue_wait_ms=" << t_queue
              << " inference_ms=" << t_infer
              << " postprocess_ms=" << t_post
              << " end_to_end_ms=" << end_to_end
              << " frame_age_ms=" << frame_age
              << " detections=" << detect_result_group.count
              << " overwritten=" << pool_stats.overwritten
              << " queued=" << pool_stats.queued
              << std::endl;

    // 统计与定期打印
    sum_capture += capture_ms;
    sum_preprocess += preprocess_ms;
    sum_infer += t_infer;
    sum_post += t_post;
    sum_display += t_display;
    stat_count++;

    // 每5秒打印一次统计信息
    auto now_print2 = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now_print2 - last_print_time).count() > 5000 && stat_count > 0) {
        std::cout << "\n[5s统计] "
                  << "实时FPS: " << current_fps
                  << " | 采集: " << (sum_capture / stat_count) << " ms"
                  << " | 预处理: " << (sum_preprocess / stat_count) << " ms"
                  << " | 推理: " << (sum_infer / stat_count) << " ms"
                  << " | 后处理: " << (sum_post / stat_count) << " ms"
                  << " | 显示/写视频: " << (sum_display / stat_count) << " ms"
                  << std::endl;
        // 添加线程池性能统计
        if (thread_pool) {
            std::vector<int> task_counts;
            std::vector<float> avg_times;
            thread_pool->GetPerformanceStats(task_counts, avg_times);
            
            std::cout << "[线程池统计] ";
            for (size_t i = 0U; i < task_counts.size(); ++i) {
                std::cout << "W" << i << ":" << task_counts[i] << "(" << avg_times[i] << "us) ";
            }
            std::cout << std::endl;
        }

        // 如果有检测到物体，打印检测信息
        if (!detection_info.empty()) {
            std::cout << "[当前检测] " << detection_info << std::endl;
        }
        
        sum_capture = sum_preprocess = sum_infer = sum_post = sum_display = 0;
        stat_count = 0;
        last_print_time = now_print2;
    }
}

// 每路独立采集；optional NEAR 失败只退出本线程，不能反向停止 FRONT 安全链路。
void read_thread(rk3588_blind::CameraConfig camera, bool required,
                 int model_in_h, int model_in_w, float conf_thresh, float nms_thresh,
                 std::vector<int32_t> qnt_zps, std::vector<float> qnt_scales)
{
    cv::VideoCapture capture;
    constexpr int kMaxRetry = 5;
    int retry_count = 0;
    int preprocess_failures = 0;
    uint64_t last_infer_pts_ns = 0U;
    const auto run_started = PipelineClock::now();
    const size_t camera_index = rk3588_blind::CameraRoleIndex(camera.role);
    std::string config_error;
    if (!rk3588_blind::ValidateCameraConfig(camera, &config_error)) {
        std::cerr << "[ERROR] CAMERA_CONFIG role="
                  << rk3588_blind::CameraRoleName(camera.role)
                  << " detail=" << config_error << std::endl;
        if (required) end_reading = true;
        return;
    }

    while (!end_reading && retry_count < kMaxRetry) {
        std::string pipeline;
        if (camera.role == rk3588_blind::CameraRole::kNear) {
            // 已在 ELF2 验证的 UVC MJPEG 解码链路；appsink 单槽保证采集层不积压。
            pipeline = "v4l2src device=" + camera.device + " ! "
                       "image/jpeg,width=1280,height=720,framerate=30/1 ! "
                       "jpegdec ! videoconvert ! video/x-raw,format=NV12 ! "
                       "appsink drop=true max-buffers=1 sync=false";
        } else if (runtime_config.preprocess == rk3588_blind::PreprocessBackend::kRga) {
            pipeline = "v4l2src device=" + camera.device + " ! "
                       "video/x-raw,format=NV12,width=640,height=480,framerate=30/1 ! "
                       "appsink drop=true max-buffers=1 sync=false";
        } else {
            pipeline = "v4l2src device=" + camera.device + " ! "
                       "video/x-raw,format=NV12,width=640,height=480,framerate=30/1 ! "
                       "videoconvert ! video/x-raw,format=BGR ! "
                       "appsink drop=true max-buffers=1 sync=false";
        }
        if (!capture.open(pipeline, cv::CAP_GSTREAMER)) {
            ++retry_count;
            phase11_capture_failures[camera_index].fetch_add(1U,
                                                              std::memory_order_relaxed);
            std::cerr << "[WARN] CAMERA_OPEN role="
                      << rk3588_blind::CameraRoleName(camera.role)
                      << " attempt=" << retry_count << " device=" << camera.device
                      << " required=" << (required ? 1 : 0) << std::endl;
            std::this_thread::sleep_for(std::chrono::seconds(1));
            continue;
        }
        retry_count = 0;
        if (camera.role == rk3588_blind::CameraRole::kNear) {
            phase11_near_available.store(true, std::memory_order_release);
        }
        const cv::Size actual_size(
            static_cast<int>(capture.get(cv::CAP_PROP_FRAME_WIDTH)),
            static_cast<int>(capture.get(cv::CAP_PROP_FRAME_HEIGHT)));
        const double actual_fps = capture.get(cv::CAP_PROP_FPS);
        if (camera.role == rk3588_blind::CameraRole::kFront) {
            frame_size = actual_size;
            set_fps = actual_fps;
        }
        std::cout << "[INFO] CAMERA_OPEN role="
                  << rk3588_blind::CameraRoleName(camera.role)
                  << " device=" << camera.device << " resolution=" << actual_size
                  << " fps=" << actual_fps << std::endl;

        cv::Mat img;
        while (!end_reading) {
            if (thread_pool != nullptr && thread_pool->GetPreprocessFailureCount() >=
                                              static_cast<uint64_t>(kMaxRetry)) {
                std::cerr << "[ERROR] worker 预处理失败达到上限，停止采集以避免错误风暴"
                          << std::endl;
                end_reading = true;
                break;
            }
            if (signal_requested != 0) {
                std::cout << "[INFO] 收到退出信号: signal=" << signal_requested << std::endl;
                end_reading = true;
                break;
            }
            if (runtime_config.duration_seconds > 0 &&
                PipelineClock::now() - run_started >=
                    std::chrono::seconds(runtime_config.duration_seconds)) {
                end_reading = true;
                break;
            }

            const auto capture_started = PipelineClock::now();
            if (!capture.read(img)) {
                phase11_capture_failures[camera_index].fetch_add(1U,
                                                                  std::memory_order_relaxed);
                std::cerr << "[WARN] CAMERA_READ role="
                          << rk3588_blind::CameraRoleName(camera.role)
                          << " device=" << camera.device << " reconnect=1" << std::endl;
                capture.release();
                if (camera.role == rk3588_blind::CameraRole::kNear) {
                    phase11_near_available.store(false, std::memory_order_release);
                }
                break;
            }
            const auto capture_done = PipelineClock::now();
            uint64_t host_pts_ns = 0U;
            std::string timestamp_error;
            if (!rk3588_blind::MonotonicNowNs(&host_pts_ns, &timestamp_error)) {
                std::cerr << "[ERROR] CAMERA_TIMESTAMP role="
                          << rk3588_blind::CameraRoleName(camera.role)
                          << " detail=" << timestamp_error << std::endl;
                if (required) end_reading = true;
                break;
            }
            const uint64_t frame_id =
                phase11_captured_by_camera[camera_index].fetch_add(
                    1U, std::memory_order_relaxed);
            captured_frames.fetch_add(1U, std::memory_order_relaxed);
            const bool is_nv12 = img.type() == CV_8UC1 && img.cols == camera.width &&
                                 img.rows == camera.height * 3 / 2;
            const bool is_bgr = img.type() == CV_8UC3 && img.cols == camera.width &&
                                img.rows == camera.height;
            const bool expects_nv12 = runtime_config.preprocess ==
                                           rk3588_blind::PreprocessBackend::kRga ||
                                       camera.role == rk3588_blind::CameraRole::kNear;
            if ((expects_nv12 && !is_nv12) || (!expects_nv12 && !is_bgr) ||
                !img.isContinuous()) {
                phase11_capture_failures[camera_index].fetch_add(1U,
                                                                  std::memory_order_relaxed);
                std::cerr << "[ERROR] CAMERA_FORMAT role="
                          << rk3588_blind::CameraRoleName(camera.role)
                          << " frame_id=" << frame_id << " type=" << img.type()
                          << " cols=" << img.cols << " rows=" << img.rows
                          << " continuous=" << (img.isContinuous() ? 1 : 0) << std::endl;
                if (required) end_reading = true;
                break;
            }

            rk3588_blind::FrameMetadata metadata;
            metadata.camera_id = camera.camera_id;
            metadata.camera_role = camera.role;
            metadata.frame_id = frame_id;
            metadata.host_pts_ns = host_pts_ns;
            metadata.capture_done_ns = host_pts_ns;
            if (phase11_frame_sync) {
                std::string sync_error;
                if (!phase11_frame_sync->Push(metadata, &sync_error)) {
                    std::cerr << "[WARN] SYNC_PUSH role="
                              << rk3588_blind::CameraRoleName(camera.role)
                              << " frame_id=" << frame_id << " detail=" << sync_error
                              << std::endl;
                } else {
                    rk3588_blind::FramePair pair;
                    if (phase11_frame_sync->TryPopPair(&pair)) {
                        // 推理 callback 持有同一互斥锁输出 METRIC，避免多线程拼接坏行。
                        std::lock_guard<std::mutex> log_lock(callback_mutex);
                        std::cout << std::fixed << std::setprecision(3)
                                  << "SYNC_PAIR front_frame=" << pair.front.frame_id
                                  << " near_frame=" << pair.near.frame_id
                                  << " pair_delta_ms="
                                  << static_cast<double>(pair.delta_ns) / 1000000.0
                                  << " pair_state=MATCH" << std::endl;
                    }
                }
            }

#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
            if (camera.role == rk3588_blind::CameraRole::kNear &&
                !runtime_config.near_inference_enabled) {
                continue;
            }
#endif

            const uint64_t minimum_interval_ns = camera.infer_fps >= camera.fps
                ? 0U : 1000000000ULL / static_cast<uint64_t>(camera.infer_fps);
            if (minimum_interval_ns != 0U && last_infer_pts_ns != 0U &&
                host_pts_ns > last_infer_pts_ns &&
                host_pts_ns - last_infer_pts_ns < minimum_interval_ns) {
                continue;
            }
            last_infer_pts_ns = host_pts_ns;

#ifdef RK3588_BLIND_PHASE8_MEDIA
            rk3588_blind::MediaService *media_service =
                phase8_media_service.load(std::memory_order_acquire);
            if (camera.role == rk3588_blind::CameraRole::kFront && media_service != nullptr) {
                try {
                    rk3588_blind::Nv12Frame media_frame;
                    media_frame.frame_id = frame_id;
                    const size_t media_bytes = img.total() * img.elemSize();
                    media_frame.bytes.assign(img.data, img.data + media_bytes);
                    static_cast<void>(media_service->Submit(std::move(media_frame)));
                } catch (const std::bad_alloc &error) {
                    phase8_media_copy_failures.fetch_add(1U, std::memory_order_relaxed);
                    std::cerr << "[ERROR] MEDIA NV12 旁路复制内存不足: frame_id="
                              << frame_id << ", detail=" << error.what() << std::endl;
                }
            }
#endif

            cv::Mat resized_img;
            rk3588_blind::LetterboxTransform letterbox;
            std::string preprocess_error;
            bool preprocess_ok = false;
            if (runtime_config.io_mode == rk3588_blind::RknnIoMode::kZeroCopy) {
                preprocess_ok = rk3588_blind::CalculateLetterbox(
                    img.cols, img.rows * 2 / 3, model_in_w, model_in_h,
                    &letterbox, &preprocess_error);
            } else {
                preprocess_ok = rk3588_blind::PreprocessFrame(
                    img, model_in_w, model_in_h, runtime_config.preprocess,
                    &resized_img, &letterbox, &preprocess_error);
            }
            if (!preprocess_ok) {
                ++preprocess_failures;
                std::cerr << "[ERROR] PREPROCESS role="
                          << rk3588_blind::CameraRoleName(camera.role)
                          << " frame_id=" << frame_id
                          << " consecutive_failures=" << preprocess_failures
                          << " detail=" << preprocess_error << std::endl;
                if (preprocess_failures >= kMaxRetry) {
                    if (required) end_reading = true;
                    break;
                }
                continue;
            }
            preprocess_failures = 0;
            const auto preprocess_done = PipelineClock::now();
            const double capture_ms = std::chrono::duration<double, std::milli>(
                capture_done - capture_started).count();
            const double preprocess_ms = std::chrono::duration<double, std::milli>(
                preprocess_done - capture_done).count();
            const size_t input_bytes =
                runtime_config.io_mode == rk3588_blind::RknnIoMode::kZeroCopy
                    ? img.total() * img.elemSize()
                    : resized_img.total() * resized_img.elemSize();
            if (input_bytes == 0U || input_bytes > static_cast<size_t>(INT_MAX)) {
                std::cerr << "[ERROR] 模型输入大小非法: role="
                          << rk3588_blind::CameraRoleName(camera.role)
                          << " frame_id=" << frame_id << " bytes=" << input_bytes
                          << std::endl;
                if (required) end_reading = true;
                break;
            }

            std::vector<unsigned char> input_data;
            cv::Mat origin_clone;
            double input_copy_ms = 0.0;
            try {
                const auto copy_started = PipelineClock::now();
                const unsigned char *input_begin =
                    runtime_config.io_mode == rk3588_blind::RknnIoMode::kZeroCopy
                        ? img.data : resized_img.data;
                input_data.assign(input_begin, input_begin + input_bytes);
                input_copy_ms = std::chrono::duration<double, std::milli>(
                    PipelineClock::now() - copy_started).count();
                if (needs_annotated_frame()) {
                    if (is_nv12) cv::cvtColor(img, origin_clone, cv::COLOR_YUV2BGR_NV12);
                    else origin_clone = img.clone();
                }
            } catch (const cv::Exception &error) {
                std::cerr << "[ERROR] 原图转换失败: role="
                          << rk3588_blind::CameraRoleName(camera.role)
                          << " frame_id=" << frame_id << " detail=" << error.what()
                          << std::endl;
                continue;
            } catch (const std::bad_alloc &error) {
                std::cerr << "[ERROR] 帧缓冲分配失败: role="
                          << rk3588_blind::CameraRoleName(camera.role)
                          << " frame_id=" << frame_id << " bytes=" << input_bytes
                          << " detail=" << error.what() << std::endl;
                if (required) end_reading = true;
                break;
            }

            InferenceCallback inference_done =
                [img_clone = std::move(origin_clone), model_in_h, model_in_w,
                 conf_thresh, nms_thresh, qnt_zps, qnt_scales, letterbox,
                 capture_ms, preprocess_ms]
                (const InferenceTiming& timing,
                 std::vector<std::vector<int8_t>>& outputs) mutable {
                    if (outputs.size() < 3U) {
                        std::cerr << "[ERROR] 推理输出少于 3 个 tensor: camera_role="
                                  << rk3588_blind::CameraRoleName(timing.camera_role)
                                  << " frame_id=" << timing.frame_id << std::endl;
                        return;
                    }
                    inference_callback(timing, outputs, img_clone, model_in_h,
                                       model_in_w, conf_thresh, nms_thresh,
                                       qnt_zps, qnt_scales, letterbox,
                                       capture_ms, preprocess_ms);
                };
            bool submitted = false;
            if (runtime_config.io_mode == rk3588_blind::RknnIoMode::kZeroCopy) {
                submitted = thread_pool->SubmitZeroCopyTask(
                    std::move(input_data), img.cols, img.rows * 2 / 3,
                    letterbox, frame_id, capture_done, input_copy_ms,
                    std::move(inference_done), camera.role, host_pts_ns, 0U);
            } else {
                submitted = thread_pool->SubmitTask(
                    std::move(input_data), static_cast<int32_t>(input_bytes),
                    frame_id, capture_done, preprocess_ms, input_copy_ms,
                    std::move(inference_done), camera.role, host_pts_ns, 0U);
            }
            if (submitted) submitted_frames.fetch_add(1U, std::memory_order_relaxed);
            else {
                std::cerr << "[WARN] 推理任务未接受: camera_role="
                          << rk3588_blind::CameraRoleName(camera.role)
                          << " frame_id=" << frame_id << std::endl;
            }
        }
    }

    capture.release();
    if (camera.role == rk3588_blind::CameraRole::kNear) {
        phase11_near_available.store(false, std::memory_order_release);
    }
    if (retry_count >= kMaxRetry) {
        std::cerr << (required ? "[ERROR]" : "[WARN]")
                  << " CAMERA_UNAVAILABLE role="
                  << rk3588_blind::CameraRoleName(camera.role)
                  << " attempts=" << kMaxRetry
                  << " fallback_front=" << (required ? 0 : 1) << std::endl;
        if (required) end_reading = true;
    }
    if (camera.role == rk3588_blind::CameraRole::kFront) {
        capture_runtime_us.store(
            std::chrono::duration_cast<std::chrono::microseconds>(
                PipelineClock::now() - run_started).count(),
            std::memory_order_relaxed);
    }
    std::cout << "[INFO] CAMERA_THREAD_EXIT role="
              << rk3588_blind::CameraRoleName(camera.role) << std::endl;
}


namespace {

struct ProgramOptions {
    std::string model_path;
    // ELF2 Phase3 三轮实测表明单路 30 FPS 输入下 1 worker 延迟更低且吞吐等价。
    int32_t num_threads = 1;
    // 默认交给调度器；Phase5 A/B 只有显式传入真实 topology 结果时才绑核。
    std::vector<int32_t> worker_cpu_ids;
#ifdef RK3588_BLIND_PHASE6_AUDIO
    std::vector<std::string> tts_test_messages;
#endif
};

void PrintUsage(const char *program)
{
    std::cerr
        << "用法: " << program << " <model_path> [num_threads] [选项]\n"
        << "  num_threads             NPU worker 数 1..3（默认 1，ELF2 Phase3 实测）\n"
        << "  --preprocess opencv|rga  选择预处理后端（默认 rga）\n"
        << "  --io copy|zero-copy      RKNN 输入模式（默认 zero-copy）\n"
        << "  --queue fifo|latest      选择推理队列（默认 latest）\n"
        << "  --worker-cpus none|LIST  显式绑定 worker，如 4,5,6,7（默认 none）\n"
        << "  --headless | --display   关闭/启用窗口（benchmark 使用 headless）\n"
        << "  --duration SECONDS       到时后正常退出，0 表示持续运行\n"
        << "  --camera /dev/videoN     指定摄像头设备\n"
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
        << "  --near-camera PATH       USB UVC 稳定 by-id 路径\n"
        << "  --no-near-camera         退化为 Phase10 FRONT 单摄模式\n"
        << "  --dual-display           Debug 双画面；benchmark 禁止启用\n"
        << "  --pair-window-ms N       帧诊断配对窗口 1..1000（默认 33）\n"
        << "  --pair-queue-size N      每路同步元数据容量 1..64（默认 4）\n"
        << "  --event-fusion-window-ms N 事件融合窗口 1..1000（默认 150）\n"
        << "  --infer-fps-front N      FRONT 推理上限 1..30（默认 30）\n"
        << "  --infer-fps-near N       NEAR 推理上限 1..30（默认 30）\n"
        << "  --near-capture-only      保留 USB 采集/同步但不提交 NEAR 推理\n"
#endif
        << "  --conf FLOAT             检测置信度阈值 0..1（默认 0.25）\n"
        << "  --nms FLOAT              NMS IoU 阈值 0..1（默认 0.45）\n"
        << "  --snapshot PATH          保存首帧带框图，用于 headless 正确性检查\n"
        << "  --no-audio | --audio     关闭/启用原有语音播报\n"
#ifdef RK3588_BLIND_PHASE6_AUDIO
        << "  --no-detection-audio     测试时关闭视觉检测播报，保留 TTS/ASR 服务\n"
        << "  --audio-capture          启用 ALSA + Silero VAD + SenseVoice 输入链路\n"
        << "  --audio-input DEVICE     稳定 ALSA MIC 名称（默认 rockchipnau8822）\n"
        << "  --audio-output DEVICE    ALSA SPK 名称（默认 pulse，共享 NAU8822）\n"
        << "  --vad-model PATH         silero_vad.onnx 路径\n"
        << "  --asr-model PATH         SenseVoice model.int8.onnx 路径\n"
        << "  --asr-tokens PATH        SenseVoice tokens.txt 路径\n"
        << "  --asr-threads N          SenseVoice CPU 线程数 1..4（默认 2）\n"
        << "  --mic-gain keep|max      保留 mixer 或设置 ADC/PGA 最大并回读（默认 keep）\n"
        << "  --tts-backend espeak     TTS 后端（Phase9 当前只允许已验证的 espeak）\n"
        << "  --tts-voice VOICE        eSpeak voice（默认 cmn）\n"
        << "  --tts-volume N           eSpeak 音量 0..200（默认 150）\n"
        << "  --half-duplex-guard-ms N 播放后 ASR 抑制 0..2000 ms（默认 250）\n"
        << "  --tts-test TEXT          启动后投递测试文本；可重复传入验证连续播放\n"
#endif
#ifdef RK3588_BLIND_PHASE7_SAFETY
        << "  --safety-roi L,T,R       道路风险 ROI 归一化坐标（默认 0.25,0.45,0.75）\n"
        << "  --key-classes CSV        风险关键类别（默认 person,bicycle,motorcycle,car,bus,truck）\n"
#endif
#ifdef RK3588_BLIND_PHASE8_MEDIA
        << "  --record PATH           MPP H.264 裸流录像路径\n"
        << "  --no-record             关闭本地录像（Phase8 默认）\n"
        << "  --stream IPv4:PORT      RTP/H.264 经 UDP 推送到 PC\n"
        << "  --no-stream             关闭 PC 推流（Phase8 默认）\n"
        << "  --bitrate BPS           H.264 CBR 码率 64000..100000000\n"
        << "  --gop FRAMES            H.264 GOP 帧数 1..300\n"
        << "  --encode-queue N        编码旁路队列容量 1..32（默认 4）\n"
#endif
        << "  --no-video-output        关闭录像\n"
        << "  --video-output PATH      启用录像并设置输出路径\n";
}

bool ParseInt32(const char *text, int32_t minimum, int32_t maximum, int32_t *value)
{
    if (text == nullptr || value == nullptr || *text == '\0') return false;
    errno = 0;
    char *end = nullptr;
    const long parsed = std::strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || parsed < minimum || parsed > maximum) {
        return false;
    }
    *value = static_cast<int32_t>(parsed);
    return true;
}

bool IsSafeVideoDevice(const std::string &device)
{
    const std::string prefix = "/dev/video";
    if (device.compare(0, prefix.size(), prefix) != 0 || device.size() == prefix.size()) {
        return false;
    }
    return std::all_of(device.begin() + static_cast<std::ptrdiff_t>(prefix.size()),
                       device.end(), [](char character) {
                           return character >= '0' && character <= '9';
                       });
}

#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
bool IsSafeNearCameraDevice(const std::string &device)
{
    rk3588_blind::CameraConfig config;
    config.camera_id = 1U;
    config.role = rk3588_blind::CameraRole::kNear;
    config.name = "microdia_uvc";
    config.device = device;
    config.backend = rk3588_blind::CameraBackend::kGstreamer;
    config.width = 1280;
    config.height = 720;
    config.fps = 30;
    config.infer_fps = runtime_config.infer_fps_near;
    config.pixel_format = "MJPEG";
    std::string error;
    return rk3588_blind::ValidateCameraConfig(config, &error);
}
#endif

bool IsSafeOutputPath(const std::string &path)
{
    return !path.empty() && std::all_of(path.begin(), path.end(), [](char character) {
        return (character >= 'a' && character <= 'z') ||
               (character >= 'A' && character <= 'Z') ||
               (character >= '0' && character <= '9') ||
               character == '_' || character == '-' || character == '.' || character == '/';
    });
}

#ifdef RK3588_BLIND_PHASE6_AUDIO
bool IsSafeAlsaDevice(const std::string &device)
{
    return !device.empty() && device.size() <= 128U &&
           std::all_of(device.begin(), device.end(), [](char character) {
               return (character >= 'a' && character <= 'z') ||
                      (character >= 'A' && character <= 'Z') ||
                      (character >= '0' && character <= '9') ||
                      character == '_' || character == '-' || character == ':' ||
                      character == ',' || character == '=' || character == '.';
           });
}

bool IsSafeTtsText(const std::string &text)
{
    if (text.empty() || text.size() > 1024U) return false;
    return std::none_of(text.begin(), text.end(), [](char character) {
        const unsigned char value = static_cast<unsigned char>(character);
        return value < 0x20U || value == 0x7FU;
    });
}
#endif

bool ParseArguments(int argc, char **argv, ProgramOptions *options)
{
    if (options == nullptr || argc < 2) return false;
    options->model_path = argv[1];
    bool legacy_threads_consumed = false;

    for (int index = 2; index < argc; ++index) {
        const std::string argument = argv[index];
        auto require_value = [&](const char *name) -> const char * {
            if (index + 1 >= argc) {
                std::cerr << "[ERROR] 参数缺少值: " << name << std::endl;
                return nullptr;
            }
            return argv[++index];
        };

        if (argument == "--preprocess") {
            const char *value = require_value("--preprocess");
            if (value == nullptr || !rk3588_blind::ParsePreprocessBackend(value, &runtime_config.preprocess)) {
                std::cerr << "[ERROR] --preprocess 仅支持 opencv 或 rga" << std::endl;
                return false;
            }
        } else if (argument == "--io") {
            const char *value = require_value("--io");
            if (value == nullptr ||
                !rk3588_blind::ParseRknnIoMode(value, &runtime_config.io_mode)) {
                std::cerr << "[ERROR] --io 仅支持 copy 或 zero-copy" << std::endl;
                return false;
            }
        } else if (argument == "--queue") {
            const char *value = require_value("--queue");
            if (value == nullptr ||
                !rk3588_blind::ParseQueuePolicy(value, &runtime_config.queue_policy)) {
                std::cerr << "[ERROR] --queue 仅支持 fifo 或 latest" << std::endl;
                return false;
            }
        } else if (argument == "--worker-cpus") {
            const char *value = require_value("--worker-cpus");
            std::string error;
            if (value == nullptr || !rk3588_blind::ParseCpuList(
                                        value == nullptr ? "" : value,
                                        &options->worker_cpu_ids, &error)) {
                std::cerr << "[ERROR] --worker-cpus 非法: " << error << std::endl;
                return false;
            }
        } else if (argument == "--headless") {
            runtime_config.display = false;
        } else if (argument == "--display") {
            runtime_config.display = true;
        } else if (argument == "--duration") {
            const char *value = require_value("--duration");
            if (value == nullptr || !ParseInt32(value, 0, 86400, &runtime_config.duration_seconds)) {
                std::cerr << "[ERROR] --duration 必须是 0..86400 的整数" << std::endl;
                return false;
            }
        } else if (argument == "--camera") {
            const char *value = require_value("--camera");
            if (value == nullptr || !IsSafeVideoDevice(value)) {
                std::cerr << "[ERROR] --camera 必须匹配 /dev/videoN" << std::endl;
                return false;
            }
            runtime_config.camera_device = value;
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
        } else if (argument == "--near-camera") {
            const char *value = require_value("--near-camera");
            if (value == nullptr || !IsSafeNearCameraDevice(value)) {
                std::cerr << "[ERROR] --near-camera 必须是安全的 /dev/ by-id 路径"
                          << std::endl;
                return false;
            }
            runtime_config.near_camera_device = value;
            runtime_config.near_camera_enabled = true;
        } else if (argument == "--no-near-camera") {
            runtime_config.near_camera_enabled = false;
        } else if (argument == "--dual-display") {
            runtime_config.dual_display = true;
            runtime_config.display = true;
        } else if (argument == "--pair-window-ms") {
            const char *value = require_value("--pair-window-ms");
            if (value == nullptr || !ParseInt32(value, 1, 1000,
                                                &runtime_config.pair_window_ms)) {
                std::cerr << "[ERROR] --pair-window-ms 必须是 1..1000" << std::endl;
                return false;
            }
        } else if (argument == "--pair-queue-size") {
            const char *value = require_value("--pair-queue-size");
            if (value == nullptr || !ParseInt32(value, 1, 64,
                                                &runtime_config.pair_queue_size)) {
                std::cerr << "[ERROR] --pair-queue-size 必须是 1..64" << std::endl;
                return false;
            }
        } else if (argument == "--event-fusion-window-ms") {
            const char *value = require_value("--event-fusion-window-ms");
            if (value == nullptr || !ParseInt32(value, 1, 1000,
                                                &runtime_config.event_fusion_window_ms)) {
                std::cerr << "[ERROR] --event-fusion-window-ms 必须是 1..1000" << std::endl;
                return false;
            }
        } else if (argument == "--infer-fps-front") {
            const char *value = require_value("--infer-fps-front");
            if (value == nullptr || !ParseInt32(value, 1, 30,
                                                &runtime_config.infer_fps_front)) {
                std::cerr << "[ERROR] --infer-fps-front 必须是 1..30" << std::endl;
                return false;
            }
        } else if (argument == "--infer-fps-near") {
            const char *value = require_value("--infer-fps-near");
            if (value == nullptr || !ParseInt32(value, 1, 30,
                                                &runtime_config.infer_fps_near)) {
                std::cerr << "[ERROR] --infer-fps-near 必须是 1..30" << std::endl;
                return false;
            }
            runtime_config.near_inference_enabled = true;
        } else if (argument == "--near-capture-only") {
            runtime_config.near_inference_enabled = false;
#endif
        } else if (argument == "--conf") {
            const char *value = require_value("--conf");
            std::string error;
            if (value == nullptr || !rk3588_blind::ParseFloatInRange(
                                        value == nullptr ? "" : value, 0.0F, 1.0F,
                                        &runtime_config.confidence_threshold, &error)) {
                std::cerr << "[ERROR] --conf 非法: " << error << std::endl;
                return false;
            }
        } else if (argument == "--nms") {
            const char *value = require_value("--nms");
            std::string error;
            if (value == nullptr || !rk3588_blind::ParseFloatInRange(
                                        value == nullptr ? "" : value, 0.0F, 1.0F,
                                        &runtime_config.nms_threshold, &error)) {
                std::cerr << "[ERROR] --nms 非法: " << error << std::endl;
                return false;
            }
        } else if (argument == "--snapshot") {
            const char *value = require_value("--snapshot");
            if (value == nullptr || !IsSafeOutputPath(value)) {
                std::cerr << "[ERROR] --snapshot 路径包含非法字符" << std::endl;
                return false;
            }
            runtime_config.snapshot_path = value;
        } else if (argument == "--no-audio") {
            enable_audio_output = false;
        } else if (argument == "--audio") {
            enable_audio_output = true;
#ifdef RK3588_BLIND_PHASE6_AUDIO
        } else if (argument == "--no-detection-audio") {
            enable_detection_audio_output = false;
        } else if (argument == "--detection-audio") {
            enable_detection_audio_output = true;
        } else if (argument == "--audio-capture") {
            runtime_config.audio_capture = true;
        } else if (argument == "--no-audio-capture") {
            runtime_config.audio_capture = false;
        } else if (argument == "--audio-input") {
            const char *value = require_value("--audio-input");
            if (value == nullptr || !IsSafeAlsaDevice(value)) {
                std::cerr << "[ERROR] --audio-input 包含非法 ALSA 设备字符" << std::endl;
                return false;
            }
            runtime_config.audio_input_device = value;
        } else if (argument == "--audio-output") {
            const char *value = require_value("--audio-output");
            if (value == nullptr || !IsSafeAlsaDevice(value)) {
                std::cerr << "[ERROR] --audio-output 包含非法 ALSA 设备字符" << std::endl;
                return false;
            }
            runtime_config.audio_output_device = value;
        } else if (argument == "--vad-model") {
            const char *value = require_value("--vad-model");
            if (value == nullptr || !IsSafeOutputPath(value)) {
                std::cerr << "[ERROR] --vad-model 路径包含非法字符" << std::endl;
                return false;
            }
            runtime_config.vad_model_path = value;
        } else if (argument == "--asr-model") {
            const char *value = require_value("--asr-model");
            if (value == nullptr || !IsSafeOutputPath(value)) {
                std::cerr << "[ERROR] --asr-model 路径包含非法字符" << std::endl;
                return false;
            }
            runtime_config.asr_model_path = value;
        } else if (argument == "--asr-tokens") {
            const char *value = require_value("--asr-tokens");
            if (value == nullptr || !IsSafeOutputPath(value)) {
                std::cerr << "[ERROR] --asr-tokens 路径包含非法字符" << std::endl;
                return false;
            }
            runtime_config.asr_tokens_path = value;
        } else if (argument == "--asr-threads") {
            const char *value = require_value("--asr-threads");
            if (value == nullptr || !ParseInt32(value, 1, 4, &runtime_config.asr_threads)) {
                std::cerr << "[ERROR] --asr-threads 必须是 1..4 的整数" << std::endl;
                return false;
            }
        } else if (argument == "--mic-gain") {
            const char *value = require_value("--mic-gain");
            std::string error;
            if (value == nullptr || !rk3588_blind::ParseMicGainMode(
                                        value == nullptr ? "" : value,
                                        &runtime_config.mic_gain_mode, &error)) {
                std::cerr << "[ERROR] --mic-gain 非法: " << error << std::endl;
                return false;
            }
        } else if (argument == "--tts-backend") {
            const char *value = require_value("--tts-backend");
            if (value == nullptr || std::string(value) != "espeak") {
                std::cerr << "[ERROR] --tts-backend 当前仅支持 espeak" << std::endl;
                return false;
            }
            runtime_config.tts_backend = value;
        } else if (argument == "--tts-voice") {
            const char *value = require_value("--tts-voice");
            if (value == nullptr || !IsSafeAlsaDevice(value)) {
                std::cerr << "[ERROR] --tts-voice 包含非法字符" << std::endl;
                return false;
            }
            runtime_config.tts_voice = value;
        } else if (argument == "--tts-volume") {
            const char *value = require_value("--tts-volume");
            if (value == nullptr || !ParseInt32(value, 0, 200, &runtime_config.tts_volume)) {
                std::cerr << "[ERROR] --tts-volume 必须是 0..200 的整数" << std::endl;
                return false;
            }
        } else if (argument == "--half-duplex-guard-ms") {
            const char *value = require_value("--half-duplex-guard-ms");
            int32_t guard_ms = 0;
            if (value == nullptr || !ParseInt32(value, 0, 2000, &guard_ms)) {
                std::cerr << "[ERROR] --half-duplex-guard-ms 必须是 0..2000" << std::endl;
                return false;
            }
            runtime_config.half_duplex_guard_ms = static_cast<uint32_t>(guard_ms);
        } else if (argument == "--tts-test") {
            const char *value = require_value("--tts-test");
            if (value == nullptr || !IsSafeTtsText(value)) {
                std::cerr << "[ERROR] --tts-test 必须是 1..1024 字节且不含控制字符" << std::endl;
                return false;
            }
            options->tts_test_messages.emplace_back(value);
#endif
#ifdef RK3588_BLIND_PHASE7_SAFETY
        } else if (argument == "--safety-roi") {
            const char *value = require_value("--safety-roi");
            rk3588_blind::SafetyRoiConfig roi;
            std::string error;
            if (value == nullptr || !rk3588_blind::ParseSafetyRoi(
                                        value == nullptr ? "" : value, &roi, &error)) {
                std::cerr << "[ERROR] --safety-roi 非法: " << error << std::endl;
                return false;
            }
            runtime_config.safety.roi_left = roi.left;
            runtime_config.safety.roi_top = roi.top;
            runtime_config.safety.roi_right = roi.right;
        } else if (argument == "--key-classes") {
            const char *value = require_value("--key-classes");
            std::string error;
            if (value == nullptr || !rk3588_blind::ParseKeyClasses(
                                        value == nullptr ? "" : value,
                                        &runtime_config.safety.key_classes, &error)) {
                std::cerr << "[ERROR] --key-classes 非法: " << error << std::endl;
                return false;
            }
#endif
#ifdef RK3588_BLIND_PHASE8_MEDIA
        } else if (argument == "--record") {
            const char *value = require_value("--record");
            if (value == nullptr || !IsSafeOutputPath(value)) {
                std::cerr << "[ERROR] --record 路径包含非法字符" << std::endl;
                return false;
            }
            phase8_media_config.record_path = value;
        } else if (argument == "--no-record") {
            phase8_media_config.record_path.clear();
        } else if (argument == "--stream") {
            const char *value = require_value("--stream");
            std::string error;
            if (value == nullptr || !rk3588_blind::ParseStreamEndpoint(
                                        value == nullptr ? "" : value,
                                        &phase8_media_config.stream, &error)) {
                std::cerr << "[ERROR] --stream 非法: " << error << std::endl;
                return false;
            }
            phase8_media_config.stream_enabled = true;
        } else if (argument == "--no-stream") {
            phase8_media_config.stream_enabled = false;
        } else if (argument == "--bitrate") {
            const char *value = require_value("--bitrate");
            if (value == nullptr || !ParseInt32(value, 64000, 100000000,
                                                &phase8_media_config.bitrate)) {
                std::cerr << "[ERROR] --bitrate 必须是 64000..100000000" << std::endl;
                return false;
            }
        } else if (argument == "--gop") {
            const char *value = require_value("--gop");
            if (value == nullptr || !ParseInt32(value, 1, 300, &phase8_media_config.gop)) {
                std::cerr << "[ERROR] --gop 必须是 1..300" << std::endl;
                return false;
            }
        } else if (argument == "--encode-queue") {
            const char *value = require_value("--encode-queue");
            int32_t capacity = 0;
            if (value == nullptr || !ParseInt32(value, 1, 32, &capacity)) {
                std::cerr << "[ERROR] --encode-queue 必须是 1..32" << std::endl;
                return false;
            }
            phase8_media_config.queue_capacity = static_cast<size_t>(capacity);
#endif
        } else if (argument == "--no-video-output") {
            enable_video_output = false;
        } else if (argument == "--video-output") {
            const char *value = require_value("--video-output");
            if (value == nullptr || !IsSafeOutputPath(value)) {
                std::cerr << "[ERROR] --video-output 路径含 GStreamer 非法字符" << std::endl;
                return false;
            }
            output_video_path = value;
            enable_video_output = true;
        } else if (argument == "--help") {
            return false;
        } else if (!legacy_threads_consumed && argument.compare(0, 2, "--") != 0) {
            if (!ParseInt32(argument.c_str(), 1, 3, &options->num_threads)) {
                std::cerr << "[ERROR] num_threads 必须是 1..3 的整数" << std::endl;
                return false;
            }
            legacy_threads_consumed = true;
        } else {
            std::cerr << "[ERROR] 未知参数: " << argument << std::endl;
            return false;
        }
    }
    if (runtime_config.io_mode == rk3588_blind::RknnIoMode::kZeroCopy &&
        runtime_config.preprocess != rk3588_blind::PreprocessBackend::kRga) {
        std::cerr << "[ERROR] zero-copy 当前仅支持 --preprocess rga" << std::endl;
        return false;
    }
#ifdef RK3588_BLIND_PHASE6_AUDIO
    if (runtime_config.audio_capture &&
        (runtime_config.vad_model_path.empty() || runtime_config.asr_model_path.empty() ||
         runtime_config.asr_tokens_path.empty())) {
        std::cerr << "[ERROR] --audio-capture 必须同时提供 --vad-model、--asr-model、--asr-tokens"
                  << std::endl;
        return false;
    }
#endif
#ifdef RK3588_BLIND_PHASE8_MEDIA
    phase8_media_config.width = rk3588_blind::kMediaWidth;
    phase8_media_config.height = rk3588_blind::kMediaHeight;
    phase8_media_config.fps = rk3588_blind::kMediaFps;
#endif
    if (!IsSafeOutputPath(options->model_path)) {
        std::cerr << "[ERROR] model_path 路径包含非法字符" << std::endl;
        return false;
    }
    return true;
}

}  // namespace

int main(int argc, char* argv[])
{
    for (int index = 1; index < argc; ++index) {
        if (std::string(argv[index]) == "--help") {
            PrintUsage(argv[0]);
            return EXIT_SUCCESS;
        }
    }
    ProgramOptions options;
    if (!ParseArguments(argc, argv, &options)) {
        PrintUsage(argv[0]);
        return EXIT_FAILURE;
    }
#ifdef RK3588_BLIND_PHASE7_SAFETY
    phase7_safety_engine.reset(new (std::nothrow)
        rk3588_blind::SafetyEventEngine(&phase7_scene_state, runtime_config.safety));
    if (!phase7_safety_engine) {
        std::cerr << "[ERROR] SafetyEventEngine 内存分配失败" << std::endl;
        return EXIT_FAILURE;
    }
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
    rk3588_blind::SafetyEngineConfig near_safety = runtime_config.safety;
    near_safety.camera_role = rk3588_blind::CameraRole::kNear;
    phase11_near_safety_engine.reset(new (std::nothrow)
        rk3588_blind::SafetyEventEngine(&phase11_near_scene_state,
                                        std::move(near_safety)));
    rk3588_blind::MultiCameraFusionConfig fusion_config;
    fusion_config.fusion_window =
        std::chrono::milliseconds(runtime_config.event_fusion_window_ms);
    phase11_event_fusion.reset(new (std::nothrow)
        rk3588_blind::MultiCameraEventFusion(fusion_config));
    if (runtime_config.near_camera_enabled) {
        phase11_frame_sync.reset(new (std::nothrow) rk3588_blind::FramePairSynchronizer(
            static_cast<size_t>(runtime_config.pair_queue_size),
            static_cast<uint64_t>(runtime_config.pair_window_ms) * 1000000ULL));
    }
    if (!phase11_near_safety_engine || !phase11_event_fusion ||
        (runtime_config.near_camera_enabled && !phase11_frame_sync)) {
        std::cerr << "[ERROR] Phase11 多摄核心对象内存分配失败" << std::endl;
        return EXIT_FAILURE;
    }
#endif
#endif

    std::signal(SIGINT, handle_termination_signal);
    std::signal(SIGTERM, handle_termination_signal);
    init_fps();
    std::cout << "[INFO] RK3588 视觉链路启动"
              << " model=" << options.model_path
              << " workers=" << options.num_threads
              << " preprocess=" << rk3588_blind::PreprocessBackendName(runtime_config.preprocess)
              << " io_mode=" << rk3588_blind::RknnIoModeName(runtime_config.io_mode)
              << " queue=" << rk3588_blind::QueuePolicyName(runtime_config.queue_policy)
              << " worker_cpus=" << rk3588_blind::FormatCpuList(options.worker_cpu_ids)
              << " display=" << runtime_config.display
              << " conf=" << runtime_config.confidence_threshold
              << " nms=" << runtime_config.nms_threshold
              << " audio=" << enable_audio_output.load()
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
              << " front_camera=" << runtime_config.camera_device
              << " near_enabled=" << runtime_config.near_camera_enabled
              << " near_camera=" << runtime_config.near_camera_device
              << " dual_display=" << runtime_config.dual_display
              << " pair_window_ms=" << runtime_config.pair_window_ms
              << " pair_queue_size=" << runtime_config.pair_queue_size
              << " event_fusion_window_ms=" << runtime_config.event_fusion_window_ms
              << " infer_fps_front=" << runtime_config.infer_fps_front
              << " infer_fps_near=" << runtime_config.infer_fps_near
              << " near_inference=" << runtime_config.near_inference_enabled
#endif
#ifdef RK3588_BLIND_PHASE6_AUDIO
              << " audio_capture=" << runtime_config.audio_capture
              << " detection_audio=" << enable_detection_audio_output.load()
              << " audio_input=" << runtime_config.audio_input_device
              << " audio_output=" << runtime_config.audio_output_device
              << " asr_threads=" << runtime_config.asr_threads
              << " mic_gain=" << rk3588_blind::MicGainModeName(runtime_config.mic_gain_mode)
              << " tts_backend=" << runtime_config.tts_backend
              << " tts_voice=" << runtime_config.tts_voice
              << " tts_volume=" << runtime_config.tts_volume
              << " half_duplex_guard_ms=" << runtime_config.half_duplex_guard_ms
#endif
#ifdef RK3588_BLIND_PHASE7_SAFETY
              << " safety_roi=" << runtime_config.safety.roi_left << ","
              << runtime_config.safety.roi_top << "," << runtime_config.safety.roi_right
              << " key_classes=" << runtime_config.safety.key_classes.size()
#endif
              << " video_output=" << enable_video_output.load()
#ifdef RK3588_BLIND_PHASE8_MEDIA
              << " record=" << (phase8_media_config.record_path.empty()
                                      ? "off" : phase8_media_config.record_path)
              << " stream=" << (phase8_media_config.stream_enabled
                                      ? phase8_media_config.stream.host + ":" +
                                            std::to_string(phase8_media_config.stream.port)
                                      : "off")
              << " bitrate=" << phase8_media_config.bitrate
              << " gop=" << phase8_media_config.gop
              << " encode_queue=" << phase8_media_config.queue_capacity
#endif
              << " duration_s=" << runtime_config.duration_seconds << std::endl;

    Yolov5ThreadPool pool;
    thread_pool = &pool;
    if (!pool.Init(options.model_path, options.num_threads,
                   runtime_config.queue_policy, runtime_config.io_mode,
                   options.worker_cpu_ids)) {
        std::cerr << "[ERROR] 推理线程池初始化失败" << std::endl;
        thread_pool = nullptr;
        return EXIT_FAILURE;
    }

    Yolov5Model *model = pool.GetFirstModel();
    if (model == nullptr || model->GetInputWidth() <= 0 || model->GetInputHeight() <= 0) {
        std::cerr << "[ERROR] 模型输入信息不可用" << std::endl;
        pool.Stop();
        thread_pool = nullptr;
        return EXIT_FAILURE;
    }
    const auto &output_atts = model->GetOutputAtts();
    if (output_atts.size() < 3U) {
        std::cerr << "[ERROR] 模型输出 tensor 少于 3 个: count="
                  << output_atts.size() << std::endl;
        pool.Stop();
        thread_pool = nullptr;
        return EXIT_FAILURE;
    }

    std::vector<int32_t> qnt_zps;
    std::vector<float> qnt_scales;
    for (size_t index = 0; index < 3U; ++index) {
        qnt_zps.push_back(output_atts[index].zp);
        qnt_scales.push_back(output_atts[index].scale);
    }

    if (runtime_config.display) {
        try {
            namedWindow(
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
                runtime_config.dual_display ? "Phase11 Dual Camera" :
#endif
                "YOLOv5 Object Detection", WINDOW_AUTOSIZE);
        } catch (const cv::Exception &error) {
            std::cerr << "[ERROR] 创建显示窗口失败，请使用 --headless: "
                      << error.what() << std::endl;
            pool.Stop();
            thread_pool = nullptr;
            return EXIT_FAILURE;
        }
    }

#ifndef RK3588_BLIND_PHASE6_AUDIO
    std::thread audio_thread;
#endif
    std::thread video_thread;
#ifdef RK3588_BLIND_PHASE8_MEDIA
    std::unique_ptr<rk3588_blind::MediaService> media_service;
    const bool media_enabled = !phase8_media_config.record_path.empty() ||
                               phase8_media_config.stream_enabled;
    if (media_enabled) {
        media_service.reset(new (std::nothrow)
                                rk3588_blind::MediaService(phase8_media_config));
        std::string media_error;
        if (!media_service || !media_service->Start(&media_error)) {
            std::cerr << "[ERROR] Phase8 媒体服务初始化失败: " << media_error << std::endl;
            if (runtime_config.display) cv::destroyAllWindows();
            pool.Stop();
            thread_pool = nullptr;
            return EXIT_FAILURE;
        }
        phase8_media_service.store(media_service.get(), std::memory_order_release);
    }
#endif
#ifdef RK3588_BLIND_PHASE6_AUDIO
    std::unique_ptr<rk3588_blind::AudioService> audio_service;
    if (enable_audio_output || runtime_config.audio_capture) {
        rk3588_blind::AudioServiceConfig audio_config;
        audio_config.enable_capture = runtime_config.audio_capture;
        audio_config.enable_playback = enable_audio_output;
#ifdef RK3588_BLIND_PHASE7_SAFETY
        // Phase7 由 SafetyCommandRouter 处理“停止”，只取消非关键语音，不能误停 DANGER。
        audio_config.auto_stop_command = false;
#endif
        audio_config.capture.device = runtime_config.audio_input_device;
        audio_config.capture.set_hardware_gain_max =
            runtime_config.mic_gain_mode == rk3588_blind::MicGainMode::kMax;
        audio_config.playback.device = runtime_config.audio_output_device;
        audio_config.playback.voice = runtime_config.tts_voice;
        audio_config.playback.volume = runtime_config.tts_volume;
        audio_config.vad_asr.vad_model = runtime_config.vad_model_path;
        audio_config.vad_asr.asr_model = runtime_config.asr_model_path;
        audio_config.vad_asr.tokens = runtime_config.asr_tokens_path;
        audio_config.vad_asr.num_threads = runtime_config.asr_threads;
        audio_config.half_duplex_guard_ms = runtime_config.half_duplex_guard_ms;
        audio_service.reset(new (std::nothrow) rk3588_blind::AudioService(std::move(audio_config)));
        std::string audio_error;
        rk3588_blind::AudioService::ResultCallback asr_callback;
#ifdef RK3588_BLIND_PHASE7_SAFETY
        if (audio_service) {
            asr_callback = [service = audio_service.get()](const rk3588_blind::AsrResult &result) {
                const rk3588_blind::SafetyCommandResponse response =
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
                    rk3588_blind::RouteMultiCameraSafetyCommand(
                        result.command, phase7_scene_state, phase11_near_scene_state,
                        *phase11_event_fusion);
#else
                    rk3588_blind::RouteSafetyCommand(result.command, phase7_scene_state);
#endif
                if (!response.handled) {
                    std::cout << "SAFETY_COMMAND command="
                              << rk3588_blind::VoiceCommandName(result.command)
                              << " handled=0" << std::endl;
                    return;
                }
                bool accepted = true;
                switch (response.action) {
                case rk3588_blind::SafetyCommandAction::kSpeak:
                    accepted = service->Speak(response.text, rk3588_blind::kAudioPriorityNormal,
                                              result.completed_at);
                    if (accepted) phase7_scene_state.RecordAnnouncement(response.text);
                    break;
                case rk3588_blind::SafetyCommandAction::kRepeatLast:
                    accepted = service->RepeatLast();
                    break;
                case rk3588_blind::SafetyCommandAction::kCancelNoncritical:
                    service->CancelNoncritical();
                    break;
                case rk3588_blind::SafetyCommandAction::kNone:
                default:
                    accepted = false;
                    break;
                }
                const double command_to_tts_ms = std::chrono::duration<double, std::milli>(
                    PipelineClock::now() - result.completed_at).count();
                std::cout << std::fixed << std::setprecision(3)
                          << "SAFETY_COMMAND command="
                          << rk3588_blind::VoiceCommandName(result.command)
                          << " handled=1 action=" << static_cast<int32_t>(response.action)
                          << " accepted=" << (accepted ? 1 : 0)
                          << " command_to_tts_enqueue_ms=" << command_to_tts_ms << std::endl;
                if (!accepted) {
                    std::cerr << "[WARN] Phase7 命令响应未执行: command="
                              << rk3588_blind::VoiceCommandName(result.command) << std::endl;
                }
            };
        }
#else
        asr_callback = [](const rk3588_blind::AsrResult &) {};
#endif
        if (!audio_service || !audio_service->Start(std::move(asr_callback), &audio_error)) {
            std::cerr << "[ERROR] Phase6 音频服务初始化失败: " << audio_error << std::endl;
            if (runtime_config.display) cv::destroyAllWindows();
            pool.Stop();
            thread_pool = nullptr;
            return EXIT_FAILURE;
        }
        phase6_audio_service.store(audio_service.get(), std::memory_order_release);
        for (const std::string &message : options.tts_test_messages) {
            if (!audio_service->Speak(message)) {
                std::cerr << "[ERROR] 启动 TTS 测试消息未接受" << std::endl;
                phase6_audio_service.store(nullptr, std::memory_order_release);
                audio_service->Stop();
                if (runtime_config.display) cv::destroyAllWindows();
                pool.Stop();
                thread_pool = nullptr;
                return EXIT_FAILURE;
            }
        }
    }
#else
    if (enable_audio_output) audio_thread = std::thread(audio_output_thread);
#endif
    if (enable_video_output) video_thread = std::thread(video_writer_thread);

    rk3588_blind::CameraConfig front_camera;
    front_camera.device = runtime_config.camera_device;
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
    front_camera.infer_fps = runtime_config.infer_fps_front;
#endif
    std::thread front_capture_thread(read_thread, front_camera, true,
                                     model->GetInputHeight(), model->GetInputWidth(),
                                     runtime_config.confidence_threshold,
                                     runtime_config.nms_threshold, qnt_zps, qnt_scales);
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
    std::thread near_capture_thread;
    if (runtime_config.near_camera_enabled) {
        rk3588_blind::CameraConfig near_camera;
        near_camera.camera_id = 1U;
        near_camera.role = rk3588_blind::CameraRole::kNear;
        near_camera.name = "microdia_uvc";
        near_camera.device = runtime_config.near_camera_device;
        near_camera.backend = rk3588_blind::CameraBackend::kGstreamer;
        near_camera.width = 1280;
        near_camera.height = 720;
        near_camera.fps = 30;
        near_camera.pixel_format = "MJPEG";
        near_camera.infer_fps = runtime_config.infer_fps_near;
        near_capture_thread = std::thread(read_thread, near_camera, false,
                                          model->GetInputHeight(), model->GetInputWidth(),
                                          runtime_config.confidence_threshold,
                                          runtime_config.nms_threshold, qnt_zps, qnt_scales);
    }
#endif
    front_capture_thread.join();
    end_reading = true;
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
    if (near_capture_thread.joinable()) near_capture_thread.join();
#endif

#ifdef RK3588_BLIND_PHASE8_MEDIA
    phase8_media_service.store(nullptr, std::memory_order_release);
#endif

    // 给单槽中最后一帧一个被 worker 领取的机会；Stop 会等待已开始的推理完成。
    const auto drain_deadline = PipelineClock::now() + std::chrono::seconds(2);
    while (pool.GetStats().queued > 0U && PipelineClock::now() < drain_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    pool.Stop();
    thread_pool = nullptr;

    end_reading = true;
    video_queue.stop();
#ifdef RK3588_BLIND_PHASE6_AUDIO
    phase6_audio_service.store(nullptr, std::memory_order_release);
    if (audio_service) audio_service->Stop();
#else
    audio_queue.stop();
#endif
    if (video_thread.joinable()) video_thread.join();
#ifdef RK3588_BLIND_PHASE8_MEDIA
    if (media_service) media_service->Stop();
#endif
#ifndef RK3588_BLIND_PHASE6_AUDIO
    if (audio_thread.joinable()) audio_thread.join();
#endif
    if (runtime_config.display) cv::destroyAllWindows();

    const ThreadPoolStats stats = pool.GetStats();
    const std::vector<WorkerPerformanceStats> worker_stats = pool.GetWorkerStats();
    const bool worker_stats_complete =
        worker_stats.size() == static_cast<size_t>(options.num_threads);
    const bool workers_drained = worker_stats_complete &&
        std::all_of(worker_stats.begin(), worker_stats.end(),
                    [](const WorkerPerformanceStats &worker) {
                        return worker.pending_tasks == 0U;
                    });
    for (const WorkerPerformanceStats &worker : worker_stats) {
        std::cout << std::fixed << std::setprecision(3)
                  << "WORKER_SUMMARY worker_id=" << worker.worker_id
                  << " core_id=" << worker.core_id
                  << " cpu_id=" << worker.cpu_id
                  << " core_mask_bound=" << (worker.core_mask_bound ? 1 : 0)
                  << " tasks=" << worker.processed_tasks
                  << " pending=" << worker.pending_tasks
                  << " inference_avg_ms=" << worker.average_inference_ms
                  << std::endl;
    }
    if (!workers_drained) {
        std::cerr << "[ERROR] worker 统计不完整或退出时任务未排空: expected_workers="
                  << options.num_threads << ", actual_workers=" << worker_stats.size()
                  << std::endl;
    }
    std::cout << "SUMMARY captured=" << captured_frames.load()
              << " submitted=" << submitted_frames.load()
              << " processed=" << processed_frames.load()
              << " overwritten=" << stats.overwritten
              << " fifo_dropped=" << stats.fifo_dropped
              << " inference_failures=" << stats.inference_failures
              << " preprocess_failures=" << stats.preprocess_failures
              << " workers_drained=" << (workers_drained ? 1 : 0)
              << " capture_runtime_ms="
              << static_cast<double>(capture_runtime_us.load()) / 1000.0
              << std::endl;
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
    const rk3588_blind::FramePairStats sync_stats = phase11_frame_sync
        ? phase11_frame_sync->GetStats() : rk3588_blind::FramePairStats{};
    const rk3588_blind::MultiCameraFusionStats fusion_stats = phase11_event_fusion
        ? phase11_event_fusion->GetStats() : rk3588_blind::MultiCameraFusionStats{};
    std::cout << std::fixed << std::setprecision(3)
              << "CAMERA_SUMMARY front_captured=" << phase11_captured_by_camera[0].load()
              << " near_captured=" << phase11_captured_by_camera[1].load()
              << " front_submitted=" << stats.submitted_by_camera[0]
              << " near_submitted=" << stats.submitted_by_camera[1]
              << " front_processed=" << stats.completed_by_camera[0]
              << " near_processed=" << stats.completed_by_camera[1]
              << " front_overwritten=" << stats.overwritten_by_camera[0]
              << " near_overwritten=" << stats.overwritten_by_camera[1]
              << " front_capture_failures=" << phase11_capture_failures[0].load()
              << " near_capture_failures=" << phase11_capture_failures[1].load()
              << " near_available_at_exit=" << phase11_near_available.load()
              << " scheduler_front_tasks=" << stats.camera_scheduler.selected[0]
              << " scheduler_near_tasks=" << stats.camera_scheduler.selected[1]
              << " scheduler_front_starvation="
              << stats.camera_scheduler.starvation_count[0]
              << " scheduler_near_starvation="
              << stats.camera_scheduler.starvation_count[1] << std::endl;
    std::cout << "SYNC_SUMMARY matched=" << sync_stats.matched
              << " pair_match_rate=" << sync_stats.match_rate
              << " pair_delta_p50_ms=" << sync_stats.delta_p50_ms
              << " pair_delta_p95_ms=" << sync_stats.delta_p95_ms
              << " pair_delta_p99_ms=" << sync_stats.delta_p99_ms
              << " pair_delta_max_ms=" << sync_stats.max_delta_ms
              << " pair_drop_front=" << sync_stats.drop_front
              << " pair_drop_near=" << sync_stats.drop_near << std::endl;
    std::cout << "FUSION_SUMMARY candidates=" << fusion_stats.candidates
              << " emitted=" << fusion_stats.emitted
              << " fused=" << fusion_stats.fused
              << " duplicate_suppressed=" << fusion_stats.duplicate_suppressed
              << " last_fusion_latency_ms=" << fusion_stats.last_fusion_latency_ms
              << std::endl;
#endif
#ifdef RK3588_BLIND_PHASE7_SAFETY
    const rk3588_blind::SafetyEngineStats safety_stats = phase7_safety_engine
        ? phase7_safety_engine->GetStats() : rk3588_blind::SafetyEngineStats{};
    const rk3588_blind::SceneSnapshot final_scene = phase7_scene_state.Snapshot();
    std::cout << std::fixed << std::setprecision(3)
              << "SAFETY_SUMMARY frames=" << safety_stats.frames
              << " invalid_detections=" << safety_stats.invalid_detections
              << " event_candidates=" << safety_stats.event_candidates
              << " events_emitted=" << safety_stats.events_emitted
              << " events_suppressed=" << safety_stats.events_suppressed
              << " evaluation_failures=" << phase7_safety_failures.load()
              << " safety_engine_ms=" << safety_stats.last_evaluation_ms
              << " final_level=" << rk3588_blind::SafetyLevelName(final_scene.safety_level)
              << " scene_generation=" << final_scene.generation << std::endl;
#ifdef RK3588_BLIND_PHASE11_MULTI_CAMERA
    const rk3588_blind::SafetyEngineStats near_safety_stats =
        phase11_near_safety_engine ? phase11_near_safety_engine->GetStats()
                                   : rk3588_blind::SafetyEngineStats{};
    const rk3588_blind::SceneSnapshot near_final_scene = phase11_near_scene_state.Snapshot();
    std::cout << "NEAR_SAFETY_SUMMARY frames=" << near_safety_stats.frames
              << " invalid_detections=" << near_safety_stats.invalid_detections
              << " event_candidates=" << near_safety_stats.event_candidates
              << " events_emitted=" << near_safety_stats.events_emitted
              << " events_suppressed=" << near_safety_stats.events_suppressed
              << " final_level="
              << rk3588_blind::SafetyLevelName(near_final_scene.safety_level)
              << " scene_generation=" << near_final_scene.generation << std::endl;
#endif
#endif
#ifdef RK3588_BLIND_PHASE8_MEDIA
    rk3588_blind::MediaStats media_stats;
    bool media_runtime_failure = false;
    if (media_service) {
        media_stats = media_service->GetStats();
        media_runtime_failure = media_service->HasRuntimeFailure();
    }
    std::cout << std::fixed << std::setprecision(3)
              << "MEDIA_SUMMARY enabled=" << (media_service ? 1 : 0)
              << " submitted=" << media_stats.submitted
              << " dropped=" << media_stats.dropped
              << " encoded=" << media_stats.encoded
              << " encoded_bytes=" << media_stats.encoded_bytes
              << " encode_failures=" << media_stats.encode_failures
              << " file_failures=" << media_stats.file_failures
              << " stream_failures=" << media_stats.stream_failures
              << " copy_failures=" << phase8_media_copy_failures.load()
              << " queue_high_watermark=" << media_stats.queue_high_watermark
              << " encode_fps=" << media_stats.encode_fps
              << " bitrate_bps=" << media_stats.bitrate_bps << std::endl;
#endif
    return stats.inference_failures == 0U && stats.preprocess_failures == 0U &&
                   workers_drained
#ifdef RK3588_BLIND_PHASE7_SAFETY
                   && phase7_safety_failures.load(std::memory_order_relaxed) == 0U
#endif
#ifdef RK3588_BLIND_PHASE8_MEDIA
                   && !media_runtime_failure &&
                   phase8_media_copy_failures.load(std::memory_order_relaxed) == 0U
#endif
               ? EXIT_SUCCESS : EXIT_FAILURE;
}

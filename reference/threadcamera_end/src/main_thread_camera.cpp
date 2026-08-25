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

static atomic<bool> enable_video_output(true);
static string output_video_path = "./output.avi";

static std::atomic<bool> enable_audio_output(true);
static bool calibration_mode = false;  // 标定模式标志

// 距离滤波和平滑处理
struct DistanceFilter {
    std::map<std::string, std::deque<float>> distance_history;
    std::map<std::string, float> filtered_distances;
    const int max_history_size = 5;
    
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

void draw_detection_results(Mat& img, const detect_result_group_t& detect_result_group) {
    char text[256];
    for (int i = 0; i < detect_result_group.count; i++) {
        const detect_result_t* det_result = &detect_result_group.results[i];
        int x1 = det_result->box.left;
        int y1 = det_result->box.top;
        int x2 = det_result->box.right;
        int y2 = det_result->box.bottom;
        
        // 计算距离并应用滤波
        float raw_distance = calculate_distance(det_result, camera_params);
        float filtered_distance = distance_filter.get_filtered_distance(det_result->name, raw_distance);
        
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
    system("aplay -l");
    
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
void inference_callback(int task_id, const std::vector<std::vector<int8_t>>& outputs, cv::Mat origin_img,
                       int model_in_h, int model_in_w, float conf_thresh, float nms_thresh,
                       std::vector<int32_t> qnt_zps, std::vector<float> qnt_scales,
                       std::chrono::high_resolution_clock::time_point t_start,
                       std::chrono::high_resolution_clock::time_point t_after_capture,
                       std::chrono::high_resolution_clock::time_point t_after_preprocess) {
    auto t_before_post = std::chrono::high_resolution_clock::now();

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
    float scale_w = (float)model_in_w / origin_img.cols;
    float scale_h = (float)model_in_h / origin_img.rows;
    post_process(out0, out1, out2, model_in_h, model_in_w, conf_thresh, nms_thresh,
                 scale_w, scale_h, qnt_zps, qnt_scales, &detect_result_group);

    auto t_after_post = std::chrono::high_resolution_clock::now();

    // 3. 画框
    draw_detection_results(origin_img, detect_result_group);

    // 4. FPS统计和显示
    float current_fps = calculate_real_time_fps();
    
    // 在图像上添加FPS信息
    cv::putText(origin_img, cv::format("FPS: %.1f", current_fps), cv::Point(10, 30),
                cv::FONT_HERSHEY_SIMPLEX, 0.7, cv::Scalar(0, 255, 0), 2);
    
    // 添加检测到的目标数量
    cv::putText(origin_img, cv::format("Objects: %d", detect_result_group.count), cv::Point(10, 60),
                cv::FONT_HERSHEY_SIMPLEX, 0.6, cv::Scalar(255, 255, 0), 2);
    
    // 添加距离精度信息和调试信息
    if (detect_result_group.count > 0) {
        cv::putText(origin_img, cv::format("Distance Precision: %.1f%%", 
                    detect_result_group.results[0].prop * 100), cv::Point(10, 90),
                    cv::FONT_HERSHEY_SIMPLEX, 0.5, cv::Scalar(0, 255, 255), 2);
        
        // 显示焦距信息用于调试
        cv::putText(origin_img, cv::format("Focal: %.0fpx", camera_params.focal_length_px), 
                    cv::Point(10, 120), cv::FONT_HERSHEY_SIMPLEX, 0.5, cv::Scalar(255, 0, 255), 2);
    }

    // 5. 显示
    cv::imshow("YOLOv5 Object Detection", origin_img);
    int key = cv::waitKey(1);
    if (key == 27) end_reading = true;
    
    // 摄像头标定功能
    if (key == 'c' || key == 'C') {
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
    if (key == 'f' || key == 'F') {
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

    auto t_after_display = std::chrono::high_resolution_clock::now();

   // 6. 生成语音提示和检测信息
    std::string detection_info;
    if (detect_result_group.count > 0 && enable_audio_output) {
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
            // 优化延迟：只保留最新播报内容
            audio_queue.clear();
            audio_queue.push(std::move(audio_text));
        }
    }

    // 7. 写视频
    if (enable_video_output) {
        video_queue.push(std::move(origin_img));
    }

    // 8. 耗时统计
    double t_display = std::chrono::duration_cast<std::chrono::milliseconds>(t_after_display - t_after_post).count();
    double t_capture = std::chrono::duration_cast<std::chrono::milliseconds>(t_after_capture - t_start).count();
    double t_preprocess = std::chrono::duration_cast<std::chrono::milliseconds>(t_after_preprocess - t_after_capture).count();
    double t_infer = std::chrono::duration_cast<std::chrono::milliseconds>(t_before_post - t_after_preprocess).count();
    double t_post = std::chrono::duration_cast<std::chrono::milliseconds>(t_after_post - t_before_post).count();

    // 统计与定期打印
    sum_capture += t_capture;
    sum_preprocess += t_preprocess;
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
            for (int i = 0; i < task_counts.size(); ++i) {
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

// 读取视频帧线程
void read_thread(const char* video_path, int model_in_h, int model_in_w, float conf_thresh, float nms_thresh,
                 std::vector<int32_t> qnt_zps, std::vector<float> qnt_scales) 
{
    cv::VideoCapture capture;  // 必须在函数体内声明
    bool is_camera = true;     // 默认用摄像头
    const int max_retry = 5;
    int retry_count = 0;

    while (!end_reading && retry_count < max_retry) {
        if (is_camera) {
            std::string pipeline = "v4l2src device=/dev/video11 ! "
                                   "video/x-raw, format=NV12, width=640, height=480, framerate=30/1 ! "
                                   "videoconvert ! appsink";
            if (!capture.open(pipeline, cv::CAP_GSTREAMER)) {
                std::cerr << "Camera open attempt " << retry_count + 1 << " failed" << std::endl;
                retry_count++;
                std::this_thread::sleep_for(std::chrono::seconds(1));
                continue;
            }
            retry_count = 0;
            std::cout << "Camera opened with GStreamer" << std::endl;
        } else {
            if (!capture.open(video_path)) {
                std::cerr << "Failed to open video file" << std::endl;
                end_reading = true;
                return;
            }
        }

        frame_size = cv::Size(capture.get(cv::CAP_PROP_FRAME_WIDTH), capture.get(cv::CAP_PROP_FRAME_HEIGHT));
        set_fps = capture.get(cv::CAP_PROP_FPS);
        std::cout << "Resolution: " << frame_size << " @ " << set_fps << " FPS" << std::endl;

        cv::Mat img;
        while (!end_reading) {
            // 采集前
            auto t_start = std::chrono::high_resolution_clock::now();//采集开始时间

            if (!capture.read(img)) {
                std::cerr << "Frame read failed, reconnecting..." << std::endl;
                capture.release();
                break;
            }
            auto t_after_capture = std::chrono::high_resolution_clock::now();

            // 预处理
            cv::Mat resized_img;
            cv::resize(img, resized_img, cv::Size(model_in_w, model_in_h));
            cv::cvtColor(resized_img, resized_img, cv::COLOR_BGR2RGB);
            auto t_after_preprocess = std::chrono::high_resolution_clock::now();

            // 提交推理任务，回调里用原始img做后处理和显示
            std::vector<unsigned char> input_data(resized_img.data, resized_img.data + resized_img.total() * resized_img.elemSize());

            // 把采集和预处理时间传递到回调
            thread_pool->SubmitTask(
                input_data,
                resized_img.total() * resized_img.elemSize(),
                [img_clone = img.clone(), model_in_h, model_in_w, conf_thresh, nms_thresh, qnt_zps, qnt_scales,
                 t_start, t_after_capture, t_after_preprocess]
                (int task_id, std::vector<std::vector<int8_t>>& outputs) mutable {
                    if (outputs.size() < 3) {
                        std::cerr << "Warning: inference outputs less than 3, skip postprocess." << std::endl;
                        return;
                    }
                    inference_callback(task_id, outputs, img_clone, model_in_h, model_in_w, conf_thresh, nms_thresh, qnt_zps, qnt_scales,
                                      t_start, t_after_capture, t_after_preprocess);
                }
            );

            // 控制推理速率，防止队列堆积
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

    if (retry_count >= max_retry) {
        std::cerr << "Camera unavailable after " << max_retry << " attempts" << std::endl;
    }
    end_reading = true;
    std::cout << "Read thread exited" << std::endl;
}


int main(int argc, char* argv[]) {
    if (argc < 2) {
        cerr << "Usage: " << argv[0] 
             << " <model_path> [num_threads] [output_video_path] [focal_length] [calibrate]" << endl
             << "  model_path: RKNN model path" << endl
             << "  num_threads: default 4 (optimal for RK3588)" << endl
             << "  output_video_path: default ./output.avi" << endl
             << "  focal_length: camera focal length in pixels (default 1000)" << endl
             << "  calibrate: 'cal' to enable camera calibration mode" << endl;
        return -1;
    }
    string model_path = argv[1];
    const int num_threads = (argc > 2) ? atoi(argv[2]) : 4;
    if (argc > 3) {
        output_video_path = argv[3];
    }
    if (argc > 4) {
        camera_params.focal_length_px = atof(argv[4]);
    }
    
    // 摄像头标定模式
    if (argc > 5 && string(argv[5]) == "cal") {
        calibration_mode = true;
        cout << "\n=== Camera Calibration Mode ===" << endl;
        cout << "Place a known object (e.g., A4 paper) at a known distance" << endl;
        cout << "Press 'c' to calibrate when object is detected" << endl;
        cout << "================================\n" << endl;
    }
    
    init_fps();
    cout << "RK3588 YOLOv5 Distance Detection Pipeline\n"
         << "Model: " << model_path << endl
         << "Threads: " << num_threads << endl
         << "Output: " << output_video_path << endl
         << "Focal Length: " << camera_params.focal_length_px << " pixels" << endl;
    
    // 显示距离检测说明
            cout << "\n=== Distance Detection Setup ===" << endl;
        cout << "Camera: OV13855" << endl;
        cout << "Sensor: " << camera_params.sensor_width_mm << "x" << camera_params.sensor_height_mm << " mm" << endl;
        cout << "Resolution: " << camera_params.image_width_px << "x" << camera_params.image_height_px << " pixels" << endl;
        cout << "Initial focal length: " << camera_params.focal_length_px << " pixels" << endl;
        cout << "Note: For accurate distance measurement, calibrate focal_length using known object at known distance" << endl;
        cout << "Formula: focal_length = (object_pixels * known_distance) / object_real_size" << endl;
        cout << "\nControls:" << endl;
        cout << "  'c' - Camera calibration mode" << endl;
        cout << "  'f' - Quick focal length adjustment" << endl;
        cout << "  ESC - Exit program" << endl;
        cout << "================================\n" << endl;

    thread_pool = new Yolov5ThreadPool();
    if (!thread_pool->Init(model_path, num_threads)) {
        cerr << "Failed to start thread pool!" << endl;
        return -1;
    }

    std::cout << "Thread pool initialized successfully with " << num_threads << " workers" << std::endl;
    std::cout << "Starting video processing..." << std::endl;

    Yolov5Model* model = thread_pool->GetFirstModel();
    if (!model) {
        std::cerr << "No model found in thread pool!" << std::endl;
        return -1;
    }
    int model_in_h = model->GetInputHeight();
    int model_in_w = model->GetInputWidth();
    float conf_thresh = 0.25f;
    float nms_thresh = 0.45f;

    std::vector<int32_t> qnt_zps;
    std::vector<float> qnt_scales;
    const auto& output_atts = model->GetOutputAtts();
    for (int i = 0; i < 3; ++i) {
        qnt_zps.push_back(output_atts[i].zp);
        qnt_scales.push_back(output_atts[i].scale);
    }

    namedWindow("YOLOv5 Object Detection", WINDOW_AUTOSIZE);
    
    // 确保在其他线程之前启动音频线程
    std::cout << "Starting audio thread..." << std::endl;
    thread audio_thread(audio_output_thread);
    
    thread video_thread(video_writer_thread);
    thread read_file_thread(read_thread, nullptr, model_in_h, model_in_w, conf_thresh, nms_thresh, qnt_zps, qnt_scales);
    
    read_file_thread.join();
    
    // 确保正确停止音频队列
    std::cout << "Stopping audio queue..." << std::endl;
    audio_queue.stop();
    
    video_thread.join();
    audio_thread.join();
    
    delete thread_pool;
    cout << "\nProcessing completed\n"
         << "Output saved to: " << output_video_path << endl;
    return 0;
}





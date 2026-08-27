#ifndef RK3588_BLIND_YOLOV5THREADPOOL_H
#define RK3588_BLIND_YOLOV5THREADPOOL_H

#include <atomic>
#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <memory>
#include <queue>
#include <string>
#include <thread>
#include <vector>

#include "runtime/camera_scheduler.h"
#include "video/letterbox.h"
#include "runtime/io_mode.h"
#include "runtime/worker_scheduler.h"
#include "yolov5model.h"

using rk3588_blind::QueuePolicy;

using PipelineClock = std::chrono::steady_clock;

struct InferenceTiming {
    int32_t task_id = -1;
    int32_t worker_id = -1;
    int32_t core_id = -1;
    int32_t cpu_id = -1;
    uint64_t frame_id = 0U;
    uint32_t camera_id = 0U;
    rk3588_blind::CameraRole camera_role = rk3588_blind::CameraRole::kFront;
    uint64_t host_pts_ns = 0U;
    uint64_t driver_pts_ns = 0U;
    PipelineClock::time_point capture_timestamp{};
    PipelineClock::time_point submitted_timestamp{};
    PipelineClock::time_point worker_start_timestamp{};
    PipelineClock::time_point inference_start_timestamp{};
    PipelineClock::time_point result_timestamp{};
    double preprocess_ms = 0.0;
    double input_copy_ms = 0.0;
    uint64_t copied_bytes = 0U;
};

using InferenceCallback = std::function<void(
    const InferenceTiming &, std::vector<std::vector<int8_t>> &)>;

struct InferenceTask {
    int32_t task_id = -1;
    uint64_t frame_id = 0U;
    uint32_t camera_id = 0U;
    rk3588_blind::CameraRole camera_role = rk3588_blind::CameraRole::kFront;
    uint64_t host_pts_ns = 0U;
    uint64_t driver_pts_ns = 0U;
    std::vector<unsigned char> input_data;
    int32_t input_size = 0;
    bool input_is_nv12 = false;
    int32_t source_width = 0;
    int32_t source_height = 0;
    rk3588_blind::LetterboxTransform letterbox{};
    double preprocess_ms = 0.0;
    double input_copy_ms = 0.0;
    uint64_t copied_bytes = 0U;
    PipelineClock::time_point capture_timestamp{};
    PipelineClock::time_point submitted_timestamp{};
    InferenceCallback callback;
};

struct ThreadPoolStats {
    uint64_t submitted = 0U;
    uint64_t completed = 0U;
    uint64_t inference_failures = 0U;
    uint64_t preprocess_failures = 0U;
    uint64_t overwritten = 0U;
    std::array<uint64_t, rk3588_blind::kCameraRoleCount> submitted_by_camera{{0U, 0U}};
    std::array<uint64_t, rk3588_blind::kCameraRoleCount> completed_by_camera{{0U, 0U}};
    std::array<uint64_t, rk3588_blind::kCameraRoleCount> overwritten_by_camera{{0U, 0U}};
    rk3588_blind::CameraSchedulerStats camera_scheduler;
    uint64_t fifo_dropped = 0U;
    size_t queued = 0U;
};

struct WorkerPerformanceStats {
    int32_t worker_id = -1;
    int32_t core_id = -1;
    int32_t cpu_id = -1;
    bool core_mask_bound = false;
    uint64_t processed_tasks = 0U;
    uint64_t pending_tasks = 0U;
    double average_inference_ms = 0.0;
};

class Yolov5ThreadPool {
public:
    Yolov5ThreadPool();
    ~Yolov5ThreadPool();

    Yolov5ThreadPool(const Yolov5ThreadPool &) = delete;
    Yolov5ThreadPool &operator=(const Yolov5ThreadPool &) = delete;

    bool Init(const std::string &model_path, int32_t core_num, QueuePolicy policy,
              rk3588_blind::RknnIoMode io_mode,
              const std::vector<int32_t> &worker_cpu_ids = {});

    /* input_data 的所有权移入线程池，避免提交时再次复制整帧。 */
    bool SubmitTask(std::vector<unsigned char> &&input_data, int32_t input_size,
                    uint64_t frame_id, PipelineClock::time_point capture_timestamp,
                    double preprocess_ms, double input_copy_ms,
                    InferenceCallback callback,
                    rk3588_blind::CameraRole camera_role =
                        rk3588_blind::CameraRole::kFront,
                    uint64_t host_pts_ns = 0U, uint64_t driver_pts_ns = 0U);

    /* NV12 所有权移入单槽队列；worker 用 RGA 直接写自己的 RKNN DMA 输入。 */
    bool SubmitZeroCopyTask(
        std::vector<unsigned char> &&nv12_data, int32_t source_width,
        int32_t source_height, const rk3588_blind::LetterboxTransform &letterbox,
        uint64_t frame_id, PipelineClock::time_point capture_timestamp,
        double input_copy_ms, InferenceCallback callback,
        rk3588_blind::CameraRole camera_role = rk3588_blind::CameraRole::kFront,
        uint64_t host_pts_ns = 0U, uint64_t driver_pts_ns = 0U);

    int32_t GetAvailableWorkerCount() const { return core_num_; }
    Yolov5Model *GetFirstModel() const;
    void GetPerformanceStats(std::vector<int> &task_counts,
                             std::vector<float> &avg_times) const;
    std::vector<WorkerPerformanceStats> GetWorkerStats() const;
    ThreadPoolStats GetStats() const;
    uint64_t GetPreprocessFailureCount() const
    {
        return preprocess_failures_.load(std::memory_order_relaxed);
    }
    void Stop();

private:
    static constexpr size_t kMaxFifoDepthPerWorker = 120U;

    struct Worker {
        std::thread thread;
        std::queue<InferenceTask> task_queue;
        mutable std::mutex mutex;
        std::condition_variable condition;
        std::atomic<bool> running{false};
        int32_t core_id = -1;
        int32_t cpu_id = -1;
        Yolov5Model *model = nullptr;
        std::atomic<uint64_t> processed_tasks{0U};
        std::atomic<int64_t> total_time_us{0};
        // 包含执行中与已排队任务；调度器据此避开慢 worker。
        std::atomic<uint64_t> pending_tasks{0U};
    };

    bool PopFifoTask(Worker *worker, InferenceTask *task);
    bool PushLatestTask(InferenceTask &&task);
    bool PopLatestTask(InferenceTask *task);
    bool EnqueueTask(InferenceTask &&task);
    void WorkerLoop(Worker *worker);

    std::vector<Worker *> workers_;
    int32_t core_num_;
    QueuePolicy policy_;
    rk3588_blind::RknnIoMode io_mode_;
    std::mutex dispatch_mutex_;
    uint32_t tie_break_cursor_;
    std::atomic<int32_t> task_id_gen_;
    std::atomic<bool> stopped_;
    mutable std::mutex latest_mutex_;
    std::condition_variable latest_condition_;
    std::array<std::unique_ptr<InferenceTask>, rk3588_blind::kCameraRoleCount> latest_tasks_;
    rk3588_blind::CameraAwareScheduler camera_scheduler_;
    std::atomic<uint64_t> submitted_{0U};
    std::atomic<uint64_t> completed_{0U};
    std::atomic<uint64_t> inference_failures_{0U};
    std::atomic<uint64_t> preprocess_failures_{0U};
    std::atomic<uint64_t> fifo_dropped_{0U};
    rk3588_blind::CameraAtomicCounters submitted_by_camera_;
    rk3588_blind::CameraAtomicCounters completed_by_camera_;
    rk3588_blind::CameraAtomicCounters overwritten_by_camera_;
    std::vector<WorkerPerformanceStats> final_worker_stats_;
};

#endif  // RK3588_BLIND_YOLOV5THREADPOOL_H

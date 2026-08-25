#ifndef RK3588_BLIND_YOLOV5THREADPOOL_H
#define RK3588_BLIND_YOLOV5THREADPOOL_H

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <vector>

#include "video/latest_frame.h"
#include "yolov5model.h"

enum class QueuePolicy : uint8_t { kFifo = 0, kLatest = 1 };

const char *QueuePolicyName(QueuePolicy policy);
bool ParseQueuePolicy(const std::string &value, QueuePolicy *policy);

using PipelineClock = std::chrono::steady_clock;

struct InferenceTiming {
    int32_t task_id = -1;
    uint64_t frame_id = 0U;
    PipelineClock::time_point capture_timestamp{};
    PipelineClock::time_point submitted_timestamp{};
    PipelineClock::time_point inference_start_timestamp{};
    PipelineClock::time_point result_timestamp{};
};

using InferenceCallback = std::function<void(
    const InferenceTiming &, std::vector<std::vector<int8_t>> &)>;

struct InferenceTask {
    int32_t task_id = -1;
    uint64_t frame_id = 0U;
    std::vector<unsigned char> input_data;
    int32_t input_size = 0;
    PipelineClock::time_point capture_timestamp{};
    PipelineClock::time_point submitted_timestamp{};
    InferenceCallback callback;
};

struct ThreadPoolStats {
    uint64_t submitted = 0U;
    uint64_t completed = 0U;
    uint64_t inference_failures = 0U;
    uint64_t overwritten = 0U;
    uint64_t fifo_dropped = 0U;
    size_t queued = 0U;
};

class Yolov5ThreadPool {
public:
    Yolov5ThreadPool();
    ~Yolov5ThreadPool();

    Yolov5ThreadPool(const Yolov5ThreadPool &) = delete;
    Yolov5ThreadPool &operator=(const Yolov5ThreadPool &) = delete;

    bool Init(const std::string &model_path, int32_t core_num, QueuePolicy policy);

    /* input_data 的所有权移入线程池，避免提交时再次复制整帧。 */
    bool SubmitTask(std::vector<unsigned char> &&input_data, int32_t input_size,
                    uint64_t frame_id, PipelineClock::time_point capture_timestamp,
                    InferenceCallback callback);

    int32_t GetAvailableWorkerCount() const { return core_num_; }
    Yolov5Model *GetFirstModel() const;
    void GetPerformanceStats(std::vector<int> &task_counts,
                             std::vector<float> &avg_times) const;
    ThreadPoolStats GetStats() const;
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
        Yolov5Model *model = nullptr;
        std::atomic<uint64_t> processed_tasks{0U};
        std::atomic<int64_t> total_time_us{0};
    };

    bool PopFifoTask(Worker *worker, InferenceTask *task);
    void WorkerLoop(Worker *worker);

    std::vector<Worker *> workers_;
    int32_t core_num_;
    QueuePolicy policy_;
    std::atomic<uint32_t> round_robin_idx_;
    std::atomic<int32_t> task_id_gen_;
    std::atomic<bool> stopped_;
    rk3588_blind::LatestFrameSlot<InferenceTask> latest_slot_;
    std::atomic<uint64_t> submitted_{0U};
    std::atomic<uint64_t> completed_{0U};
    std::atomic<uint64_t> inference_failures_{0U};
    std::atomic<uint64_t> fifo_dropped_{0U};
};

#endif  // RK3588_BLIND_YOLOV5THREADPOOL_H

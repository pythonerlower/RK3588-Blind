#include "yolov5threadpool.h"

#include <algorithm>
#include <iostream>
#include <limits>
#include <new>
#include <system_error>

#include <pthread.h>
#include <sched.h>

namespace {
constexpr int32_t kRk3588NpuCoreCount = 3;
constexpr size_t kMaxSchedulerWorkers = 3U;
}  // namespace

Yolov5ThreadPool::Yolov5ThreadPool()
    : core_num_(0), policy_(QueuePolicy::kLatest),
      io_mode_(rk3588_blind::RknnIoMode::kCopy), tie_break_cursor_(0U),
      task_id_gen_(0), stopped_(true)
{
}

Yolov5ThreadPool::~Yolov5ThreadPool()
{
    Stop();
}

bool Yolov5ThreadPool::Init(const std::string &model_path, int32_t core_num,
                           QueuePolicy policy, rk3588_blind::RknnIoMode io_mode,
                           const std::vector<int32_t> &worker_cpu_ids)
{
    if (!workers_.empty() || !stopped_.load(std::memory_order_acquire)) {
        std::cerr << "[ERROR] 线程池重复初始化" << std::endl;
        return false;
    }
    if (model_path.empty() || core_num <= 0) {
        std::cerr << "[ERROR] 线程池初始化参数非法: model_path_empty="
                  << model_path.empty() << ", core_num=" << core_num << std::endl;
        return false;
    }

    core_num_ = std::min(core_num, kRk3588NpuCoreCount);
    policy_ = policy;
    io_mode_ = io_mode;
    tie_break_cursor_ = 0U;
    final_worker_stats_.clear();
    try {
        // worker 数量初始化后固定；预留空间避免线程启动后 push_back 再分配失败。
        workers_.reserve(static_cast<size_t>(core_num_));
    } catch (const std::bad_alloc &error) {
        std::cerr << "[ERROR] 预留 worker 容器失败: workers=" << core_num_
                  << ", detail=" << error.what() << std::endl;
        core_num_ = 0;
        return false;
    }
    stopped_.store(false, std::memory_order_release);
    std::cout << "[INFO] 初始化推理线程池: workers=" << core_num_
              << ", queue_policy=" << rk3588_blind::QueuePolicyName(policy_)
              << ", io_mode=" << rk3588_blind::RknnIoModeName(io_mode_)
              << ", explicit_cpu_affinity=" << !worker_cpu_ids.empty() << std::endl;

    for (int32_t index = 0; index < core_num_; ++index) {
        Worker *worker = new (std::nothrow) Worker();
        if (worker == nullptr) {
            std::cerr << "[ERROR] 分配 worker 失败: index=" << index << std::endl;
            Stop();
            return false;
        }
        worker->core_id = index;
        worker->cpu_id = worker_cpu_ids.empty()
                             ? -1
                             : worker_cpu_ids[static_cast<size_t>(index) %
                                              worker_cpu_ids.size()];
        worker->model = new (std::nothrow) Yolov5Model();
        if (worker->model == nullptr ||
            !worker->model->InitWithCoreId(model_path, index, io_mode_)) {
            std::cerr << "[ERROR] 初始化 NPU worker 失败: index=" << index << std::endl;
            delete worker->model;
            delete worker;
            Stop();
            return false;
        }
        worker->running.store(true, std::memory_order_release);
        try {
            worker->thread = std::thread(&Yolov5ThreadPool::WorkerLoop, this, worker);
        } catch (const std::system_error &error) {
            std::cerr << "[ERROR] 创建 worker 线程失败: index=" << index
                      << ", detail=" << error.what() << std::endl;
            delete worker->model;
            delete worker;
            Stop();
            return false;
        }
        workers_.push_back(worker);

        if (worker->cpu_id >= 0) {
            cpu_set_t cpu_set;
            CPU_ZERO(&cpu_set);
            CPU_SET(worker->cpu_id, &cpu_set);
            const int affinity_result = pthread_setaffinity_np(
                worker->thread.native_handle(), sizeof(cpu_set_t), &cpu_set);
            cpu_set_t verified_set;
            CPU_ZERO(&verified_set);
            const int verify_result = affinity_result == 0
                                          ? pthread_getaffinity_np(worker->thread.native_handle(),
                                                                   sizeof(cpu_set_t), &verified_set)
                                          : affinity_result;
            if (affinity_result != 0 || verify_result != 0 ||
                CPU_COUNT(&verified_set) != 1 || !CPU_ISSET(worker->cpu_id, &verified_set)) {
                std::cerr << "[ERROR] 显式 worker CPU 亲和性设置/回读失败: worker="
                          << index << ", requested_cpu=" << worker->cpu_id
                          << ", set_error=" << affinity_result
                          << ", verify_error=" << verify_result << std::endl;
                Stop();
                return false;
            }
            std::cout << "[INFO] worker CPU 亲和性已回读确认: worker=" << index
                      << ", cpu=" << worker->cpu_id << std::endl;
        }
    }
    return true;
}

bool Yolov5ThreadPool::SubmitTask(
    std::vector<unsigned char> &&input_data, int32_t input_size,
    uint64_t frame_id, PipelineClock::time_point capture_timestamp,
    double preprocess_ms, double input_copy_ms, InferenceCallback callback,
    rk3588_blind::CameraRole camera_role, uint64_t host_pts_ns,
    uint64_t driver_pts_ns)
{
    if (stopped_.load(std::memory_order_acquire) || workers_.empty()) {
        std::cerr << "[ERROR] 线程池未运行，拒绝 frame_id=" << frame_id << std::endl;
        return false;
    }
    if (io_mode_ != rk3588_blind::RknnIoMode::kCopy || input_size <= 0 ||
        static_cast<size_t>(input_size) != input_data.size() ||
        preprocess_ms < 0.0 || input_copy_ms < 0.0 || !callback) {
        std::cerr << "[ERROR] 推理任务参数非法: frame_id=" << frame_id
                  << ", input_size=" << input_size
                  << ", buffer_size=" << input_data.size() << std::endl;
        return false;
    }

    InferenceTask task;
    task.task_id = task_id_gen_.fetch_add(1, std::memory_order_relaxed);
    task.frame_id = frame_id;
    task.camera_role = camera_role;
    task.camera_id = static_cast<uint32_t>(rk3588_blind::CameraRoleIndex(camera_role));
    task.host_pts_ns = host_pts_ns;
    task.driver_pts_ns = driver_pts_ns;
    task.copied_bytes = input_data.size();
    task.input_data = std::move(input_data);
    task.input_size = input_size;
    task.preprocess_ms = preprocess_ms;
    task.input_copy_ms = input_copy_ms;
    task.capture_timestamp = capture_timestamp;
    task.submitted_timestamp = PipelineClock::now();
    task.callback = std::move(callback);

    return EnqueueTask(std::move(task));
}

bool Yolov5ThreadPool::SubmitZeroCopyTask(
    std::vector<unsigned char> &&nv12_data, int32_t source_width,
    int32_t source_height, const rk3588_blind::LetterboxTransform &letterbox,
    uint64_t frame_id, PipelineClock::time_point capture_timestamp,
    double input_copy_ms, InferenceCallback callback,
    rk3588_blind::CameraRole camera_role, uint64_t host_pts_ns,
    uint64_t driver_pts_ns)
{
    if (stopped_.load(std::memory_order_acquire) || workers_.empty()) {
        std::cerr << "[ERROR] 线程池未运行，拒绝 zero-copy frame_id="
                  << frame_id << std::endl;
        return false;
    }
    const uint64_t expected_bytes = source_width > 0 && source_height > 0
                                        ? static_cast<uint64_t>(source_width) *
                                              static_cast<uint64_t>(source_height) * 3U / 2U
                                        : 0U;
    if (io_mode_ != rk3588_blind::RknnIoMode::kZeroCopy ||
        expected_bytes == 0U || expected_bytes != nv12_data.size() ||
        (source_width & 1) != 0 || (source_height & 1) != 0 ||
        nv12_data.size() > static_cast<size_t>(std::numeric_limits<int32_t>::max()) ||
        input_copy_ms < 0.0 || !callback) {
        std::cerr << "[ERROR] zero-copy 任务参数非法: frame_id=" << frame_id
                  << ", width=" << source_width << ", height=" << source_height
                  << ", expected_bytes=" << expected_bytes
                  << ", buffer_size=" << nv12_data.size() << std::endl;
        return false;
    }

    InferenceTask task;
    task.task_id = task_id_gen_.fetch_add(1, std::memory_order_relaxed);
    task.frame_id = frame_id;
    task.camera_role = camera_role;
    task.camera_id = static_cast<uint32_t>(rk3588_blind::CameraRoleIndex(camera_role));
    task.host_pts_ns = host_pts_ns;
    task.driver_pts_ns = driver_pts_ns;
    task.input_size = static_cast<int32_t>(nv12_data.size());
    task.input_data = std::move(nv12_data);
    task.input_is_nv12 = true;
    task.source_width = source_width;
    task.source_height = source_height;
    task.letterbox = letterbox;
    task.input_copy_ms = input_copy_ms;
    task.copied_bytes = task.input_data.size();
    task.capture_timestamp = capture_timestamp;
    task.submitted_timestamp = PipelineClock::now();
    task.callback = std::move(callback);
    return EnqueueTask(std::move(task));
}

bool Yolov5ThreadPool::EnqueueTask(InferenceTask &&task)
{
    const uint64_t frame_id = task.frame_id;
    const size_t camera_index = rk3588_blind::CameraRoleIndex(task.camera_role);

    bool accepted = false;
    if (policy_ == QueuePolicy::kLatest) {
        accepted = PushLatestTask(std::move(task));
    } else {
        std::lock_guard<std::mutex> dispatch_lock(dispatch_mutex_);
        uint64_t pending[kMaxSchedulerWorkers] = {};
        for (size_t index = 0U; index < workers_.size(); ++index) {
            pending[index] = workers_[index]->pending_tasks.load(std::memory_order_relaxed);
        }
        const size_t worker_index = rk3588_blind::SelectLeastLoadedWorker(
            pending, workers_.size(), tie_break_cursor_);
        if (worker_index >= workers_.size()) {
            std::cerr << "[ERROR] availability 调度器未找到 worker: frame_id="
                      << frame_id << ", workers=" << workers_.size() << std::endl;
            return false;
        }
        tie_break_cursor_ = static_cast<uint32_t>((worker_index + 1U) % workers_.size());
        Worker *worker = workers_[worker_index];
        {
            std::lock_guard<std::mutex> lock(worker->mutex);
            if (worker->task_queue.size() >= kMaxFifoDepthPerWorker) {
                fifo_dropped_.fetch_add(1U, std::memory_order_relaxed);
                return false;
            }
            try {
                // 在调度锁内预占负载，避免并发提交者同时选择同一空闲 worker。
                worker->pending_tasks.fetch_add(1U, std::memory_order_relaxed);
                worker->task_queue.push(std::move(task));
            } catch (const std::bad_alloc &error) {
                worker->pending_tasks.fetch_sub(1U, std::memory_order_relaxed);
                fifo_dropped_.fetch_add(1U, std::memory_order_relaxed);
                std::cerr << "[ERROR] FIFO 入队内存分配失败: frame_id=" << frame_id
                          << ", worker=" << worker_index
                          << ", detail=" << error.what() << std::endl;
                return false;
            }
            accepted = true;
        }
        worker->condition.notify_one();
    }

    if (accepted) {
        submitted_.fetch_add(1U, std::memory_order_relaxed);
        submitted_by_camera_[camera_index].fetch_add(1U, std::memory_order_relaxed);
    }
    return accepted;
}

bool Yolov5ThreadPool::PushLatestTask(InferenceTask &&task)
{
    if (stopped_.load(std::memory_order_acquire)) return false;
    const size_t role = rk3588_blind::CameraRoleIndex(task.camera_role);
    const rk3588_blind::CameraRole camera_role = task.camera_role;
    std::unique_ptr<InferenceTask> replacement(new (std::nothrow)
                                                   InferenceTask(std::move(task)));
    if (!replacement) {
        std::cerr << "[ERROR] Latest Frame 任务分配失败: camera_role="
                  << rk3588_blind::CameraRoleName(camera_role) << std::endl;
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(latest_mutex_);
        if (stopped_.load(std::memory_order_acquire)) return false;
        if (latest_tasks_[role]) {
            overwritten_by_camera_[role].fetch_add(1U, std::memory_order_relaxed);
        }
        latest_tasks_[role] = std::move(replacement);
    }
    latest_condition_.notify_one();
    return true;
}

bool Yolov5ThreadPool::PopLatestTask(InferenceTask *task)
{
    if (task == nullptr) return false;
    std::unique_lock<std::mutex> lock(latest_mutex_);
    latest_condition_.wait(lock, [this] {
        return stopped_.load(std::memory_order_acquire) || latest_tasks_[0] ||
               latest_tasks_[1];
    });
    std::array<bool, rk3588_blind::kCameraRoleCount> ready{{
        latest_tasks_[0] != nullptr, latest_tasks_[1] != nullptr}};
    if (!ready[0] && !ready[1]) return false;
    std::array<uint64_t, rk3588_blind::kCameraRoleCount> timestamps{{
        ready[0] ? latest_tasks_[0]->host_pts_ns : 0U,
        ready[1] ? latest_tasks_[1]->host_pts_ns : 0U}};
    // 旧 Phase 调用不提供 host timestamp；frame_id+1 保持单摄兼容的单调契约。
    for (size_t role = 0U; role < rk3588_blind::kCameraRoleCount; ++role) {
        if (ready[role] && timestamps[role] == 0U) {
            timestamps[role] = latest_tasks_[role]->frame_id + 1U;
        }
    }
    const std::array<uint64_t, rk3588_blind::kCameraRoleCount> intervals{{0U, 0U}};
    const size_t role = camera_scheduler_.Select(ready, timestamps, intervals);
    if (role >= rk3588_blind::kCameraRoleCount || !latest_tasks_[role]) return false;
    *task = std::move(*latest_tasks_[role]);
    latest_tasks_[role].reset();
    return true;
}

bool Yolov5ThreadPool::PopFifoTask(Worker *worker, InferenceTask *task)
{
    if (worker == nullptr || task == nullptr) return false;
    std::unique_lock<std::mutex> lock(worker->mutex);
    worker->condition.wait(lock, [worker] {
        return !worker->task_queue.empty() || !worker->running.load(std::memory_order_acquire);
    });
    if (worker->task_queue.empty()) return false;
    *task = std::move(worker->task_queue.front());
    worker->task_queue.pop();
    return true;
}

void Yolov5ThreadPool::WorkerLoop(Worker *worker)
{
    if (worker == nullptr || worker->model == nullptr) {
        std::cerr << "[ERROR] worker 上下文为空" << std::endl;
        return;
    }
    while (worker->running.load(std::memory_order_acquire)) {
        InferenceTask task;
        const bool has_task = policy_ == QueuePolicy::kLatest
                                  ? PopLatestTask(&task)
                                  : PopFifoTask(worker, &task);
        if (!has_task) {
            if (!worker->running.load(std::memory_order_acquire) ||
                stopped_.load(std::memory_order_acquire)) break;
            continue;
        }

        InferenceTiming timing;
        timing.task_id = task.task_id;
        timing.worker_id = worker->core_id;
        timing.core_id = worker->core_id;
        timing.cpu_id = worker->cpu_id;
        timing.frame_id = task.frame_id;
        timing.camera_id = task.camera_id;
        timing.camera_role = task.camera_role;
        timing.host_pts_ns = task.host_pts_ns;
        timing.driver_pts_ns = task.driver_pts_ns;
        timing.capture_timestamp = task.capture_timestamp;
        timing.submitted_timestamp = task.submitted_timestamp;
        timing.worker_start_timestamp = PipelineClock::now();
        if (policy_ == QueuePolicy::kLatest) {
            worker->pending_tasks.fetch_add(1U, std::memory_order_relaxed);
        }

        std::vector<std::vector<int8_t>> outputs;
        bool success = false;
        if (task.input_is_nv12) {
            const auto preprocess_start = PipelineClock::now();
            std::string error;
            if (!worker->model->PrepareZeroCopyInput(
                    task.input_data.data(), task.input_data.size(),
                    task.source_width, task.source_height, task.letterbox, &error)) {
                preprocess_failures_.fetch_add(1U, std::memory_order_relaxed);
                std::cerr << "[ERROR] worker zero-copy 预处理失败: worker="
                          << worker->core_id << ", frame_id=" << task.frame_id
                          << ", detail=" << error << std::endl;
                worker->pending_tasks.fetch_sub(1U, std::memory_order_relaxed);
                continue;
            }
            const auto preprocess_end = PipelineClock::now();
            timing.preprocess_ms = std::chrono::duration<double, std::milli>(
                preprocess_end - preprocess_start).count();
            timing.inference_start_timestamp = preprocess_end;
            success = worker->model->InferencePrepared(&outputs);
        } else {
            timing.preprocess_ms = task.preprocess_ms;
            timing.inference_start_timestamp = PipelineClock::now();
            success = worker->model->InferenceCopy(
                static_cast<const void *>(task.input_data.data()),
                static_cast<size_t>(task.input_size), &outputs);
        }
        timing.input_copy_ms = task.input_copy_ms;
        timing.copied_bytes = task.copied_bytes;
        timing.result_timestamp = PipelineClock::now();

        const int64_t inference_us = std::chrono::duration_cast<std::chrono::microseconds>(
            timing.result_timestamp - timing.inference_start_timestamp).count();
        worker->processed_tasks.fetch_add(1U, std::memory_order_relaxed);
        worker->total_time_us.fetch_add(inference_us, std::memory_order_relaxed);
        if (!success) {
            inference_failures_.fetch_add(1U, std::memory_order_relaxed);
            std::cerr << "[ERROR] NPU 推理失败: worker=" << worker->core_id
                      << ", frame_id=" << task.frame_id << std::endl;
            worker->pending_tasks.fetch_sub(1U, std::memory_order_relaxed);
            continue;
        }
        completed_.fetch_add(1U, std::memory_order_relaxed);
        completed_by_camera_[rk3588_blind::CameraRoleIndex(task.camera_role)]
            .fetch_add(1U, std::memory_order_relaxed);
        if (task.callback) task.callback(timing, outputs);
        worker->pending_tasks.fetch_sub(1U, std::memory_order_relaxed);
    }
}

Yolov5Model *Yolov5ThreadPool::GetFirstModel() const
{
    return workers_.empty() || workers_.front() == nullptr ? nullptr : workers_.front()->model;
}

void Yolov5ThreadPool::GetPerformanceStats(std::vector<int> &task_counts,
                                           std::vector<float> &avg_times) const
{
    task_counts.clear();
    avg_times.clear();
    for (const Worker *worker : workers_) {
        const uint64_t count = worker->processed_tasks.load(std::memory_order_relaxed);
        const int64_t total_time = worker->total_time_us.load(std::memory_order_relaxed);
        task_counts.push_back(count > static_cast<uint64_t>(std::numeric_limits<int>::max())
                                  ? std::numeric_limits<int>::max() : static_cast<int>(count));
        avg_times.push_back(count == 0U ? 0.0F : static_cast<float>(total_time) / count);
    }
}

std::vector<WorkerPerformanceStats> Yolov5ThreadPool::GetWorkerStats() const
{
    if (workers_.empty()) return final_worker_stats_;

    std::vector<WorkerPerformanceStats> result;
    try {
        result.reserve(workers_.size());
        for (size_t index = 0U; index < workers_.size(); ++index) {
            const Worker *worker = workers_[index];
            const uint64_t count = worker->processed_tasks.load(std::memory_order_relaxed);
            const int64_t total_us = worker->total_time_us.load(std::memory_order_relaxed);
            WorkerPerformanceStats stats;
            stats.worker_id = static_cast<int32_t>(index);
            stats.core_id = worker->core_id;
            stats.cpu_id = worker->cpu_id;
            stats.core_mask_bound = worker->model != nullptr &&
                                    worker->model->IsCoreMaskBound();
            stats.processed_tasks = count;
            stats.pending_tasks = worker->pending_tasks.load(std::memory_order_relaxed);
            stats.average_inference_ms = count == 0U
                                             ? 0.0
                                             : static_cast<double>(total_us) /
                                                   static_cast<double>(count) / 1000.0;
            result.push_back(stats);
        }
    } catch (const std::bad_alloc &error) {
        std::cerr << "[ERROR] 收集 worker 统计失败: detail=" << error.what() << std::endl;
        result.clear();
    }
    return result;
}

ThreadPoolStats Yolov5ThreadPool::GetStats() const
{
    ThreadPoolStats stats;
    stats.submitted = submitted_.load(std::memory_order_relaxed);
    stats.completed = completed_.load(std::memory_order_relaxed);
    stats.inference_failures = inference_failures_.load(std::memory_order_relaxed);
    stats.preprocess_failures = preprocess_failures_.load(std::memory_order_relaxed);
    for (size_t role = 0U; role < rk3588_blind::kCameraRoleCount; ++role) {
        stats.submitted_by_camera[role] =
            submitted_by_camera_[role].load(std::memory_order_relaxed);
        stats.completed_by_camera[role] =
            completed_by_camera_[role].load(std::memory_order_relaxed);
        stats.overwritten_by_camera[role] =
            overwritten_by_camera_[role].load(std::memory_order_relaxed);
        stats.overwritten += stats.overwritten_by_camera[role];
    }
    stats.fifo_dropped = fifo_dropped_.load(std::memory_order_relaxed);
    if (policy_ == QueuePolicy::kLatest) {
        std::lock_guard<std::mutex> lock(latest_mutex_);
        stats.camera_scheduler = camera_scheduler_.GetStats();
        stats.queued = static_cast<size_t>(latest_tasks_[0] != nullptr) +
                       static_cast<size_t>(latest_tasks_[1] != nullptr);
    } else {
        for (const Worker *worker : workers_) {
            std::lock_guard<std::mutex> lock(worker->mutex);
            stats.queued += worker->task_queue.size();
        }
    }
    return stats;
}

void Yolov5ThreadPool::Stop()
{
    if (stopped_.exchange(true, std::memory_order_acq_rel)) return;
    {
        std::lock_guard<std::mutex> lock(latest_mutex_);
        latest_tasks_[0].reset();
        latest_tasks_[1].reset();
    }
    latest_condition_.notify_all();
    for (Worker *worker : workers_) {
        worker->running.store(false, std::memory_order_release);
        worker->condition.notify_all();
    }
    for (Worker *worker : workers_) {
        if (worker->thread.joinable()) worker->thread.join();
    }
    final_worker_stats_ = GetWorkerStats();
    for (Worker *worker : workers_) {
        delete worker->model;
        delete worker;
    }
    workers_.clear();
    core_num_ = 0;
}

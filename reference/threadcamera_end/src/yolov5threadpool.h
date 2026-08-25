#ifndef YOLOV5THREADPOOL_H
#define YOLOV5THREADPOOL_H

#include <vector>
#include <thread>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <atomic>
#include "yolov5model.h"

// 推理任务结构体
struct InferenceTask {
    int task_id;
    std::vector<unsigned char> input_data;
    int input_size;
    std::function<void(int, std::vector<std::vector<int8_t>>&)> callback; // 回调：task_id, 推理结果
};

class Yolov5ThreadPool {
public:
    Yolov5ThreadPool();
    ~Yolov5ThreadPool();

    // 新增：获取性能统计信息
    void GetPerformanceStats(std::vector<int>& task_counts, std::vector<float>& avg_times) const;

    // 初始化线程池，core_num为NPU核心数
    bool Init(const std::string& model_path, int core_num);

    // 提交单个推理任务，自动分配到不同核心
    void SubmitTask(const std::vector<unsigned char>& input_data, int input_size,
                std::function<void(int, std::vector<std::vector<int8_t>>&)> callback);

    // 新增：批量提交任务，同时向所有worker提交相同任务实现并行推理
    void SubmitBatchTask(const std::vector<unsigned char>& input_data, int input_size,
                         std::function<void(int, std::vector<std::vector<int8_t>>&)> callback);

    // 新增：获取当前可用的worker数量
    int GetAvailableWorkerCount() const { return core_num_; }

    // 新增：获取指定worker的模型
    Yolov5Model* GetWorkerModel(int worker_id) const {
        if (worker_id >= 0 && worker_id < core_num_ && workers_[worker_id]) {
            return workers_[worker_id]->model;
        }
        return nullptr;
    }

    Yolov5Model* GetFirstModel() const {
        if (!workers_.empty() && workers_[0]) return workers_[0]->model;
        return nullptr;
    }
    
    // 停止所有线程
    void Stop();

private:
    struct Worker {
        std::thread th;
        std::queue<InferenceTask> task_queue;
        std::mutex mtx;
        std::condition_variable cv;
        std::atomic<bool> running;
        int core_id;
        Yolov5Model* model;
        std::atomic<int> processed_tasks{0};  // 新增：处理任务计数
        std::atomic<int64_t> total_time_us{0}; // 新增：总耗时统计
    };

    std::vector<Worker*> workers_;
    int core_num_;
    std::atomic<int> round_robin_idx_;
    std::atomic<int> task_id_gen_;
    std::atomic<bool> stopped_;

    void WorkerLoop(Worker* worker);
    
};

#endif // YOLOV5THREADPOOL_H

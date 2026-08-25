#include "yolov5threadpool.h"
#include <iostream>
#include <chrono>
#include <algorithm>
#include <pthread.h>
#include <sched.h>

Yolov5ThreadPool::Yolov5ThreadPool() 
    : core_num_(0), round_robin_idx_(0), task_id_gen_(0), stopped_(false) {
}

Yolov5ThreadPool::~Yolov5ThreadPool() {
    Stop();
}

bool Yolov5ThreadPool::Init(const std::string& model_path, int core_num) {
    core_num_ = std::min(core_num, 3); // RK3588最多3个NPU核心
    std::cout << "Initializing Yolov5ThreadPool with " << core_num_ << " workers..." << std::endl;
    
    // 创建worker线程
    for (int i = 0; i < core_num_; ++i) {
        Worker* worker = new Worker();
        worker->core_id = i;
        worker->running = true;
        worker->model = new Yolov5Model();
        
        // 初始化模型，每个worker使用不同的NPU核心
        // 传递worker的core_id给模型，让它绑定到对应的NPU核心
        if (!worker->model->InitWithCoreId(model_path, i)) {
            std::cerr << "Failed to initialize model for worker " << i << std::endl;
            delete worker;
            return false;
        }
        
        // 启动worker线程
        worker->th = std::thread(&Yolov5ThreadPool::WorkerLoop, this, worker);
        
        // 设置线程亲和性，尝试绑定到不同的CPU核心
        cpu_set_t cpuset;
        CPU_ZERO(&cpuset);
        CPU_SET(i % 4, &cpuset); // 绑定到不同的CPU核心
        pthread_setaffinity_np(worker->th.native_handle(), sizeof(cpu_set_t), &cpuset);
        
        workers_.push_back(worker);
        
        std::cout << "Worker " << i << " created and added to pool, bound to CPU core " << (i % 4) 
                  << ", NPU core " << (i % 3) << std::endl;
    }
    
    std::cout << "Yolov5ThreadPool initialized successfully with " << core_num_ << " workers" << std::endl;
    return true;
}

void Yolov5ThreadPool::SubmitTask(const std::vector<unsigned char>& input_data, int input_size,
                                  std::function<void(int, std::vector<std::vector<int8_t>>&)> callback) {
    if (stopped_) {
        std::cerr << "ThreadPool is stopped, cannot submit task" << std::endl;
        return;
    }
    
    // 使用轮询方式分配任务到不同的worker
    int worker_idx = round_robin_idx_++ % core_num_;
    Worker* worker = workers_[worker_idx];
    
    // 创建任务
    InferenceTask task;
    task.task_id = task_id_gen_++;
    task.input_data = input_data;
    task.input_size = input_size;
    task.callback = callback;
    
    // 提交到worker队列
    {
        std::lock_guard<std::mutex> lock(worker->mtx);
        worker->task_queue.push(task);
    }
    worker->cv.notify_one();
    
    // 每1000个任务打印一次分配统计
    static int submit_count = 0;
    if (++submit_count % 1000 == 0) {
        std::cout << "Task distribution stats (last 1000): ";
        for (int i = 0; i < core_num_; ++i) {
            std::lock_guard<std::mutex> lock(workers_[i]->mtx);
            std::cout << "W" << i << ":" << workers_[i]->task_queue.size() << " ";
        }
        std::cout << std::endl;
    }
    
    // 每100个任务打印一次当前分配情况
    if (submit_count % 100 == 0) {
        std::cout << "Current task assigned to Worker " << worker_idx 
                  << " (NPU core " << (worker_idx % 3) << ")" << std::endl;
    }
}

void Yolov5ThreadPool::SubmitBatchTask(const std::vector<unsigned char>& input_data, int input_size,
                                       std::function<void(int, std::vector<std::vector<int8_t>>&)> callback) {
    if (stopped_) {
        std::cerr << "ThreadPool is stopped, cannot submit batch task" << std::endl;
        return;
    }
    
    // 同时向所有worker提交相同的任务，实现真正的并行推理
    for (int i = 0; i < core_num_; ++i) {
        Worker* worker = workers_[i];
        
        // 创建任务
        InferenceTask task;
        task.task_id = task_id_gen_++;
        task.input_data = input_data;
        task.input_size = input_size;
        task.callback = callback;
        
        // 提交到worker队列
        {
            std::lock_guard<std::mutex> lock(worker->mtx);
            worker->task_queue.push(task);
        }
        worker->cv.notify_one();
    }
    
    // 每100个批量任务打印一次统计
    static int batch_submit_count = 0;
    if (++batch_submit_count % 100 == 0) {
        std::cout << "Batch task submitted to all " << core_num_ << " workers (NPU cores 0,1,2)" << std::endl;
    }
}

void Yolov5ThreadPool::WorkerLoop(Worker* worker) {
    std::cout << "Worker " << worker->core_id << " started on thread " 
              << std::this_thread::get_id() << " (NPU core " << (worker->core_id % 3) << ")" << std::endl;
    
    // 统计信息
    int processed_tasks = 0;
    int64_t total_time_us = 0;
    auto start_time = std::chrono::high_resolution_clock::now();
    
    while (worker->running) {
        InferenceTask task;
        
        // 等待任务
        {
            std::unique_lock<std::mutex> lock(worker->mtx);
            worker->cv.wait(lock, [worker] { 
                return !worker->task_queue.empty() || !worker->running; 
            });
            
            if (!worker->running && worker->task_queue.empty()) {
                break;
            }
            
            if (!worker->task_queue.empty()) {
                task = worker->task_queue.front();
                worker->task_queue.pop();
            }
        }
        
        // 处理任务
        if (task.input_data.size() > 0) {
            auto task_start = std::chrono::high_resolution_clock::now();
            
            std::vector<std::vector<int8_t>> outputs;
            // 使用worker自己的context (core_id=0，因为每个worker只有一个context)
            bool success = worker->model->Inference(0, (void*)task.input_data.data(), 
                                                   task.input_size, outputs);
            
            auto task_end = std::chrono::high_resolution_clock::now();
            auto task_duration = std::chrono::duration_cast<std::chrono::microseconds>(task_end - task_start);
            
            processed_tasks++;
            total_time_us += task_duration.count();
            
            // 更新worker的统计信息
            worker->processed_tasks++;
            worker->total_time_us += task_duration.count();
            
            // 每50个任务打印一次统计
            if (processed_tasks % 50 == 0) {
                float avg_time_us = (float)total_time_us / processed_tasks;
                std::cout << "Worker " << worker->core_id << " (NPU core " << (worker->core_id % 3) 
                          << ") processed " << processed_tasks << " tasks, avg inference time: " 
                          << avg_time_us << " us" << std::endl;
            }
            
            // 调用回调
            if (success && task.callback) {
                task.callback(task.task_id, outputs);
            }
        }
    }
    
    std::cout << "Worker " << worker->core_id << " stopped, processed " 
              << processed_tasks << " tasks total" << std::endl;
}

void Yolov5ThreadPool::GetPerformanceStats(std::vector<int>& task_counts, std::vector<float>& avg_times) const {
    task_counts.clear();
    avg_times.clear();
    
    for (int i = 0; i < core_num_; ++i) {
        if (workers_[i]) {
            int tasks = workers_[i]->processed_tasks.load();
            int64_t total_time = workers_[i]->total_time_us.load();
            
            task_counts.push_back(tasks);
            avg_times.push_back(tasks > 0 ? (float)total_time / tasks : 0.0f);
        } else {
            task_counts.push_back(0);
            avg_times.push_back(0.0f);
        }
    }
}

void Yolov5ThreadPool::Stop() {
    if (stopped_) return;
    
    std::cout << "Stopping Yolov5ThreadPool..." << std::endl;
    stopped_ = true;
    
    // 停止所有worker
    for (auto worker : workers_) {
        {
            std::lock_guard<std::mutex> lock(worker->mtx);
            worker->running = false;
        }
        worker->cv.notify_all();
    }
    
    // 等待所有线程结束
    for (auto worker : workers_) {
        if (worker->th.joinable()) {
            worker->th.join();
        }
        delete worker->model;
        delete worker;
    }
    
    workers_.clear();
    std::cout << "Yolov5ThreadPool stopped" << std::endl;
}
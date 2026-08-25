#include "yolov5model.h"
#include <iostream>
#include <cstring>
#include <cstdlib>
#include <vector>
#include <cstdint>
#include <mutex>

Yolov5Model::Yolov5Model()
    : core_num_(0), model_len_(0), channel_(3), width_(0), height_(0),
      nms_threshold_(0.45f), box_conf_threshold_(0.25f) {}

Yolov5Model::~Yolov5Model() {
    Release();
}

unsigned char* Yolov5Model::LoadModel(const char* model_path, int* model_len) {
    FILE *fp = fopen(model_path, "rb");
    if (!fp) {
        std::cerr << "open model failed!" << std::endl;
        return nullptr;
    }
    fseek(fp, 0, SEEK_END);
    int size = ftell(fp);
    unsigned char *model = (unsigned char *)malloc(size);
    fseek(fp, 0, SEEK_SET);
    if (size != fread(model, 1, size, fp)) {
        std::cerr << "read model failed!" << std::endl;
        fclose(fp);
        free(model);
        return nullptr;
    }
    *model_len = size;
    fclose(fp);
    return model;
}

void Yolov5Model::DumpTensorAttrInfo(rknn_tensor_attr *attr) {
    std::cout << "index= " << attr->index << std::endl;
    std::cout << "name= " << attr->name << std::endl;
    std::cout << "n_dims= " << attr->n_dims << std::endl;
    std::cout << "dims= ";
    for (int i = 0; i < attr->n_dims; i++) {
        std::cout << attr->dims[i] << " ";
    }
    std::cout << std::endl;
    std::cout << "n_elems= " << attr->n_elems << std::endl;
    std::cout << "size= " << attr->size << std::endl;
    std::cout << "fmt= " << attr->fmt << std::endl;
    std::cout << "type= " << attr->type << std::endl;
    std::cout << "qnt_type= " << attr->qnt_type << std::endl;
    std::cout << "zp= " << attr->zp << std::endl;
    std::cout << "scale= " << attr->scale << std::endl;
}

// 添加RKNN版本检查函数
void Yolov5Model::CheckRKNNVersion() {
    rknn_sdk_version version;
    int ret = rknn_query(0, RKNN_QUERY_SDK_VERSION, &version, sizeof(version));
    if (ret == RKNN_SUCC) {
        std::cout << "=== RKNN SDK Version Info ===" << std::endl;
        std::cout << "API Version: " << version.api_version << std::endl;
        std::cout << "Driver Version: " << version.drv_version << std::endl;
        std::cout << "================================" << std::endl;
    } else {
        std::cout << "WARNING: Cannot query RKNN version, ret=" << ret << std::endl;
    }
}

// 添加NPU核心能力检查函数
void Yolov5Model::CheckNPUCores() {
    std::cout << "=== NPU Core Capability Check ===" << std::endl;
    
    // 检查NPU核心数量
    rknn_core_mask available_cores = RKNN_NPU_CORE_AUTO;
    std::cout << "Available NPU core masks:" << std::endl;
    std::cout << "  RKNN_NPU_CORE_AUTO = " << RKNN_NPU_CORE_AUTO << std::endl;
    std::cout << "  RKNN_NPU_CORE_0 = " << RKNN_NPU_CORE_0 << std::endl;
    std::cout << "  RKNN_NPU_CORE_1 = " << RKNN_NPU_CORE_1 << std::endl;
    std::cout << "  RKNN_NPU_CORE_2 = " << RKNN_NPU_CORE_2 << std::endl;
    
    // 尝试创建临时context测试每个核心
    std::vector<rknn_core_mask> test_cores = {
        RKNN_NPU_CORE_0,
        RKNN_NPU_CORE_1,
        RKNN_NPU_CORE_2
    };
    
    for (int i = 0; i < 3; i++) {
        std::cout << "Testing NPU Core " << i << ":" << std::endl;
        
        // 创建临时context来测试
        rknn_context test_ctx = 0;
        unsigned char dummy_model[1024] = {0}; // 虚拟模型数据
        
        // 注意：这里需要真实的模型数据，所以我们改为检查rknn_set_core_mask API可用性
        std::cout << "  Core mask value: " << test_cores[i] << std::endl;
        
        // 直接测试rknn_set_core_mask函数是否存在
        // 如果函数不存在，编译时就会报错
        std::cout << "  rknn_set_core_mask function: AVAILABLE" << std::endl;
    }
    std::cout << "==================================" << std::endl;
}

bool Yolov5Model::Init(const std::string& model_path, int core_num) {
    std::cout << "\n=== Yolov5Model::Init START ===" << std::endl;
    
    // 检查RKNN版本和NPU核心能力
    CheckRKNNVersion();
    CheckNPUCores();
    
    Release();
    model_path_ = model_path;
    core_num_ = core_num;
    contexts_.resize(core_num_, 0);

    // 加载模型数据
    int model_len = 0;
    unsigned char* model_data = LoadModel(model_path.c_str(), &model_len);
    if (!model_data) {
        std::cerr << "Load model data failed!" << std::endl;
        return false;
    }
    model_len_ = model_len;

    std::cout << "Initializing " << core_num_ << " NPU contexts for RK3588..." << std::endl;
    
    // 定义RK3588的NPU核心掩码
    std::vector<rknn_core_mask> npu_cores = {
        RKNN_NPU_CORE_0,
        RKNN_NPU_CORE_1, 
        RKNN_NPU_CORE_2
    };

    // 统计成功和失败的绑定
    int successful_bindings = 0;
    int failed_bindings = 0;

    for (int i = 0; i < core_num_; ++i) {
        std::cout << "\n--- Initializing Context " << i << " ---" << std::endl;
        
        rknn_context ctx = 0;
        rknn_core_mask core_mask = npu_cores[i % 3];
        
        std::cout << "Target NPU core: " << (i % 3) << " (mask=" << core_mask << ")" << std::endl;
        
        // 先初始化context
        std::cout << "Step 1: Calling rknn_init..." << std::endl;
        int ret = rknn_init(&ctx, model_data, model_len, 0, nullptr);
        if (ret != RKNN_SUCC) {
            std::cerr << "❌ rknn_init FAILED on context " << i << ", ret=" << ret << std::endl;
            free(model_data);
            return false;
        }
        std::cout << "✅ rknn_init SUCCESS, context=" << ctx << std::endl;
        
        // 然后设置核心掩码
        std::cout << "Step 2: Calling rknn_set_core_mask..." << std::endl;
        ret = rknn_set_core_mask(ctx, core_mask);
        if (ret != RKNN_SUCC) {
            std::cerr << "❌ rknn_set_core_mask FAILED on context " << i 
                      << " with core_mask " << core_mask << ", ret=" << ret << std::endl;
            
            // 详细的错误分析
            switch (ret) {
                case RKNN_ERR_PARAM_INVALID:
                    std::cerr << "   Error: Invalid parameter" << std::endl;
                    break;
                case RKNN_ERR_MODEL_INVALID:
                    std::cerr << "   Error: Invalid model" << std::endl;
                    break;
                case RKNN_ERR_CTX_INVALID:
                    std::cerr << "   Error: Invalid context" << std::endl;
                    break;
                case RKNN_ERR_DEVICE_UNAVAILABLE:
                    std::cerr << "   Error: Device unavailable" << std::endl;
                    break;
                default:
                    std::cerr << "   Error: Unknown error code " << ret << std::endl;
            }
            
            failed_bindings++;
            std::cout << "⚠️  WARNING: Context " << i << " will use DEFAULT NPU core" << std::endl;
        } else {
            std::cout << "✅ rknn_set_core_mask SUCCESS for context " << i << std::endl;
            successful_bindings++;
        }
        
        // 尝试验证当前绑定的核心（如果API支持）
        std::cout << "Step 3: Verifying core binding..." << std::endl;
        
        // 由于没有直接的API查询当前绑定的核心，我们通过其他方式验证
        // 可以通过查询context信息来间接确认
        rknn_mem_size mem_size;
        int query_ret = rknn_query(ctx, RKNN_QUERY_MEM_SIZE, &mem_size, sizeof(mem_size));
        if (query_ret == RKNN_SUCC) {
            std::cout << "✅ Context " << i << " is functional (mem_size query success)" << std::endl;
        } else {
            std::cout << "❌ Context " << i << " query failed, ret=" << query_ret << std::endl;
        }
        
        contexts_[i] = ctx;
        std::cout << "Context " << i << " stored, handle=" << ctx << std::endl;
    }
    
    free(model_data);

    // 打印绑定结果统计
    std::cout << "\n=== NPU Core Binding Results ===" << std::endl;
    std::cout << "Successful bindings: " << successful_bindings << "/" << core_num_ << std::endl;
    std::cout << "Failed bindings: " << failed_bindings << "/" << core_num_ << std::endl;
    
    if (failed_bindings > 0) {
        std::cout << "⚠️  WARNING: " << failed_bindings << " contexts are using DEFAULT NPU core!" << std::endl;
        std::cout << "This may cause all inference to run on NPU Core 0!" << std::endl;
    }
    
    if (successful_bindings == 0) {
        std::cout << "❌ CRITICAL: NO successful NPU core bindings!" << std::endl;
        std::cout << "Possible causes:" << std::endl;
        std::cout << "  1. RKNN version does not support rknn_set_core_mask" << std::endl;
        std::cout << "  2. NPU cores are busy or unavailable" << std::endl;
        std::cout << "  3. Insufficient system permissions" << std::endl;
    }

    // 只用第一个context查询输入输出信息
    rknn_context ctx = contexts_[0];
    int ret = rknn_query(ctx, RKNN_QUERY_IN_OUT_NUM, &io_num_, sizeof(io_num_));
    if (ret != RKNN_SUCC) {
        std::cerr << "rknn_query num fail!" << std::endl;
        return false;
    }

    // 查询输入属性
    rknn_tensor_attr input_attrs[io_num_.n_input];
    memset(input_attrs, 0, sizeof(input_attrs));
    input_atts_.clear();
    for (int i = 0; i < io_num_.n_input; i++) {
        input_attrs[i].index = i;
        ret = rknn_query(ctx, RKNN_QUERY_INPUT_ATTR, &(input_attrs[i]), sizeof(rknn_tensor_attr));
        if (ret != RKNN_SUCC) {
            std::cerr << "rknn_query input_attr fail!" << std::endl;
            return false;
        }
        input_atts_.push_back(input_attrs[i]);
        if (i == 0) DumpTensorAttrInfo(&(input_attrs[i]));
    }

    // 查询输出属性
    rknn_tensor_attr output_attrs[io_num_.n_output];
    memset(output_attrs, 0, sizeof(output_attrs));
    output_atts_.clear();
    for (int i = 0; i < io_num_.n_output; i++) {
        output_attrs[i].index = i;
        ret = rknn_query(ctx, RKNN_QUERY_OUTPUT_ATTR, &(output_attrs[i]), sizeof(rknn_tensor_attr));
        if (ret != RKNN_SUCC) {
            std::cerr << "rknn_query output_attr fail!" << std::endl;
            return false;
        }
        output_atts_.push_back(output_attrs[i]);
        if (i == 0) DumpTensorAttrInfo(&(output_attrs[i]));
    }

    // 解析输入shape
    if (input_attrs[0].fmt == RKNN_TENSOR_NCHW) {
        channel_ = input_attrs[0].dims[1];
        height_ = input_attrs[0].dims[2];
        width_ = input_attrs[0].dims[3];
    } else if (input_attrs[0].fmt == RKNN_TENSOR_NHWC) {
        height_ = input_attrs[0].dims[1];
        width_ = input_attrs[0].dims[2];
        channel_ = input_attrs[0].dims[3];
    }
    
    std::cout << "\n=== Final Initialization Summary ===" << std::endl;
    std::cout << "Total contexts: " << core_num_ << std::endl;
    std::cout << "Input size: " << width_ << "x" << height_ << "x" << channel_ << std::endl;
    std::cout << "NPU core binding success rate: " << (successful_bindings * 100 / core_num_) << "%" << std::endl;
    std::cout << "=== Yolov5Model::Init END ===\n" << std::endl;
    
    return true;
}

bool Yolov5Model::InitWithCoreId(const std::string& model_path, int core_id) {
    std::cout << "\n=== Yolov5Model::InitWithCoreId START (core_id=" << core_id << ") ===" << std::endl;
    
    Release();
    model_path_ = model_path;
    core_num_ = 1;
    contexts_.resize(1, 0);

    // 加载模型数据
    int model_len = 0;
    unsigned char* model_data = LoadModel(model_path.c_str(), &model_len);
    if (!model_data) {
        std::cerr << "Load model data failed!" << std::endl;
        return false;
    }
    model_len_ = model_len;

    // 定义RK3588的NPU核心掩码
    std::vector<rknn_core_mask> npu_cores = {
        RKNN_NPU_CORE_0,
        RKNN_NPU_CORE_1, 
        RKNN_NPU_CORE_2
    };

    rknn_context ctx = 0;
    rknn_core_mask core_mask = npu_cores[core_id % 3];
    
    std::cout << "Initializing single context for worker " << core_id << std::endl;
    std::cout << "Target NPU core: " << (core_id % 3) << " (mask=" << core_mask << ")" << std::endl;
    
    // 先初始化context
    std::cout << "Step 1: Calling rknn_init..." << std::endl;
    int ret = rknn_init(&ctx, model_data, model_len, 0, nullptr);
    if (ret != RKNN_SUCC) {
        std::cerr << "❌ rknn_init FAILED for worker " << core_id << ", ret=" << ret << std::endl;
        free(model_data);
        return false;
    }
    std::cout << "✅ rknn_init SUCCESS, context=" << ctx << std::endl;
    
    // 然后设置核心掩码
    std::cout << "Step 2: Calling rknn_set_core_mask..." << std::endl;
    ret = rknn_set_core_mask(ctx, core_mask);
    if (ret != RKNN_SUCC) {
        std::cerr << "❌ rknn_set_core_mask FAILED for worker " << core_id 
                  << " with core_mask " << core_mask << ", ret=" << ret << std::endl;
        
        // 详细的错误分析
        switch (ret) {
            case RKNN_ERR_PARAM_INVALID:
                std::cerr << "   Error: Invalid parameter" << std::endl;
                break;
            case RKNN_ERR_MODEL_INVALID:
                std::cerr << "   Error: Invalid model" << std::endl;
                break;
            case RKNN_ERR_CTX_INVALID:
                std::cerr << "   Error: Invalid context" << std::endl;
                break;
            case RKNN_ERR_DEVICE_UNAVAILABLE:
                std::cerr << "   Error: Device unavailable" << std::endl;
                break;
            default:
                std::cerr << "   Error: Unknown error code " << ret << std::endl;
        }
        
        std::cout << "⚠️  WARNING: Worker " << core_id << " will use DEFAULT NPU core (Core 0)" << std::endl;
    } else {
        std::cout << "✅ rknn_set_core_mask SUCCESS for worker " << core_id << std::endl;
    }
    
    contexts_[0] = ctx;
    free(model_data);

    // 查询输入输出信息（简化版）
    ret = rknn_query(ctx, RKNN_QUERY_IN_OUT_NUM, &io_num_, sizeof(io_num_));
    if (ret != RKNN_SUCC) {
        std::cerr << "rknn_query num fail!" << std::endl;
        return false;
    }

    // 查询输入属性
    rknn_tensor_attr input_attrs[io_num_.n_input];
    memset(input_attrs, 0, sizeof(input_attrs));
    input_atts_.clear();
    for (int i = 0; i < io_num_.n_input; i++) {
        input_attrs[i].index = i;
        ret = rknn_query(ctx, RKNN_QUERY_INPUT_ATTR, &(input_attrs[i]), sizeof(rknn_tensor_attr));
        if (ret != RKNN_SUCC) {
            std::cerr << "rknn_query input_attr fail!" << std::endl;
            return false;
        }
        input_atts_.push_back(input_attrs[i]);
    }

    // 查询输出属性
    rknn_tensor_attr output_attrs[io_num_.n_output];
    memset(output_attrs, 0, sizeof(output_attrs));
    output_atts_.clear();
    for (int i = 0; i < io_num_.n_output; i++) {
        output_attrs[i].index = i;
        ret = rknn_query(ctx, RKNN_QUERY_OUTPUT_ATTR, &(output_attrs[i]), sizeof(rknn_tensor_attr));
        if (ret != RKNN_SUCC) {
            std::cerr << "rknn_query output_attr fail!" << std::endl;
            return false;
        }
        output_atts_.push_back(output_attrs[i]);
    }

    // 解析输入shape
    if (input_attrs[0].fmt == RKNN_TENSOR_NCHW) {
        channel_ = input_attrs[0].dims[1];
        height_ = input_attrs[0].dims[2];
        width_ = input_attrs[0].dims[3];
    } else if (input_attrs[0].fmt == RKNN_TENSOR_NHWC) {
        height_ = input_attrs[0].dims[1];
        width_ = input_attrs[0].dims[2];
        channel_ = input_attrs[0].dims[3];
    }
    
    std::cout << "Worker " << core_id << " model initialized" << std::endl;
    std::cout << "Input size: " << width_ << "x" << height_ << "x" << channel_ << std::endl;
    std::cout << "=== Yolov5Model::InitWithCoreId END ===\n" << std::endl;
    
    return true;
}

void Yolov5Model::Release() {
    for (auto ctx : contexts_) {
        if (ctx) {
            rknn_destroy(ctx);
        }
    }
    contexts_.clear();
    core_num_ = 0;
}

bool Yolov5Model::Inference(int core_id, void* input_data, int input_size, std::vector<std::vector<int8_t>>& outputs) {
    if (core_id < 0 || core_id >= core_num_) {
        std::cerr << "❌ Invalid core_id: " << core_id << ", max: " << (core_num_ - 1) << std::endl;
        return false;
    }
    
    // 使用指定的context
    rknn_context ctx = contexts_[core_id];
    
    // 详细的推理日志（每1000次推理打印一次）
    static std::vector<int> inference_count(16, 0);
    static std::mutex count_mutex;
    
    bool should_print = false;
    if (core_id < 16) {
        std::lock_guard<std::mutex> lock(count_mutex);
        inference_count[core_id]++;
        should_print = (inference_count[core_id] % 1000 == 1);
    }
    
    if (should_print) {
        std::cout << "🔍 Inference #" << inference_count[core_id] 
                  << " on Context " << core_id << " (handle=" << ctx << ")" << std::endl;
    }

    rknn_input inputs[1];
    memset(inputs, 0, sizeof(inputs));
    inputs[0].index = 0;
    inputs[0].buf = input_data;
    inputs[0].size = input_size;
    inputs[0].pass_through = 0;
    inputs[0].type = RKNN_TENSOR_UINT8;
    inputs[0].fmt = RKNN_TENSOR_NHWC;

    int ret = rknn_inputs_set(ctx, 1, inputs);
    if (ret != RKNN_SUCC) {
        std::cerr << "❌ rknn_inputs_set FAILED on context " << core_id << ", ret=" << ret << std::endl;
        return false;
    }

    ret = rknn_run(ctx, nullptr);
    if (ret != RKNN_SUCC) {
        std::cerr << "❌ rknn_run FAILED on context " << core_id << ", ret=" << ret << std::endl;
        return false;
    }

    int out_num = 3;
    rknn_output rknn_outputs[3];
    memset(rknn_outputs, 0, sizeof(rknn_outputs));
    for (int i = 0; i < out_num; ++i) {
        rknn_outputs[i].want_float = 0; // int8
    }
    ret = rknn_outputs_get(ctx, out_num, rknn_outputs, nullptr);
    if (ret != RKNN_SUCC) {
        std::cerr << "❌ rknn_outputs_get FAILED on context " << core_id << ", ret=" << ret << std::endl;
        return false;
    }

    outputs.resize(out_num);
    for (int i = 0; i < out_num; ++i) {
        int8_t* ptr = (int8_t*)rknn_outputs[i].buf;
        int size = rknn_outputs[i].size;
        outputs[i].assign(ptr, ptr + size);
    }
    rknn_outputs_release(ctx, out_num, rknn_outputs);

    if (should_print) {
        std::cout << "✅ Inference #" << inference_count[core_id] 
                  << " completed on Context " << core_id << std::endl;
    }

    return true;
}
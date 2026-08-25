#ifndef YOLOV5MODEL_H
#define YOLOV5MODEL_H

#include <vector>
#include <string>
#include "rknn_api.h"

class Yolov5Model {
public:
    Yolov5Model();
    ~Yolov5Model();

    // 多核心初始化，core_num为NPU核心数
    bool Init(const std::string& model_path, int core_num);
    
    // 单核心初始化，指定NPU核心ID
    bool InitWithCoreId(const std::string& model_path, int core_id);

    // 释放所有context
    void Release();

    // 推理接口，指定core id
    bool Inference(int core_id, void* input_data, int input_size, std::vector<std::vector<int8_t>>& outputs);

    int GetCoreNum() const { return core_num_; }

    // 获取输入输出信息
    int GetInputWidth() const { return width_; }
    int GetInputHeight() const { return height_; }
    int GetInputChannel() const { return channel_; }
    const std::vector<rknn_tensor_attr>& GetOutputAtts() const { return output_atts_; }

private:
    std::vector<rknn_context> contexts_; // 每个core一个context
    int core_num_;
    std::string model_path_;

    // 模型参数
    int model_len_;
    int channel_;
    int width_;
    int height_;
    float nms_threshold_;
    float box_conf_threshold_;
    rknn_input_output_num io_num_;
    std::vector<rknn_tensor_attr> input_atts_;
    std::vector<rknn_tensor_attr> output_atts_;

    // 加载模型文件到内存
    unsigned char* LoadModel(const char* model_path, int* model_len);
    void DumpTensorAttrInfo(rknn_tensor_attr *attr);
    
    // 新增的私有方法
    void CheckRKNNVersion();
    void CheckNPUCores();
};

#endif // YOLOV5MODEL_H
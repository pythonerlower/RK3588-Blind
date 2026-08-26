#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

#include "media/bounded_media_queue.h"
#include "media/media_config.h"

namespace {

void Require(bool condition, const char *message)
{
    if (!condition) {
        std::cerr << "[FAIL] " << message << std::endl;
        std::exit(EXIT_FAILURE);
    }
}

void TestQueueDropsWithoutBlockingAndDrainsAfterStop()
{
    rk3588_blind::BoundedMediaQueue<int> queue(2U);
    Require(queue.TryPush(1), "第一帧应入队");
    Require(queue.TryPush(2), "第二帧应入队");
    Require(!queue.TryPush(3), "队列满时应立即丢弃旁路帧");
    Require(queue.HighWatermark() == 2U, "队列水位应受容量约束");
    queue.Stop();
    int value = 0;
    Require(queue.WaitPop(&value) && value == 1, "停止后应排空第一帧");
    Require(queue.WaitPop(&value) && value == 2, "停止后应排空第二帧");
    Require(!queue.WaitPop(&value), "排空后应结束等待");
    Require(!queue.TryPush(4), "停止后不能再次入队");
}

void TestStreamEndpointValidation()
{
    rk3588_blind::StreamEndpoint endpoint;
    std::string error;
    Require(rk3588_blind::ParseStreamEndpoint("192.168.137.100:5004", &endpoint, &error),
            "合法 IPv4 endpoint 应通过");
    Require(endpoint.host == "192.168.137.100" && endpoint.port == 5004U,
            "endpoint 解析结果错误");
    Require(!rk3588_blind::ParseStreamEndpoint("host;bad:5004", &endpoint, &error),
            "非 IPv4 地址必须拒绝");
    Require(!rk3588_blind::ParseStreamEndpoint("127.0.0.1:0", &endpoint, &error),
            "端口 0 必须拒绝");
    Require(!rk3588_blind::ParseStreamEndpoint("127.0.0.1:65536", &endpoint, &error),
            "越界端口必须拒绝");
}

void TestMediaConfigValidation()
{
    rk3588_blind::MediaConfig config;
    std::string error;
    Require(!rk3588_blind::ValidateMediaConfig(config, &error),
            "无 sink 配置必须拒绝");
    config.record_path = "output.h264";
    Require(rk3588_blind::ValidateMediaConfig(config, &error), "默认录像配置应通过");
    config.width = 641;
    Require(!rk3588_blind::ValidateMediaConfig(config, &error), "奇数 NV12 宽度必须拒绝");
}

}  // namespace

int main()
{
    TestQueueDropsWithoutBlockingAndDrainsAfterStop();
    TestStreamEndpointValidation();
    TestMediaConfigValidation();
    std::cout << "phase8 unit tests passed" << std::endl;
    return EXIT_SUCCESS;
}

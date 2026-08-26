#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#include "audio/bounded_queue.h"
#include "audio/command_router.h"
#include "audio/pcm_channel_mapper.h"
#include "audio/vad_state_tracker.h"

namespace {

int failures = 0;

void Expect(bool condition, const char *message)
{
    if (!condition) {
        std::cerr << "[FAIL] " << message << std::endl;
        ++failures;
    }
}

}  // namespace

int main()
{
    rk3588_blind::DropOldestQueue<int> queue(2U);
    Expect(queue.IsValid(), "正容量队列必须有效");
    Expect(queue.Push(1) == rk3588_blind::QueuePushResult::kPushed,
           "第一项应直接入队");
    Expect(queue.Push(2) == rk3588_blind::QueuePushResult::kPushed,
           "第二项应直接入队");
    Expect(queue.Push(3) == rk3588_blind::QueuePushResult::kDroppedOldest,
           "满载时必须丢弃最旧项而不是阻塞生产者");
    int value = 0;
    Expect(queue.WaitPop(&value) && value == 2, "被保留的第一项应是 2");
    Expect(queue.WaitPop(&value) && value == 3, "被保留的第二项应是 3");
    Expect(queue.DroppedCount() == 1U, "丢弃计数必须准确");
    Expect(queue.HighWatermark() == 2U, "高水位不得超过容量");

    auto waiter = std::async(std::launch::async, [&queue] {
        int ignored = 0;
        return queue.WaitPop(&ignored);
    });
    queue.Close();
    Expect(waiter.wait_for(std::chrono::milliseconds(100)) == std::future_status::ready,
           "Close 必须唤醒阻塞消费者");
    Expect(!waiter.get(), "关闭且空的队列不得伪造数据");
    Expect(queue.Push(4) == rk3588_blind::QueuePushResult::kClosed,
           "关闭后必须拒绝生产者");

    rk3588_blind::DropOldestQueue<int> invalid_queue(0U);
    Expect(!invalid_queue.IsValid(), "零容量队列必须被识别为非法");
    Expect(invalid_queue.Push(1) == rk3588_blind::QueuePushResult::kClosed,
           "零容量队列不得接受输入");

    using rk3588_blind::VoiceCommand;
    Expect(rk3588_blind::ClassifyVoiceCommand("请问前面有什么？") ==
               VoiceCommand::kDescribeAhead,
           "应识别前方场景命令");
    Expect(rk3588_blind::ClassifyVoiceCommand("有什么。") == VoiceCommand::kDescribeAhead,
           "声学回采丢失前缀时仍应按无歧义核心短语归类");
    Expect(rk3588_blind::ClassifyVoiceCommand("现在有车吗") == VoiceCommand::kCheckVehicle,
           "应识别车辆命令同义表达");
    Expect(rk3588_blind::ClassifyVoiceCommand("红灯还是绿灯") == VoiceCommand::kTrafficLight,
           "应识别交通灯命令");
    Expect(rk3588_blind::ClassifyVoiceCommand("麻烦再说一遍") == VoiceCommand::kRepeat,
           "应识别重复命令");
    Expect(rk3588_blind::ClassifyVoiceCommand("停止播报，重复一下") ==
               VoiceCommand::kStopPlayback,
           "停止命令必须具有更高解析优先级");
    Expect(rk3588_blind::ClassifyVoiceCommand("今天天气如何") == VoiceCommand::kUnknown,
           "自由对话不得被伪装成固定命令");

    rk3588_blind::VadStateTracker tracker;
    Expect(tracker.State() == rk3588_blind::VadState::kSilence, "VAD 初始必须静音");
    Expect(tracker.Update(true, false) == rk3588_blind::VadState::kSpeechBegin,
           "首次检测到语音必须进入 SPEECH_BEGIN");
    Expect(tracker.Update(true, false) == rk3588_blind::VadState::kSpeaking,
           "持续检测到语音必须进入 SPEECHING");
    Expect(tracker.Update(false, true) == rk3588_blind::VadState::kSpeechEnd,
           "产出完整 segment 必须进入 SPEECH_END");
    Expect(tracker.Update(false, false) == rk3588_blind::VadState::kSilence,
           "结束后必须回到 SILENCE");
    tracker.Reset();
    Expect(tracker.State() == rk3588_blind::VadState::kSilence, "Reset 必须回到静音");

    const std::vector<int16_t> mono = {
        0, 1234, -1234, std::numeric_limits<int16_t>::min(),
        std::numeric_limits<int16_t>::max()};
    std::vector<int16_t> differential;
    Expect(rk3588_blind::MonoToDifferentialStereo(
               mono.data(), mono.size(), &differential),
           "单声道必须能转换为 P19 差分双声道");
    Expect(differential.size() == mono.size() * 2U,
           "差分输出必须为双声道交错帧");
    Expect(differential[2] == 1234 && differential[3] == -1234 &&
               differential[4] == -1234 && differential[5] == 1234,
           "每帧必须满足 L=S、R=-S，避免 L=R 抵消");
    Expect(differential[6] == std::numeric_limits<int16_t>::min() &&
               differential[7] == std::numeric_limits<int16_t>::max(),
           "INT16_MIN 反相必须饱和，禁止有符号溢出");
    Expect(!rk3588_blind::MonoToDifferentialStereo(nullptr, 1U, &differential),
           "非空帧不得接受空输入指针");

    if (failures != 0) {
        return EXIT_FAILURE;
    }
    std::cout << "Phase6 audio core tests passed" << std::endl;
    return EXIT_SUCCESS;
}

#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <string>

#include "audio/audio_arbitrator.h"
#include "audio/audio_message.h"
#include "audio/priority_audio_queue.h"
#include "safety/command_router.h"
#include "safety/safety_event_engine.h"

namespace {

int failures = 0;

void Expect(bool condition, const char *message)
{
    if (!condition) {
        std::cerr << "[FAIL] " << message << std::endl;
        ++failures;
    }
}

rk3588_blind::SafetyDetection Detection(const char *label, float left, float top,
                                         float right, float bottom)
{
    rk3588_blind::SafetyDetection detection;
    detection.label = label;
    detection.confidence = 0.9F;
    detection.left = left;
    detection.top = top;
    detection.right = right;
    detection.bottom = bottom;
    return detection;
}

rk3588_blind::AudioMessage Message(const char *text, int32_t priority)
{
    rk3588_blind::AudioMessage message;
    message.text = text;
    message.priority = priority;
    message.timestamp = std::chrono::steady_clock::now();
    return message;
}

}  // namespace

int main()
{
    using namespace std::chrono;
    using rk3588_blind::SafetyLevel;

    rk3588_blind::SceneState scene(4U);
    rk3588_blind::SafetyEngineConfig config;
    config.enter_persistence_frames = 2U;
    config.exit_persistence_frames = 2U;
    config.cooldown = milliseconds(1000);
    rk3588_blind::SafetyEventEngine engine(&scene, config);
    const auto base = steady_clock::now();
    std::string error;
    rk3588_blind::SafetyEvaluation evaluation;
    const auto caution_car = Detection("car", 0.35F, 0.55F, 0.65F, 0.80F);
    Expect(engine.Evaluate({caution_car}, base, &evaluation, &error),
           "首帧风险评估必须成功");
    Expect(evaluation.level == SafetyLevel::kNormal && !evaluation.event_emitted,
           "风险必须经过 persistence，首帧不得播报");
    Expect(engine.Evaluate({caution_car}, base + milliseconds(33), &evaluation, &error),
           "第二帧风险评估必须成功");
    Expect(evaluation.level == SafetyLevel::kCaution && evaluation.event_emitted,
           "持续两帧的 ROI 车辆必须进入 CAUTION 并触发事件");
    Expect(engine.Evaluate({caution_car}, base + milliseconds(66), &evaluation, &error),
           "重复风险评估必须成功");
    Expect(!evaluation.event_emitted,
           "cooldown 内同类别同等级事件不得逐帧重复播报");
    Expect(engine.Evaluate({caution_car}, base + milliseconds(1100), &evaluation, &error),
           "cooldown 后风险评估必须成功");
    Expect(evaluation.event_emitted, "持续风险在 cooldown 后允许提醒一次");

    const auto danger_car = Detection("car", 0.25F, 0.35F, 0.75F, 0.75F);
    Expect(engine.Evaluate({danger_car}, base + milliseconds(1200), &evaluation, &error),
           "DANGER 第一帧评估必须成功");
    Expect(engine.Evaluate({danger_car}, base + milliseconds(1233), &evaluation, &error),
           "DANGER 第二帧评估必须成功");
    Expect(evaluation.level == SafetyLevel::kDanger && evaluation.event_emitted &&
               evaluation.event.announcement.find("危险") != std::string::npos,
           "风险升级必须绕过旧 CAUTION cooldown 并输出危险播报");

    const rk3588_blind::SceneSnapshot snapshot = scene.Snapshot();
    Expect(snapshot.safety_level == SafetyLevel::kDanger &&
               snapshot.latest_summary.find("汽车") != std::string::npos,
           "SceneState 必须原子发布最新风险与场景摘要");
    auto response = rk3588_blind::RouteSafetyCommand(
        rk3588_blind::VoiceCommand::kDescribeAhead, scene);
    Expect(response.handled && response.action == rk3588_blind::SafetyCommandAction::kSpeak &&
               response.text.find("汽车") != std::string::npos,
           "前方问询必须读取 SceneState 最新摘要");
    response = rk3588_blind::RouteSafetyCommand(
        rk3588_blind::VoiceCommand::kCheckVehicle, scene);
    Expect(response.text == "前方检测到车辆", "车辆问询必须识别 COCO 车辆类别");
    response = rk3588_blind::RouteSafetyCommand(
        rk3588_blind::VoiceCommand::kRepeat, scene);
    Expect(response.action == rk3588_blind::SafetyCommandAction::kRepeatLast,
           "重复命令必须路由到 AudioService，而不是生成伪文本");
    response = rk3588_blind::RouteSafetyCommand(
        rk3588_blind::VoiceCommand::kStopPlayback, scene);
    Expect(response.action == rk3588_blind::SafetyCommandAction::kCancelNoncritical,
           "停止命令不得取消 P0 DANGER");

    rk3588_blind::PriorityAudioQueue priority_queue(3U);
    Expect(priority_queue.Push(Message("普通一", rk3588_blind::kAudioPriorityNormal)) ==
               rk3588_blind::PriorityQueuePushResult::kPushed,
           "普通消息必须入队");
    Expect(priority_queue.Push(Message("普通二", rk3588_blind::kAudioPriorityNormal)) ==
               rk3588_blind::PriorityQueuePushResult::kPushed,
           "同优先级消息必须入队");
    Expect(priority_queue.Push(Message("危险", rk3588_blind::kAudioPriorityDanger)) ==
               rk3588_blind::PriorityQueuePushResult::kPushed,
           "危险消息必须入队");
    rk3588_blind::AudioMessage popped;
    Expect(priority_queue.WaitPop(&popped) && popped.text == "危险",
           "P0 DANGER 必须先于已排队普通语音播放");
    Expect(priority_queue.WaitPop(&popped) && popped.text == "普通一",
           "同优先级必须保持 FIFO");
    Expect(priority_queue.ClearBelow(rk3588_blind::kAudioPriorityDanger) == 1U,
           "cancel_noncritical 必须只清理 P1 队列");

    rk3588_blind::AudioArbitrator arbitrator(milliseconds(250));
    Expect(arbitrator.IsValid(), "250ms half-duplex guard 必须有效");
    arbitrator.OnPlaybackState(true, base);
    Expect(arbitrator.ShouldSuppressAsrAt(base + milliseconds(500)),
           "TTS 播放期间必须屏蔽 ASR");
    arbitrator.OnPlaybackState(false, base + milliseconds(600));
    Expect(arbitrator.ShouldSuppressAsrAt(base + milliseconds(849)),
           "播放结束后的 guard 内仍必须屏蔽 ASR");
    Expect(!arbitrator.ShouldSuppressAsrAt(base + milliseconds(851)),
           "guard 到期后必须恢复 LISTENING");

    const auto stats = engine.GetStats();
    Expect(stats.events_emitted >= 3U && stats.events_suppressed >= 1U,
           "事件发出与抑制必须可观察");

    rk3588_blind::SceneState configured_scene(4U);
    rk3588_blind::SafetyEngineConfig configured;
    configured.enter_persistence_frames = 1U;
    configured.key_classes = {"person"};
    rk3588_blind::SafetyEventEngine configured_engine(&configured_scene, configured);
    Expect(configured_engine.Evaluate({danger_car}, base, &evaluation, &error) &&
               evaluation.level == SafetyLevel::kNormal,
           "Phase9 自定义关键类别必须排除未配置的车辆");
    const auto danger_person = Detection("person", 0.25F, 0.35F, 0.75F, 0.75F);
    Expect(configured_engine.Evaluate({danger_person}, base + milliseconds(33),
                                     &evaluation, &error) &&
               evaluation.level == SafetyLevel::kDanger,
           "Phase9 自定义关键类别必须保留已配置类别的风险判断");

    if (failures != 0) return EXIT_FAILURE;
    std::cout << "Phase7 safety/audio arbitration tests passed" << std::endl;
    return EXIT_SUCCESS;
}

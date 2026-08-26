#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <utility>

#include "audio/audio_service.h"
#include "safety/command_router.h"
#include "safety/safety_event_engine.h"

namespace {

rk3588_blind::SafetyDetection DangerCar()
{
    rk3588_blind::SafetyDetection detection;
    detection.label = "car";
    detection.confidence = 0.95F;
    detection.left = 0.25F;
    detection.top = 0.35F;
    detection.right = 0.75F;
    detection.bottom = 0.75F;
    return detection;
}

}  // namespace

int main(int argc, char **argv)
{
    const std::string device = argc >= 2 ? argv[1] : "pulse";
    rk3588_blind::AudioServiceConfig audio_config;
    audio_config.enable_capture = false;
    audio_config.enable_playback = true;
    audio_config.auto_stop_command = false;
    audio_config.playback.device = device;
    rk3588_blind::AudioService audio(std::move(audio_config));
    std::string error;
    if (!audio.Start([](const rk3588_blind::AsrResult &) {}, &error)) {
        std::cerr << "[ERROR] Phase7 scenario audio start failed: " << error << std::endl;
        return EXIT_FAILURE;
    }

    const std::string long_normal =
        "正在播报普通道路信息，前方道路状态正在持续更新，请保持正常行走速度";
    if (!audio.Speak(long_normal, rk3588_blind::kAudioPriorityNormal)) {
        std::cerr << "[ERROR] Phase7 scenario normal message rejected" << std::endl;
        audio.Stop();
        return EXIT_FAILURE;
    }
    const auto playback_deadline = std::chrono::steady_clock::now() +
                                   std::chrono::seconds(2);
    while (audio.GetStats().arbitration.playback_starts == 0U &&
           std::chrono::steady_clock::now() < playback_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (audio.GetStats().arbitration.playback_starts == 0U) {
        std::cerr << "[ERROR] Phase7 scenario normal playback did not start" << std::endl;
        audio.Stop();
        return EXIT_FAILURE;
    }

    rk3588_blind::SceneState scene;
    rk3588_blind::SafetyEngineConfig engine_config;
    engine_config.enter_persistence_frames = 2U;
    rk3588_blind::SafetyEventEngine engine(&scene, engine_config);
    rk3588_blind::SafetyEvaluation evaluation;
    const auto detected_at = std::chrono::steady_clock::now();
    if (!engine.Evaluate({DangerCar()}, detected_at, &evaluation, &error)) {
        std::cerr << "[ERROR] Phase7 scenario first danger frame failed: " << error
                  << std::endl;
        audio.Stop();
        return EXIT_FAILURE;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const auto persistent_at = std::chrono::steady_clock::now();
    if (!engine.Evaluate({DangerCar()}, persistent_at, &evaluation, &error) ||
        !evaluation.event_emitted ||
        evaluation.event.level != rk3588_blind::SafetyLevel::kDanger) {
        std::cerr << "[ERROR] Phase7 scenario danger event failed: " << error << std::endl;
        audio.Stop();
        return EXIT_FAILURE;
    }
    if (!audio.Speak(evaluation.event.announcement, rk3588_blind::kAudioPriorityDanger,
                     evaluation.event.detected_at)) {
        std::cerr << "[ERROR] Phase7 scenario danger TTS rejected" << std::endl;
        audio.Stop();
        return EXIT_FAILURE;
    }
    scene.RecordAnnouncement(evaluation.event.announcement);
    rk3588_blind::SafetyEvaluation duplicate;
    if (!engine.Evaluate({DangerCar()}, std::chrono::steady_clock::now(),
                         &duplicate, &error) || duplicate.event_emitted) {
        std::cerr << "[ERROR] Phase7 scenario duplicate suppression failed: " << error
                  << std::endl;
        audio.Stop();
        return EXIT_FAILURE;
    }

    const auto response = rk3588_blind::RouteSafetyCommand(
        rk3588_blind::VoiceCommand::kDescribeAhead, scene);
    const auto command_at = std::chrono::steady_clock::now();
    const bool command_accepted = response.handled &&
        response.action == rk3588_blind::SafetyCommandAction::kSpeak &&
        audio.Speak(response.text, rk3588_blind::kAudioPriorityNormal, command_at);

    const auto completion_deadline = std::chrono::steady_clock::now() +
                                     std::chrono::seconds(8);
    while (audio.GetStats().playback.synthesized < 2U &&
           std::chrono::steady_clock::now() < completion_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    const rk3588_blind::AudioServiceStats audio_stats = audio.GetStats();
    const rk3588_blind::SafetyEngineStats safety_stats = engine.GetStats();
    const bool passed = command_accepted && audio_stats.playback.priority_preemptions >= 1U &&
                        audio_stats.playback.synthesized >= 2U &&
                        safety_stats.events_emitted == 1U &&
                        safety_stats.events_suppressed >= 1U;
    std::cout << "PHASE7_SCENARIO_SUMMARY"
              << " danger_events=" << safety_stats.events_emitted
              << " suppressed_events=" << safety_stats.events_suppressed
              << " priority_preemptions=" << audio_stats.playback.priority_preemptions
              << " synthesized=" << audio_stats.playback.synthesized
              << " command_accepted=" << (command_accepted ? 1 : 0)
              << " pass=" << (passed ? 1 : 0) << std::endl;
    audio.Stop();
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}

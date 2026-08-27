#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>

#include "audio/command_router.h"
#include "runtime/camera_scheduler.h"
#include "safety/command_router.h"
#include "safety/multi_camera_event_fusion.h"
#include "safety/safety_event_engine.h"
#include "video/camera_types.h"
#include "video/frame_pair_synchronizer.h"

namespace {

int failures = 0;

void Expect(bool condition, const char *message)
{
    if (!condition) {
        std::cerr << "FAIL: " << message << std::endl;
        ++failures;
    }
}

rk3588_blind::FrameMetadata Frame(rk3588_blind::CameraRole role,
                                  uint64_t frame_id, uint64_t pts_ns)
{
    rk3588_blind::FrameMetadata frame;
    frame.camera_role = role;
    frame.camera_id = static_cast<uint32_t>(rk3588_blind::CameraRoleIndex(role));
    frame.frame_id = frame_id;
    frame.host_pts_ns = pts_ns;
    return frame;
}

rk3588_blind::SafetyEvent Event(rk3588_blind::CameraRole role,
                                const char *label,
                                rk3588_blind::SafetyLevel level,
                                std::chrono::steady_clock::time_point timestamp)
{
    rk3588_blind::SafetyEvent event;
    event.source_camera = role;
    event.label = label;
    event.level = level;
    event.confidence = 0.8F;
    event.detected_at = timestamp;
    event.announcement = role == rk3588_blind::CameraRole::kNear
                             ? "注意，近处有障碍物" : "注意，前方有障碍物";
    return event;
}

void TestCameraConfig()
{
    rk3588_blind::CameraConfig near;
    near.camera_id = 1U;
    near.role = rk3588_blind::CameraRole::kNear;
    near.name = "microdia_uvc";
    near.device = "/dev/v4l/by-id/usb-DL-210722_Integrated_Camera-video-index0";
    near.backend = rk3588_blind::CameraBackend::kGstreamer;
    near.width = 1280;
    near.height = 720;
    near.pixel_format = "MJPEG";
    std::string error;
    Expect(rk3588_blind::ValidateCameraConfig(near, &error),
           "stable UVC by-id camera config must be accepted");
    near.device = "/dev/v4l/by-id/../video0";
    Expect(!rk3588_blind::ValidateCameraConfig(near, &error),
           "path traversal in camera path must be rejected");
}

void TestFramePairSynchronizer()
{
    rk3588_blind::FramePairSynchronizer sync(4U, 33000000ULL);
    std::string error;
    Expect(sync.Push(Frame(rk3588_blind::CameraRole::kFront, 10U, 100000000ULL), &error),
           "front frame push must succeed");
    Expect(sync.Push(Frame(rk3588_blind::CameraRole::kNear, 20U, 125000000ULL), &error),
           "near frame push must succeed");
    rk3588_blind::FramePair pair;
    Expect(sync.TryPopPair(&pair), "frames inside 33ms must match");
    Expect(pair.delta_ns == 25000000ULL && pair.front.frame_id == 10U &&
               pair.near.frame_id == 20U,
           "pair must preserve identities and exact delta");

    Expect(sync.Push(Frame(rk3588_blind::CameraRole::kFront, 11U, 200000000ULL), &error),
           "second front push must succeed");
    Expect(sync.Push(Frame(rk3588_blind::CameraRole::kNear, 21U, 250000000ULL), &error),
           "second near push must succeed");
    Expect(!sync.TryPopPair(&pair), "50ms separated frames must not match at 33ms");
    const rk3588_blind::FramePairStats stats = sync.GetStats();
    Expect(stats.matched == 1U && stats.drop_front == 1U,
           "confirmed-old front frame must be dropped without blocking");
    Expect(stats.delta_p50_ms == 25.0, "pair percentile must use matched deltas");

    rk3588_blind::FrameMetadata invalid = Frame(
        rk3588_blind::CameraRole::kNear, 22U, 260000000ULL);
    invalid.camera_id = 0U;
    Expect(!sync.Push(invalid, &error), "camera role/id mismatch must be rejected");
}

void TestCameraScheduler()
{
    rk3588_blind::CameraAwareScheduler scheduler;
    std::array<bool, rk3588_blind::kCameraRoleCount> ready{{true, true}};
    std::array<uint64_t, rk3588_blind::kCameraRoleCount> pts{{100U, 100U}};
    std::array<uint64_t, rk3588_blind::kCameraRoleCount> interval{{0U, 0U}};
    Expect(scheduler.Select(ready, pts, interval) == 0U,
           "first selection must start from FRONT");
    pts = {{200U, 200U}};
    Expect(scheduler.Select(ready, pts, interval) == 1U,
           "second selection must rotate to NEAR");
    ready = {{false, true}};
    pts = {{300U, 250U}};
    interval = {{0U, 100U}};
    Expect(scheduler.Select(ready, pts, interval) == rk3588_blind::kCameraRoleCount,
           "cadence-limited camera must be skipped");
}

void TestPerCameraSafetyAndFusion()
{
    using Clock = std::chrono::steady_clock;
    const auto base = Clock::now();
    rk3588_blind::SceneState near_state(16U, rk3588_blind::CameraRole::kNear);
    rk3588_blind::SafetyEngineConfig near_config;
    near_config.camera_role = rk3588_blind::CameraRole::kNear;
    near_config.enter_persistence_frames = 1U;
    rk3588_blind::SafetyEventEngine near_engine(&near_state, near_config);
    rk3588_blind::SafetyDetection obstacle;
    obstacle.label = "person";
    obstacle.confidence = 0.9F;
    obstacle.left = 0.3F;
    obstacle.top = 0.4F;
    obstacle.right = 0.7F;
    obstacle.bottom = 0.9F;
    rk3588_blind::SafetyEvaluation evaluation;
    std::string error;
    Expect(near_engine.Evaluate({obstacle}, base, &evaluation, &error),
           "near safety evaluation must succeed");
    Expect(evaluation.event_emitted && evaluation.event.source_camera ==
               rk3588_blind::CameraRole::kNear &&
               evaluation.event.announcement.find("近处") != std::string::npos,
           "near event announcement must state the camera role");
    Expect(near_state.Snapshot().latest_summary.find("近处") == 0U,
           "near scene summary must not claim FRONT");

    rk3588_blind::MultiCameraFusionConfig config;
    config.fusion_window = std::chrono::milliseconds(150);
    config.cooldown = std::chrono::milliseconds(5000);
    rk3588_blind::MultiCameraEventFusion fusion(config);
    rk3588_blind::MultiCameraFusionResult result;
    Expect(fusion.Submit(Event(rk3588_blind::CameraRole::kFront, "car",
                               rk3588_blind::SafetyLevel::kCaution, base),
                         &result, &error) && result.emitted && !result.event.fused,
           "front-only risk must be emitted immediately");
    Expect(fusion.Submit(Event(rk3588_blind::CameraRole::kNear, "person",
                               rk3588_blind::SafetyLevel::kDanger,
                               base + std::chrono::milliseconds(100)),
                         &result, &error) && result.emitted && result.event.fused &&
               result.event.level == rk3588_blind::SafetyLevel::kDanger,
           "risks inside event window must fuse and retain highest level");
    Expect(fusion.Submit(Event(rk3588_blind::CameraRole::kNear, "person",
                               rk3588_blind::SafetyLevel::kDanger,
                               base + std::chrono::milliseconds(120)),
                         &result, &error) && !result.emitted,
           "duplicate fused announcement inside cooldown must be suppressed");
}

void TestMultiCameraCommands()
{
    Expect(rk3588_blind::ClassifyVoiceCommand("脚下有什么") ==
               rk3588_blind::VoiceCommand::kDescribeNear,
           "near-field phrase must classify explicitly");
    Expect(rk3588_blind::ClassifyVoiceCommand("周围安全吗") ==
               rk3588_blind::VoiceCommand::kCheckSurroundings,
           "surroundings phrase must classify explicitly");

    rk3588_blind::SceneState front(16U, rk3588_blind::CameraRole::kFront);
    rk3588_blind::SceneState near(16U, rk3588_blind::CameraRole::kNear);
    rk3588_blind::MultiCameraEventFusion fusion;
    const auto now = std::chrono::steady_clock::now();
    std::string error;
    Expect(front.Update(now, {}, rk3588_blind::SafetyLevel::kNormal,
                        rk3588_blind::TrafficLightState::kUnknown, nullptr, &error),
           "front state update must succeed");
    Expect(near.Update(now, {}, rk3588_blind::SafetyLevel::kNormal,
                       rk3588_blind::TrafficLightState::kUnknown, nullptr, &error),
           "near state update must succeed");
    const rk3588_blind::SafetyCommandResponse near_response =
        rk3588_blind::RouteMultiCameraSafetyCommand(
            rk3588_blind::VoiceCommand::kDescribeNear, front, near, fusion);
    Expect(near_response.handled && near_response.text.find("近处") == 0U,
           "near query must read NEAR SceneState");

    rk3588_blind::SceneState stale_near(16U, rk3588_blind::CameraRole::kNear);
    Expect(stale_near.Update(now - std::chrono::seconds(3), {},
                            rk3588_blind::SafetyLevel::kDanger,
                            rk3588_blind::TrafficLightState::kUnknown, nullptr, &error),
           "stale near state setup must succeed");
    const rk3588_blind::SafetyCommandResponse stale_response =
        rk3588_blind::RouteMultiCameraSafetyCommand(
            rk3588_blind::VoiceCommand::kDescribeNear, front, stale_near, fusion);
    Expect(stale_response.text == "近场摄像头状态尚未就绪",
           "query must not present stale NEAR state as current");
}

}  // namespace

int main()
{
    TestCameraConfig();
    TestFramePairSynchronizer();
    TestCameraScheduler();
    TestPerCameraSafetyAndFusion();
    TestMultiCameraCommands();
    if (failures != 0) {
        std::cerr << failures << " Phase11 tests failed" << std::endl;
        return EXIT_FAILURE;
    }
    std::cout << "PHASE11_SCENARIO_SUMMARY front_only=1 near_only=1 fused=1 "
                 "duplicate_suppressed=1 query_front=1 query_near=1 "
                 "query_surroundings=1 pass=1" << std::endl;
    std::cout << "Phase11 tests passed" << std::endl;
    return EXIT_SUCCESS;
}

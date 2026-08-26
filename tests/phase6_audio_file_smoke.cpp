#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "audio/audio_service.h"
#include "audio/asr_result.h"
#include "audio/audio_types.h"
#include "audio/bounded_queue.h"
#include "audio/vad_asr_worker.h"
#include "safety/command_router.h"
#include "safety/scene_state.h"

namespace {

constexpr uint32_t kMaximumWavSeconds = 30U;
constexpr size_t kMaximumQueuedFrames =
    (static_cast<size_t>(rk3588_blind::kAudioSampleRateHz) * kMaximumWavSeconds /
     rk3588_blind::kAudioVadWindowSamples) + 64U;

uint16_t ReadLe16(const uint8_t *bytes)
{
    return static_cast<uint16_t>(bytes[0]) |
           static_cast<uint16_t>(static_cast<uint16_t>(bytes[1]) << 8U);
}

uint32_t ReadLe32(const uint8_t *bytes)
{
    return static_cast<uint32_t>(bytes[0]) |
           (static_cast<uint32_t>(bytes[1]) << 8U) |
           (static_cast<uint32_t>(bytes[2]) << 16U) |
           (static_cast<uint32_t>(bytes[3]) << 24U);
}

bool ReadPcm16Mono16k(const std::string &path, std::vector<int16_t> *samples,
                      std::string *error)
{
    if (samples == nullptr || error == nullptr || path.empty()) return false;
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        *error = "无法打开 WAV: " + path;
        return false;
    }
    input.seekg(0, std::ios::end);
    const std::streamoff length = input.tellg();
    input.seekg(0, std::ios::beg);
    const uint64_t maximum_bytes = 44ULL +
        static_cast<uint64_t>(rk3588_blind::kAudioSampleRateHz) *
            kMaximumWavSeconds * sizeof(int16_t) + 4096ULL;
    if (length < 44 || static_cast<uint64_t>(length) > maximum_bytes) {
        *error = "WAV 大小超出 44 字节..30 秒上限";
        return false;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(length));
    if (!input.read(reinterpret_cast<char *>(bytes.data()), length)) {
        *error = "读取 WAV 失败";
        return false;
    }
    if (!std::equal(bytes.begin(), bytes.begin() + 4, "RIFF") ||
        !std::equal(bytes.begin() + 8, bytes.begin() + 12, "WAVE")) {
        *error = "WAV RIFF/WAVE 头非法";
        return false;
    }

    bool format_ok = false;
    size_t data_offset = 0U;
    size_t data_size = 0U;
    size_t offset = 12U;
    while (offset + 8U <= bytes.size()) {
        const uint32_t chunk_size = ReadLe32(bytes.data() + offset + 4U);
        const size_t payload = offset + 8U;
        if (chunk_size > bytes.size() - payload) {
            *error = "WAV chunk 越界";
            return false;
        }
        const std::string id(reinterpret_cast<const char *>(bytes.data() + offset), 4U);
        if (id == "fmt ") {
            if (chunk_size < 16U) {
                *error = "WAV fmt chunk 过短";
                return false;
            }
            const uint16_t encoding = ReadLe16(bytes.data() + payload);
            const uint16_t channels = ReadLe16(bytes.data() + payload + 2U);
            const uint32_t rate = ReadLe32(bytes.data() + payload + 4U);
            const uint16_t bits = ReadLe16(bytes.data() + payload + 14U);
            format_ok = encoding == 1U && channels == 1U &&
                        rate == rk3588_blind::kAudioSampleRateHz && bits == 16U;
        } else if (id == "data") {
            data_offset = payload;
            data_size = chunk_size;
        }
        const size_t padded = static_cast<size_t>(chunk_size) + (chunk_size & 1U);
        if (padded > bytes.size() - payload) break;
        offset = payload + padded;
    }
    if (!format_ok || data_size == 0U || (data_size % sizeof(int16_t)) != 0U) {
        *error = "WAV 必须是 16kHz/mono/S16_LE 且 data 非空";
        return false;
    }
    const size_t count = data_size / sizeof(int16_t);
    samples->resize(count);
    for (size_t index = 0U; index < count; ++index) {
        (*samples)[index] = static_cast<int16_t>(ReadLe16(
            bytes.data() + data_offset + index * sizeof(int16_t)));
    }
    return true;
}

}  // namespace

int main(int argc, char **argv)
{
    const bool phase7_route = argc == 8 && std::string(argv[6]) == "--phase7-route";
    if (argc != 6 && !phase7_route) {
        std::cerr << "用法: " << argv[0]
                  << " <silero_vad.onnx> <model.int8.onnx> <tokens.txt> <16k_mono.wav>"
                     " <expected_command> [--phase7-route <audio_output>]"
                  << std::endl;
        return EXIT_FAILURE;
    }
    std::vector<int16_t> wav_samples;
    std::string error;
    if (!ReadPcm16Mono16k(argv[4], &wav_samples, &error)) {
        std::cerr << "[ERROR] " << error << std::endl;
        return EXIT_FAILURE;
    }

    rk3588_blind::VadAsrConfig config;
    config.vad_model = argv[1];
    config.asr_model = argv[2];
    config.tokens = argv[3];
    config.num_threads = 2;
    rk3588_blind::DropOldestQueue<rk3588_blind::PcmFrame> queue(kMaximumQueuedFrames);
    rk3588_blind::VadAsrWorker worker(config);
    std::vector<rk3588_blind::AsrResult> results;
    if (!worker.Start(&queue,
                      [&results](const rk3588_blind::AsrResult &result) {
                          results.push_back(result);
                      },
                      &error)) {
        std::cerr << "[ERROR] 启动 WAV VAD/ASR worker 失败: " << error << std::endl;
        return EXIT_FAILURE;
    }

    // 前后静音保证离线文件也走与实时 MIC 相同的 VAD begin/end 契约。
    std::vector<int16_t> padded(rk3588_blind::kAudioSampleRateHz / 4U, 0);
    padded.insert(padded.end(), wav_samples.begin(), wav_samples.end());
    padded.insert(padded.end(), rk3588_blind::kAudioSampleRateHz, 0);
    uint64_t sequence = 0U;
    for (size_t offset = 0U; offset < padded.size();
         offset += rk3588_blind::kAudioVadWindowSamples) {
        const size_t count = std::min<size_t>(rk3588_blind::kAudioVadWindowSamples,
                                              padded.size() - offset);
        rk3588_blind::PcmFrame frame;
        frame.sequence = sequence++;
        frame.captured_at = std::chrono::steady_clock::now();
        frame.samples.assign(padded.begin() + static_cast<std::ptrdiff_t>(offset),
                             padded.begin() + static_cast<std::ptrdiff_t>(offset + count));
        if (queue.Push(std::move(frame)) == rk3588_blind::QueuePushResult::kClosed) {
            std::cerr << "[ERROR] WAV PCM queue 意外关闭" << std::endl;
            worker.Stop();
            return EXIT_FAILURE;
        }
    }
    worker.Stop();

    const std::string expected = argv[5];
    const auto match = std::find_if(results.begin(), results.end(),
                                    [&expected](const rk3588_blind::AsrResult &result) {
                                        return expected == rk3588_blind::VoiceCommandName(result.command);
                                    });
    const rk3588_blind::VadAsrStats stats = worker.GetStats();
    std::cout << "AUDIO_FILE_SUMMARY wav=" << argv[4]
              << " expected=" << expected
              << " results=" << results.size()
              << " matched=" << (match != results.end() ? 1 : 0)
              << " vad_begins=" << stats.vad_begins
              << " vad_ends=" << stats.vad_ends
              << " asr_nonempty=" << stats.asr_nonempty
              << " drops=" << queue.DroppedCount()
              << " failures=" << stats.failures << std::endl;
    const bool asr_passed = match != results.end() && stats.failures == 0U &&
                            queue.DroppedCount() == 0U;
    if (!phase7_route || !asr_passed) return asr_passed ? EXIT_SUCCESS : EXIT_FAILURE;

    rk3588_blind::SceneState scene;
    rk3588_blind::SafetyDetection detection;
    detection.label = "car";
    detection.confidence = 0.9F;
    detection.left = 0.35F;
    detection.top = 0.55F;
    detection.right = 0.65F;
    detection.bottom = 0.80F;
    const auto scene_time = std::chrono::steady_clock::now();
    if (!scene.Update(scene_time, {detection}, rk3588_blind::SafetyLevel::kNormal,
                      rk3588_blind::TrafficLightState::kUnknown, nullptr, &error)) {
        std::cerr << "[ERROR] Phase7 文件问询 SceneState 初始化失败: " << error << std::endl;
        return EXIT_FAILURE;
    }
    const rk3588_blind::SafetyCommandResponse response =
        rk3588_blind::RouteSafetyCommand(match->command, scene);
    rk3588_blind::AudioServiceConfig audio_config;
    audio_config.enable_capture = false;
    audio_config.enable_playback = true;
    audio_config.auto_stop_command = false;
    audio_config.playback.device = argv[7];
    rk3588_blind::AudioService audio(std::move(audio_config));
    if (!audio.Start([](const rk3588_blind::AsrResult &) {}, &error)) {
        std::cerr << "[ERROR] Phase7 文件问询 TTS 启动失败: " << error << std::endl;
        return EXIT_FAILURE;
    }
    const bool accepted = response.handled &&
        response.action == rk3588_blind::SafetyCommandAction::kSpeak &&
        audio.Speak(response.text, rk3588_blind::kAudioPriorityNormal,
                    match->completed_at);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (audio.GetStats().playback.synthesized < 1U &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    const rk3588_blind::AudioServiceStats audio_stats = audio.GetStats();
    const bool route_passed = accepted && audio_stats.playback.synthesized >= 1U &&
                              audio_stats.playback.write_errors == 0U;
    std::cout << "PHASE7_COMMAND_FILE_SUMMARY"
              << " asr_matched=1"
              << " route_handled=" << (response.handled ? 1 : 0)
              << " tts_accepted=" << (accepted ? 1 : 0)
              << " synthesized=" << audio_stats.playback.synthesized
              << " first_audio_ms=" << audio_stats.playback.last_first_audio_ms
              << " pass=" << (route_passed ? 1 : 0) << std::endl;
    audio.Stop();
    return route_passed ? EXIT_SUCCESS : EXIT_FAILURE;
}

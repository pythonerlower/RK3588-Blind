#include "audio/audio_service.h"

#include <atomic>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <new>
#include <utility>

#include "audio/bounded_queue.h"

namespace rk3588_blind {

class AudioService::Impl {
public:
    explicit Impl(AudioServiceConfig config)
        : config_(std::move(config)),
          pcm_queue_(config_.capture.queue_capacity),
          capture_(config_.capture),
          vad_asr_(config_.vad_asr),
          playback_(config_.playback) {}

    ~Impl() { Stop(); }

    bool Start(ResultCallback callback, std::string *error)
    {
        if (running_.load(std::memory_order_acquire)) {
            if (error != nullptr) *error = "audio service is already running";
            return false;
        }
        if (!config_.enable_capture && !config_.enable_playback) {
            if (error != nullptr) *error = "audio service has no enabled component";
            return false;
        }
        callback_ = std::move(callback);
        if (config_.enable_playback && !playback_.Start(error)) {
            callback_ = ResultCallback{};
            return false;
        }
        if (config_.enable_capture) {
            if (!pcm_queue_.IsValid()) {
                if (error != nullptr) *error = "PCM queue capacity must be greater than zero";
                playback_.Stop();
                callback_ = ResultCallback{};
                return false;
            }
            if (!vad_asr_.Start(&pcm_queue_,
                                [this](const AsrResult &result) { OnAsrResult(result); },
                                error)) {
                playback_.Stop();
                callback_ = ResultCallback{};
                return false;
            }
            if (!capture_.Start(&pcm_queue_, error)) {
                vad_asr_.Stop();
                playback_.Stop();
                callback_ = ResultCallback{};
                return false;
            }
        }
        running_.store(true, std::memory_order_release);
        std::cout << "AUDIO_SERVICE_START capture=" << (config_.enable_capture ? 1 : 0)
                  << " playback=" << (config_.enable_playback ? 1 : 0) << std::endl;
        return true;
    }

    bool Speak(std::string text, int32_t priority)
    {
        if (!running_.load(std::memory_order_acquire) || !config_.enable_playback ||
            text.empty()) {
            return false;
        }
        AudioMessage message;
        message.text = std::move(text);
        message.priority = priority;
        message.timestamp = std::chrono::steady_clock::now();
        return playback_.Enqueue(std::move(message));
    }

    void StopPlayback()
    {
        if (config_.enable_playback) playback_.Interrupt();
    }

    void Stop()
    {
        if (config_.enable_capture) {
            // 先停止唯一生产者，再关闭队列；否则 capture 可能继续向关闭队列写入。
            capture_.Stop();
            vad_asr_.Stop();
        }
        if (config_.enable_playback) playback_.Stop();
        const bool was_running = running_.exchange(false, std::memory_order_acq_rel);
        if (was_running) {
            const AudioServiceStats stats = GetStats();
            std::cout << std::fixed << std::setprecision(3)
                      << "AUDIO_SUMMARY captured_frames=" << stats.capture.captured_frames
                      << " captured_samples=" << stats.capture.captured_samples
                      << " nonzero_samples=" << stats.capture.nonzero_samples
                      << " capture_overruns=" << stats.capture.overruns
                      << " capture_recoveries=" << stats.capture.recoveries
                      << " capture_errors=" << stats.capture.read_errors
                      << " pcm_drops=" << stats.capture.queue_drops
                      << " pcm_high_watermark=" << stats.pcm_queue_high_watermark
                      << " vad_begins=" << stats.vad_asr.vad_begins
                      << " vad_ends=" << stats.vad_asr.vad_ends
                      << " asr_results=" << stats.vad_asr.asr_results
                      << " asr_nonempty=" << stats.vad_asr.asr_nonempty
                      << " command_matches=" << stats.vad_asr.command_matches
                      << " asr_failures=" << stats.vad_asr.failures
                      << " playback_underruns=" << stats.playback.underruns
                      << " playback_errors=" << stats.playback.write_errors
                      << " playback_synthesized=" << stats.playback.synthesized
                      << " first_audio_ms=" << stats.playback.last_first_audio_ms
                      << " asr_decode_ms=" << stats.vad_asr.last_decode_ms
                      << " asr_rtf=" << stats.vad_asr.last_rtf << std::endl;
        }
        callback_ = ResultCallback{};
    }

    bool IsRunning() const { return running_.load(std::memory_order_acquire); }

    AudioServiceStats GetStats() const
    {
        AudioServiceStats result;
        result.capture = capture_.GetStats();
        result.vad_asr = vad_asr_.GetStats();
        result.playback = playback_.GetStats();
        result.pcm_queue_depth = pcm_queue_.Size();
        result.pcm_queue_high_watermark = pcm_queue_.HighWatermark();
        return result;
    }

private:
    void OnAsrResult(const AsrResult &result)
    {
        if (result.command == VoiceCommand::kStopPlayback) {
            StopPlayback();
        }
        if (callback_) callback_(result);
    }

    AudioServiceConfig config_;
    DropOldestQueue<PcmFrame> pcm_queue_;
    AudioCapture capture_;
    VadAsrWorker vad_asr_;
    AudioPlayback playback_;
    ResultCallback callback_;
    std::atomic<bool> running_{false};
};

AudioService::AudioService(AudioServiceConfig config)
    : impl_(new (std::nothrow) Impl(std::move(config))) {}

AudioService::~AudioService() = default;

bool AudioService::Start(ResultCallback callback, std::string *error)
{
    if (!impl_) {
        if (error != nullptr) *error = "allocate AudioService implementation failed";
        return false;
    }
    return impl_->Start(std::move(callback), error);
}

bool AudioService::Speak(std::string text, int32_t priority)
{
    return impl_ && impl_->Speak(std::move(text), priority);
}

void AudioService::StopPlayback()
{
    if (impl_) impl_->StopPlayback();
}

void AudioService::Stop()
{
    if (impl_) impl_->Stop();
}

bool AudioService::IsRunning() const
{
    return impl_ && impl_->IsRunning();
}

AudioServiceStats AudioService::GetStats() const
{
    return impl_ ? impl_->GetStats() : AudioServiceStats{};
}

}  // namespace rk3588_blind

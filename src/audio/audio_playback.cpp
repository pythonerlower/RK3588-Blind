#include "audio/audio_playback.h"

#include <alsa/asoundlib.h>
#include <espeak-ng/speak_lib.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <limits>
#include <new>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "audio/priority_audio_queue.h"
#include "audio/pcm_channel_mapper.h"

namespace rk3588_blind {
namespace {

constexpr size_t kMaximumTtsTextBytes = 1024U;
std::atomic<void *> g_active_playback{nullptr};

bool SetPlaybackError(const char *operation, int code, std::string *error)
{
    if (error != nullptr) {
        *error = std::string(operation) + " failed: code=" + std::to_string(code) +
                 " message=" + snd_strerror(code);
    }
    return false;
}

}  // namespace

class AudioPlayback::Impl {
public:
    explicit Impl(AudioPlaybackConfig config)
        : config_(std::move(config)), queue_(config_.queue_capacity) {}
    ~Impl() { Stop(); }

    bool Start(StateCallback state_callback, std::string *error)
    {
        if (running_.load(std::memory_order_acquire)) {
            if (error != nullptr) *error = "audio playback is already running";
            return false;
        }
        if (!queue_.IsValid() || config_.device.empty() || config_.voice.empty() ||
            config_.speech_rate < espeakRATE_MINIMUM ||
            config_.speech_rate > espeakRATE_MAXIMUM || config_.volume < 0 ||
            config_.volume > 200 || config_.channels != 2U || config_.period_frames == 0U ||
            config_.buffer_frames < config_.period_frames * 2U) {
            if (error != nullptr) *error = "invalid persistent playback configuration";
            return false;
        }
        void *expected = nullptr;
        if (!g_active_playback.compare_exchange_strong(expected, this,
                                                       std::memory_order_acq_rel)) {
            if (error != nullptr) *error = "only one eSpeak playback instance is supported";
            return false;
        }
        sample_rate_ = espeak_Initialize(AUDIO_OUTPUT_SYNCHRONOUS, 60, nullptr,
                                         espeakINITIALIZE_DONT_EXIT);
        if (sample_rate_ <= 0) {
            g_active_playback.store(nullptr, std::memory_order_release);
            if (error != nullptr) *error = "espeak_Initialize failed";
            return false;
        }
        espeak_SetSynthCallback(&Impl::SynthCallback);
        const espeak_ERROR voice_rc = espeak_SetVoiceByName(config_.voice.c_str());
        const espeak_ERROR rate_rc = voice_rc == EE_OK
                                         ? espeak_SetParameter(espeakRATE, config_.speech_rate, 0)
                                         : EE_INTERNAL_ERROR;
        const espeak_ERROR volume_rc = rate_rc == EE_OK
                                           ? espeak_SetParameter(espeakVOLUME, config_.volume, 0)
                                           : EE_INTERNAL_ERROR;
        if (voice_rc != EE_OK || rate_rc != EE_OK || volume_rc != EE_OK) {
            espeak_Terminate();
            g_active_playback.store(nullptr, std::memory_order_release);
            if (error != nullptr) {
                *error = "configure eSpeak failed: voice=" + config_.voice +
                         " voice_rc=" + std::to_string(voice_rc) +
                         " rate_rc=" + std::to_string(rate_rc) +
                         " volume_rc=" + std::to_string(volume_rc);
            }
            return false;
        }
        if (!OpenPcm(error)) {
            espeak_Terminate();
            g_active_playback.store(nullptr, std::memory_order_release);
            return false;
        }

        state_callback_ = std::move(state_callback);
        stop_requested_.store(false, std::memory_order_release);
        interrupt_requested_.store(false, std::memory_order_release);
        running_.store(true, std::memory_order_release);
        try {
            thread_ = std::thread(&Impl::Run, this);
        } catch (const std::system_error &exception) {
            running_.store(false, std::memory_order_release);
            ClosePcm();
            espeak_Terminate();
            g_active_playback.store(nullptr, std::memory_order_release);
            state_callback_ = StateCallback{};
            if (error != nullptr) *error = std::string("create playback thread failed: ") + exception.what();
            return false;
        }
        std::cout << "AUDIO_PLAYBACK_CONFIG device=" << config_.device
                  << " sample_rate=" << sample_rate_
                  << " channels=" << config_.channels
                  << " channel_mode=differential_antiphase"
                  << " voice=" << config_.voice
                  << " persistent=1" << std::endl;
        return true;
    }

    bool Enqueue(AudioMessage message)
    {
        if (!running_.load(std::memory_order_acquire) || message.text.empty() ||
            message.text.size() > kMaximumTtsTextBytes) {
            return false;
        }
        if (message.timestamp == std::chrono::steady_clock::time_point{}) {
            message.timestamp = std::chrono::steady_clock::now();
        }
        const int32_t priority = message.priority;
        const PriorityQueuePushResult result = queue_.Push(std::move(message));
        if (result == PriorityQueuePushResult::kClosed ||
            result == PriorityQueuePushResult::kDroppedIncoming) {
            if (result == PriorityQueuePushResult::kDroppedIncoming) {
                queue_drops_.fetch_add(1U, std::memory_order_relaxed);
            }
            return false;
        }
        enqueued_.fetch_add(1U, std::memory_order_relaxed);
        if (result == PriorityQueuePushResult::kDroppedLowerPriority) {
            queue_drops_.fetch_add(1U, std::memory_order_relaxed);
        }
        const int32_t active = active_priority_.load(std::memory_order_acquire);
        if (active != kNoActivePriority && priority > active) {
            interrupt_requested_.store(true, std::memory_order_release);
            priority_preemptions_.fetch_add(1U, std::memory_order_relaxed);
        }
        return true;
    }

    void Interrupt()
    {
        if (!running_.load(std::memory_order_acquire)) return;
        interrupt_requested_.store(true, std::memory_order_release);
        const size_t removed = queue_.Clear();
        interrupted_.fetch_add(1U + static_cast<uint64_t>(removed), std::memory_order_relaxed);
    }

    void CancelBelow(int32_t minimum_priority)
    {
        if (!running_.load(std::memory_order_acquire)) return;
        const size_t removed = queue_.ClearBelow(minimum_priority);
        uint64_t canceled = static_cast<uint64_t>(removed);
        const int32_t active = active_priority_.load(std::memory_order_acquire);
        if (active != kNoActivePriority && active < minimum_priority) {
            interrupt_requested_.store(true, std::memory_order_release);
            ++canceled;
        }
        noncritical_canceled_.fetch_add(canceled, std::memory_order_relaxed);
    }

    void Stop()
    {
        stop_requested_.store(true, std::memory_order_release);
        interrupt_requested_.store(true, std::memory_order_release);
        queue_.Close();
        if (thread_.joinable()) thread_.join();
        running_.store(false, std::memory_order_release);
        NotifyPlaybackState(false);
        state_callback_ = StateCallback{};
        ClosePcm();
        if (g_active_playback.load(std::memory_order_acquire) == this) {
            const espeak_ERROR rc = espeak_Terminate();
            if (rc != EE_OK) {
                std::cerr << "[WARN] espeak_Terminate failed: code=" << rc << std::endl;
            }
            g_active_playback.store(nullptr, std::memory_order_release);
        }
    }

    bool IsRunning() const { return running_.load(std::memory_order_acquire); }

    AudioPlaybackStats GetStats() const
    {
        AudioPlaybackStats result;
        result.enqueued = enqueued_.load(std::memory_order_relaxed);
        result.queue_drops = queue_drops_.load(std::memory_order_relaxed);
        result.synthesized = synthesized_.load(std::memory_order_relaxed);
        result.synthesis_failures = synthesis_failures_.load(std::memory_order_relaxed);
        result.underruns = underruns_.load(std::memory_order_relaxed);
        result.recoveries = recoveries_.load(std::memory_order_relaxed);
        result.write_errors = write_errors_.load(std::memory_order_relaxed);
        result.interrupted = interrupted_.load(std::memory_order_relaxed);
        result.priority_preemptions = priority_preemptions_.load(std::memory_order_relaxed);
        result.noncritical_canceled = noncritical_canceled_.load(std::memory_order_relaxed);
        result.written_samples = written_samples_.load(std::memory_order_relaxed);
        result.queue_depth = queue_.Size();
        result.queue_high_watermark = queue_.HighWatermark();
        result.last_first_audio_ms =
            static_cast<double>(last_first_audio_us_.load(std::memory_order_relaxed)) / 1000.0;
        return result;
    }

private:
    void NotifyPlaybackState(bool playing)
    {
        const bool previous = playback_active_.exchange(playing, std::memory_order_acq_rel);
        if (previous == playing || !state_callback_) return;
        try {
            state_callback_(playing);
        } catch (const std::exception &exception) {
            std::cerr << "[ERROR] playback state callback failed: " << exception.what()
                      << std::endl;
        } catch (...) {
            std::cerr << "[ERROR] playback state callback failed: unknown exception" << std::endl;
        }
    }

    bool OpenPcm(std::string *error)
    {
        int rc = snd_pcm_open(&pcm_, config_.device.c_str(), SND_PCM_STREAM_PLAYBACK,
                              SND_PCM_NONBLOCK);
        if (rc < 0) return SetPlaybackError("snd_pcm_open(playback)", rc, error);
        snd_pcm_hw_params_t *params = nullptr;
        rc = snd_pcm_hw_params_malloc(&params);
        if (rc < 0) {
            ClosePcm();
            return SetPlaybackError("snd_pcm_hw_params_malloc", rc, error);
        }
        rc = snd_pcm_hw_params_any(pcm_, params);
        if (rc >= 0) rc = snd_pcm_hw_params_set_access(pcm_, params, SND_PCM_ACCESS_RW_INTERLEAVED);
        if (rc >= 0) rc = snd_pcm_hw_params_set_format(pcm_, params, SND_PCM_FORMAT_S16_LE);
        if (rc >= 0) rc = snd_pcm_hw_params_set_rate(pcm_, params,
                                                     static_cast<unsigned int>(sample_rate_), 0);
        if (rc >= 0) rc = snd_pcm_hw_params_set_channels(pcm_, params, config_.channels);
        snd_pcm_uframes_t period = config_.period_frames;
        int direction = 0;
        if (rc >= 0) rc = snd_pcm_hw_params_set_period_size_near(pcm_, params, &period, &direction);
        snd_pcm_uframes_t buffer = config_.buffer_frames;
        if (rc >= 0) rc = snd_pcm_hw_params_set_buffer_size_near(pcm_, params, &buffer);
        if (rc >= 0) rc = snd_pcm_hw_params(pcm_, params);
        snd_pcm_hw_params_free(params);
        if (rc < 0) {
            ClosePcm();
            return SetPlaybackError("configure playback hw_params", rc, error);
        }
        rc = snd_pcm_prepare(pcm_);
        if (rc < 0) {
            ClosePcm();
            return SetPlaybackError("snd_pcm_prepare(playback)", rc, error);
        }
        return true;
    }

    void ClosePcm()
    {
        if (pcm_ == nullptr) return;
        const int drop_rc = snd_pcm_drop(pcm_);
        if (drop_rc < 0 && drop_rc != -EBADFD) {
            std::cerr << "[WARN] snd_pcm_drop(playback) failed: code=" << drop_rc
                      << " message=" << snd_strerror(drop_rc) << std::endl;
        }
        const int close_rc = snd_pcm_close(pcm_);
        if (close_rc < 0) {
            std::cerr << "[WARN] snd_pcm_close(playback) failed: code=" << close_rc
                      << " message=" << snd_strerror(close_rc) << std::endl;
        }
        pcm_ = nullptr;
    }

    bool Recover(int error_code)
    {
        if (error_code == -EPIPE) underruns_.fetch_add(1U, std::memory_order_relaxed);
        const int rc = snd_pcm_recover(pcm_, error_code, 1);
        if (rc < 0) {
            write_errors_.fetch_add(1U, std::memory_order_relaxed);
            std::cerr << "[ERROR] ALSA playback recovery failed: original_code=" << error_code
                      << " recovery_code=" << rc << " message=" << snd_strerror(rc) << std::endl;
            return false;
        }
        recoveries_.fetch_add(1U, std::memory_order_relaxed);
        return true;
    }

    int OnPcm(int16_t *samples, int count)
    {
        if (stop_requested_.load(std::memory_order_acquire) ||
            interrupt_requested_.load(std::memory_order_acquire)) {
            return 1;
        }
        if (samples == nullptr || count <= 0) return 0;
        if (!MonoToDifferentialStereo(samples, static_cast<size_t>(count), &stereo_samples_)) {
            write_errors_.fetch_add(1U, std::memory_order_relaxed);
            std::cerr << "[ERROR] map mono TTS to differential stereo failed: frames="
                      << count << std::endl;
            return 1;
        }
        size_t offset = 0U;
        const size_t total = static_cast<size_t>(count);
        while (offset < total) {
            if (stop_requested_.load(std::memory_order_acquire) ||
                interrupt_requested_.load(std::memory_order_acquire)) {
                return 1;
            }
            const snd_pcm_sframes_t written = snd_pcm_writei(
                pcm_, stereo_samples_.data() + offset * config_.channels,
                static_cast<snd_pcm_uframes_t>(total - offset));
            if (written == -EAGAIN) {
                const int wait_rc = snd_pcm_wait(pcm_, 100);
                if (wait_rc < 0 && !Recover(wait_rc)) return 1;
                continue;
            }
            if (written < 0) {
                if (!Recover(static_cast<int>(written))) return 1;
                continue;
            }
            if (written == 0) continue;
            offset += static_cast<size_t>(written);
            written_samples_.fetch_add(static_cast<uint64_t>(written), std::memory_order_relaxed);
            bool expected = false;
            if (first_audio_written_.compare_exchange_strong(expected, true,
                                                             std::memory_order_acq_rel)) {
                const int64_t now_us = std::chrono::duration_cast<std::chrono::microseconds>(
                                           std::chrono::steady_clock::now().time_since_epoch())
                                           .count();
                const int64_t queued_us = current_message_time_us_.load(std::memory_order_relaxed);
                const int64_t latency_us = now_us >= queued_us ? now_us - queued_us : 0;
                last_first_audio_us_.store(latency_us, std::memory_order_relaxed);
                std::cout << std::fixed << std::setprecision(3)
                          << "AUDIO_PLAYBACK first_audio_ms="
                          << static_cast<double>(latency_us) / 1000.0
                          << " priority="
                          << active_priority_.load(std::memory_order_relaxed) << std::endl;
            }
        }
        return 0;
    }

    static int SynthCallback(short *samples, int count, espeak_EVENT *)
    {
        void *raw = g_active_playback.load(std::memory_order_acquire);
        if (raw == nullptr) return 1;
        return static_cast<Impl *>(raw)->OnPcm(reinterpret_cast<int16_t *>(samples), count);
    }

    void Run()
    {
        try {
            AudioMessage message;
            while (!stop_requested_.load(std::memory_order_acquire) && queue_.WaitPop(&message)) {
                if (stop_requested_.load(std::memory_order_acquire)) break;
                interrupt_requested_.store(false, std::memory_order_release);
                active_priority_.store(message.priority, std::memory_order_release);
                if (queue_.HighestPriority() > message.priority) {
                    interrupt_requested_.store(true, std::memory_order_release);
                    priority_preemptions_.fetch_add(1U, std::memory_order_relaxed);
                }
                first_audio_written_.store(false, std::memory_order_release);
                current_message_time_us_.store(
                    std::chrono::duration_cast<std::chrono::microseconds>(
                        message.timestamp.time_since_epoch()).count(),
                    std::memory_order_relaxed);
                NotifyPlaybackState(true);
                unsigned int identifier = 0U;
                const espeak_ERROR rc = espeak_Synth(
                    message.text.c_str(), message.text.size() + 1U, 0U, POS_CHARACTER, 0U,
                    espeakCHARS_UTF8 | espeakENDPAUSE, &identifier, this);
                if (rc != EE_OK) {
                    synthesis_failures_.fetch_add(1U, std::memory_order_relaxed);
                    std::cerr << "[ERROR] espeak_Synth failed: code=" << rc
                              << " text_bytes=" << message.text.size() << std::endl;
                } else if (!interrupt_requested_.load(std::memory_order_acquire)) {
                    synthesized_.fetch_add(1U, std::memory_order_relaxed);
                }
                active_priority_.store(kNoActivePriority, std::memory_order_release);
                NotifyPlaybackState(false);
            }
        } catch (const std::exception &exception) {
            synthesis_failures_.fetch_add(1U, std::memory_order_relaxed);
            std::cerr << "[ERROR] playback worker exception: " << exception.what() << std::endl;
        } catch (...) {
            synthesis_failures_.fetch_add(1U, std::memory_order_relaxed);
            std::cerr << "[ERROR] playback worker unknown exception" << std::endl;
        }
        active_priority_.store(kNoActivePriority, std::memory_order_release);
        NotifyPlaybackState(false);
        running_.store(false, std::memory_order_release);
    }

    static constexpr int32_t kNoActivePriority = std::numeric_limits<int32_t>::min();
    AudioPlaybackConfig config_;
    PriorityAudioQueue queue_;
    // 仅播放线程/同步 eSpeak callback 访问；首次扩容后复用，避免逐 period 反复分配。
    std::vector<int16_t> stereo_samples_;
    snd_pcm_t *pcm_ = nullptr;
    int32_t sample_rate_ = 0;
    std::thread thread_;
    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> interrupt_requested_{false};
    std::atomic<bool> running_{false};
    std::atomic<bool> playback_active_{false};
    std::atomic<int32_t> active_priority_{kNoActivePriority};
    std::atomic<bool> first_audio_written_{false};
    std::atomic<uint64_t> enqueued_{0U};
    std::atomic<uint64_t> queue_drops_{0U};
    std::atomic<uint64_t> synthesized_{0U};
    std::atomic<uint64_t> synthesis_failures_{0U};
    std::atomic<uint64_t> underruns_{0U};
    std::atomic<uint64_t> recoveries_{0U};
    std::atomic<uint64_t> write_errors_{0U};
    std::atomic<uint64_t> interrupted_{0U};
    std::atomic<uint64_t> priority_preemptions_{0U};
    std::atomic<uint64_t> noncritical_canceled_{0U};
    std::atomic<uint64_t> written_samples_{0U};
    std::atomic<int64_t> current_message_time_us_{0};
    std::atomic<int64_t> last_first_audio_us_{0};
    StateCallback state_callback_;
};

AudioPlayback::AudioPlayback(AudioPlaybackConfig config)
    : impl_(new (std::nothrow) Impl(std::move(config))) {}

AudioPlayback::~AudioPlayback() = default;

bool AudioPlayback::Start(StateCallback state_callback, std::string *error)
{
    if (!impl_) {
        if (error != nullptr) *error = "allocate AudioPlayback implementation failed";
        return false;
    }
    return impl_->Start(std::move(state_callback), error);
}

bool AudioPlayback::Enqueue(AudioMessage message)
{
    return impl_ && impl_->Enqueue(std::move(message));
}

void AudioPlayback::Interrupt()
{
    if (impl_) impl_->Interrupt();
}

void AudioPlayback::CancelBelow(int32_t minimum_priority)
{
    if (impl_) impl_->CancelBelow(minimum_priority);
}

void AudioPlayback::Stop()
{
    if (impl_) impl_->Stop();
}

bool AudioPlayback::IsRunning() const
{
    return impl_ && impl_->IsRunning();
}

AudioPlaybackStats AudioPlayback::GetStats() const
{
    return impl_ ? impl_->GetStats() : AudioPlaybackStats{};
}

}  // namespace rk3588_blind

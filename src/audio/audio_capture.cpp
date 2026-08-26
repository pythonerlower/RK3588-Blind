#include "audio/audio_capture.h"

#include <alsa/asoundlib.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace rk3588_blind {
namespace {

bool SetAlsaError(const char *operation, int code, std::string *error)
{
    if (error != nullptr) {
        *error = std::string(operation) + " failed: code=" + std::to_string(code) +
                 " message=" + snd_strerror(code);
    }
    return false;
}

bool ParseCardIndex(const std::string &device, int32_t *card_index, std::string *error)
{
    if (card_index == nullptr || device.empty()) {
        if (error != nullptr) *error = "invalid ALSA card parser contract";
        return false;
    }
    std::string card;
    const size_t named = device.find("CARD=");
    if (named != std::string::npos) {
        const size_t begin = named + 5U;
        const size_t end = device.find(',', begin);
        card = device.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
    } else {
        const size_t colon = device.find(':');
        if (colon != std::string::npos) {
            const size_t begin = colon + 1U;
            const size_t end = device.find(',', begin);
            card = device.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
        }
    }
    if (card.empty()) {
        if (error != nullptr) *error = "cannot extract ALSA card from device: " + device;
        return false;
    }
    errno = 0;
    char *end = nullptr;
    const long numeric = std::strtol(card.c_str(), &end, 10);
    if (errno == 0 && end != card.c_str() && *end == '\0' && numeric >= 0 &&
        numeric <= std::numeric_limits<int32_t>::max()) {
        *card_index = static_cast<int32_t>(numeric);
        return true;
    }
    const int resolved = snd_card_get_index(card.c_str());
    if (resolved < 0) {
        if (error != nullptr) {
            *error = "resolve ALSA card failed: card=" + card +
                     " code=" + std::to_string(resolved) +
                     " message=" + snd_strerror(resolved);
        }
        return false;
    }
    *card_index = resolved;
    return true;
}

bool SetIntegerControlMax(snd_ctl_t *control, const char *name,
                          long *before, long *after, std::string *error)
{
    if (control == nullptr || name == nullptr || before == nullptr || after == nullptr) {
        if (error != nullptr) *error = "invalid ALSA control contract";
        return false;
    }
    snd_ctl_elem_id_t *identifier = nullptr;
    snd_ctl_elem_info_t *information = nullptr;
    snd_ctl_elem_value_t *value = nullptr;
    int rc = snd_ctl_elem_id_malloc(&identifier);
    if (rc >= 0) rc = snd_ctl_elem_info_malloc(&information);
    if (rc >= 0) rc = snd_ctl_elem_value_malloc(&value);
    if (rc < 0) {
        if (identifier != nullptr) snd_ctl_elem_id_free(identifier);
        if (information != nullptr) snd_ctl_elem_info_free(information);
        if (value != nullptr) snd_ctl_elem_value_free(value);
        return SetAlsaError("allocate mixer metadata", rc, error);
    }
    snd_ctl_elem_id_set_interface(identifier, SND_CTL_ELEM_IFACE_MIXER);
    snd_ctl_elem_id_set_name(identifier, name);
    snd_ctl_elem_info_set_id(information, identifier);
    rc = snd_ctl_elem_info(control, information);
    if (rc >= 0 && snd_ctl_elem_info_get_type(information) != SND_CTL_ELEM_TYPE_INTEGER) {
        rc = -EINVAL;
    }
    const unsigned int count = rc >= 0 ? snd_ctl_elem_info_get_count(information) : 0U;
    if (rc >= 0 && (count == 0U || count > 32U)) rc = -ERANGE;
    const long maximum = rc >= 0 ? snd_ctl_elem_info_get_max(information) : 0L;
    snd_ctl_elem_value_set_id(value, identifier);
    if (rc >= 0) rc = snd_ctl_elem_read(control, value);
    if (rc >= 0) *before = snd_ctl_elem_value_get_integer(value, 0U);
    for (unsigned int index = 0U; rc >= 0 && index < count; ++index) {
        snd_ctl_elem_value_set_integer(value, index, maximum);
    }
    if (rc >= 0) rc = snd_ctl_elem_write(control, value);
    if (rc >= 0) rc = snd_ctl_elem_read(control, value);
    if (rc >= 0) {
        *after = snd_ctl_elem_value_get_integer(value, 0U);
        for (unsigned int index = 0U; index < count; ++index) {
            if (snd_ctl_elem_value_get_integer(value, index) != maximum) {
                rc = -EIO;
                break;
            }
        }
    }
    snd_ctl_elem_value_free(value);
    snd_ctl_elem_info_free(information);
    snd_ctl_elem_id_free(identifier);
    if (rc < 0) {
        const std::string operation = std::string("set/read mixer control ") + name;
        return SetAlsaError(operation.c_str(), rc, error);
    }
    return true;
}

bool SetMicGainMaxFromDevice(const std::string &device, std::string *error)
{
    int32_t card_index = -1;
    if (!ParseCardIndex(device, &card_index, error)) return false;
    snd_ctl_t *control = nullptr;
    const std::string control_name = "hw:" + std::to_string(card_index);
    int rc = snd_ctl_open(&control, control_name.c_str(), 0);
    if (rc < 0) return SetAlsaError("snd_ctl_open(mic gain)", rc, error);
    long adc_before = 0L;
    long adc_after = 0L;
    long pga_before = 0L;
    long pga_after = 0L;
    const bool adc_ok = SetIntegerControlMax(
        control, "ADC Volume", &adc_before, &adc_after, error);
    const bool pga_ok = adc_ok && SetIntegerControlMax(
        control, "PGA Volume", &pga_before, &pga_after, error);
    rc = snd_ctl_close(control);
    if (!pga_ok) return false;
    if (rc < 0) return SetAlsaError("snd_ctl_close(mic gain)", rc, error);
    std::cout << "AUDIO_MIC_GAIN card=" << card_index
              << " mode=max adc_before=" << adc_before << " adc_after=" << adc_after
              << " pga_before=" << pga_before << " pga_after=" << pga_after << std::endl;
    return true;
}

}  // namespace

class AudioCapture::Impl {
public:
    explicit Impl(AudioCaptureConfig config) : config_(std::move(config)) {}
    ~Impl() { Stop(); }

    bool Start(DropOldestQueue<PcmFrame> *queue, std::string *error)
    {
        if (running_.load(std::memory_order_acquire)) {
            if (error != nullptr) *error = "audio capture is already running";
            return false;
        }
        if (queue == nullptr || !queue->IsValid()) {
            if (error != nullptr) *error = "audio capture queue is null or has zero capacity";
            return false;
        }
        if (config_.device.empty() || config_.sample_rate != kAudioSampleRateHz ||
            config_.channels != kAudioChannels || config_.period_frames == 0U ||
            config_.buffer_frames < config_.period_frames * 2U) {
            if (error != nullptr) *error = "invalid 16-kHz mono capture configuration";
            return false;
        }

        if (config_.set_hardware_gain_max && !SetMicGainMaxFromDevice(config_.device, error)) {
            return false;
        }
        int rc = snd_pcm_open(&pcm_, config_.device.c_str(), SND_PCM_STREAM_CAPTURE,
                              SND_PCM_NONBLOCK);
        if (rc < 0) return SetAlsaError("snd_pcm_open(capture)", rc, error);

        snd_pcm_hw_params_t *params = nullptr;
        rc = snd_pcm_hw_params_malloc(&params);
        if (rc < 0) {
            ClosePcm();
            return SetAlsaError("snd_pcm_hw_params_malloc", rc, error);
        }
        const auto release_params = [&params] {
            if (params != nullptr) snd_pcm_hw_params_free(params);
        };

        rc = snd_pcm_hw_params_any(pcm_, params);
        if (rc >= 0) rc = snd_pcm_hw_params_set_access(pcm_, params, SND_PCM_ACCESS_RW_INTERLEAVED);
        if (rc >= 0) rc = snd_pcm_hw_params_set_format(pcm_, params, SND_PCM_FORMAT_S16_LE);
        if (rc >= 0) rc = snd_pcm_hw_params_set_rate(pcm_, params, config_.sample_rate, 0);
        if (rc >= 0) rc = snd_pcm_hw_params_set_channels(pcm_, params, config_.channels);
        snd_pcm_uframes_t period = config_.period_frames;
        int direction = 0;
        if (rc >= 0) rc = snd_pcm_hw_params_set_period_size_near(pcm_, params, &period, &direction);
        snd_pcm_uframes_t buffer = config_.buffer_frames;
        if (rc >= 0) rc = snd_pcm_hw_params_set_buffer_size_near(pcm_, params, &buffer);
        if (rc >= 0) rc = snd_pcm_hw_params(pcm_, params);
        unsigned int actual_rate = 0U;
        unsigned int actual_channels = 0U;
        direction = 0;
        if (rc >= 0) rc = snd_pcm_hw_params_get_rate(params, &actual_rate, &direction);
        if (rc >= 0) rc = snd_pcm_hw_params_get_channels(params, &actual_channels);
        if (rc >= 0) rc = snd_pcm_hw_params_get_period_size(params, &period, &direction);
        release_params();
        if (rc < 0) {
            ClosePcm();
            return SetAlsaError("configure capture hw_params", rc, error);
        }
        if (actual_rate != config_.sample_rate || actual_channels != config_.channels ||
            period == 0U || period > static_cast<snd_pcm_uframes_t>(std::numeric_limits<int32_t>::max())) {
            ClosePcm();
            if (error != nullptr) {
                *error = "capture device did not accept exact 16-kHz mono contract";
            }
            return false;
        }
        actual_period_frames_ = static_cast<uint32_t>(period);
        rc = snd_pcm_prepare(pcm_);
        if (rc < 0) {
            ClosePcm();
            return SetAlsaError("snd_pcm_prepare(capture)", rc, error);
        }
        // NONBLOCK capture 在首读前不会自动进入 RUNNING；若先 wait 会永久等不到首帧。
        rc = snd_pcm_start(pcm_);
        if (rc < 0) {
            ClosePcm();
            return SetAlsaError("snd_pcm_start(capture)", rc, error);
        }

        queue_ = queue;
        stop_requested_.store(false, std::memory_order_release);
        running_.store(true, std::memory_order_release);
        try {
            thread_ = std::thread(&Impl::Run, this);
        } catch (const std::system_error &exception) {
            running_.store(false, std::memory_order_release);
            queue_ = nullptr;
            ClosePcm();
            if (error != nullptr) *error = std::string("create capture thread failed: ") + exception.what();
            return false;
        }
        std::cout << "AUDIO_CAPTURE_CONFIG device=" << config_.device
                  << " rate=" << actual_rate << " channels=" << actual_channels
                  << " period_frames=" << actual_period_frames_
                  << " buffer_frames=" << buffer << std::endl;
        return true;
    }

    void Stop()
    {
        stop_requested_.store(true, std::memory_order_release);
        if (thread_.joinable()) thread_.join();
        running_.store(false, std::memory_order_release);
        queue_ = nullptr;
        ClosePcm();
    }

    bool IsRunning() const { return running_.load(std::memory_order_acquire); }

    AudioCaptureStats GetStats() const
    {
        AudioCaptureStats result;
        result.captured_frames = captured_frames_.load(std::memory_order_relaxed);
        result.captured_samples = captured_samples_.load(std::memory_order_relaxed);
        result.queue_drops = queue_drops_.load(std::memory_order_relaxed);
        result.overruns = overruns_.load(std::memory_order_relaxed);
        result.recoveries = recoveries_.load(std::memory_order_relaxed);
        result.read_errors = read_errors_.load(std::memory_order_relaxed);
        result.nonzero_samples = nonzero_samples_.load(std::memory_order_relaxed);
        result.last_peak = last_peak_.load(std::memory_order_relaxed);
        return result;
    }

private:
    void ClosePcm()
    {
        if (pcm_ != nullptr) {
            const int drop_rc = snd_pcm_drop(pcm_);
            if (drop_rc < 0 && drop_rc != -EBADFD) {
                std::cerr << "[WARN] snd_pcm_drop(capture) failed: code=" << drop_rc
                          << " message=" << snd_strerror(drop_rc) << std::endl;
            }
            const int close_rc = snd_pcm_close(pcm_);
            if (close_rc < 0) {
                std::cerr << "[WARN] snd_pcm_close(capture) failed: code=" << close_rc
                          << " message=" << snd_strerror(close_rc) << std::endl;
            }
            pcm_ = nullptr;
        }
    }

    bool Recover(int error_code)
    {
        if (error_code == -EPIPE) overruns_.fetch_add(1U, std::memory_order_relaxed);
        const int rc = snd_pcm_recover(pcm_, error_code, 1);
        if (rc < 0) {
            read_errors_.fetch_add(1U, std::memory_order_relaxed);
            std::cerr << "[ERROR] ALSA capture recovery failed: original_code=" << error_code
                      << " recovery_code=" << rc << " message=" << snd_strerror(rc) << std::endl;
            return false;
        }
        recoveries_.fetch_add(1U, std::memory_order_relaxed);
        return true;
    }

    void Run()
    {
        try {
            std::vector<int16_t> samples(actual_period_frames_);
            uint64_t sequence = 0U;
            while (!stop_requested_.load(std::memory_order_acquire)) {
                const int wait_rc = snd_pcm_wait(pcm_, 100);
                if (wait_rc == 0) continue;
                if (wait_rc < 0) {
                    if (!Recover(wait_rc)) break;
                    continue;
                }
                const snd_pcm_sframes_t frames = snd_pcm_readi(
                    pcm_, samples.data(), static_cast<snd_pcm_uframes_t>(samples.size()));
                if (frames == -EAGAIN) continue;
                if (frames < 0) {
                    if (!Recover(static_cast<int>(frames))) break;
                    continue;
                }
                if (frames == 0) continue;

                const size_t count = static_cast<size_t>(frames);
                int32_t peak = 0;
                uint64_t nonzero = 0U;
                for (size_t index = 0U; index < count; ++index) {
                    const int32_t value = static_cast<int32_t>(samples[index]);
                    const int32_t magnitude = value < 0 ? -value : value;
                    peak = std::max(peak, magnitude);
                    if (value != 0) ++nonzero;
                }
                PcmFrame frame;
                frame.sequence = sequence++;
                frame.captured_at = std::chrono::steady_clock::now();
                frame.samples.assign(
                    samples.begin(), samples.begin() + static_cast<std::ptrdiff_t>(count));
                const QueuePushResult push_result = queue_->Push(std::move(frame));
                if (push_result == QueuePushResult::kClosed) break;
                if (push_result == QueuePushResult::kDroppedOldest) {
                    queue_drops_.fetch_add(1U, std::memory_order_relaxed);
                }
                captured_frames_.fetch_add(1U, std::memory_order_relaxed);
                captured_samples_.fetch_add(count, std::memory_order_relaxed);
                nonzero_samples_.fetch_add(nonzero, std::memory_order_relaxed);
                last_peak_.store(peak, std::memory_order_relaxed);
            }
        } catch (const std::exception &exception) {
            read_errors_.fetch_add(1U, std::memory_order_relaxed);
            std::cerr << "[ERROR] ALSA capture thread exception: " << exception.what() << std::endl;
        } catch (...) {
            read_errors_.fetch_add(1U, std::memory_order_relaxed);
            std::cerr << "[ERROR] ALSA capture thread unknown exception" << std::endl;
        }
        running_.store(false, std::memory_order_release);
    }

    AudioCaptureConfig config_;
    snd_pcm_t *pcm_ = nullptr;
    uint32_t actual_period_frames_ = 0U;
    DropOldestQueue<PcmFrame> *queue_ = nullptr;
    std::thread thread_;
    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> running_{false};
    std::atomic<uint64_t> captured_frames_{0U};
    std::atomic<uint64_t> captured_samples_{0U};
    std::atomic<uint64_t> queue_drops_{0U};
    std::atomic<uint64_t> overruns_{0U};
    std::atomic<uint64_t> recoveries_{0U};
    std::atomic<uint64_t> read_errors_{0U};
    std::atomic<uint64_t> nonzero_samples_{0U};
    std::atomic<int32_t> last_peak_{0};
};

AudioCapture::AudioCapture(AudioCaptureConfig config)
    : impl_(new (std::nothrow) Impl(std::move(config))) {}

AudioCapture::~AudioCapture() = default;

bool AudioCapture::Start(DropOldestQueue<PcmFrame> *queue, std::string *error)
{
    if (!impl_) {
        if (error != nullptr) *error = "allocate AudioCapture implementation failed";
        return false;
    }
    return impl_->Start(queue, error);
}

void AudioCapture::Stop()
{
    if (impl_) impl_->Stop();
}

bool AudioCapture::IsRunning() const
{
    return impl_ && impl_->IsRunning();
}

AudioCaptureStats AudioCapture::GetStats() const
{
    return impl_ ? impl_->GetStats() : AudioCaptureStats{};
}

}  // namespace rk3588_blind

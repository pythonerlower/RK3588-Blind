#include "audio/vad_asr_worker.h"

#include <sherpa-onnx/c-api/c-api.h>

#include <atomic>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <new>
#include <sstream>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "audio/command_router.h"
#include "audio/vad_state_tracker.h"

namespace rk3588_blind {
namespace {

bool ReadableRegularFile(const std::string &path)
{
    if (path.empty()) return false;
    std::ifstream stream(path, std::ios::binary);
    return stream.good();
}

int64_t ToMicroseconds(const std::chrono::steady_clock::duration &duration)
{
    return std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
}

}  // namespace

class VadAsrWorker::Impl {
public:
    explicit Impl(VadAsrConfig config) : config_(std::move(config)) {}
    ~Impl() { Stop(); }

    bool Start(DropOldestQueue<PcmFrame> *queue, ResultCallback callback, InputGate input_gate,
               std::string *error)
    {
        if (running_.load(std::memory_order_acquire)) {
            if (error != nullptr) *error = "VAD/ASR worker is already running";
            return false;
        }
        if (queue == nullptr || !queue->IsValid()) {
            if (error != nullptr) *error = "VAD/ASR queue is null or invalid";
            return false;
        }
        if (!ValidateConfig(error) || !CreateEngines(error)) {
            DestroyEngines();
            return false;
        }
        queue_ = queue;
        callback_ = std::move(callback);
        input_gate_ = std::move(input_gate);
        running_.store(true, std::memory_order_release);
        try {
            thread_ = std::thread(&Impl::Run, this);
        } catch (const std::system_error &exception) {
            running_.store(false, std::memory_order_release);
            queue_ = nullptr;
            callback_ = ResultCallback{};
            input_gate_ = InputGate{};
            DestroyEngines();
            if (error != nullptr) *error = std::string("create VAD/ASR thread failed: ") + exception.what();
            return false;
        }
        std::cout << "AUDIO_ASR_CONFIG provider=" << config_.provider
                  << " threads=" << config_.num_threads
                  << " language=" << config_.language
                  << " vad_window=" << config_.window_samples
                  << " vad_threshold=" << config_.threshold << std::endl;
        return true;
    }

    void Stop()
    {
        if (queue_ != nullptr) queue_->Close();
        if (thread_.joinable()) thread_.join();
        running_.store(false, std::memory_order_release);
        queue_ = nullptr;
        callback_ = ResultCallback{};
        input_gate_ = InputGate{};
        pending_samples_.clear();
        tracker_.Reset();
        half_duplex_muted_ = false;
        have_sequence_ = false;
        DestroyEngines();
    }

    bool IsRunning() const { return running_.load(std::memory_order_acquire); }

    VadAsrStats GetStats() const
    {
        VadAsrStats result;
        result.consumed_frames = consumed_frames_.load(std::memory_order_relaxed);
        result.discontinuities = discontinuities_.load(std::memory_order_relaxed);
        result.vad_begins = vad_begins_.load(std::memory_order_relaxed);
        result.vad_ends = vad_ends_.load(std::memory_order_relaxed);
        result.asr_results = asr_results_.load(std::memory_order_relaxed);
        result.asr_nonempty = asr_nonempty_.load(std::memory_order_relaxed);
        result.command_matches = command_matches_.load(std::memory_order_relaxed);
        result.failures = failures_.load(std::memory_order_relaxed);
        result.half_duplex_suppressed_frames =
            half_duplex_suppressed_frames_.load(std::memory_order_relaxed);
        result.last_decode_ms = static_cast<double>(last_decode_us_.load(std::memory_order_relaxed)) / 1000.0;
        result.last_rtf = static_cast<double>(last_rtf_ppm_.load(std::memory_order_relaxed)) / 1000000.0;
        return result;
    }

private:
    bool ValidateConfig(std::string *error) const
    {
        if (!ReadableRegularFile(config_.vad_model) || !ReadableRegularFile(config_.asr_model) ||
            !ReadableRegularFile(config_.tokens)) {
            if (error != nullptr) {
                *error = "VAD model, SenseVoice model, or tokens file is missing/unreadable";
            }
            return false;
        }
        if (config_.provider != "cpu" || config_.num_threads < 1 || config_.num_threads > 4 ||
            config_.window_samples != kAudioVadWindowSamples || config_.threshold <= 0.0F ||
            config_.threshold >= 1.0F || config_.min_silence_seconds < 0.0F ||
            config_.min_speech_seconds < 0.0F || config_.max_speech_seconds <= 0.0F ||
            config_.vad_buffer_seconds < config_.max_speech_seconds) {
            if (error != nullptr) *error = "invalid sherpa VAD/SenseVoice configuration";
            return false;
        }
        return true;
    }

    bool CreateEngines(std::string *error)
    {
        SherpaOnnxOfflineRecognizerConfig recognizer_config{};
        recognizer_config.feat_config.sample_rate = static_cast<int32_t>(kAudioSampleRateHz);
        recognizer_config.feat_config.feature_dim = 80;
        recognizer_config.model_config.sense_voice.model = config_.asr_model.c_str();
        recognizer_config.model_config.sense_voice.language = config_.language.c_str();
        recognizer_config.model_config.sense_voice.use_itn = 1;
        recognizer_config.model_config.tokens = config_.tokens.c_str();
        recognizer_config.model_config.provider = config_.provider.c_str();
        recognizer_config.model_config.num_threads = config_.num_threads;
        recognizer_config.model_config.debug = 0;
        recognizer_config.decoding_method = "greedy_search";
        recognizer_config.max_active_paths = 4;
        recognizer_ = SherpaOnnxCreateOfflineRecognizer(&recognizer_config);
        if (recognizer_ == nullptr) {
            if (error != nullptr) *error = "SherpaOnnxCreateOfflineRecognizer returned null";
            return false;
        }

        SherpaOnnxVadModelConfig vad_config{};
        vad_config.silero_vad.model = config_.vad_model.c_str();
        vad_config.silero_vad.threshold = config_.threshold;
        vad_config.silero_vad.min_silence_duration = config_.min_silence_seconds;
        vad_config.silero_vad.min_speech_duration = config_.min_speech_seconds;
        vad_config.silero_vad.max_speech_duration = config_.max_speech_seconds;
        vad_config.silero_vad.window_size = static_cast<int32_t>(config_.window_samples);
        vad_config.sample_rate = static_cast<int32_t>(kAudioSampleRateHz);
        vad_config.num_threads = 1;
        vad_config.debug = 0;
        vad_ = SherpaOnnxCreateVoiceActivityDetector(&vad_config, config_.vad_buffer_seconds);
        if (vad_ == nullptr) {
            if (error != nullptr) *error = "SherpaOnnxCreateVoiceActivityDetector returned null";
            return false;
        }
        return true;
    }

    void DestroyEngines()
    {
        if (vad_ != nullptr) {
            SherpaOnnxDestroyVoiceActivityDetector(vad_);
            vad_ = nullptr;
        }
        if (recognizer_ != nullptr) {
            SherpaOnnxDestroyOfflineRecognizer(recognizer_);
            recognizer_ = nullptr;
        }
    }

    void ResetAfterDiscontinuity(uint64_t expected, uint64_t actual)
    {
        ++discontinuities_;
        pending_samples_.clear();
        tracker_.Reset();
        SherpaOnnxVoiceActivityDetectorReset(vad_);
        std::cerr << "[WARN] AUDIO_PCM_DISCONTINUITY expected_sequence=" << expected
                  << " actual_sequence=" << actual
                  << " action=reset_vad" << std::endl;
    }

    void EmitVadState(bool segment_ready,
                      const std::chrono::steady_clock::time_point &captured_at)
    {
        const bool detected = SherpaOnnxVoiceActivityDetectorDetected(vad_) != 0;
        const VadState previous = tracker_.State();
        const VadState current = tracker_.Update(detected, segment_ready);
        if (current == previous && current != VadState::kSpeechBegin) return;
        const double latency_ms = static_cast<double>(ToMicroseconds(
                                      std::chrono::steady_clock::now() - captured_at)) /
                                  1000.0;
        if (current == VadState::kSpeechBegin) ++vad_begins_;
        if (current == VadState::kSpeechEnd) ++vad_ends_;
        std::cout << std::fixed << std::setprecision(3)
                  << "VAD_EVENT state=" << VadStateName(current)
                  << " latency_ms=" << latency_ms << std::endl;
    }

    bool DecodeSegment(const SherpaOnnxSpeechSegment *segment,
                       const std::chrono::steady_clock::time_point &speech_end_at)
    {
        if (segment == nullptr || segment->samples == nullptr || segment->n <= 0) {
            ++failures_;
            std::cerr << "[ERROR] AUDIO_ASR invalid speech segment" << std::endl;
            return false;
        }
        const SherpaOnnxOfflineStream *stream = SherpaOnnxCreateOfflineStream(recognizer_);
        if (stream == nullptr) {
            ++failures_;
            std::cerr << "[ERROR] AUDIO_ASR create offline stream failed" << std::endl;
            return false;
        }
        const auto decode_started = std::chrono::steady_clock::now();
        SherpaOnnxAcceptWaveformOffline(stream, static_cast<int32_t>(kAudioSampleRateHz),
                                        segment->samples, segment->n);
        SherpaOnnxDecodeOfflineStream(recognizer_, stream);
        const SherpaOnnxOfflineRecognizerResult *raw_result =
            SherpaOnnxGetOfflineStreamResult(stream);
        if (raw_result == nullptr) {
            SherpaOnnxDestroyOfflineStream(stream);
            ++failures_;
            std::cerr << "[ERROR] AUDIO_ASR get result failed" << std::endl;
            return false;
        }

        AsrResult result;
        result.text = raw_result->text != nullptr ? raw_result->text : "";
        result.command = ClassifyVoiceCommand(result.text);
        result.speech_end_at = speech_end_at;
        result.completed_at = std::chrono::steady_clock::now();
        result.segment_samples = static_cast<uint64_t>(segment->n);
        result.decode_ms = static_cast<double>(ToMicroseconds(result.completed_at - decode_started)) /
                           1000.0;
        const double audio_ms = static_cast<double>(segment->n) * 1000.0 /
                                static_cast<double>(kAudioSampleRateHz);
        result.real_time_factor = audio_ms > 0.0 ? result.decode_ms / audio_ms : 0.0;

        SherpaOnnxDestroyOfflineRecognizerResult(raw_result);
        SherpaOnnxDestroyOfflineStream(stream);
        ++asr_results_;
        if (!result.text.empty()) ++asr_nonempty_;
        if (result.command != VoiceCommand::kUnknown) ++command_matches_;
        last_decode_us_.store(static_cast<int64_t>(result.decode_ms * 1000.0),
                              std::memory_order_relaxed);
        last_rtf_ppm_.store(static_cast<int64_t>(result.real_time_factor * 1000000.0),
                            std::memory_order_relaxed);
        const double end_to_result_ms = static_cast<double>(ToMicroseconds(
                                           result.completed_at - speech_end_at)) /
                                       1000.0;
        std::cout << std::fixed << std::setprecision(3)
                  << "ASR_RESULT text=\"" << result.text << "\""
                  << " command=" << VoiceCommandName(result.command)
                  << " decode_ms=" << result.decode_ms
                  << " speech_end_to_result_ms=" << end_to_result_ms
                  << " rtf=" << result.real_time_factor << std::endl;
        if (callback_) {
            try {
                callback_(result);
            } catch (const std::exception &exception) {
                ++failures_;
                std::cerr << "[ERROR] AUDIO_ASR callback failed: " << exception.what() << std::endl;
            } catch (...) {
                ++failures_;
                std::cerr << "[ERROR] AUDIO_ASR callback failed: unknown exception" << std::endl;
            }
        }
        return true;
    }

    void DrainReadySegments(const std::chrono::steady_clock::time_point &captured_at)
    {
        while (SherpaOnnxVoiceActivityDetectorEmpty(vad_) == 0) {
            EmitVadState(true, captured_at);
            const auto speech_end_at = std::chrono::steady_clock::now();
            const SherpaOnnxSpeechSegment *segment =
                SherpaOnnxVoiceActivityDetectorFront(vad_);
            DecodeSegment(segment, speech_end_at);
            if (segment != nullptr) SherpaOnnxDestroySpeechSegment(segment);
            SherpaOnnxVoiceActivityDetectorPop(vad_);
        }
    }

    void ProcessFrame(const PcmFrame &frame)
    {
        bool suppress = false;
        if (input_gate_) {
            try {
                suppress = input_gate_();
            } catch (const std::exception &exception) {
                ++failures_;
                suppress = true;
                std::cerr << "[ERROR] AUDIO_ARBITRATION input gate failed: "
                          << exception.what() << std::endl;
            } catch (...) {
                ++failures_;
                suppress = true;
                std::cerr << "[ERROR] AUDIO_ARBITRATION input gate failed: unknown exception"
                          << std::endl;
            }
        }
        if (suppress) {
            ++half_duplex_suppressed_frames_;
            if (!half_duplex_muted_) {
                pending_samples_.clear();
                tracker_.Reset();
                have_sequence_ = false;
                SherpaOnnxVoiceActivityDetectorReset(vad_);
                half_duplex_muted_ = true;
                std::cout << "AUDIO_ARBITRATION state=MIC_MUTE_FOR_ASR" << std::endl;
            }
            return;
        }
        if (half_duplex_muted_) {
            half_duplex_muted_ = false;
            std::cout << "AUDIO_ARBITRATION state=LISTENING" << std::endl;
        }
        if (have_sequence_ && frame.sequence != expected_sequence_) {
            ResetAfterDiscontinuity(expected_sequence_, frame.sequence);
        }
        have_sequence_ = true;
        expected_sequence_ = frame.sequence + 1U;
        ++consumed_frames_;
        pending_samples_.reserve(pending_samples_.size() + frame.samples.size());
        for (int16_t sample : frame.samples) {
            pending_samples_.push_back(static_cast<float>(sample) / 32768.0F);
        }

        size_t consumed = 0U;
        while (pending_samples_.size() - consumed >= config_.window_samples) {
            SherpaOnnxVoiceActivityDetectorAcceptWaveform(
                vad_, pending_samples_.data() + consumed,
                static_cast<int32_t>(config_.window_samples));
            consumed += config_.window_samples;
            DrainReadySegments(frame.captured_at);
            EmitVadState(false, frame.captured_at);
        }
        if (consumed != 0U) {
            pending_samples_.erase(pending_samples_.begin(),
                                   pending_samples_.begin() + static_cast<std::ptrdiff_t>(consumed));
        }
    }

    void Run()
    {
        try {
            PcmFrame frame;
            while (queue_->WaitPop(&frame)) {
                ProcessFrame(frame);
            }
            if (vad_ != nullptr) {
                SherpaOnnxVoiceActivityDetectorFlush(vad_);
                DrainReadySegments(std::chrono::steady_clock::now());
            }
        } catch (const std::exception &exception) {
            failures_.fetch_add(1U, std::memory_order_relaxed);
            std::cerr << "[ERROR] VAD/ASR worker exception: " << exception.what() << std::endl;
        } catch (...) {
            failures_.fetch_add(1U, std::memory_order_relaxed);
            std::cerr << "[ERROR] VAD/ASR worker unknown exception" << std::endl;
        }
        running_.store(false, std::memory_order_release);
    }

    VadAsrConfig config_;
    DropOldestQueue<PcmFrame> *queue_ = nullptr;
    ResultCallback callback_;
    InputGate input_gate_;
    const SherpaOnnxOfflineRecognizer *recognizer_ = nullptr;
    const SherpaOnnxVoiceActivityDetector *vad_ = nullptr;
    VadStateTracker tracker_;
    std::vector<float> pending_samples_;
    std::thread thread_;
    bool have_sequence_ = false;
    bool half_duplex_muted_ = false;
    uint64_t expected_sequence_ = 0U;
    std::atomic<bool> running_{false};
    std::atomic<uint64_t> consumed_frames_{0U};
    std::atomic<uint64_t> discontinuities_{0U};
    std::atomic<uint64_t> vad_begins_{0U};
    std::atomic<uint64_t> vad_ends_{0U};
    std::atomic<uint64_t> asr_results_{0U};
    std::atomic<uint64_t> asr_nonempty_{0U};
    std::atomic<uint64_t> command_matches_{0U};
    std::atomic<uint64_t> failures_{0U};
    std::atomic<uint64_t> half_duplex_suppressed_frames_{0U};
    std::atomic<int64_t> last_decode_us_{0};
    std::atomic<int64_t> last_rtf_ppm_{0};
};

VadAsrWorker::VadAsrWorker(VadAsrConfig config)
    : impl_(new (std::nothrow) Impl(std::move(config))) {}

VadAsrWorker::~VadAsrWorker() = default;

bool VadAsrWorker::Start(DropOldestQueue<PcmFrame> *queue, ResultCallback callback,
                         InputGate input_gate, std::string *error)
{
    if (!impl_) {
        if (error != nullptr) *error = "allocate VadAsrWorker implementation failed";
        return false;
    }
    return impl_->Start(queue, std::move(callback), std::move(input_gate), error);
}

bool VadAsrWorker::Start(DropOldestQueue<PcmFrame> *queue, ResultCallback callback,
                         std::string *error)
{
    return Start(queue, std::move(callback), InputGate{}, error);
}

void VadAsrWorker::Stop()
{
    if (impl_) impl_->Stop();
}

bool VadAsrWorker::IsRunning() const
{
    return impl_ && impl_->IsRunning();
}

VadAsrStats VadAsrWorker::GetStats() const
{
    return impl_ ? impl_->GetStats() : VadAsrStats{};
}

}  // namespace rk3588_blind

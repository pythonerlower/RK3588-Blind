#ifndef RK3588_BLIND_AUDIO_AUDIO_RUNTIME_CONFIG_H
#define RK3588_BLIND_AUDIO_AUDIO_RUNTIME_CONFIG_H

#include <cstddef>
#include <cstdint>
#include <string>

#include "audio/audio_types.h"

namespace rk3588_blind {

struct AudioCaptureConfig {
    // CARD 名来自 ALSA long name，card 编号改变时仍能找到 NAU8822 codec。
    std::string device = "plughw:CARD=rockchipnau8822,DEV=0";
    uint32_t sample_rate = kAudioSampleRateHz;
    uint32_t channels = kAudioChannels;
    uint32_t period_frames = kAudioVadWindowSamples;
    uint32_t buffer_frames = 4096U;
    size_t queue_capacity = 32U;
    // 默认保留系统 mixer；只有显式 --mic-gain max 才修改并严格回读硬件控件。
    bool set_hardware_gain_max = false;
};

struct VadAsrConfig {
    std::string vad_model;
    std::string asr_model;
    std::string tokens;
    std::string language = "zh";
    std::string provider = "cpu";
    int32_t num_threads = 2;
    float threshold = 0.25F;
    float min_silence_seconds = 0.5F;
    float min_speech_seconds = 0.25F;
    float max_speech_seconds = 10.0F;
    uint32_t window_samples = kAudioVadWindowSamples;
    float vad_buffer_seconds = 30.0F;
};

struct AudioPlaybackConfig {
    // ELF2 桌面会话的 PulseAudio 长期占用 codec；使用 pulse 插件共享同一稳定默认 sink。
    std::string device = "pulse";
    // ELF2 的 zh 条目指向未安装的 MBROLA mb-cn1；cmn 是板上可用的内置普通话 voice。
    std::string voice = "cmn";
    int32_t speech_rate = 175;
    int32_t volume = 150;
    // ELF2 P19 跨接 LSPKOUT/RSPKOUT，必须输出 L=S、R=-S 的双声道差分 PCM。
    uint32_t channels = 2U;
    uint32_t period_frames = 512U;
    uint32_t buffer_frames = 4096U;
    size_t queue_capacity = 10U;
};

struct AudioServiceConfig {
    bool enable_capture = false;
    bool enable_playback = true;
    bool auto_stop_command = true;
    AudioCaptureConfig capture;
    VadAsrConfig vad_asr;
    AudioPlaybackConfig playback;
    uint32_t half_duplex_guard_ms = 250U;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_AUDIO_AUDIO_RUNTIME_CONFIG_H

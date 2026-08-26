#ifndef RK3588_BLIND_AUDIO_VAD_ASR_WORKER_H
#define RK3588_BLIND_AUDIO_VAD_ASR_WORKER_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "audio/asr_result.h"
#include "audio/audio_runtime_config.h"
#include "audio/bounded_queue.h"

namespace rk3588_blind {

struct VadAsrStats {
    uint64_t consumed_frames = 0U;
    uint64_t discontinuities = 0U;
    uint64_t vad_begins = 0U;
    uint64_t vad_ends = 0U;
    uint64_t asr_results = 0U;
    uint64_t asr_nonempty = 0U;
    uint64_t command_matches = 0U;
    uint64_t failures = 0U;
    uint64_t half_duplex_suppressed_frames = 0U;
    double last_decode_ms = 0.0;
    double last_rtf = 0.0;
};

class VadAsrWorker {
public:
    using ResultCallback = std::function<void(const AsrResult &)>;
    using InputGate = std::function<bool()>;

    explicit VadAsrWorker(VadAsrConfig config);
    ~VadAsrWorker();
    VadAsrWorker(const VadAsrWorker &) = delete;
    VadAsrWorker &operator=(const VadAsrWorker &) = delete;

    /* Start/Stop 不可并发调用；Stop 会关闭输入队列并等待已领取数据结束。 */
    bool Start(DropOldestQueue<PcmFrame> *queue, ResultCallback callback, InputGate input_gate,
               std::string *error);
    /* Phase6 文件烟测不需要 half-duplex，保留原 API 以避免破坏既有调用方。 */
    bool Start(DropOldestQueue<PcmFrame> *queue, ResultCallback callback,
               std::string *error);
    void Stop();
    bool IsRunning() const;
    VadAsrStats GetStats() const;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_AUDIO_VAD_ASR_WORKER_H

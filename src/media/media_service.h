#ifndef RK3588_BLIND_MEDIA_MEDIA_SERVICE_H_
#define RK3588_BLIND_MEDIA_MEDIA_SERVICE_H_

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>

#include "media/bounded_media_queue.h"
#include "media/file_sink.h"
#include "media/media_config.h"
#include "media/mpp_encoder.h"
#include "media/stream_sink.h"

namespace rk3588_blind {

struct MediaStats {
    uint64_t submitted = 0U;
    uint64_t dropped = 0U;
    uint64_t encoded = 0U;
    uint64_t encoded_bytes = 0U;
    uint64_t encode_failures = 0U;
    uint64_t file_failures = 0U;
    uint64_t stream_failures = 0U;
    size_t queue_high_watermark = 0U;
    double encode_fps = 0.0;
    double bitrate_bps = 0.0;
};

class MediaService {
public:
    explicit MediaService(MediaConfig config);
    ~MediaService();

    MediaService(const MediaService &) = delete;
    MediaService &operator=(const MediaService &) = delete;

    bool Start(std::string *error);
    bool Submit(Nv12Frame frame);
    void Stop();
    MediaStats GetStats() const;
    bool HasRuntimeFailure() const;

private:
    bool WriteToSinks(const EncodedPacket &packet);
    void WorkerLoop();

    const MediaConfig config_;
    BoundedMediaQueue<Nv12Frame> queue_;
    MppEncoder encoder_;
    FileSink file_sink_;
    StreamSink stream_sink_;
    std::thread worker_;
    std::atomic<bool> started_{false};
    std::atomic<bool> stopped_{false};
    std::atomic<uint64_t> submitted_{0U};
    std::atomic<uint64_t> dropped_{0U};
    std::atomic<uint64_t> encoded_{0U};
    std::atomic<uint64_t> encoded_bytes_{0U};
    std::atomic<uint64_t> encode_failures_{0U};
    std::atomic<uint64_t> file_failures_{0U};
    std::atomic<uint64_t> stream_failures_{0U};
    std::atomic<int64_t> active_encode_us_{0};
    bool file_failed_ = false;
    bool stream_failed_ = false;
};

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_MEDIA_MEDIA_SERVICE_H_

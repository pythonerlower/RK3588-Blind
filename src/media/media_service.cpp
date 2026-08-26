#include "media/media_service.h"

#include <iomanip>
#include <iostream>
#include <new>
#include <utility>

namespace rk3588_blind {

MediaService::MediaService(MediaConfig config)
    : config_(std::move(config)), queue_(config_.queue_capacity)
{
}

MediaService::~MediaService()
{
    Stop();
}

bool MediaService::Start(std::string *error)
{
    if (started_.exchange(true, std::memory_order_acq_rel)) {
        if (error != nullptr) *error = "MediaService 已启动";
        return false;
    }
    std::string local_error;
    if (!ValidateMediaConfig(config_, &local_error)) {
        if (error != nullptr) *error = local_error;
        started_.store(false, std::memory_order_release);
        return false;
    }
    if (!config_.record_path.empty() && !file_sink_.Open(config_.record_path, &local_error)) {
        if (error != nullptr) *error = local_error;
        started_.store(false, std::memory_order_release);
        return false;
    }
    if (config_.stream_enabled && !stream_sink_.Open(config_, &local_error)) {
        file_sink_.Close(nullptr);
        if (error != nullptr) *error = local_error;
        started_.store(false, std::memory_order_release);
        return false;
    }
    EncodedPacket header;
    if (!encoder_.Initialize(config_, &header, &local_error)) {
        stream_sink_.Close(nullptr);
        file_sink_.Close(nullptr);
        if (error != nullptr) *error = local_error;
        started_.store(false, std::memory_order_release);
        return false;
    }
    if (!WriteToSinks(header)) {
        encoder_.Shutdown();
        stream_sink_.Close(nullptr);
        file_sink_.Close(nullptr);
        if (error != nullptr) *error = "写入初始 H.264 SPS/PPS 失败";
        started_.store(false, std::memory_order_release);
        return false;
    }
    stopped_.store(false, std::memory_order_release);
    try {
        worker_ = std::thread(&MediaService::WorkerLoop, this);
    } catch (const std::system_error &thread_error) {
        encoder_.Shutdown();
        stream_sink_.Close(nullptr);
        file_sink_.Close(nullptr);
        started_.store(false, std::memory_order_release);
        if (error != nullptr) *error = "创建 MPP worker 失败: " + std::string(thread_error.what());
        return false;
    }
    return true;
}

bool MediaService::Submit(Nv12Frame frame)
{
    if (!started_.load(std::memory_order_acquire) || stopped_.load(std::memory_order_acquire)) {
        return false;
    }
    if (!queue_.TryPush(std::move(frame))) {
        dropped_.fetch_add(1U, std::memory_order_relaxed);
        return false;
    }
    submitted_.fetch_add(1U, std::memory_order_relaxed);
    return true;
}

void MediaService::Stop()
{
    if (!started_.load(std::memory_order_acquire)) return;
    if (!stopped_.exchange(true, std::memory_order_acq_rel)) queue_.Stop();
    if (worker_.joinable()) worker_.join();
    std::string error;
    if (!file_sink_.Close(&error)) {
        file_failures_.fetch_add(1U, std::memory_order_relaxed);
        std::cerr << "[ERROR] MEDIA file close: " << error << std::endl;
    }
    if (!stream_sink_.Close(&error)) {
        stream_failures_.fetch_add(1U, std::memory_order_relaxed);
        std::cerr << "[ERROR] MEDIA stream close: " << error << std::endl;
    }
    encoder_.Shutdown();
    started_.store(false, std::memory_order_release);
}

MediaStats MediaService::GetStats() const
{
    MediaStats stats;
    stats.submitted = submitted_.load(std::memory_order_relaxed);
    stats.dropped = dropped_.load(std::memory_order_relaxed);
    stats.encoded = encoded_.load(std::memory_order_relaxed);
    stats.encoded_bytes = encoded_bytes_.load(std::memory_order_relaxed);
    stats.encode_failures = encode_failures_.load(std::memory_order_relaxed);
    stats.file_failures = file_failures_.load(std::memory_order_relaxed);
    stats.stream_failures = stream_failures_.load(std::memory_order_relaxed);
    stats.queue_high_watermark = queue_.HighWatermark();
    const double seconds = static_cast<double>(
                               active_encode_us_.load(std::memory_order_relaxed)) /
                           1000000.0;
    if (seconds > 0.0) {
        stats.encode_fps = static_cast<double>(stats.encoded) / seconds;
        stats.bitrate_bps = static_cast<double>(stats.encoded_bytes) * 8.0 / seconds;
    }
    return stats;
}

bool MediaService::HasRuntimeFailure() const
{
    return encode_failures_.load(std::memory_order_relaxed) != 0U ||
           file_failures_.load(std::memory_order_relaxed) != 0U ||
           stream_failures_.load(std::memory_order_relaxed) != 0U;
}

bool MediaService::WriteToSinks(const EncodedPacket &packet)
{
    bool success = true;
    std::string error;
    if (!file_failed_ && file_sink_.IsOpen() && !file_sink_.Write(packet, &error)) {
        file_failures_.fetch_add(1U, std::memory_order_relaxed);
        std::cerr << "[ERROR] MEDIA file write: frame_id=" << packet.frame_id
                  << ", detail=" << error << std::endl;
        success = false;
        file_failed_ = true;
        file_sink_.Close(nullptr);
    }
    if (!stream_failed_ && stream_sink_.IsOpen() && !stream_sink_.Write(packet, &error)) {
        stream_failures_.fetch_add(1U, std::memory_order_relaxed);
        std::cerr << "[ERROR] MEDIA stream write: frame_id=" << packet.frame_id
                  << ", detail=" << error << std::endl;
        success = false;
        stream_failed_ = true;
        stream_sink_.Close(nullptr);
    }
    return success;
}

void MediaService::WorkerLoop()
{
    Nv12Frame frame;
    std::chrono::steady_clock::time_point first_frame_at;
    while (queue_.WaitPop(&frame)) {
        if (encoded_.load(std::memory_order_relaxed) == 0U) {
            first_frame_at = std::chrono::steady_clock::now();
        }
        EncodedPacket packet;
        std::string error;
        if (!encoder_.Encode(frame, &packet, &error)) {
            encode_failures_.fetch_add(1U, std::memory_order_relaxed);
            std::cerr << "[ERROR] MEDIA encode: frame_id=" << frame.frame_id
                      << ", detail=" << error << std::endl;
            continue;
        }
        if (!WriteToSinks(packet)) {
            // sink 失败不停止 worker；AI 主链路和仍健康的另一个 sink 必须继续。
        }
        encoded_.fetch_add(1U, std::memory_order_relaxed);
        encoded_bytes_.fetch_add(packet.bytes.size(), std::memory_order_relaxed);
        active_encode_us_.store(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - first_frame_at).count(),
            std::memory_order_relaxed);
    }
    std::cout << "[INFO] MEDIA worker 已排空并退出" << std::endl;
}

}  // namespace rk3588_blind

#include "media/mpp_encoder.h"

#include <cstring>
#include <iostream>
#include <limits>
#include <new>
#include <sstream>

#include <rockchip/mpp_buffer.h>
#include <rockchip/mpp_frame.h>
#include <rockchip/mpp_packet.h>
#include <rockchip/rk_mpi.h>
#include <rockchip/rk_venc_cfg.h>

namespace rk3588_blind {

namespace {

constexpr int64_t kMppTimeoutMs = 1000;

void SetMppError(std::string *error, const char *operation, MPP_RET result)
{
    if (error == nullptr) return;
    std::ostringstream stream;
    stream << operation << " 失败: mpp_ret=" << result;
    *error = stream.str();
}

void LogCleanupError(const char *operation, MPP_RET result)
{
    if (result != MPP_OK) {
        std::cerr << "[ERROR] MEDIA MPP cleanup: operation=" << operation
                  << ", mpp_ret=" << result << std::endl;
    }
}

}  // namespace

class MppEncoder::Impl {
public:
    bool Initialize(const MediaConfig &config, EncodedPacket *codec_header,
                    std::string *error)
    {
        if (initialized_) {
            if (error != nullptr) *error = "MPP encoder 已初始化";
            return false;
        }
        if (codec_header == nullptr || !ValidateMediaConfig(config, error)) return false;
        config_ = config;
        const uint64_t frame_bytes = static_cast<uint64_t>(config.width) *
                                     static_cast<uint64_t>(config.height) * 3U / 2U;
        if (frame_bytes == 0U || frame_bytes > std::numeric_limits<size_t>::max()) {
            if (error != nullptr) *error = "NV12 帧缓冲大小溢出";
            return false;
        }
        frame_size_ = static_cast<size_t>(frame_bytes);

        MPP_RET result = mpp_create(&context_, &api_);
        if (result != MPP_OK || context_ == nullptr || api_ == nullptr) {
            SetMppError(error, "mpp_create", result);
            Shutdown();
            return false;
        }
        int64_t timeout = kMppTimeoutMs;
        result = api_->control(context_, MPP_SET_INPUT_TIMEOUT, &timeout);
        if (result == MPP_OK) result = api_->control(context_, MPP_SET_OUTPUT_TIMEOUT, &timeout);
        if (result != MPP_OK) {
            SetMppError(error, "设置 MPP 超时", result);
            Shutdown();
            return false;
        }
        result = mpp_init(context_, MPP_CTX_ENC, MPP_VIDEO_CodingAVC);
        if (result != MPP_OK) {
            SetMppError(error, "mpp_init H.264 encoder", result);
            Shutdown();
            return false;
        }
        context_initialized_ = true;
        result = mpp_enc_cfg_init(&encoder_config_);
        if (result == MPP_OK) result = api_->control(context_, MPP_ENC_GET_CFG, encoder_config_);
        if (result != MPP_OK || !Configure(error)) {
            if (result != MPP_OK) SetMppError(error, "获取 MPP encoder config", result);
            Shutdown();
            return false;
        }
        result = mpp_buffer_group_get_internal(&buffer_group_, MPP_BUFFER_TYPE_DRM);
        if (result == MPP_OK) result = mpp_buffer_get(buffer_group_, &frame_buffer_, frame_size_);
        if (result == MPP_OK) result = mpp_buffer_get(buffer_group_, &header_buffer_, frame_size_);
        if (result != MPP_OK) {
            SetMppError(error, "分配 MPP DRM 帧缓冲", result);
            Shutdown();
            return false;
        }

        MppPacket header = nullptr;
        // MPP 1.3.9 的 GET_HDR_SYNC 会把 SPS/PPS 复制到调用方 backing buffer；
        // 空 packet 会在 MPP worker 的 mpp_packet_copy 中解引用空地址。
        result = mpp_packet_init_with_buffer(&header, header_buffer_);
        if (result == MPP_OK) mpp_packet_set_length(header, 0U);
        if (result == MPP_OK) result = api_->control(context_, MPP_ENC_GET_HDR_SYNC, header);
        if (result != MPP_OK || header == nullptr) {
            SetMppError(error, "获取 H.264 SPS/PPS", result);
            if (header != nullptr) {
                LogCleanupError("mpp_packet_deinit(header failure)",
                                mpp_packet_deinit(&header));
            }
            Shutdown();
            return false;
        }
        const void *header_data = mpp_packet_get_pos(header);
        const size_t header_size = mpp_packet_get_length(header);
        if (header_data == nullptr || header_size == 0U) {
            if (error != nullptr) *error = "MPP 返回空 H.264 SPS/PPS";
            LogCleanupError("mpp_packet_deinit(empty header)", mpp_packet_deinit(&header));
            Shutdown();
            return false;
        }
        try {
            const uint8_t *begin = static_cast<const uint8_t *>(header_data);
            codec_header->bytes.assign(begin, begin + header_size);
        } catch (const std::bad_alloc &) {
            if (error != nullptr) *error = "复制 H.264 SPS/PPS 时内存不足";
            LogCleanupError("mpp_packet_deinit(header allocation failure)",
                            mpp_packet_deinit(&header));
            Shutdown();
            return false;
        }
        codec_header->codec_header = true;
        codec_header->key_frame = true;
        result = mpp_packet_deinit(&header);
        if (result != MPP_OK) {
            SetMppError(error, "释放 H.264 SPS/PPS packet", result);
            Shutdown();
            return false;
        }
        initialized_ = true;
        return true;
    }

    bool Encode(const Nv12Frame &frame, EncodedPacket *packet, std::string *error)
    {
        if (!initialized_ || packet == nullptr) {
            if (error != nullptr) *error = "MPP encoder 未初始化或输出参数为空";
            return false;
        }
        if (frame.bytes.size() != frame_size_) {
            if (error != nullptr) {
                std::ostringstream stream;
                stream << "NV12 帧大小错误: frame_id=" << frame.frame_id
                       << ", expected=" << frame_size_ << ", actual=" << frame.bytes.size();
                *error = stream.str();
            }
            return false;
        }
        // CPU 写入 DRM buffer 前后显式同步缓存，避免在非一致性 DMA 平台读取旧 NV12 数据。
        MPP_RET result = mpp_buffer_sync_begin(frame_buffer_);
        if (result == MPP_OK) {
            result = mpp_buffer_write(frame_buffer_, 0U,
                                      const_cast<uint8_t *>(frame.bytes.data()), frame_size_);
        }
        if (result == MPP_OK) result = mpp_buffer_sync_end(frame_buffer_);
        if (result != MPP_OK) {
            SetMppError(error, "写入 MPP NV12 帧缓冲", result);
            return false;
        }

        MppFrame mpp_frame = nullptr;
        result = mpp_frame_init(&mpp_frame);
        if (result != MPP_OK || mpp_frame == nullptr) {
            SetMppError(error, "mpp_frame_init", result);
            return false;
        }
        mpp_frame_set_width(mpp_frame, config_.width);
        mpp_frame_set_height(mpp_frame, config_.height);
        mpp_frame_set_hor_stride(mpp_frame, config_.width);
        mpp_frame_set_ver_stride(mpp_frame, config_.height);
        mpp_frame_set_fmt(mpp_frame, MPP_FMT_YUV420SP);
        mpp_frame_set_pts(mpp_frame, static_cast<int64_t>(frame.frame_id));
        mpp_frame_set_buffer(mpp_frame, frame_buffer_);

        result = api_->encode_put_frame(context_, mpp_frame);
        const MPP_RET frame_deinit_result = mpp_frame_deinit(&mpp_frame);
        if (result != MPP_OK) {
            SetMppError(error, "MPP 提交编码帧", result);
            return false;
        }
        if (frame_deinit_result != MPP_OK) {
            SetMppError(error, "释放已提交 MPP frame", frame_deinit_result);
            return false;
        }

        MppPacket mpp_packet = nullptr;
        result = api_->encode_get_packet(context_, &mpp_packet);
        if (result != MPP_OK || mpp_packet == nullptr) {
            SetMppError(error, "MPP 获取编码 packet", result);
            if (mpp_packet != nullptr) {
                LogCleanupError("mpp_packet_deinit(get failure)",
                                mpp_packet_deinit(&mpp_packet));
            }
            return false;
        }
        const void *data = mpp_packet_get_pos(mpp_packet);
        const size_t size = mpp_packet_get_length(mpp_packet);
        if (data == nullptr || size == 0U) {
            if (error != nullptr) *error = "MPP 返回空编码 packet";
            LogCleanupError("mpp_packet_deinit(empty packet)",
                            mpp_packet_deinit(&mpp_packet));
            return false;
        }
        try {
            const uint8_t *begin = static_cast<const uint8_t *>(data);
            packet->bytes.assign(begin, begin + size);
        } catch (const std::bad_alloc &) {
            if (error != nullptr) *error = "复制编码 packet 时内存不足";
            LogCleanupError("mpp_packet_deinit(copy failure)",
                            mpp_packet_deinit(&mpp_packet));
            return false;
        }
        packet->frame_id = frame.frame_id;
        packet->codec_header = false;
        // GOP 首帧和周期帧是 IDR；实际 SPS/PPS 由 EACH_IDR 模式重复插入。
        packet->key_frame = (encoded_count_ % static_cast<uint64_t>(config_.gop)) == 0U;
        ++encoded_count_;
        result = mpp_packet_deinit(&mpp_packet);
        if (result != MPP_OK) {
            SetMppError(error, "释放编码 packet", result);
            return false;
        }
        return true;
    }

    void Shutdown()
    {
        initialized_ = false;
        if (context_initialized_ && context_ != nullptr && api_ != nullptr) {
            LogCleanupError("mpi reset", api_->reset(context_));
        }
        context_initialized_ = false;
        if (frame_buffer_ != nullptr) {
            LogCleanupError("mpp_buffer_put(frame)", mpp_buffer_put(frame_buffer_));
        }
        frame_buffer_ = nullptr;
        if (header_buffer_ != nullptr) {
            LogCleanupError("mpp_buffer_put(header)", mpp_buffer_put(header_buffer_));
        }
        header_buffer_ = nullptr;
        if (buffer_group_ != nullptr) {
            LogCleanupError("mpp_buffer_group_put", mpp_buffer_group_put(buffer_group_));
        }
        buffer_group_ = nullptr;
        if (encoder_config_ != nullptr) {
            LogCleanupError("mpp_enc_cfg_deinit", mpp_enc_cfg_deinit(encoder_config_));
        }
        encoder_config_ = nullptr;
        if (context_ != nullptr) LogCleanupError("mpp_destroy", mpp_destroy(context_));
        context_ = nullptr;
        api_ = nullptr;
        frame_size_ = 0U;
        encoded_count_ = 0U;
    }

private:
    bool Configure(std::string *error)
    {
        auto set_s32 = [&](const char *key, int32_t value) -> bool {
            const MPP_RET result = mpp_enc_cfg_set_s32(encoder_config_, key, value);
            if (result != MPP_OK) SetMppError(error, key, result);
            return result == MPP_OK;
        };
        if (!set_s32("prep:width", config_.width) ||
            !set_s32("prep:height", config_.height) ||
            !set_s32("prep:hor_stride", config_.width) ||
            !set_s32("prep:ver_stride", config_.height) ||
            !set_s32("prep:format", MPP_FMT_YUV420SP) ||
            !set_s32("rc:mode", MPP_ENC_RC_MODE_CBR) ||
            !set_s32("rc:fps_in_flex", 0) ||
            !set_s32("rc:fps_in_num", config_.fps) ||
            !set_s32("rc:fps_in_denom", 1) ||
            !set_s32("rc:fps_out_flex", 0) ||
            !set_s32("rc:fps_out_num", config_.fps) ||
            !set_s32("rc:fps_out_denom", 1) ||
            !set_s32("rc:bps_target", config_.bitrate) ||
            !set_s32("rc:bps_max", config_.bitrate * 17 / 16) ||
            !set_s32("rc:bps_min", config_.bitrate * 15 / 16) ||
            !set_s32("rc:gop", config_.gop) ||
            !set_s32("rc:qp_init", -1) ||
            !set_s32("rc:qp_max", 51) ||
            !set_s32("rc:qp_min", 10) ||
            !set_s32("rc:qp_max_i", 51) ||
            !set_s32("rc:qp_min_i", 10) ||
            !set_s32("rc:qp_ip", 2) ||
            !set_s32("codec:type", MPP_VIDEO_CodingAVC) ||
            !set_s32("h264:profile", 100) ||
            !set_s32("h264:level", 40) ||
            !set_s32("h264:cabac_en", 1) ||
            !set_s32("h264:cabac_idc", 0) ||
            !set_s32("h264:trans8x8", 1)) {
            return false;
        }
        MPP_RET result = api_->control(context_, MPP_ENC_SET_CFG, encoder_config_);
        if (result != MPP_OK) {
            SetMppError(error, "MPP_ENC_SET_CFG", result);
            return false;
        }
        MppEncHeaderMode header_mode = MPP_ENC_HEADER_MODE_EACH_IDR;
        result = api_->control(context_, MPP_ENC_SET_HEADER_MODE, &header_mode);
        if (result != MPP_OK) {
            SetMppError(error, "MPP_ENC_SET_HEADER_MODE", result);
            return false;
        }
        return true;
    }

    MediaConfig config_;
    MppCtx context_ = nullptr;
    MppApi *api_ = nullptr;
    MppEncCfg encoder_config_ = nullptr;
    MppBufferGroup buffer_group_ = nullptr;
    MppBuffer frame_buffer_ = nullptr;
    MppBuffer header_buffer_ = nullptr;
    size_t frame_size_ = 0U;
    uint64_t encoded_count_ = 0U;
    bool initialized_ = false;
    bool context_initialized_ = false;
};

MppEncoder::MppEncoder() : impl_(new (std::nothrow) Impl()) {}

MppEncoder::~MppEncoder()
{
    Shutdown();
}

bool MppEncoder::Initialize(const MediaConfig &config, EncodedPacket *codec_header,
                            std::string *error)
{
    if (!impl_) {
        if (error != nullptr) *error = "分配 MPP encoder context 失败";
        return false;
    }
    return impl_->Initialize(config, codec_header, error);
}

bool MppEncoder::Encode(const Nv12Frame &frame, EncodedPacket *packet, std::string *error)
{
    if (!impl_) {
        if (error != nullptr) *error = "MPP encoder context 为空";
        return false;
    }
    return impl_->Encode(frame, packet, error);
}

void MppEncoder::Shutdown()
{
    if (impl_) impl_->Shutdown();
}

}  // namespace rk3588_blind

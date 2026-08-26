#include "media/stream_sink.h"

#include <gst/app/gstappsrc.h>
#include <gst/gst.h>

#include <new>
#include <sstream>

namespace rk3588_blind {

class StreamSink::Impl {
public:
    bool Open(const MediaConfig &config, std::string *error)
    {
        if (pipeline_ != nullptr || !config.stream_enabled) {
            if (error != nullptr) *error = "StreamSink 已打开或 stream 未启用";
            return false;
        }
        int argc = 0;
        char **argv = nullptr;
        GError *init_error = nullptr;
        if (!gst_init_check(&argc, &argv, &init_error)) {
            if (error != nullptr) {
                *error = "GStreamer 初始化失败";
                if (init_error != nullptr && init_error->message != nullptr) {
                    *error += ": " + std::string(init_error->message);
                }
            }
            if (init_error != nullptr) g_error_free(init_error);
            return false;
        }
        std::ostringstream description;
        // leaky queue 是第二道隔离：即使下游异常，也不能让 appsrc 反压 MPP worker。
        description
            << "appsrc name=source is-live=true block=false format=time max-bytes=1048576 "
            << "! queue max-size-buffers=4 max-size-bytes=0 max-size-time=0 leaky=downstream "
            << "! h264parse config-interval=-1 "
            << "! rtph264pay config-interval=1 pt=96 mtu=1200 "
            << "! udpsink host=" << config.stream.host
            << " port=" << config.stream.port << " sync=false async=false";
        GError *parse_error = nullptr;
        pipeline_ = gst_parse_launch(description.str().c_str(), &parse_error);
        if (pipeline_ == nullptr || parse_error != nullptr) {
            if (error != nullptr) {
                *error = "创建 RTP/UDP pipeline 失败";
                if (parse_error != nullptr && parse_error->message != nullptr) {
                    *error += ": " + std::string(parse_error->message);
                }
            }
            if (parse_error != nullptr) g_error_free(parse_error);
            Close(nullptr);
            return false;
        }
        appsrc_ = gst_bin_get_by_name(GST_BIN(pipeline_), "source");
        if (appsrc_ == nullptr) {
            if (error != nullptr) *error = "RTP pipeline 中找不到 appsrc";
            Close(nullptr);
            return false;
        }
        GstCaps *caps = gst_caps_new_simple(
            "video/x-h264", "stream-format", G_TYPE_STRING, "byte-stream",
            "alignment", G_TYPE_STRING, "au", "width", G_TYPE_INT, config.width,
            "height", G_TYPE_INT, config.height, "framerate", GST_TYPE_FRACTION,
            config.fps, 1, nullptr);
        if (caps == nullptr) {
            if (error != nullptr) *error = "分配 H.264 appsrc caps 失败";
            Close(nullptr);
            return false;
        }
        gst_app_src_set_caps(GST_APP_SRC(appsrc_), caps);
        gst_caps_unref(caps);
        fps_ = config.fps;
        const GstStateChangeReturn state_result = gst_element_set_state(pipeline_, GST_STATE_PLAYING);
        if (state_result == GST_STATE_CHANGE_FAILURE) {
            if (error != nullptr) *error = "RTP pipeline 进入 PLAYING 失败";
            Close(nullptr);
            return false;
        }
        return CheckBus(error);
    }

    bool Write(const EncodedPacket &packet, std::string *error)
    {
        if (appsrc_ == nullptr || packet.bytes.empty() || fps_ <= 0) {
            if (error != nullptr) *error = "StreamSink 未打开或 packet 无效";
            return false;
        }
        if (!CheckBus(error)) return false;
        GstBuffer *buffer = gst_buffer_new_allocate(nullptr, packet.bytes.size(), nullptr);
        if (buffer == nullptr) {
            if (error != nullptr) *error = "分配 RTP GstBuffer 失败";
            return false;
        }
        const gsize copied = gst_buffer_fill(buffer, 0U, packet.bytes.data(), packet.bytes.size());
        if (copied != packet.bytes.size()) {
            if (error != nullptr) *error = "复制 H.264 packet 到 GstBuffer 不完整";
            gst_buffer_unref(buffer);
            return false;
        }
        const GstClockTime duration = gst_util_uint64_scale_int(1U, GST_SECOND, fps_);
        GST_BUFFER_PTS(buffer) = packet.codec_header
                                     ? 0U
                                     : gst_util_uint64_scale(packet.frame_id, GST_SECOND,
                                                             static_cast<uint64_t>(fps_));
        GST_BUFFER_DTS(buffer) = GST_BUFFER_PTS(buffer);
        GST_BUFFER_DURATION(buffer) = packet.codec_header ? 0U : duration;
        if (packet.key_frame) GST_BUFFER_FLAG_UNSET(buffer, GST_BUFFER_FLAG_DELTA_UNIT);
        const GstFlowReturn flow = gst_app_src_push_buffer(GST_APP_SRC(appsrc_), buffer);
        if (flow != GST_FLOW_OK) {
            if (error != nullptr) {
                std::ostringstream stream;
                stream << "RTP appsrc push 失败: gst_flow=" << static_cast<int>(flow);
                *error = stream.str();
            }
            return false;
        }
        return CheckBus(error);
    }

    bool Close(std::string *error)
    {
        bool success = true;
        if (appsrc_ != nullptr) {
            const GstFlowReturn eos = gst_app_src_end_of_stream(GST_APP_SRC(appsrc_));
            if (eos != GST_FLOW_OK && eos != GST_FLOW_FLUSHING) {
                success = false;
                if (error != nullptr) *error = "RTP appsrc 发送 EOS 失败";
            }
            gst_object_unref(appsrc_);
            appsrc_ = nullptr;
        }
        if (pipeline_ != nullptr) {
            if (gst_element_set_state(pipeline_, GST_STATE_NULL) == GST_STATE_CHANGE_FAILURE) {
                success = false;
                if (error != nullptr && error->empty()) *error = "RTP pipeline 停止失败";
            }
            gst_object_unref(pipeline_);
            pipeline_ = nullptr;
        }
        fps_ = 0;
        return success;
    }

    bool IsOpen() const { return pipeline_ != nullptr && appsrc_ != nullptr; }

private:
    bool CheckBus(std::string *error)
    {
        if (pipeline_ == nullptr) return false;
        GstBus *bus = gst_element_get_bus(pipeline_);
        if (bus == nullptr) {
            if (error != nullptr) *error = "无法读取 RTP pipeline bus";
            return false;
        }
        GstMessage *message = gst_bus_pop_filtered(
            bus, static_cast<GstMessageType>(GST_MESSAGE_ERROR));
        gst_object_unref(bus);
        if (message == nullptr) return true;
        GError *gst_error = nullptr;
        gchar *debug = nullptr;
        gst_message_parse_error(message, &gst_error, &debug);
        if (error != nullptr) {
            *error = "RTP pipeline 运行错误";
            if (gst_error != nullptr && gst_error->message != nullptr) {
                *error += ": " + std::string(gst_error->message);
            }
        }
        if (gst_error != nullptr) g_error_free(gst_error);
        if (debug != nullptr) g_free(debug);
        gst_message_unref(message);
        return false;
    }

    GstElement *pipeline_ = nullptr;
    GstElement *appsrc_ = nullptr;
    int32_t fps_ = 0;
};

StreamSink::StreamSink() : impl_(new (std::nothrow) Impl()) {}

StreamSink::~StreamSink()
{
    Close(nullptr);
}

bool StreamSink::Open(const MediaConfig &config, std::string *error)
{
    if (!impl_) {
        if (error != nullptr) *error = "分配 StreamSink context 失败";
        return false;
    }
    return impl_->Open(config, error);
}

bool StreamSink::Write(const EncodedPacket &packet, std::string *error)
{
    return impl_ && impl_->Write(packet, error);
}

bool StreamSink::Close(std::string *error)
{
    return !impl_ || impl_->Close(error);
}

bool StreamSink::IsOpen() const
{
    return impl_ && impl_->IsOpen();
}

}  // namespace rk3588_blind

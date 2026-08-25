#ifndef RK3588_BLIND_AUDIO_COMMAND_ROUTER_H
#define RK3588_BLIND_AUDIO_COMMAND_ROUTER_H

#include <string>

#include "audio/asr_result.h"

namespace rk3588_blind {

/* 纯函数，可被 ASR worker 调用；未知文本必须显式返回 kUnknown。 */
VoiceCommand ClassifyVoiceCommand(const std::string &text);

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_AUDIO_COMMAND_ROUTER_H

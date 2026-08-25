#ifndef RK3588_BLIND_VIDEO_LETTERBOX_H
#define RK3588_BLIND_VIDEO_LETTERBOX_H

#include <cstdint>
#include <string>

namespace rk3588_blind {

struct LetterboxTransform {
    int32_t src_width = 0;
    int32_t src_height = 0;
    int32_t dst_width = 0;
    int32_t dst_height = 0;
    int32_t resized_width = 0;
    int32_t resized_height = 0;
    int32_t pad_left = 0;
    int32_t pad_top = 0;
    int32_t pad_right = 0;
    int32_t pad_bottom = 0;
    float scale = 0.0F;

    bool IsValid() const;
};

struct RectF {
    float left = 0.0F;
    float top = 0.0F;
    float right = 0.0F;
    float bottom = 0.0F;
};

/*
 * 计算保持宽高比的缩放与填边参数。
 *
 * 返回值：成功返回 true；尺寸非法或计算结果不可用时返回 false，并通过 error
 * 返回可诊断原因。函数无共享状态，可在任意线程并发调用。
 */
bool CalculateLetterbox(int32_t src_width, int32_t src_height,
                        int32_t dst_width, int32_t dst_height,
                        LetterboxTransform *transform, std::string *error);

/*
 * 把模型输入坐标逆映射到原始图像坐标，并裁剪到图像有效范围。
 * 输入框允许部分位于 padding 区；完全退化的结果仍保持 left<=right、top<=bottom。
 */
bool RestoreRect(const RectF &model_rect,
                 const LetterboxTransform &transform,
                 RectF *source_rect);

}  // namespace rk3588_blind

#endif  // RK3588_BLIND_VIDEO_LETTERBOX_H

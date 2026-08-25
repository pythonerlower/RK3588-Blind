#include "video/letterbox.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rk3588_blind {

namespace {

float Clamp(float value, float lower, float upper)
{
    return std::max(lower, std::min(value, upper));
}

}  // namespace

bool LetterboxTransform::IsValid() const
{
    if (src_width <= 0 || src_height <= 0 || dst_width <= 0 || dst_height <= 0 ||
        resized_width <= 0 || resized_height <= 0 || !std::isfinite(scale) || scale <= 0.0F) {
        return false;
    }

    return resized_width + pad_left + pad_right == dst_width &&
           resized_height + pad_top + pad_bottom == dst_height &&
           pad_left >= 0 && pad_top >= 0 && pad_right >= 0 && pad_bottom >= 0;
}

bool CalculateLetterbox(int32_t src_width, int32_t src_height,
                        int32_t dst_width, int32_t dst_height,
                        LetterboxTransform *transform, std::string *error)
{
    if (transform == nullptr) {
        if (error != nullptr) {
            *error = "letterbox 输出参数为空";
        }
        return false;
    }

    *transform = LetterboxTransform{};
    if (src_width <= 0 || src_height <= 0 || dst_width <= 0 || dst_height <= 0) {
        if (error != nullptr) {
            *error = "letterbox 输入或输出尺寸必须大于 0";
        }
        return false;
    }

    const double scale = std::min(static_cast<double>(dst_width) / src_width,
                                  static_cast<double>(dst_height) / src_height);
    if (!std::isfinite(scale) || scale <= 0.0 ||
        scale > static_cast<double>(std::numeric_limits<float>::max())) {
        if (error != nullptr) {
            *error = "letterbox 缩放比例不可表示";
        }
        return false;
    }

    const int32_t resized_width = std::max<int32_t>(
        1, std::min<int32_t>(dst_width, static_cast<int32_t>(std::lround(src_width * scale))));
    const int32_t resized_height = std::max<int32_t>(
        1, std::min<int32_t>(dst_height, static_cast<int32_t>(std::lround(src_height * scale))));
    const int32_t horizontal_padding = dst_width - resized_width;
    const int32_t vertical_padding = dst_height - resized_height;

    transform->src_width = src_width;
    transform->src_height = src_height;
    transform->dst_width = dst_width;
    transform->dst_height = dst_height;
    transform->resized_width = resized_width;
    transform->resized_height = resized_height;
    transform->pad_left = horizontal_padding / 2;
    transform->pad_right = horizontal_padding - transform->pad_left;
    transform->pad_top = vertical_padding / 2;
    transform->pad_bottom = vertical_padding - transform->pad_top;
    transform->scale = static_cast<float>(scale);

    if (!transform->IsValid()) {
        *transform = LetterboxTransform{};
        if (error != nullptr) {
            *error = "letterbox 参数内部一致性检查失败";
        }
        return false;
    }

    return true;
}

bool RestoreRect(const RectF &model_rect,
                 const LetterboxTransform &transform,
                 RectF *source_rect)
{
    if (source_rect == nullptr || !transform.IsValid() ||
        !std::isfinite(model_rect.left) || !std::isfinite(model_rect.top) ||
        !std::isfinite(model_rect.right) || !std::isfinite(model_rect.bottom)) {
        return false;
    }

    const float inv_scale = 1.0F / transform.scale;
    const float source_left = (model_rect.left - transform.pad_left) * inv_scale;
    const float source_top = (model_rect.top - transform.pad_top) * inv_scale;
    const float source_right = (model_rect.right - transform.pad_left) * inv_scale;
    const float source_bottom = (model_rect.bottom - transform.pad_top) * inv_scale;

    source_rect->left = Clamp(std::min(source_left, source_right), 0.0F,
                              static_cast<float>(transform.src_width - 1));
    source_rect->top = Clamp(std::min(source_top, source_bottom), 0.0F,
                             static_cast<float>(transform.src_height - 1));
    source_rect->right = Clamp(std::max(source_left, source_right), 0.0F,
                               static_cast<float>(transform.src_width - 1));
    source_rect->bottom = Clamp(std::max(source_top, source_bottom), 0.0F,
                                static_cast<float>(transform.src_height - 1));
    return true;
}

}  // namespace rk3588_blind

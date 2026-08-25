#include "video/latest_frame.h"
#include "video/letterbox.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <thread>

namespace {

int failures = 0;

void Expect(bool condition, const std::string &message)
{
    if (!condition) {
        std::cerr << "[FAIL] " << message << std::endl;
        ++failures;
    }
}

void TestLandscapeLetterbox()
{
    rk3588_blind::LetterboxTransform transform;
    std::string error;
    Expect(rk3588_blind::CalculateLetterbox(640, 480, 640, 640, &transform, &error),
           "640x480 -> 640x640 应成功: " + error);
    Expect(std::fabs(transform.scale - 1.0F) < 0.0001F, "横屏 scale 应为 1");
    Expect(transform.pad_left == 0 && transform.pad_right == 0,
           "横屏不应左右填边");
    Expect(transform.pad_top == 80 && transform.pad_bottom == 80,
           "横屏应上下各填 80 像素");

    rk3588_blind::RectF restored;
    Expect(rk3588_blind::RestoreRect({100.0F, 100.0F, 300.0F, 400.0F},
                                     transform, &restored),
           "bbox 逆映射应成功");
    Expect(std::fabs(restored.left - 100.0F) < 0.01F &&
               std::fabs(restored.top - 20.0F) < 0.01F &&
               std::fabs(restored.bottom - 320.0F) < 0.01F,
           "bbox 应扣除 letterbox 上边距");
}

void TestPortraitAndInvalidInput()
{
    rk3588_blind::LetterboxTransform transform;
    std::string error;
    Expect(rk3588_blind::CalculateLetterbox(480, 640, 640, 640, &transform, &error),
           "竖屏 letterbox 应成功");
    Expect(transform.pad_left == 80 && transform.pad_right == 80 &&
               transform.pad_top == 0 && transform.pad_bottom == 0,
           "竖屏应左右各填 80 像素");
    Expect(!rk3588_blind::CalculateLetterbox(0, 480, 640, 640, &transform, &error),
           "零宽输入必须拒绝");
    Expect(!error.empty(), "非法尺寸必须返回诊断信息");
}

void TestLatestFrameOverwriteAndStop()
{
    rk3588_blind::LatestFrameSlot<int32_t> slot;
    Expect(slot.Push(1), "首次 Push 应成功");
    Expect(slot.Push(2), "覆盖 Push 应成功");
    Expect(slot.OverwrittenCount() == 1U, "覆盖计数应为 1");
    int32_t value = 0;
    Expect(slot.WaitPop(&value) && value == 2, "消费者必须取得最新值 2");

    bool wait_result = true;
    std::thread waiter([&] { wait_result = slot.WaitPop(&value); });
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    slot.Stop();
    waiter.join();
    Expect(!wait_result, "Stop 必须唤醒等待者并返回 false");
    Expect(!slot.Push(3), "Stop 后必须拒绝新值");
}

}  // namespace

int main()
{
    TestLandscapeLetterbox();
    TestPortraitAndInvalidInput();
    TestLatestFrameOverwriteAndStop();
    if (failures != 0) {
        std::cerr << failures << " 个 Phase 1 单元测试失败" << std::endl;
        return 1;
    }
    std::cout << "Phase 1 单元测试全部通过" << std::endl;
    return 0;
}

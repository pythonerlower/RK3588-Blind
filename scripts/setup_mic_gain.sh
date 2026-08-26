#!/usr/bin/env bash
set -euo pipefail

# 设置 RK3588 NAU8822 麦克风增益到硬件范围上限，并依靠 amixer 回读验证。
# 该脚本只接受显式数字声卡号，避免把 CARD=rockchipnau8822 错解析为 card 0。

CARD="${1:-1}"

if [[ ! "$CARD" =~ ^[0-9]+$ ]]; then
    echo "[ERROR] 声卡号必须是非负整数: $CARD" >&2
    exit 2
fi

if ! arecord -l 2>/dev/null | grep -Eq "^card ${CARD}: .*rockchip.*nau8822"; then
    echo "[ERROR] card ${CARD} 不是可见的 Rockchip NAU8822 采集设备" >&2
    exit 1
fi

echo "正在设置声卡 ${CARD} 的麦克风增益..."

# 设置 ADC 到最大 (255)
echo "设置 ADC 到 100%..."
amixer -c "$CARD" set "ADC" 255

# 设置 PGA 到实际硬件上限 63；传入 255 只会被 ALSA 钳制，容易误导日志。
echo "设置 PGA 到 100%..."
amixer -c "$CARD" set "PGA" 63

# 查看当前状态
echo ""
echo "当前麦克风增益配置："
adc_state="$(amixer -c "$CARD" get "ADC")"
pga_state="$(amixer -c "$CARD" get "PGA")"
printf '%s\n' "$adc_state"
printf '%s\n' "$pga_state"

if [[ "$adc_state" != *"255 [100%]"* || "$pga_state" != *"63 [100%]"* ]]; then
    echo "[ERROR] ADC/PGA 回读未达到请求值" >&2
    exit 1
fi

echo ""
echo "麦克风增益设置完成！"

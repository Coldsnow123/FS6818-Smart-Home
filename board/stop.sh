#!/bin/sh
# =============================================================
# stop.sh — 停止所有智能家居服务
# =============================================================
echo "正在停止智能家居系统..."

killall wake_engine 2>/dev/null && echo "[OK] wake_engine 已停止"
killall ctrl_dev 2>/dev/null    && echo "[OK] ctrl_dev 已停止"
killall wake_loop.sh 2>/dev/null && echo "[OK] wake_loop.sh 已停止"

# 关闭所有设备
for i in 1 2 3 4 5 6 7 8; do
    echo 1 > "/sys/class/leds/led${i}/brightness" 2>/dev/null
done
echo "0,0" > /sys/devices/platform/pwm/pwm.2 2>/dev/null

echo "系统已停止"

#!/bin/sh
# start_all.sh — 智能家居全局启动
# ==============================================
# 功能: 一键启动语音控制 + QT GUI
# 电脑上需手动启动: hand_gesture.py + DeepSeek agent.py
#
# 用法: /app/start_all.sh

echo "========================================"
echo "  智能家居系统 — 全局启动"
echo "========================================"

# ===== 1. 启动语音+设备控制 =====
echo "[1/2] 启动语音控制..."
cd /app
./stop.sh 2>/dev/null
sleep 1

# 启动 wake_engine（前台录音）和 ctrl_dev（后台设备控制）
./wake_engine &
WAKED_PID=$!
sleep 2

./ctrl_dev &
CTRLD_PID=$!

echo "  wake_engine PID=$WAKED_PID"
echo "  ctrl_dev   PID=$CTRLD_PID"

sleep 1

# ===== 2. 启动 QT GUI =====
echo "[2/2] 启动 QT 智能家居 GUI..."
export LD_LIBRARY_PATH=/lib:/usr/lib
export QT_QPA_PLATFORM=linuxfb:rotation=0
export QT_QPA_PLATFORM_PLUGIN_PATH=/usr/lib/qt/plugins/platforms
export QT_QPA_FONTDIR=/usr/lib/fonts

./smart_home -platform linuxfb:rotation=0

# QT 退出后清理
echo "QT 已退出, 清理后台进程..."
kill $WAKED_PID $CTRLD_PID 2>/dev/null
./stop.sh 2>/dev/null
echo "系统已停止"

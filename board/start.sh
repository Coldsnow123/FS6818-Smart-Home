#!/bin/sh
# start.sh — 智能家居系统一键启动
# 用法: cd /app && sh start.sh
# 退出: Ctrl+C 或 sh stop.sh

APP="/app"
cd "$APP" || exit 1

echo "=========================================="
echo "  智能家居语音控制系统"
echo "=========================================="

# 网络
ping -c 1 -W 2 baidu.com >/dev/null 2>&1
if [ $? -ne 0 ]; then
    route add default gw 192.168.1.1 2>/dev/null
    echo "nameserver 114.114.114.114" > /etc/resolv.conf
fi

# 清理旧进程
killall wake_engine ctrl_dev 2>/dev/null
sleep 1

# Ctrl+C 时杀掉所有子进程
trap 'echo ""; echo "正在停止..."; killall wake_engine ctrl_dev 2>/dev/null; exit 0' INT TERM

# 后台启动 ctrl_dev
if [ -x "$APP/ctrl_dev" ]; then
    "$APP/ctrl_dev" &
    CTRL_PID=$!
    echo "[OK] ctrl_dev    PID=$CTRL_PID"
    sleep 1
fi

# 前台启动 wake_engine (Ctrl+C 可直接停掉它)
if [ -x "$APP/wake_engine" ]; then
    echo "[OK] wake_engine PID=$$"
    echo ""
    echo "  >>> 说 "小鲸" 唤醒 <<<"
    echo "  >>> Ctrl+C 退出 <<<"
    echo ""
    exec "$APP/wake_engine"
else
    echo "[WARN] wake_engine 未编译"
    # 保持前台运行
    while true; do sleep 10; done
fi

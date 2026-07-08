#!/bin/sh
# go.sh — 智能家居全模块一键启动 (板端)
# PC端需手动: 1) hand_gesture.py  2) VM: bash /home/linux/start_smart_home.sh

echo "========================================"
echo "  智能家居系统 v4 — 全模块启动"
echo "========================================"

# 配网络
route add default gw 192.168.1.1 2>/dev/null
echo "nameserver 114.114.114.114" > /etc/resolv.conf
echo "nameserver 8.8.8.8" >> /etc/resolv.conf

# 杀掉旧进程
killall ctrl_dev wake_engine smart_home 2>/dev/null
sleep 1

# 1. ctrl_dev (传感器+设备控制+指令分发)
if [ -x /app/ctrl_dev ]; then
    /app/ctrl_dev &
    echo "[OK] ctrl_dev"
else
    echo "[!!] ctrl_dev 未找到!"
fi

sleep 1

# 2. wake_engine (语音唤醒+ASR识别)
if [ -x /app/wake_engine ]; then
    /app/wake_engine &
    echo "[OK] wake_engine (唤醒词: 小鲸)"
else
    echo "[!!] wake_engine 未编译!"
fi

sleep 1

# 3. QT GUI (触摸+传感器显示+手势翻页)
if [ -x /app/smart_home ]; then
    /app/start_qt.sh &
    echo "[OK] smart_home QT GUI"
else
    echo "[!!] smart_home 未找到!"
fi

echo ""
echo "  板端模块全部启动中..."
echo "  说"小鲸"唤醒, 然后说指令"
echo ""
echo "  等待 PC 端启动:"
echo "    手势: python hand_gesture.py"
echo "    AI:   python3 agent.py &"
echo ""
echo "  串口可继续用, Ctrl+C 退出全部"
echo "========================================"

# 保持前台, Ctrl+C 退出全部
trap 'echo ""; echo "正在退出..."; killall ctrl_dev wake_engine smart_home 2>/dev/null; exit 0' INT TERM
while true; do sleep 10; done

#!/bin/bash
# start_smart_home.sh - VM端智能家居代理一键启动

# 配网
sudo route add default gw 192.168.1.1 2>/dev/null
sudo ip route del default via 192.168.1.10 2>/dev/null
echo "nameserver 114.114.114.114" | sudo tee /etc/resolv.conf > /dev/null
echo "nameserver 8.8.8.8" | sudo tee -a /etc/resolv.conf > /dev/null
echo "[net] 网络已配置"

# 杀旧进程
killall tts_proxy.py agent.py asr_proxy.py 2>/dev/null
sleep 1

# ASR代理
python3 /source/rootfs/app/asr_proxy.py &
echo "[OK] asr_proxy PID=$!"

# TTS代理
python3 /source/rootfs/app/tts_proxy.py &
echo "[OK] tts_proxy PID=$!"

# AI代理 (DeepSeek)
python3 /mnt/hgfs/share/agent.py &
echo "[OK] agent PID=$!"

echo ""
echo "VM代理全部启动"
echo "板子端: sh /app/go.sh"
echo "PC端:   python hand_gesture.py"

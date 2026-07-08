# 智能家居项目 — 常用命令速查

## 开发板 (PuTTY 串口)

### 网络
```bash
# 配网关和DNS (每次开机都要做)
route add default gw 192.168.1.1
echo "nameserver 114.114.114.114" > /etc/resolv.conf
echo "nameserver 8.8.8.8" >> /etc/resolv.conf

# 测试网络
ping baidu.com
```

### 进程管理
```bash
# 查看所有后台进程
ps aux | grep -E "wake_loop|ctrl_dev"

# 退出唤醒循环
killall wake_loop.sh

# 退出中央控制器
killall ctrl_dev

# 退出所有本项目进程
killall wake_loop.sh ctrl_dev

# 强制退出
killall -9 wake_loop.sh ctrl_dev
```

### 启动服务
```bash
cd /app

# 启动唤醒循环 (后台)
./wake_loop.sh &

# 查看唤醒状态
cat /app/wake_state.txt
```

### 语音识别
```bash
cd /app

# 单次识别测试
sh invok_asr.sh

# 看识别结果
cat /app/result.txt
```

### LED 控制
```bash
# 开灯 (低电平有效: 0=亮)
echo 0 > /sys/class/leds/led1/brightness

# 关灯 (1=灭)
echo 1 > /sys/class/leds/led1/brightness

# 全亮
for i in 1 2 3; do echo 0 > /sys/class/leds/led$i/brightness; done

# 全灭
for i in 1 2 3; do echo 1 > /sys/class/leds/led$i/brightness; done
```

### 蜂鸣器
```bash
# 响一声
echo "2500,50" > /sys/devices/platform/pwm/pwm.2 && sleep 0.3 && echo "0,0" > /sys/devices/platform/pwm/pwm.2

# 急促报警
echo "100,30" > /sys/devices/platform/pwm/pwm.2 && sleep 2 && echo "0,0" > /sys/devices/platform/pwm/pwm.2
```

### 传感器
```bash
# DHT11 温湿度
cat /dev/dht11 | od -x

# ADC (光照=通道1, 烟雾=通道7)
# /dev/adc 需要先用 ioctl 选通道, 建议写小程序调用
```

---

## 虚拟机 (Ubuntu 18)

### 同步文件到开发板
```bash
# 启动实时同步 (首次)
sudo nohup /usr/local/bin/sync_to_board.sh &

# 检查同步进程
ps aux | grep sync_to_board

# 重启同步
sudo killall sync_to_board.sh
sudo nohup /usr/local/bin/sync_to_board.sh &
```

### NFS 服务
```bash
# 重启NFS
sudo /etc/init.d/nfs-kernel-server restart

# 检查导出
showmount -e

# 查看共享文件
ls /source/rootfs/app/
```

### 交叉编译
```bash
# 检查交叉编译器
which arm-linux-gcc
arm-linux-gcc --version

# 手动编译
arm-linux-gcc -std=c99 -o xxx xxx.c -lasound -lpthread -lm

# 部署到NFS
cp xxx /source/rootfs/app/
```

### 网络 & IP
```bash
# 查看IP
ifconfig ens33

# 测试到开发板
ping 192.168.1.121

# 修改IP (改后需重启网络)
sudo nano /etc/network/interfaces
sudo /etc/init.d/networking restart
```

---

## Windows

### DeepSeek Agent
```bash
conda activate mediapipe_env
cd D:\桌面\qrsks\project\gesture

# 启动
python deepseek_agent.py

# 指定城市
python deepseek_agent.py --city 北京

# 测试对话
echo 今天天气 > D:\桌面\qrsks\project\share\user_query.txt
```

### 手势识别
```bash
conda activate mediapipe_env
cd D:\桌面\qrsks\project\gesture
python hand_gesture.py
# 张开手掌左右挥动 → 输出 swipe_left/swipe_right 到 gesture.txt
```

### 查看输出
```bash
# 看AI回复
type D:\桌面\qrsks\project\share\llm_response.txt

# 看手势状态
type D:\桌面\qrsks\project\share\gesture.txt
```

---

## 开发板 uboot (PuTTY 倒计时)

```bash
# 进入uboot: 倒计时按回车
# 查看环境变量
printenv

# 设置NFS启动
setenv serverip 192.168.1.143
setenv ipaddr 192.168.1.121
setenv bootargs root=/dev/nfs nfsroot=192.168.1.143:/source/rootfs console=ttySAC0,115200 init=/linuxrc ip=192.168.1.121:::::eth0:off
setenv bootcmd ext4load mmc 2:1 0x48000000 uImage\;bootm 0x48000000
saveenv

# 启动
boot
```

# 智能家居语音控制系统 — 完整项目现状 (更新: 2026-07-08)

## 硬件拓扑

```
路由器 192.168.1.1
  ├── PC (Windows, 192.168.1.100, DHCP)
  ├── 开发板 FS6818 (192.168.1.121, uboot静态)
  └── 虚拟机 Ubuntu18 (192.168.1.143, 桥接PC有线网卡)

FS6818 底板
  ├── J14/J16 ─── 排线 ─── M4底板 ─── Arduino传感器板 + Arduino电机板
  ├── LED1~3 (底板直连, sysfs)
  ├── 蜂鸣器 (PWM pwm.2)
  └── 声卡 WM8960 (ALSA)
```

- 开发板: NFS 启动，根文件系统 = 虚拟机 `/source/rootfs/`
- VM DNS: `nameserver 114.114.114.114` (每次开机需重配)
- VM 默认网关: `route add default gw 192.168.1.1` (已修复 /etc/network/interfaces 中错误网关)
- 板端 DNS 不工作, 用 `/etc/hosts` 硬编码 Baidu API IP 绕过

## 文件同步

Windows 编辑 `D:\桌面\qrsks\project\share\` → VMware共享到 `/mnt/hgfs/share/` → sync_to_board.sh 自动拷贝到 `/source/rootfs/app/`(NFS) → 开发板 `/app/`

## VM SSH

```
ssh linux@192.168.1.143
密码: 1
```

VM 开机自动启动脚本: `/home/linux/start_smart_home.sh` (已设 crontab @reboot)

## 编译器

**全部 SDK 交叉编译**:

```bash
export CC=~/arm-buildroot-linux-gnueabihf_sdk-buildroot/bin/arm-buildroot-linux-gnueabihf-gcc
$CC -std=gnu99 -o /source/rootfs/app/xxx /mnt/hgfs/share/xxx.c -lasound -lpthread -lm
```

**QT 编译**: 在 VM 上 `cd /mnt/hgfs/share/build-smart_home-fs6818-Debug && make -j4`

**asrmain/recording 是旧 ARM 二进制** (ld-linux.so.3)，需要用 wrapper 脚本设置特殊 LD_LIBRARY_PATH。不能直接用 SDK 编译。

## API Key

- 百度ASR/TTS: Key=YOUR_BAIDU_API_KEY Secret=YOUR_BAIDU_SECRET_KEY
- DeepSeek: YOUR_DEEPSEEK_API_KEY

---

## 已验证外设

| 外设 | 设备路径 | ioctl/操作 | 状态 |
|------|---------|-----------|------|
| LED1~3 | `/sys/class/leds/led{1,2,3}/brightness` | 0=亮, 1=灭 | ✅ |
| 蜂鸣器 | `/sys/devices/platform/pwm/pwm.2` | `echo "freq,duty"` | ✅ |
| 直流电机(风扇) | GPIO94 sysfs | 1=ON, 0=OFF | ✅ (GPIO sysfs方式, /dev/dc_motor不工作) |
| 舵机 | `/dev/servo` | `MY_IO('S',0~4)` | ✅ (与LCD背光PWM冲突, 操作时屏幕微闪) |
| 继电器 | `/dev/relay` | `MY_IO('R',0)`=ON/`('R',1)`=OFF | ⚠️ GPIOC30与风扇冲突, QT中已禁用 |
| 光电开关 | `/dev/light_E` | `read 1字节` | ✅ |
| ADC(烟雾ch5) | `/dev/adc` | `_IO('A',0)`选通道 | ✅ |
| ADC(光强ch6) | `/dev/adc` | 同上 | ✅ |
| ADC(酒精ch7) | `/dev/adc` | 同上 | ✅ |
| 温度 | — | 模拟值(23.0~24.9°C随机跳变) | 🔧 假数据 |
| 步进电机 | — | — | ❌ 放弃 |
| DHT11 | — | — | ❌ 放弃 |
| 红外人体 | — | — | ❌ 放弃 |
| DS18B20 | — | — | ❌ 放弃 |

## GPIO 冲突表

```
GPIOC30 — 直流D13 / 步进D8 / 继电器D16   (三选一, 当前D13=ON用风扇, 继电器不可用)
GPIOC6  — 直流D12 / 步进D9                (二选一, 当前D12=ON用风扇)
GPIOC7  — 舵机D6  / 步进D10               (二选一, 当前D6=ON用舵机)
GPIOC29 — 蜂鸣器D15/ 步进D11              (二选一, 当前D15=ON用蜂鸣器)
GPIOC1  — 光电D14 / 红外D2                (二选一, 当前D14=ON用光电)
```

## 拨码开关配置

电机板: **D6=ON, D12=ON, D13=ON**, D8/D9/D10/D11=OFF
传感器板: **D14=ON, D15=ON**, D2=OFF, D16=OFF

## AD拨码

| AD拨码 | 传感器 | ADC通道 | 典型值 |
|--------|--------|---------|--------|
| AD1=ON | 酒精 MQ-3 | ch7 | 洁净~1500, 有酒精>2500 |
| AD2=ON | 光强 GL5506 | ch6 | 暗>2800, 亮<2400 |
| AD3=ON | 火焰 | ch6(共享) | — |
| AD4=ON | 烟雾 MQ-5 | ch5 | 洁净<100, 有烟>400 |

---

## 系统架构

```
┌── 开发板 ───────────────────────────────────────────┐
│                                                     │
│  wake_engine ──ALSA──> rec.wav ──> asrmain ──> 百度ASR  │
│       │                                         │    │
│       └── 写 result.txt                          │    │
│                  │                               │    │
│               ctrl_dev                           │    │
│              /    │    \                         │    │
│       匹配指令  LLM回复  传感器                   │    │
│       控制硬件   │       │                        │    │
│                 ▼       ▼                        │    │
│     user_query.txt  sensor_data.txt              │    │
│          │              │                        │    │
│  tts.sh ◄┘              ▼                        │    │
│    │               QT smart_home                  │    │
│  aplay ◄── tts_out.wav                           │    │
│                                                     │
│  QT 功能: 触摸控制/传感器显示/手势翻页/主题切换/语音日志   │
└──────────────────────┬──────────────────────────────┘
                       │ NFS
┌── VM ────────────────▼──────────────────────────────┐
│  tts_proxy.py  ◄── tts_text.txt → 百度TTS → tts_out.wav │
│  asr_proxy.py  ◄── rec.wav → 百度ASR → result.txt  │
│  agent.py      ◄── user_query.txt → DeepSeek → llm_response.txt │
│                                                     │
│  一键启动: bash /home/linux/start_smart_home.sh      │
└─────────────────────────────────────────────────────┘

┌── Windows PC ───────────────────────────────────────┐
│  hand_gesture.py ──MediaPipe──> gesture.txt          │
└─────────────────────────────────────────────────────┘
```

---

## 启动命令

**VM (先启动)**:
```bash
bash /home/linux/start_smart_home.sh
```

**板子**:
```bash
sh /app/go.sh
```

**PC**:
```bash
conda activate mediapipe_env
cd D:\桌面\qrsks\project\gesture
python hand_gesture.py
```

## 关键文件

| 文件 | 位置 | 说明 |
|------|------|------|
| go.sh | `/app/go.sh` | 板端一键启动(ctrl_dev+wake_engine+QT) |
| start_smart_home.sh | `/home/linux/start_smart_home.sh` | VM一键启动(asr+tts+agent代理) |
| tts_proxy.py | `/source/rootfs/app/tts_proxy.py` | VM TTS代理 |
| asr_proxy.py | `/source/rootfs/app/asr_proxy.py` | VM ASR代理 |
| ctrl_dev | `/app/ctrl_dev` | 设备控制+传感器采集 |
| wake_engine | `/app/wake_engine` | 语音唤醒引擎(VAD调整过) |
| asrmain | `/app/asrmain` | 旧二进制wrapper(需要特殊LD_LIBRARY_PATH) |
| recording | `/app/recording` | 旧二进制wrapper |
| smart_home | `/app/smart_home` | QT GUI |
| /etc/hosts | `/etc/hosts` | 含百度API IP硬编码(绕过DNS) |

## 库版本冲突 (重要!)

板子 rootfs 有两套 libc:
- **新 SDK**: `/usr/lib/`, ld-linux-armhf.so.3 (ctrl_dev/wake_engine/smart_home 用这个)
- **旧 arm-linux**: `/lib/`, `/opt/alsa/lib/`, `/baidu/curl-7.68.0/libcurl/lib/`, ld-linux.so.3 (asrmain/recording 用这个)

asrmain 和 recording 是旧 ARM 二进制，**已经用 wrapper 脚本替换**，脚本里设了 `LD_LIBRARY_PATH=/baidu/curl-7.68.0/libcurl/lib:/opt/alsa/lib:/lib:/usr/lib` 指向旧库。
真实二进制在 `/app/asrmain.real` 和 `/app/recording.real`。
**不要用 SDK 编译器重新编译 asrmain/recording**，源码不完整。

---

## QT APP 已实现功能

- Page 0: 传感器+设备状态总览, ☀/🌙 主题切换按钮
- Page 1: LED1~3 独立开关 + 全开/全关
- Page 2: 风扇(GPIO94) + 蜂鸣器 + 舵机滑块(防抖150ms) + ±10°步进按钮, 继电器(禁用+GPIO冲突说明)
- Page 3: 传感器LCD面板(温度显示小数)
- Page 4: 语音/AI日志
- 手势文件监控翻页
- 暗色/亮色主题一键切换
- 启动时自动关所有LED
- 按钮最小48px高度(触屏优化)

## QT 已知问题

1. 触屏灵敏度不够好(GTX触摸驱动本身限制)
2. 舵机操作时LCD背光微闪(PWM定时器共享, 硬件限制无法修复)
3. 传感器标签的动画效果不明显

---

## 已修复的关键 Bug

1. **QT传感器数据不显示**: ctrl_dev的write_file()缺少O_CREAT → 文件创建失败 → 修复为 O_WRONLY|O_CREAT|O_TRUNC
2. **风扇不转**: /dev/dc_motor驱动不工作 → 改用GPIO94 sysfs直接控制GPIOC30
3. **舵机GPIO冲突**: 反复开关fd导致EBUSY → 改为持久fd, 加防抖定时器
4. **TTS无声**: 缺aplay+curl+SSL库+ALSA配置 → 改为VM代理模式, 板子只管aplay播放
5. **ASR API调用失败**: libcurl/libasound版本冲突 → 旧二进制用wrapper脚本隔离库路径

---

## 待完成

1. **ASR唤醒测试** — recording+asrmain已恢复, VAD阈值已调低, hosts已配, 需要实际测试唤醒词"小鲸"
2. **DeepSeek AI对话** — agent.py已写好, 未端到端测试(需VM agent.py + 板子wake_engine联动)
3. **手势识别联调** — hand_gesture.py需在Windows启动, 确认翻页功能
4. **SSH/远程登录** — dropbear已编译但init循环问题未彻底解决, telnetd未配通
5. **整系统联调** — 语音唤醒→指令识别→设备控制→TTS反馈→QT显示 全链路测试
6. **触屏灵敏度** — GTX触摸驱动限制, 可尝试调整Qt的QPA参数
7. **光强传感器阈值** — LM393比较器, 室内光变化不灵敏

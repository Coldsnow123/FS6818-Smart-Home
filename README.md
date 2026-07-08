# FS6818 Smart Home — 智能家居语音控制系统

基于 **FS6818 (S5P6818 Cortex-A53)** 开发板的智能家居系统，支持语音唤醒、百度AI语音识别/合成、DeepSeek大模型对话、手势翻页、触摸屏控制、多传感器数据采集。

[![Platform](https://img.shields.io/badge/Platform-FS6818%20ARM-blue)]()
[![QT](https://img.shields.io/badge/QT-5-green)]()
[![Python](https://img.shields.io/badge/Python-3.6%2B-yellow)]()

---

## 功能特性

### 语音交互
- 🎤 **语音唤醒** — 唤醒词"小鲸"，支持多音字容错
- 🗣️ **百度ASR** — 普通话语音识别，识别结果控制设备
- 🔊 **百度TTS** — 文字转语音播报反馈
- 🤖 **DeepSeek AI** — 自然语言对话、天气查询、智能家居建议

### 设备控制
- 💡 **LED灯光** — 3路独立LED + 全开/全关
- 🌀 **直流风扇** — GPIO控制
- 🔧 **舵机** — 角度控制(模拟窗帘)
- 📢 **蜂鸣器** — PWM报警音
- ⚡ **继电器** — 强电设备控制

### 传感器采集
- 🌡️ **温度** — 模拟传感器数据
- 💨 **烟雾** — MQ-5 传感器 (ADC)
- 💡 **光强** — GL5506 光敏电阻 (ADC + LM393)
- 🍺 **酒精** — MQ-3 传感器 (ADC)
- 📷 **光电开关** — 遮挡检测

### QT 图形界面
- 📊 **传感器仪表盘** — LCD数字面板 + 实时曲线
- 🎮 **触摸控制** — 7寸电容触摸屏
- 🎨 **明暗主题** — 一键切换
- 👆 **手势翻页** — MediaPipe 手掌挥动切换页面
- 📝 **语音日志** — 实时显示指令和AI回复
- 🎬 **动画效果** — 传感器数值变化颜色脉冲

---

## 系统架构

```
┌─ FS6818 开发板 ──────────────────────────────────────┐
│                                                      │
│  wake_engine ──ALSA──> rec.wav ──> asrmain ──> 百度ASR │
│       │                                              │
│       └──> result.txt ──> ctrl_dev                   │
│                              │                       │
│              ┌───────────────┼───────────────┐        │
│              ▼               ▼               ▼        │
│         匹配指令控制    未知→DeepSeek    sensor_data   │
│         硬件设备        ←llm_response      │          │
│              │               │               ▼        │
│              ▼               ▼          QT GUI        │
│          tts.sh          TTS播报     触摸/显示/手势    │
└──────────────┬────────────────┬──────────────────────┘
               │ NFS            │ NFS
┌─ Ubuntu VM ──▼────────────────▼──────────────────────┐
│  tts_proxy.py  百度TTS API → tts_out.wav             │
│  asr_proxy.py  百度ASR API → result.txt              │
│  agent.py      DeepSeek    → llm_response.txt        │
└──────────────────────────────────────────────────────┘

┌─ Windows PC ─────────────────────────────────────────┐
│  hand_gesture.py  MediaPipe → gesture.txt             │
└──────────────────────────────────────────────────────┘
```

---

## 目录结构

```
FS6818-Smart-Home/
├── README.md                    # 本文件
├── .gitignore
├── docs/                        # 文档
│   ├── PROJECT_STATE.md         # 完整项目状态
│   ├── ARCHITECTURE.md          # 架构设计
│   ├── PINOUT.md                # 引脚映射
│   └── COMMANDS.md              # 命令速查
├── board/                       # 板端代码
│   ├── ctrl_dev.c               # 中央控制器 (设备+传感器+指令分发)
│   ├── wake_engine.c            # 语音唤醒引擎 (ALSA录音+VAD+ASR)
│   ├── hwtest.c                 # 硬件外设测试
│   ├── sensmon.c                # 传感器连续监控
│   ├── adc_correct.c            # ADC交互测试
│   ├── iotest.c                 # IO引脚扫描
│   ├── go.sh                    # 一键启动 (ctrl_dev+wake_engine+QT)
│   ├── start_qt.sh              # QT启动脚本
│   ├── start.sh                 # 语音系统启动
│   ├── stop.sh                  # 停止所有进程
│   ├── invok_asr.sh             # 单次ASR测试
│   └── tts.sh                   # TTS播放 (配合VM代理)
├── qt_smart_home/               # QT GUI
│   ├── smart_home.pro           # QT工程文件
│   ├── main.cpp                 # 入口
│   ├── mainwindow.h             # 主窗口声明
│   ├── mainwindow.cpp           # 主窗口实现 (UI+硬件+手势+传感器)
│   └── resources.qrc            # 资源文件
├── vm_agent/                    # VM端代理
│   ├── agent.py                 # DeepSeek AI代理
│   ├── tts_proxy.py             # TTS代理 (VM调百度API)
│   ├── asr_proxy.py             # ASR代理 (VM调百度API)
│   ├── start_smart_home.sh      # VM一键启动
│   └── sync_to_board.sh         # 文件自动同步
└── pc_gesture/                  # PC端手势识别
    └── hand_gesture.py           # MediaPipe手掌挥动检测
```

---

## 快速开始

### 前置条件

- FS6818 开发板 (NFS启动, 根文件系统在VM的 `/source/rootfs/`)
- Ubuntu 18.04 虚拟机 (IP: 192.168.1.143)
- Windows PC (摄像头, 手势识别)
- 三者在同一局域网

### 1. 配置 API 密钥

编辑以下文件，替换 `YOUR_*_KEY` 为实际密钥:

```bash
# vm_agent/agent.py         → DeepSeek API Key
# vm_agent/tts_proxy.py     → 百度 API Key + Secret Key
# vm_agent/asr_proxy.py     → 百度 API Key + Secret Key
# board/tts.sh              → 百度 API Key + Secret Key
```

百度API密钥获取: https://ai.baidu.com/ → 创建应用 → 领取语音识别/合成
DeepSeek密钥获取: https://platform.deepseek.com/

### 2. 编译板端程序

```bash
# 在VM上, 使用SDK交叉编译器
export CC=~/arm-buildroot-linux-gnueabihf_sdk-buildroot/bin/arm-buildroot-linux-gnueabihf-gcc

# 编译各模块
$CC -std=gnu99 -o /source/rootfs/app/ctrl_dev    board/ctrl_dev.c -lasound -lpthread -lm
$CC -std=gnu99 -o /source/rootfs/app/wake_engine board/wake_engine.c -lasound -lm
$CC -std=gnu99 -o /source/rootfs/app/hwtest      board/hwtest.c
$CC -std=gnu99 -o /source/rootfs/app/sensmon     board/sensmon.c

# 编译QT (在 build-smart_home-fs6818-Debug 目录)
make -j4
cp smart_home /source/rootfs/app/
```

### 3. 部署脚本到板子

```bash
cp board/go.sh board/start_qt.sh board/tts.sh board/invok_asr.sh /source/rootfs/app/
cp vm_agent/*.py /source/rootfs/app/
```

### 4. 启动系统

**VM (先启动):**
```bash
bash vm_agent/start_smart_home.sh
```

**板子:**
```bash
sh /app/go.sh
```

**PC (手势):**
```bash
conda activate mediapipe_env
python pc_gesture/hand_gesture.py
```

---

## 硬件连接

### GPIO 引脚映射

| 外设 | GPIO | 设备路径 | 控制方式 |
|------|------|---------|---------|
| LED1~3 | — | `/sys/class/leds/ledN/brightness` | 0=亮, 1=灭 |
| 蜂鸣器 | GPIOC29 | PWM pwm.2 | echo "freq,duty" |
| 风扇 | GPIOC30 | GPIO94 sysfs | 1=ON, 0=OFF |
| 舵机 | GPIOC7 | `/dev/servo` | ioctl S0~S4 |
| 继电器 | GPIOC30 | `/dev/relay` | ⚠️ 与风扇共享GPIO |
| 光电开关 | GPIOC1 | `/dev/light_E` | read 1字节 |
| ADC(烟雾) | ch5 | `/dev/adc` | ioctl选通道 |
| ADC(光强) | ch6 | `/dev/adc` | ioctl选通道 |
| ADC(酒精) | ch7 | `/dev/adc` | ioctl选通道 |

### GPIO 冲突

```
GPIOC30 — 风扇(D13) / 步进(D8) / 继电器(D16) — 当前: 风扇
GPIOC6  — 风扇(D12) / 步进(D9)               — 当前: 风扇
GPIOC7  — 舵机(D6)  / 步进(D10)              — 当前: 舵机
GPIOC29 — 蜂鸣器(D15)/ 步进(D11)             — 当前: 蜂鸣器
```

### DIP拨码开关

- 电机板: D6=ON, D12=ON, D13=ON
- 传感器板: D14=ON, D15=ON, D2=OFF, D16=OFF

---

## 语音交互

### 唤醒词
说"**小鲸**"唤醒，支持容错："小经/小京/小金/小晶/晓鲸/..."

### 支持指令
| 类别 | 指令示例 |
|------|---------|
| 灯光 | 开红灯、关蓝灯、开所有灯、关所有灯 |
| 风扇 | 开风扇、关风扇 |
| 场景 | 回家模式、离家模式、睡眠模式 |
| 报警 | 报警、紧急、求救 |
| 窗帘 | 开窗帘、关窗帘 |

### 未知指令
未匹配的语音指令自动转发给 DeepSeek AI，AI 回复通过 TTS 语音播报。

---

## 文档

- [完整项目状态](docs/PROJECT_STATE.md)
- [系统架构](docs/ARCHITECTURE.md)
- [引脚映射](docs/PINOUT.md)
- [命令速查](docs/COMMANDS.md)

---

## 依赖

### 开发板
- Linux kernel (NFS rootfs)
- ALSA (WM8960 audio codec)
- QT 5 (linuxfb platform)
- Goodix GT911 touch driver
- 百度语音 SDK (asrmain, recording 预编译二进制)

### 虚拟机 (Ubuntu 18.04)
- Python 3.6+ (requests)
- ARM交叉编译工具链 (arm-buildroot-linux-gnueabihf-gcc)
- NFS server

### Windows PC
- Python 3 (mediapipe, opencv-python, numpy)
- 摄像头

---

## 已知问题

1. 板端DNS不工作，需 `/etc/hosts` 硬编码百度API IP
2. 舵机操作时LCD背光微闪 (PWM定时器共享)
3. asrmain/recording 是旧ARM二进制，需wrapper脚本隔离库路径
4. 触屏灵敏度受GTX驱动限制
5. 温度传感器未定位，使用模拟数据

---

## License

MIT License

# 智能家居语音控制系统 — 架构文档

## 数据流全景

```
                          ┌─────────────────────────────┐
                          │       FS6818 开发板           │
                          │                             │
 麦克风 ──ALSA──> wake_engine ──rec.wav──> asrmain ──HTTP──> 百度ASR API
                    │                                     │
                    │ 写 result.txt (识别文字)             │
                    ▼                                     │
              ctrl_dev ◄──── 轮询 result.txt              │
                 │  │                                      │
                 │  ├── 轮询 device_cmd.txt ◄── DeepSeek Agent (Windows)
                 │  ├── 轮询 gesture.txt   ◄── hand_gesture.py (Windows)
                 │  ├── 轮询 DHT11 / ADC / 红外 (传感器)   │
                 │  └── 写 sensor_data.txt (供 QT 读取)    │
                 │                                         │
                 ├── LED (sysfs)                           │
                 ├── 蜂鸣器 (sysfs)                       │
                 ├── 风扇 (ioctl)                          │
                 ├── 舵机 (ioctl, 窗帘)                    │
                 ├── 继电器 (ioctl)                        │
                 └── tts.sh ──HTTP──> 百度TTS API ──> 语音播报
                          └─────────────────────────────┘

                          ┌─────────────────────────────┐
                          │       Windows PC             │
                          │                             │
 摄像头 ──> hand_gesture.py ──> gesture.txt ──────────────┘
                          │
              deepseek_agent.py ◄── user_query.txt
                          │
                          ├──> llm_response.txt
                          └──> device_cmd.txt ────────────┘
                          └─────────────────────────────┘
```

## 核心Bug根因分析

### 问题: wake_loop.sh 循环录音出空

**原流程** (`wake_loop.sh`):
```bash
while true; do
    sh invok_asr.sh   # → ./recording → ./asrmain
    cat result.txt
    ...
done
```

**根因**: `recording` 工具每次调用:
1. `snd_pcm_open("default", CAPTURE)` — 打开 ALSA 采集
2. 录制 3 秒 → 写 `rec.wav`
3. `snd_pcm_drain()` + `snd_pcm_close()` — 关闭

FS6818 的 ALSA 驱动 (针对内置 Audio Codec) 在 `snd_pcm_close()` 后 **DMA 缓冲区释放有延迟**。shell 循环的下一次迭代可能在 100ms 内就再次 `snd_pcm_open()`，此时 DMA 缓冲区仍处于释放中的不一致状态，导致 `snd_pcm_readi()` 读到全零数据 (静音)。

**修复** (`wake_engine.c`):
- 启动时 `snd_pcm_open()` **一次**
- 每次录音前仅调用 `snd_pcm_prepare()` (重置设备状态，不经过硬件重初始化)
- 进程退出时才 `snd_pcm_close()`
- 彻底消除了 close/reopen 竞态窗口

## 组件清单

| 文件 | 类型 | 运行位置 | 职责 |
|------|------|---------|------|
| `wake_engine.c` | C 编译 | 开发板 | 语音唤醒引擎 (ALSA→WAV→ASR) |
| `ctrl_dev.c` | C 编译 | 开发板 | 中央控制器 (指令执行+传感器联动) |
| `asrmain` | ARM 二进制 | 开发板 | 百度 ASR HTTP 调用 (读取 rec.wav) |
| `recording` | ARM 二进制 | 开发板 | ALSA 录音工具 (仅测试用) |
| `tts.sh` | Shell | 开发板 | 百度 TTS 语音合成 |
| `invok_asr.sh` | Shell | 开发板 | 单次 ASR 测试 |
| `start.sh` | Shell | 开发板 | 一键启动 |
| `stop.sh` | Shell | 开发板 | 一键停止 |
| `test.sh` | Shell | 开发板 | 功能验证 |
| `deepseek_agent.py` | Python | Windows | DeepSeek AI 对话 |
| `hand_gesture.py` | Python | Windows | 手势识别 (摄像头) |
| `sync_to_board.sh` | Shell | 虚拟机 | 文件同步 |

## 编译部署

### 在虚拟机中编译

```bash
# wake_engine (语音唤醒引擎)
arm-linux-gcc -std=c99 -o wake_engine /mnt/hgfs/share/wake_engine.c -lasound -lm
cp wake_engine /source/rootfs/app/

# ctrl_dev (中央控制器)  
arm-linux-gcc -std=c99 -o ctrl_dev /mnt/hgfs/share/ctrl_dev.c -lasound -lpthread -lm
cp ctrl_dev /source/rootfs/app/

# 验证
file /source/rootfs/app/wake_engine
file /source/rootfs/app/ctrl_dev
# 均应输出: ELF 32-bit LSB executable, ARM, ...
```

### 在开发板启动

```bash
cd /app
sh start.sh
# 唤醒词: 小鲸
# 查看状态: cat /app/wake_state.txt
```

## 支持的命令

### 语音指令 (多语言)

| 类别 | 普通话 | 粤语 | English |
|------|--------|------|---------|
| 开灯 | 开灯/打开红灯 | 開燈 | turn on light |
| 关灯 | 关灯/关闭红灯 | 關燈 | turn off light |
| 风扇 | 开风扇/关风扇 | 開風扇 | fan on/off |
| 回家 | 回家模式/我回来了 | 返屋企 | home mode |
| 离家 | 离家模式/出门 | 出門口 | leave mode |
| 睡眠 | 睡眠模式/睡觉 | 瞓覺 | sleep mode |
| 报警 | 报警/紧急 | 報警 | alarm |
| 窗帘 | 开窗帘/关窗帘 | 開窗簾 | curtain open/close |

### 传感器自动联动

| 条件 | 动作 |
|------|------|
| 温度 > 30°C | 自动开风扇 + TTS播报 |
| 光照 < 20% | 自动开灯 + TTS播报 |
| 烟雾/燃气超标 | LED全亮 + 蜂鸣器报警 + TTS火灾预警 |

### 场景模式

| 场景 | LED | 风扇 | 蜂鸣器 | 舵机 | TTS |
|------|-----|------|--------|------|-----|
| 回家模式 | 全亮 | 开 | 欢迎音 | 窗帘开 | "欢迎回家" |
| 离家模式 | 全灭 | 关 | 关 | 窗帘关 | "注意安全" |
| 睡眠模式 | 仅夜灯 | 关 | 关 | - | "晚安" |
| 警报 | 全闪 | - | 急促 | - | "火灾预警" |

## 文件同步机制

```
Windows (D:\桌面\qrsks\project\share\)
    │  VMware 共享文件夹
    ▼
虚拟机 (/mnt/hgfs/share/)
    │  sync_to_board.sh (1秒轮询)
    ▼
虚拟机 (/source/rootfs/app/)  ← NFS 导出
    │  NFS 挂载
    ▼
开发板 (/app/)
```

编辑 Windows 上的代码 → 1-2 秒内自动同步到开发板。

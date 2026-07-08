# smart_home — 智能家居 QT GUI 应用

## 文件说明

| 文件 | 说明 |
|------|------|
| `smart_home.pro` | QT 工程文件 |
| `main.cpp` | 应用入口 |
| `mainwindow.h` | 主窗口头文件 (类声明) |
| `mainwindow.cpp` | 主窗口实现 (UI构建+硬件控制+传感器+手势) |
| `resources.qrc` | QT 资源文件 |
| `smart_home.desktop` | 桌面图标配置 |
| `build.sh` | 编译脚本 (命令行) |

## 功能

### 手势翻页
- 监控 `/app/gesture.txt` (hand_gesture.py 写入)
- `swipe_left` → 左翻页, `swipe_right` → 右翻页
- 无需触摸屏即可切换 Tab

### 传感器仪表盘
- 读取 `/app/sensor_data.txt` (ctrl_dev 写入)
- 温度 / 湿度 数字显示
- ADC 三通道 (烟雾ch5/光强ch6/酒精ch7) 直接 ioctl 读取
- LCD 数字面板 + 首页状态栏

### 设备控制
- LED1~3 独立开关 + 全开/全关
- 风扇 (直流电机 ioctl)
- 继电器 (ioctl)
- 蜂鸣器 (PWM sysfs)
- 舵机角度滑块 (窗帘控制)

### 语音/AI 日志
- 轮询 `/app/result.txt` (语音识别结果)
- 轮询 `/app/llm_response.txt` (DeepSeek AI 回复)
- 彩色日志实时显示

## 编译方式

### 方式1: QtCreator (推荐)
1. 打开 QtCreator → Open Project → 选 smart_home.pro
2. 配置 Kits 为 6818 交叉编译工具链
3. 点击 Build

### 方式2: 命令行
```bash
cd /mnt/hgfs/share/smart_home
chmod +x build.sh
./build.sh
```

## 部署

### NFS 方式 (推荐)
编译产物直接输出到 /source/rootfs/app/，开发板直接运行:
```bash
cd /app && ./smart_home -platform linuxfb:rotation=0
```

### 桌面图标
```bash
cp smart_home.desktop /usr/share/applications/desktopsystem/desktopservice/
cp smart_home /usr/share/applications/desktopsystem/
# 重启开发板后桌面出现图标
```

## 与现有系统协作

```
                      ┌──────────────┐
                      │  QT GUI      │
                      │  smart_home  │
                      └──┬──┬──┬──┬─┘
                         │  │  │  │
        ┌────────────────┘  │  │  └──────────────┐
        v                   v  v                  v
  gesture.txt        sensor_data.txt    result.txt / llm_response.txt
  (hand_gesture.py)  (ctrl_dev 写入)    (wake_engine/asrmain/agent.py)
```

QT GUI 与 ctrl_dev **并行运行**:
- ctrl_dev 负责: 语音关键词匹配 → 设备控制 + 传感器采集 → sensor_data.txt
- QT GUI 负责: 可视化展示 + 触摸/手势操作 + 日志查看

两者不冲突 — QT 直接操作 ioctl/sysfs 控制硬件，
ctrl_dev 也操作同一套硬件接口。

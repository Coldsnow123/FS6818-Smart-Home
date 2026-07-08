#!/bin/sh
# =============================================================
# invok_asr.sh — 单次录音+百度语音识别
# =============================================================
# 用法: sh invok_asr.sh [录音秒数]
# 默认录音 3 秒, 可指定: sh invok_asr.sh 4
#
# 流程:
#   1. recording 录音到 rec.wav (硬件编码, 16kHz/mono/16bit)
#   2. asrmain  读取 rec.wav → 百度ASR API → result.txt
#   3. 输出识别结果到 stdout
#
# 注意:
#   - 必须在 /app 目录下运行 (asrmain 硬编码读 ./rec.wav)
#   - 如果单次 manual 跑正常但循环跑出空, 是因为 recording
#     每次 close/reopen ALSA 导致驱动 DMA 未释放。
#     循环场景请用 wake_engine (C版本, ALSA句柄复用)。
# =============================================================

RECORD_SECS=${1:-3}
APP_DIR="/app"

cd "$APP_DIR" || exit 1

# 清理旧文件
rm -f rec.wav result.txt

# Step 1: 录音
echo "[REC] 录音 ${RECORD_SECS}s ..."
"$APP_DIR/recording"

# recording 硬编码输出 rec.wav, 检查是否生成
if [ ! -f "rec.wav" ]; then
    echo "[ERROR] rec.wav 未生成"
    exit 1
fi

# 检查文件大小 (至少 1KB, 正常3秒≈96KB)
SIZE=$(stat -c %s rec.wav 2>/dev/null || echo 0)
if [ "$SIZE" -lt 1000 ]; then
    echo "[ERROR] rec.wav 异常 (${SIZE} bytes), 可能录音为空"
    exit 1
fi

# Step 2: 百度 ASR
echo "[ASR] 调用百度语音识别..."
./asrmain

# asrmain 硬编码输出 result.txt
if [ ! -f "result.txt" ]; then
    echo "[ERROR] result.txt 未生成"
    exit 1
fi

# Step 3: 输出结果
RESULT=$(cat result.txt 2>/dev/null)
echo "[RESULT] $RESULT"

# 清理临时 WAV
rm -f rec.wav

echo "$RESULT"

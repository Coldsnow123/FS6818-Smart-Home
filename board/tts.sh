#!/bin/sh
# tts.sh — 百度语音合成 (兼容 busybox)
# 用法: sh tts.sh "要合成的文字"
# 播放: aplay /tmp/tts_out.wav
# API凭据与 asrmain 共用

API_KEY="YOUR_BAIDU_API_KEY"
SECRET_KEY="YOUR_BAIDU_SECRET_KEY"
TEXT="$1"
OUT="/tmp/tts_out.wav"

[ -z "$TEXT" ] && exit 1

# URL-encode
ENC=$(echo "$TEXT" | sed 's/ /%20/g;s/!/%21/g;s/"/%22/g;s/#/%23/g;s/&/%26/g')

# Step 1: Get token (兼容 busybox grep, 不用 -P)
RESP=$(curl -s "https://aip.baidubce.com/oauth/2.0/token?grant_type=client_credentials&client_id=$API_KEY&client_secret=$SECRET_KEY")
TOKEN=$(echo "$RESP" | sed 's/.*access_token":"//;s/".*//')

if [ -z "$TOKEN" ] || [ ${#TOKEN} -lt 10 ]; then
    echo "[TTS ERR] token fail: $RESP" >&2
    exit 1
fi

# Step 2: TTS
curl -s -o "$OUT" \
    "http://tsn.baidu.com/text2audio?tex=$ENC&tok=$TOKEN&cuid=fs6818&ctp=1&lan=zh&spd=5&pit=5&vol=8&per=0&aue=6"

SIZE=$(stat -c %s "$OUT" 2>/dev/null || echo 0)
if [ "$SIZE" -lt 100 ]; then
    echo "[TTS ERR] small output: $(cat $OUT 2>/dev/null)" >&2
    rm -f "$OUT"
    exit 1
fi

# Play
aplay -q "$OUT" 2>/dev/null
echo "[TTS] ok ${SIZE}B"

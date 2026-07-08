#!/usr/bin/env python3
"""tts_proxy.py - VM TTS代理: 板子写文本, VM调百度API, 板子aplay播放

原理: 板子无法直接调百度API(DNS/SSL问题), VM代劳。
板子写 /app/tts_text.txt → VM检测到 → 调百度TTS → 生成 tts_out.wav → 板子aplay播放
"""

import requests
import os
import time

# ==== 配置: 替换为你的百度API密钥 ====
API_KEY = "YOUR_BAIDU_API_KEY"
SECRET_KEY = "YOUR_BAIDU_SECRET_KEY"
# ======================================

TEXT_FILE = "/source/rootfs/app/tts_text.txt"
WAV_FILE  = "/source/rootfs/app/tts_out.wav"
DONE_FILE = "/source/rootfs/app/tts_done.txt"

last_text = ""

print("[tts_proxy] TTS代理启动, 监控", TEXT_FILE)
while True:
    try:
        text = ""
        if os.path.exists(TEXT_FILE):
            with open(TEXT_FILE) as f:
                text = f.read().strip()
        if text and text != last_text:
            last_text = text
            print(f"[TTS] {text[:60]}")

            # Step 1: 获取百度 access_token
            r = requests.get(
                "https://aip.baidubce.com/oauth/2.0/token",
                params={"grant_type": "client_credentials",
                        "client_id": API_KEY, "client_secret": SECRET_KEY},
                timeout=10)
            token = r.json().get("access_token", "")
            if not token:
                print(f"[TTS ERR] token: {r.text[:100]}")
                continue

            # Step 2: 调用百度语音合成 API
            r = requests.get(
                "http://tsn.baidu.com/text2audio",
                params={"tex": text, "tok": token, "cuid": "fs6818",
                        "ctp": 1, "lan": "zh", "spd": 5, "pit": 5,
                        "vol": 8, "per": 0, "aue": 6},
                timeout=15)
            if r.status_code == 200 and len(r.content) > 100:
                with open(WAV_FILE, "wb") as f:
                    f.write(r.content)
                with open(DONE_FILE, "w") as f:
                    f.write("ok")
                print(f"[TTS] OK {len(r.content)}B")
            else:
                print(f"[TTS ERR] {r.text[:100]}")

        time.sleep(0.5)
    except KeyboardInterrupt:
        break
    except Exception as e:
        print(f"[TTS ERR] {e}")
        time.sleep(2)

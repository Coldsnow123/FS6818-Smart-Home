#!/usr/bin/env python3
"""asr_proxy.py - VM ASR代理: 板子录音, VM调百度API, 写result.txt

原理: wake_engine录rec.wav → asrmain(touch触发) → VM检测到变化 → 调百度ASR → 写result.txt
"""

import requests
import os
import time

# ==== 配置: 替换为你的百度API密钥 ====
API_KEY = "YOUR_BAIDU_API_KEY"
SECRET_KEY = "YOUR_BAIDU_SECRET_KEY"
# ======================================

WAV_FILE = "/source/rootfs/app/rec.wav"
RESULT_FILE = "/source/rootfs/app/result.txt"

last_mtime = 0
last_token = ""
token_time = 0

def get_token():
    global last_token, token_time
    if last_token and time.time() - token_time < 86400:
        return last_token
    r = requests.get(
        "http://openapi.baidu.com/oauth/2.0/token",
        params={"grant_type": "client_credentials",
                "client_id": API_KEY, "client_secret": SECRET_KEY},
        timeout=10)
    last_token = r.json()["access_token"]
    token_time = time.time()
    return last_token

print("[asr_proxy] ASR代理启动, 监控 rec.wav")
while True:
    try:
        if os.path.exists(WAV_FILE):
            mtime = os.path.getmtime(WAV_FILE)
            if mtime != last_mtime:
                last_mtime = mtime
                size = os.path.getsize(WAV_FILE)
                if size < 1000:
                    continue
                print(f"[ASR] rec.wav {size}B, calling API...")

                with open(WAV_FILE, "rb") as f:
                    audio = f.read()

                token = get_token()
                r = requests.post(
                    "http://vop.baidu.com/server_api",
                    params={"cuid": "fs6818", "token": token, "dev_pid": 1536},
                    headers={"Content-Type": "audio/wav;rate=16000"},
                    data=audio, timeout=15)

                resp = r.json()
                result = ""
                if resp.get("err_no") == 0 and resp.get("result"):
                    result = resp["result"][0]

                with open(RESULT_FILE, "w") as f:
                    f.write(result)
                print(f"[ASR] result: '{result}'")
        time.sleep(0.3)
    except KeyboardInterrupt:
        break
    except Exception as e:
        print(f"[ASR ERR] {e}")
        time.sleep(1)

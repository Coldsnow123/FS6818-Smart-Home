#!/usr/bin/env python3
"""
agent.py — 智能家居 DeepSeek AI 代理 (虚拟机运行)
==================================================
轮询 /source/rootfs/app/user_query.txt (NFS → 开发板写入)
调用 DeepSeek API → 写入 llm_response.txt + device_cmd.txt
ctrl_dev 读取 llm_response.txt → TTS 语音播报回复

用法: python3 agent.py &
"""

import requests
import json
import os
import re
import time
import sys

# ============================================================
# 配置
# ============================================================

API_KEY  = "YOUR_DEEPSEEK_API_KEY"
API_URL  = "https://api.deepseek.com/v1/chat/completions"
MODEL    = "deepseek-chat"

APP_DIR  = "/source/rootfs/app"
QUERY_F  = os.path.join(APP_DIR, "user_query.txt")
REPLY_F  = os.path.join(APP_DIR, "llm_response.txt")
CMD_F    = os.path.join(APP_DIR, "device_cmd.txt")
SENSOR_F = os.path.join(APP_DIR, "sensor_data.txt")
CLEAR_F  = os.path.join(APP_DIR, "clear_ai.txt")

POLL_SEC = 1.0
MAX_HIST = 16

# ============================================================
# 系统提示词
# ============================================================

SYSTEM_PROMPT = """你是一个智能家居语音助手"小鲸"。

## 你的能力
- 回答任意问题: 天气/百科/计算/闲聊
- 控制智能设备: 根据用户意图输出设备指令
- 传感器数据分析: 根据温湿度/光照给出建议

## 设备指令格式
当需要控制设备时, 在回复末尾附加:
```cmd
开红灯
```

可用指令: 开红灯, 关红灯, 开绿灯, 关绿灯, 开蓝灯, 关蓝灯,
          开所有灯, 关所有灯, 开风扇, 关风扇,
          回家模式, 离家模式, 睡眠模式, 报警

## 天气信息
用户询问天气时，系统会自动附加实时天气数据。请直接引用这些数据回复。

## 回复要求
- 中文, 口语化, 1-2句话, 尽量简短
- 设备控制指令直接确认即可, 不用分析传感器
- 通用问题一句话回答
- 设备指令放在 ```cmd 代码块中"""

# ============================================================
# 对话历史
# ============================================================

history = []

def fetch_weather(city="Changsha"):
    """从 wttr.in 获取实时天气 (免费, 无需 API Key)"""
    try:
        r = requests.get(f"http://wttr.in/{city}?format=j1", timeout=5)
        if r.status_code != 200:
            return ""
        w = r.json()
        cur = w["current_condition"][0]
        return (f"{city}天气: {cur['weatherDesc'][0]['value']}, "
                f"温度{cur['temp_C']}°C, 湿度{cur['humidity']}%, "
                f"风速{cur['windspeedKmph']}km/h")
    except:
        return ""

def call_api(user_text, extra_ctx=""):
    messages = [{"role": "system", "content": SYSTEM_PROMPT}]
    messages.extend(history[-MAX_HIST:])

    msg = user_text
    if extra_ctx:
        msg = user_text + "\n\n" + extra_ctx

    messages.append({"role": "user", "content": msg})

    try:
        print(f"[DEEPSEEK] Q={user_text[:120]} ctx={extra_ctx[:80] if extra_ctx else 'none'}", flush=True)
        r = requests.post(API_URL,
            headers={"Authorization": "Bearer " + API_KEY,
                     "Content-Type": "application/json"},
            json={"model": MODEL, "messages": messages,
                  "temperature": 0.7, "max_tokens": 200},
            timeout=20)
        r.raise_for_status()
        reply = r.json()["choices"][0]["message"]["content"]

        history.append({"role": "user", "content": msg})
        history.append({"role": "assistant", "content": reply})
        if len(history) > MAX_HIST * 2:
            del history[:-MAX_HIST * 2]

        return reply
    except Exception as e:
        return "[错误] " + str(e)[:100]

# ============================================================
# 解析
# ============================================================

def parse_reply(reply):
    """分离文本回复和设备指令"""
    m = re.search(r'```cmd\s*\n?(.*?)\n?```', reply, re.DOTALL)
    if m:
        cmd = m.group(1).strip()
        text = re.sub(r'```cmd\s*\n?.*?\n?```', '', reply, flags=re.DOTALL).strip()
        return text, cmd
    return reply, ""

# ============================================================
# 主循环
# ============================================================

def main():
    print("[agent] DeepSeek AI 代理启动")
    print("[agent] API: " + API_URL)
    print("[agent] 监控: " + QUERY_F)
    print("[agent] 输出: " + REPLY_F + " + " + CMD_F)
    print()

    last_query = ""
    processing = False  # 防止并发请求

    while True:
        try:
            # 检查清对话信号
            if os.path.exists(CLEAR_F):
                try:
                    with open(CLEAR_F, "r", encoding="utf-8", errors="ignore") as f:
                        if f.read().strip() == "clear":
                            history.clear()
                            last_query = ""
                            processing = False
                            print("[agent] 对话历史已清除", flush=True)
                            os.remove(CLEAR_F)
                except:
                    pass

            # 读取用户输入
            query = ""
            if os.path.exists(QUERY_F):
                with open(QUERY_F, "r", encoding="utf-8", errors="ignore") as f:
                    query = f.read().strip()

            # 读取传感器
            sensor = ""
            if os.path.exists(SENSOR_F):
                with open(SENSOR_F, "r", encoding="utf-8", errors="ignore") as f:
                    s = f.read().strip()
                    if s:
                        lines = [l for l in s.split("\n") if l][:3]
                        sensor = ", ".join(lines)

            if query and query != last_query and not processing:
                processing = True
                last_query = query
                # 读完立刻清空, 防止 ctrl_dev 重复处理
                with open(QUERY_F, "w") as f: f.write("")
                print("[Q] " + query[:80], flush=True)

                # 构建上下文
                ctx_parts = []

                if any(k in query for k in ["天气","气温","温度","下雨","几度","多少度"]):
                    w = fetch_weather()
                    if w:
                        ctx_parts.append("[实时天气] " + w)

                if sensor:
                    ctx_parts.append("[传感器] " + sensor)

                extra = "\n".join(ctx_parts) if ctx_parts else ""
                reply = call_api(query, extra)
                text, cmd = parse_reply(reply)

                print("[A] " + text[:120], flush=True)

                with open(REPLY_F, "w", encoding="utf-8") as f:
                    f.write(text)

                if cmd:
                    print("[CMD] " + cmd, flush=True)
                    with open(CMD_F, "w", encoding="utf-8") as f:
                        f.write(cmd)

                processing = False

            time.sleep(POLL_SEC)

        except KeyboardInterrupt:
            print("\n[agent] 已退出")
            break
        except Exception as e:
            print("[E] " + str(e)[:100])
            time.sleep(2)


if __name__ == "__main__":
    main()

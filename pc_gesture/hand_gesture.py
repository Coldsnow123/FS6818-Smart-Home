r"""
hand_gesture.py — 手掌挥动方向检测
====================================
基于 MediaPipe Hand Landmarker 检测手掌挥动方向，
用于 QT 卡片界面的左右切换。

规则:
  - 张开手掌(五指伸展) + 向右挥动 → 输出 "swipe_right"
  - 张开手掌(五指伸展) + 向左挥动 → 输出 "swipe_left"
  - 握拳/其他手势 → 不输出 (舍弃原LED控制逻辑)

输出: D:\桌面\qrsks\project\share\gesture.txt

依赖: mediapipe, opencv-python, numpy
"""

import cv2
import numpy as np
import mediapipe as mp
from mediapipe.tasks import python as mp_python
from mediapipe.tasks.python import vision
import time
import os
from collections import deque

# ============================================================
# 配置
# ============================================================

MODEL_PATH      = r"D:\qrsks\project\gesture\models\hand_landmarker.task"
CAMERA_ID       = 0
CAMERA_W        = 1280
CAMERA_H        = 720

# 手指伸展阈值
FINGER_CURL_THRESHOLD = 0.12

# 挥动检测参数
SWIPE_HISTORY_FRAMES = 6           # 滑窗帧数
SWIPE_X_THRESHOLD    = 0.05        # 归一化x位移阈值
SWIPE_Y_MAX          = 0.15        # y方向最大允许位移
SWIPE_COOLDOWN_FRAMES = 10         # 冷却帧数

# 输出文件
OUTPUT_FILE = r"D:\桌面\qrsks\project\share\gesture.txt"

# MediaPipe 参数
DETECT_CONFIDENCE  = 0.5
TRACKING_CONFIDENCE = 0.5

# ============================================================
# 手部关键点索引
# ============================================================
# 指尖:      4(拇指), 8(食指), 12(中指), 16(无名指), 20(小指)
# PIP关节:   3(拇指), 6(食指), 10(中指), 14(无名指), 18(小指)
# 手腕:      0

FINGER_TIPS = [4, 8, 12, 16, 20]
FINGER_PIPS = [3, 6, 10, 14, 18]

# 骨架连接 (仅用于可视化)
HAND_CONNECTIONS = [
    (0,1),(1,2),(2,3),(3,4),
    (0,5),(5,6),(6,7),(7,8),
    (0,9),(9,10),(10,11),(11,12),
    (0,13),(13,14),(14,15),(15,16),
    (0,17),(17,18),(18,19),(19,20),
    (5,9),(9,13),(13,17),
]

# ============================================================
# 手势判断
# ============================================================

def is_finger_extended(tip, pip, threshold=FINGER_CURL_THRESHOLD):
    """指尖在PIP上方 → 手指伸展"""
    return (tip.y - pip.y) < -threshold


def is_open_palm(landmarks):
    """检查是否为张开手掌: 5指全部伸展"""
    tips = [landmarks[i] for i in FINGER_TIPS]
    pips = [landmarks[i] for i in FINGER_PIPS]

    extended = sum(
        is_finger_extended(tips[i], pips[i], threshold=0.08 if i == 0 else FINGER_CURL_THRESHOLD)
        for i in range(5)
    )
    return extended >= 3  # 至少3指伸展即可


# ============================================================
# 挥动方向检测
# ============================================================

class SwipeDetector:
    """基于手腕位置的挥动方向检测器"""

    def __init__(self, history_frames=SWIPE_HISTORY_FRAMES,
                 x_threshold=SWIPE_X_THRESHOLD,
                 y_max=SWIPE_Y_MAX,
                 cooldown=SWIPE_COOLDOWN_FRAMES):
        self.positions   = deque(maxlen=history_frames)
        self.x_threshold = x_threshold
        self.y_max       = y_max
        self.cooldown    = cooldown
        self.cooldown_counter = 0

    def update(self, wrist, is_open):
        """
        输入当前手腕位置和手掌状态。
        返回: "swipe_left" | "swipe_right" | "" (无挥动)
        """
        # 冷却中: 清空缓冲, 防止旧的位移残留
        if self.cooldown_counter > 0:
            self.cooldown_counter -= 1
            if self.cooldown_counter == 0:
                self.positions.clear()  # 冷却结束才清, 期间丢弃新数据
            return ""

        self.positions.append((wrist.x, wrist.y))

        # 缓冲区不满
        if len(self.positions) < self.positions.maxlen:
            return ""

        if not is_open:
            return ""

        # 计算位移
        start_x = self.positions[0][0]
        start_y = self.positions[0][1]
        end_x   = self.positions[-1][0]
        end_y   = self.positions[-1][1]

        dx = end_x - start_x
        dy = end_y - start_y

        # 水平位移 > 阈值 且 垂直位移 < 上限
        if abs(dx) > self.x_threshold and abs(dy) < self.y_max:
            direction = "swipe_right" if dx > 0 else "swipe_left"
            self.cooldown_counter = self.cooldown
            self.positions.clear()
            return direction

        return ""

    def reset(self):
        self.positions.clear()
        self.cooldown_counter = 0


# ============================================================
# 输出
# ============================================================

def write_swipe(direction):
    """写入方向, QT 读到后会自动清空文件"""
    if direction:
        try:
            os.makedirs(os.path.dirname(OUTPUT_FILE), exist_ok=True)
            with open(OUTPUT_FILE, "w", encoding="utf-8") as f:
                f.write(direction)
        except Exception as e:
            print(f"  写入失败: {e}")


# ============================================================
# 可视化
# ============================================================

def draw_hand(img, landmarks, w, h, is_open):
    color = (100, 255, 100) if is_open else (128, 128, 128)

    pts = {}
    for i, lm in enumerate(landmarks):
        x = int(lm.x * w)
        y = int(lm.y * h)
        pts[i] = (x, y)

    for a, b in HAND_CONNECTIONS:
        if a in pts and b in pts:
            cv2.line(img, pts[a], pts[b], color, 2, cv2.LINE_AA)

    for i, (x, y) in pts.items():
        r = 6 if i in [0] + FINGER_TIPS else 3
        cv2.circle(img, (x, y), r, color, -1, cv2.LINE_AA)
        if i in FINGER_TIPS:
            cv2.circle(img, (x, y), r + 2, (255, 255, 255), 2, cv2.LINE_AA)

    # 在手腕处画十字准星
    if 0 in pts:
        wx, wy = pts[0]
        cv2.line(img, (wx - 15, wy), (wx + 15, wy), (0, 255, 255), 2)
        cv2.line(img, (wx, wy - 15), (wx, wy + 15), (0, 255, 255), 2)

    return img


def draw_info(img, hand_state, swipe_result, fps):
    lines = [
        f"Hand: {hand_state}",
        f"Swipe: {swipe_result if swipe_result else '---'}",
        f"FPS: {fps}",
        "",
        "OPEN PALM + SWIPE -> cards switch",
        "LEFT  <-  swipe left",
        "RIGHT ->  swipe right",
        "",
        "Q/ESC to quit",
    ]
    for i, text in enumerate(lines):
        y = 30 + i * 22
        cv2.putText(img, text, (10, y), cv2.FONT_HERSHEY_SIMPLEX,
                    0.5, (255, 255, 255), 1)


# ============================================================
# 主循环
# ============================================================

def main():
    print("=" * 50)
    print("  Palm Swipe Detector")
    print(f"  Output: {OUTPUT_FILE}")
    print(f"  Config: frames={SWIPE_HISTORY_FRAMES} x_thr={SWIPE_X_THRESHOLD} y_max={SWIPE_Y_MAX} cd={SWIPE_COOLDOWN_FRAMES}")
    print("=" * 50)

    # ── MediaPipe Hand Landmarker ──
    base_opts = mp_python.BaseOptions(model_asset_path=MODEL_PATH)
    opts = vision.HandLandmarkerOptions(
        base_options=base_opts,
        running_mode=vision.RunningMode.VIDEO,
        num_hands=1,
        min_hand_detection_confidence=DETECT_CONFIDENCE,
        min_tracking_confidence=TRACKING_CONFIDENCE,
    )
    detector = vision.HandLandmarker.create_from_options(opts)
    print("  Hand Landmarker 已加载")

    # ── 摄像头 ──
    cap = cv2.VideoCapture(CAMERA_ID, cv2.CAP_DSHOW)
    cap.set(cv2.CAP_PROP_FRAME_WIDTH, CAMERA_W)
    cap.set(cv2.CAP_PROP_FRAME_HEIGHT, CAMERA_H)
    if not cap.isOpened():
        cap = cv2.VideoCapture(CAMERA_ID)
    if not cap.isOpened():
        print("  无法打开摄像头!")
        detector.close()
        return
    print(f"  摄像头已打开")

    # ── 挥动检测器 ──
    swipe_detector = SwipeDetector()

    # ── 状态变量 ──
    fps_timer  = time.time()
    fps_count  = 0
    fps_value  = 0
    start_time = time.monotonic()
    last_timestamp_ms = -1

    print("  张开手掌左右挥动 → 切换卡片")
    print("  按 q/ESC 退出\n")

    while True:
        success, frame = cap.read()
        if not success:
            continue

        frame = cv2.flip(frame, 1)  # 镜像
        h, w = frame.shape[:2]

        rgb = cv2.cvtColor(frame, cv2.COLOR_BGR2RGB)
        mp_img = mp.Image(image_format=mp.ImageFormat.SRGB, data=rgb)

        timestamp_ms = int((time.monotonic() - start_time) * 1000)
        if timestamp_ms <= last_timestamp_ms:
            timestamp_ms = last_timestamp_ms + 1
        last_timestamp_ms = timestamp_ms

        result = detector.detect_for_video(mp_img, timestamp_ms)

        is_open = False
        swipe   = ""

        if result.hand_landmarks and len(result.hand_landmarks) > 0:
            landmarks = result.hand_landmarks[0]
            is_open = is_open_palm(landmarks)
            wrist   = landmarks[0]

            swipe = swipe_detector.update(wrist, is_open)
            if swipe:
                write_swipe(swipe)
                print(f"  >>> {swipe}")

            draw_hand(frame, landmarks, w, h, is_open)

            # Debug: print every 30 frames
            if fps_count % 30 == 0:
                buf = swipe_detector.positions
                if len(buf) >= 2:
                    dx = buf[-1][0] - buf[0][0]
                    dy = buf[-1][1] - buf[0][1]
                else:
                    dx = dy = 0
                print(f"[DBG] open={is_open} buf={len(buf)} cd={swipe_detector.cooldown_counter} dx={dx:.3f} dy={dy:.3f}", flush=True)
        else:
            swipe_detector.reset()

        # FPS
        fps_count += 1
        if time.time() - fps_timer >= 1.0:
            fps_value = fps_count
            fps_count = 0
            fps_timer = time.time()

        hand_state = "OPEN PALM" if is_open else ("DETECTED" if result.hand_landmarks else "NO HAND")
        draw_info(frame, hand_state, swipe, fps_value)
        cv2.imshow("Palm Swipe Detector", frame)

        if cv2.waitKey(1) & 0xFF in (27, ord('q')):
            break

    cap.release()
    cv2.destroyAllWindows()
    detector.close()
    print("  已退出")


if __name__ == "__main__":
    main()

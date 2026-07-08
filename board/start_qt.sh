#!/bin/sh
# start_qt.sh — QT 智能家居 GUI 启动脚本
# 开发板 /app/start_qt.sh

export LD_LIBRARY_PATH=/lib:/usr/lib
export QT_QPA_PLATFORM=linuxfb:rotation=0
export QT_QPA_PLATFORM_PLUGIN_PATH=/usr/lib/qt/plugins/platforms
export QT_QPA_FONTDIR=/usr/lib/fonts
export QT_QPA_EVDEV_TOUCHSCREEN_PARAMETERS=/dev/input/event1:rotate=0
export QT_QPA_GENERIC_PLUGINS=evdevtouch

cd /app
./smart_home -platform linuxfb:rotation=0 "$@"

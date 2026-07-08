# smart_home.pro — FS6818 智能家居 QT GUI
# ==========================================
# 编译: 在 QtCreator 中选择 6818-Kit 构建
# 或在 VM 命令行:
#   /path/to/sdk/qmake smart_home.pro
#   make
#
# 运行: ./smart_home -platform linuxfb:rotation=0

QT       += core gui widgets
TARGET    = smart_home
TEMPLATE  = app
CONFIG   += c++11

# 以下为交叉编译时需要的 SDK 路径 (根据实际 SDK 位置修改)
# INCLUDEPATH += /home/linux/arm-buildroot-linux-gnueabihf_sdk-buildroot/sysroot/usr/include
# LIBS += -L/home/linux/arm-buildroot-linux-gnueabihf_sdk-buildroot/sysroot/usr/lib

SOURCES += main.cpp \
           mainwindow.cpp

HEADERS += mainwindow.h

RESOURCES += resources.qrc

target.path = /app
INSTALLS += target

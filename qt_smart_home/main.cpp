/**
 * main.cpp — 智能家居应用入口
 *
 * 运行: ./smart_home -platform linuxfb:rotation=0
 */

#include <QApplication>
#include "mainwindow.h"

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    /* 设置应用信息 */
    app.setApplicationName("SmartHome");
    app.setApplicationVersion("1.0");
    app.setOrganizationName("FS6818");

    MainWindow w;

    /* 开发板 7寸屏 (1024x600) 最大化显示 */
    w.resize(1024, 600);

    /* 全屏 (取消注释以启用) */
    /* w.showFullScreen(); */

    w.show();

    return app.exec();
}

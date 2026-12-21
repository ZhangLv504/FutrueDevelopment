#include <QApplication>

#include "mainwindow.h"

// 上位机入口：创建 Qt 应用与主窗口，并进入事件循环。
int main(int argc, char* argv[])
{
    // 1) QApplication 必须先于任何窗口对象构造，负责事件分发与平台资源初始化
    QApplication app(argc, argv);

    // 2) 主窗口在栈上创建，生命周期覆盖下面的 app.exec()
    MainWindow w;
    // FIXME: 版本号未接入，标题固定显示为 "SimECG-WS v"（尾部悬空）
    w.setWindowTitle(QString("SimECG-WS v"));
    w.show();

    // 3) 进入 Qt 事件循环，关闭全部窗口后退出
    return app.exec();
}
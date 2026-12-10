#include <QApplication>
#include <QMainWindow>

#include "simess/core/version.h"

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QMainWindow w;
    w.setWindowTitle(QString("SimESS-WS v%1").arg(QString::fromUtf8(simess::core::version())));
    w.resize(960, 600);
    w.show();
    return app.exec();
}

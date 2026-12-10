#include <QApplication>
#include <QMainWindow>

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QMainWindow w;
    w.setWindowTitle(QString("SimECG-WS v%1").arg(simecg::core::version()));
    w.resize(960, 600);
    w.show();
    return app.exec();
}
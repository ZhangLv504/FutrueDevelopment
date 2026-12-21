#include <QApplication>

#include <cstdio>
#include <filesystem>
#include <string>

#include "collector.h"
#include "main_window.h"
#include "simess/core/point_table.h"
#include "simess/core/realtime_store.h"
#include "simess/core/version.h"

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);

    std::string configDir = "config";
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (std::string(argv[i]) == "--config") configDir = argv[i + 1];
    }

    const std::filesystem::path directory(configDir);
    const simess::core::LoadResult loaded = simess::core::loadPointTableFromFiles(
        directory / "devices.csv", directory / "points.csv", directory / "points.generated.csv");
    if (!loaded.ok())
    {
        std::printf("点表加载失败：\n");
        for (const simess::core::LoadError& error : loaded.errors) std::printf("  %s\n", error.toString().c_str());
        return 1;
    }

    // 每点保留 10 分钟历史（1 秒一个样本），供曲线与后续录波使用
    simess::core::RealtimeStore store(loaded.table.points.size(), 600);
    simess::ws::Collector collector(loaded.table, store);
    collector.start();

    simess::ws::MainWindow window(loaded.table, store, collector);
    window.setWindowTitle(QStringLiteral("SimESS-WS v%1").arg(QString::fromUtf8(simess::core::version())));
    window.show();

    const int code = app.exec();
    collector.stop();
    return code;
}

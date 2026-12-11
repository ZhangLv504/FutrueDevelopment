#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "scenario.h"
#include "server.h"
#include "simess/core/point_table.h"
#include "simess/core/version.h"
#include "slave_model.h"

namespace
{
    struct Options
    {
        std::uint16_t port = 502;
        std::string configDir = "config";
        std::string scenarioPath;
        std::uint32_t seed = 1;
        int tickMs = 1000;
        double durationSeconds = 0.0;
    };

    void printUsage()
    {
        std::printf("用法: simess-sim [--port N] [--config 目录] [--scenario 文件] [--seed N] [--tick-ms N] [--duration 秒]\n");
    }

    bool parseArgs(int argc, char* argv[], Options& options)
    {
        for (int i = 1; i < argc; ++i)
        {
            const std::string arg = argv[i];
            const auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : std::string(); };

            if (arg == "--port") options.port = static_cast<std::uint16_t>(std::atoi(next().c_str()));
            else if (arg == "--config") options.configDir = next();
            else if (arg == "--scenario") options.scenarioPath = next();
            else if (arg == "--seed") options.seed = static_cast<std::uint32_t>(std::strtoul(next().c_str(), nullptr, 10));
            else if (arg == "--tick-ms") options.tickMs = std::atoi(next().c_str());
            else if (arg == "--duration") options.durationSeconds = std::atof(next().c_str());
            else
            {
                std::printf("未知参数 %s\n", arg.c_str());
                printUsage();
                return false;
            }
        }
        return true;
    }

    void applyEvent(const simess::sim::ScenarioEvent& event, simess::sim::SlaveModel& model, bool& stop)
    {
        simess::sim::FaultInjection& faults = model.faults();
        switch (event.action)
        {
        case simess::sim::ScenarioAction::Set:
            if (!model.setEngineeringValue(event.pointId, event.value))
                std::printf("[场景] set 失败：点号 %s 不存在\n", event.pointId.c_str());
            break;
        case simess::sim::ScenarioAction::Delay:
            faults.delayMs = static_cast<int>(event.value);
            break;
        case simess::sim::ScenarioAction::Exception:
            faults.forceException = true;
            faults.exceptionCode = static_cast<std::uint8_t>(event.value);
            break;
        case simess::sim::ScenarioAction::Reject:
            faults.rejectWrites = event.flag;
            break;
        case simess::sim::ScenarioAction::Silent:
            faults.silent = event.flag;
            break;
        case simess::sim::ScenarioAction::Drop:
            faults.dropConnections = true;
            break;
        case simess::sim::ScenarioAction::Clear:
            faults = simess::sim::FaultInjection{};
            break;
        case simess::sim::ScenarioAction::Stop:
            stop = true;
            break;
        }
        std::printf("[场景 %6.2fs] 第 %d 行已执行\n", event.timeSeconds, event.line);
    }
}

int main(int argc, char* argv[])
{
    Options options;
    if (!parseArgs(argc, argv, options)) return 1;

    const std::filesystem::path configDir(options.configDir);
    const simess::core::LoadResult table = simess::core::loadPointTableFromFiles(
        configDir / "devices.csv", configDir / "points.csv", configDir / "points.generated.csv");
    if (!table.ok())
    {
        std::printf("点表加载失败：\n");
        for (const simess::core::LoadError& error : table.errors) std::printf("  %s\n", error.toString().c_str());
        return 1;
    }

    std::vector<std::string> scenarioErrors;
    const std::vector<simess::sim::ScenarioEvent> scenario =
        options.scenarioPath.empty() ? std::vector<simess::sim::ScenarioEvent>{}
                                     : simess::sim::loadScenarioFile(options.scenarioPath, scenarioErrors);
    if (!scenarioErrors.empty())
    {
        std::printf("场景脚本有错误：\n");
        for (const std::string& error : scenarioErrors) std::printf("  %s\n", error.c_str());
        return 1;
    }

    simess::sim::SlaveModel model(table.table, options.seed);
    simess::sim::ModbusTcpServer server(options.port, model);

    std::string error;
    if (!server.start(error))
    {
        std::printf("%s\n", error.c_str());
        return 1;
    }

    std::printf("simess-sim v%s：%zu 台设备、%zu 个点、%zu 条场景事件\n", simess::core::version(),
                table.table.devices.size(), table.table.points.size(), scenario.size());
    std::printf("监听 0.0.0.0:%u，种子 %u，演化周期 %d ms\n", server.port(), options.seed, options.tickMs);

    bool stop = false;
    std::size_t nextEvent = 0;
    const auto start = std::chrono::steady_clock::now();
    auto lastTick = start;

    while (!stop)
    {
        server.pollOnce(50);

        const auto now = std::chrono::steady_clock::now();
        if (now - lastTick >= std::chrono::milliseconds(options.tickMs))
        {
            model.tick();
            lastTick = now;
        }

        const double elapsed = std::chrono::duration<double>(now - start).count();
        while (nextEvent < scenario.size() && scenario[nextEvent].timeSeconds <= elapsed)
        {
            applyEvent(scenario[nextEvent], model, stop);
            ++nextEvent;
        }

        if (model.faults().dropConnections)
        {
            model.faults().dropConnections = false;
            server.closeClients();
            std::printf("已按注入断开全部连接\n");
        }

        if (options.durationSeconds > 0.0 && elapsed >= options.durationSeconds) stop = true;
    }

    server.shutdown();
    std::printf("simess-sim 已退出\n");
    return 0;
}

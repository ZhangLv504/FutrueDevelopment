#include "collector.h"
#include "interlock.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "server.h"
#include "simess/core/point_table.h"
#include "simess/core/realtime_store.h"
#include "slave_model.h"

using namespace simess::core;
using namespace simess::ws;

namespace
{
    int g_checks = 0;
    int g_failures = 0;

    void check(bool condition, const char* expression, const char* file, int line)
    {
        ++g_checks;
        if (condition) return;
        ++g_failures;
        std::printf("FAIL %s:%d  %s\n", file, line, expression);
    }

#define CHECK(condition) check((condition), #condition, __FILE__, __LINE__)

    std::int64_t nowUnixMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::system_clock::now().time_since_epoch())
            .count();
    }

    void waitMs(int milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); }

    std::size_t findPoint(const PointTable& table, const std::string& pointId)
    {
        for (std::size_t i = 0; i < table.points.size(); ++i)
        {
            if (table.points[i].pointId == pointId) return i;
        }
        return table.points.size();
    }

    /// 统计轮询点的质量码分布
    struct QualitySummary
    {
        std::size_t good = 0;
        std::size_t invalid = 0;
        std::size_t commLost = 0;
        std::size_t notRefreshed = 0;
    };

    QualitySummary summarize(const PointTable& table, const RealtimeStore& store)
    {
        QualitySummary summary;
        for (std::size_t i = 0; i < table.points.size(); ++i)
        {
            if (table.points[i].pollMs <= 0) continue;
            switch (store.read(i).quality)
            {
            case Quality::Good: ++summary.good; break;
            case Quality::Invalid: ++summary.invalid; break;
            case Quality::CommLost: ++summary.commLost; break;
            default: ++summary.notRefreshed; break;
            }
        }
        return summary;
    }
}

int main()
{
    LoadResult loaded = loadPointTableFromFiles("config/devices.csv", "config/points.csv",
                                                "config/points.generated.csv");
    CHECK(loaded.ok());
    if (!loaded.ok())
    {
        for (const LoadError& error : loaded.errors) std::printf("  %s\n", error.toString().c_str());
        return 1;
    }

    // 模拟器与采集器跑在同一进程，端口由系统分配
    simess::sim::SlaveModel model(loaded.table, 1);
    simess::sim::ModbusTcpServer server(0, model);
    std::string serverError;
    CHECK(server.start(serverError));
    if (server.port() == 0)
    {
        std::printf("服务器未能启动：%s\n", serverError.c_str());
        return 1;
    }

    std::atomic<bool> serverRunning{true};
    std::thread serverThread([&server, &serverRunning] {
        while (serverRunning) server.pollOnce(10);
    });

    PointTable table = loaded.table;
    for (DeviceConfig& device : table.devices)
    {
        if (device.protocol == Protocol::ModbusTcp) device.endpoint = "127.0.0.1:" + std::to_string(server.port());
    }

    RealtimeStore store(table.points.size(), 600);
    CollectorOptions options;
    options.timeoutMs = 300;
    options.retries = 1;
    Collector collector(table, store, options);
    CHECK(collector.deviceCount() == 9); // 1 台 PCS + 8 台 BMS，RTU 电表不采集

    collector.start();
    waitMs(3000);

    const CollectorStats healthy = collector.stats();
    std::printf("请求 %llu，响应 %llu，超时 %llu，异常 %llu，格式错误 %llu\n",
                static_cast<unsigned long long>(healthy.requests),
                static_cast<unsigned long long>(healthy.responses),
                static_cast<unsigned long long>(healthy.timeouts),
                static_cast<unsigned long long>(healthy.exceptions),
                static_cast<unsigned long long>(healthy.malformed));

    CHECK(healthy.requests > 0);
    CHECK(healthy.responses > 0);
    CHECK(healthy.timeouts == 0);
    CHECK(healthy.exceptions == 0);
    CHECK(healthy.malformed == 0);

    const QualitySummary summary = summarize(table, store);
    std::printf("质量码：有效 %zu，无效 %zu，通信中断 %zu，未刷新 %zu\n", summary.good, summary.invalid,
                summary.commLost, summary.notRefreshed);
    CHECK(summary.invalid == 0);
    CHECK(summary.commLost == 0);
    CHECK(summary.notRefreshed == 0);

    // NFR-02：全量刷新一轮不超过 2 秒
    const std::int64_t deadline = nowUnixMs() - 2000;
    std::size_t stale = 0;
    for (std::size_t i = 0; i < table.points.size(); ++i)
    {
        if (table.points[i].pollMs <= 0) continue;
        if (store.read(i).timestampMs < deadline) ++stale;
    }
    CHECK(stale == 0);

    // 采集值必须与从站映像一致：解码路径在两侧各走一遍，这里做端到端核对
    std::size_t compared = 0;
    std::size_t mismatched = 0;
    for (std::size_t i = 0; i < table.points.size(); ++i)
    {
        const PointDef& pt = table.points[i];
        if (pt.pollMs <= 0 || pt.fc > 4) continue;
        double expected = 0.0;
        if (!model.engineeringValue(pt.pointId, expected)) continue;
        ++compared;
        const double actual = store.read(i).value;
        if (std::abs(actual - expected) > 1e-9) ++mismatched;
    }
    std::printf("端到端比对 %zu 个点，不一致 %zu 个\n", compared, mismatched);
    CHECK(compared > 3800);
    CHECK(mismatched == 0);

    // 注入异常码：采集器应记异常并把点置为无效
    model.faults().forceException = true;
    model.faults().exceptionCode = 2;
    waitMs(1500);
    const CollectorStats afterException = collector.stats();
    CHECK(afterException.exceptions > 0);
    CHECK(summarize(table, store).invalid > 0);

    model.faults() = simess::sim::FaultInjection{};
    waitMs(2000);
    CHECK(summarize(table, store).good > 3800);

    // 注入静默：请求超时，点应置为通信中断
    model.faults().silent = true;
    waitMs(2500);
    const CollectorStats afterSilent = collector.stats();
    CHECK(afterSilent.timeouts > 0);
    CHECK(summarize(table, store).commLost > 0);

    model.faults() = simess::sim::FaultInjection{};
    waitMs(2000);
    CHECK(summarize(table, store).good > 3800);

    // ---- 控制命令：读回校验 → 下发 → 写后回读 ----
    const std::size_t setIndex = findPoint(table, "PCS1.P_SET");
    const std::size_t coilIndex = findPoint(table, "PCS1.CMD_START");
    const std::size_t readOnlyIndex = findPoint(table, "PCS1.P_AC");
    CHECK(setIndex < table.points.size());
    CHECK(coilIndex < table.points.size());

    const ControlResult setResult = collector.writePoint(setIndex, 12.5);
    std::printf("写 PCS1.P_SET=12.5：%s，回读 %g\n", setResult.ok ? "成功" : setResult.message.c_str(),
                setResult.readback);
    CHECK(setResult.ok);
    CHECK(std::fabs(setResult.readback - 12.5) < 1e-9);

    const ControlResult coilResult = collector.writePoint(coilIndex, 1.0);
    CHECK(coilResult.ok);
    CHECK(coilResult.readback == 1.0);

    const ControlResult readOnlyResult = collector.writePoint(readOnlyIndex, 1.0);
    CHECK(!readOnlyResult.ok);
    CHECK(readOnlyResult.message == "该点不可写");

    // 拒动：从站返回成功但映像不变，回读比对必须判失败
    model.faults().rejectWrites = true;
    const ControlResult rejected = collector.writePoint(setIndex, 20.0);
    std::printf("注入拒动后写 PCS1.P_SET=20：%s\n", rejected.ok ? "成功" : rejected.message.c_str());
    CHECK(!rejected.ok);
    CHECK(rejected.message.find("拒动") != std::string::npos);
    model.faults().rejectWrites = false;

    // ---- 闭锁判定 ----
    InterlockContext context;
    context.deviceOnline = true;
    context.quality = Quality::Good;
    const PointDef& setPoint = table.points[setIndex];
    CHECK(checkInterlock(setPoint, 12.5, context).allowed);

    context.deviceOnline = false;
    CHECK(!checkInterlock(setPoint, 12.5, context).allowed);

    context.deviceOnline = true;
    context.quality = Quality::CommLost;
    CHECK(!checkInterlock(setPoint, 12.5, context).allowed);

    context.quality = Quality::Good;
    CHECK(!checkInterlock(table.points[readOnlyIndex], 1.0, context).allowed);

    PointDef limited = setPoint;
    limited.limitLo = 0.0;
    limited.limitHi = 100.0;
    CHECK(checkInterlock(limited, 50.0, context).allowed);
    CHECK(!checkInterlock(limited, 150.0, context).allowed);
    CHECK(!checkInterlock(limited, -1.0, context).allowed);

    collector.stop();
    serverRunning = false;
    serverThread.join();
    server.shutdown();

    std::printf("checks=%d failures=%d\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

#include "simess/core/realtime_store.h"

#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

using namespace simess::core;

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

    void testLatestValues()
    {
        RealtimeStore store(3, 4);

        CHECK(store.pointCount() == 3);
        CHECK(store.historyCapacity() == 4);
        CHECK(store.read(0).quality == Quality::NotRefreshed);
        CHECK(store.read(99).quality == Quality::NotRefreshed); // 越界返回默认值

        store.update(PointUpdate{1, 12.5, Quality::Good, 1000});
        const PointValue value = store.read(1);
        CHECK(value.value == 12.5);
        CHECK(value.quality == Quality::Good);
        CHECK(value.timestampMs == 1000);

        // 越界写入被忽略
        store.update(PointUpdate{9, 1.0, Quality::Good, 2000});
        CHECK(store.read(9).quality == Quality::NotRefreshed);

        store.updateBatch({PointUpdate{0, 1.0, Quality::CommLost, 3000}, PointUpdate{2, 2.0, Quality::Invalid, 3000}});
        const std::vector<PointValue> range = store.readRange(0, 3);
        CHECK(range.size() == 3);
        CHECK(range[0].quality == Quality::CommLost);
        CHECK(range[1].value == 12.5);
        CHECK(range[2].quality == Quality::Invalid);

        // 读取范围越界时截断
        CHECK(store.readRange(2, 10).size() == 1);
        CHECK(store.readRange(5, 1).empty());
    }

    void testHistoryRing()
    {
        RealtimeStore store(1, 3);

        for (int i = 1; i <= 5; ++i) store.update(PointUpdate{0, static_cast<double>(i), Quality::Good, i * 100});

        CHECK(store.historySize(0) == 3);
        const std::vector<HistorySample> history = store.history(0);
        CHECK(history.size() == 3);
        // 环形覆盖后只剩最近三个，且按时间升序
        CHECK(history[0].value == 3.0);
        CHECK(history[1].value == 4.0);
        CHECK(history[2].value == 5.0);
        CHECK(history[0].timestampMs == 300);
        CHECK(history[2].timestampMs == 500);

        RealtimeStore noHistory(1, 0);
        noHistory.update(PointUpdate{0, 1.0, Quality::Good, 100});
        CHECK(noHistory.historySize(0) == 0);
        CHECK(noHistory.history(0).empty());
        CHECK(noHistory.read(0).value == 1.0);
    }

    void testConcurrentAccess()
    {
        RealtimeStore store(64, 16);
        std::atomic<bool> stop{false};

        std::thread writer([&store, &stop] {
            for (int round = 0; round < 2000; ++round)
            {
                std::vector<PointUpdate> updates;
                for (std::size_t i = 0; i < store.pointCount(); ++i)
                {
                    updates.push_back(PointUpdate{i, static_cast<double>(round), Quality::Good, round});
                }
                store.updateBatch(updates);
            }
            stop = true;
        });

        std::thread reader([&store, &stop] {
            while (!stop)
            {
                const std::vector<PointValue> values = store.readRange(0, store.pointCount());
                if (values.size() != store.pointCount()) ++g_failures;
                const std::vector<HistorySample> history = store.history(0);
                if (history.size() > store.historyCapacity()) ++g_failures;
            }
        });

        writer.join();
        reader.join();
        CHECK(store.read(0).quality == Quality::Good);
    }
}

int main()
{
    testLatestValues();
    testHistoryRing();
    testConcurrentAccess();

    std::printf("checks=%d failures=%d\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

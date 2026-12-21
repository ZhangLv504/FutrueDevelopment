#ifndef SIMESS_WS_COLLECTOR_H
#define SIMESS_WS_COLLECTOR_H

#include <winsock2.h>

#include <atomic>
#include <cstdint>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "simess/core/point_table.h"
#include "simess/core/realtime_store.h"
#include "simess/proto/modbus.h"

namespace simess::ws
{
    struct CollectorOptions
    {
        int timeoutMs = 500;             ///< 单次请求超时
        int retries = 2;                 ///< 超时后的重试次数
        int maxGap = 8;                  ///< 批量合并允许的地址间隙（寄存器个数）
        int connectRetryBaseMs = 1000;   ///< 断线重连的初始退避
        int connectRetryMaxMs = 30000;   ///< 断线重连的退避上限
    };

    struct CollectorStats
    {
        std::uint64_t requests = 0;
        std::uint64_t responses = 0;
        std::uint64_t timeouts = 0;
        std::uint64_t exceptions = 0;
        std::uint64_t malformed = 0;
        std::uint64_t connects = 0;
        std::uint64_t disconnects = 0;
    };

    struct ControlResult
    {
        bool ok = false;
        std::string message;    ///< 失败原因；成功时为空
        double readback = 0.0;  ///< 写后回读的工程值
    };

    /// 采集器：每台 Modbus TCP 设备一个线程，按分组轮询并写入实时库
    class Collector
    {
    public:
        Collector(const simess::core::PointTable& table, simess::core::RealtimeStore& store,
                  CollectorOptions options = {});
        ~Collector();

        Collector(const Collector&) = delete;
        Collector& operator=(const Collector&) = delete;

        void start();
        void stop();

        std::size_t deviceCount() const { return devices_.size(); }
        /// 设备号对应的采集下标；不在采集范围时返回 deviceCount()
        std::size_t deviceIndexOf(const std::string& deviceId) const;
        bool deviceOnline(std::size_t deviceIndex) const;
        /// 该设备最近一次完成一轮刷新的时刻（Unix 毫秒），0 表示尚未完成
        std::int64_t lastRefreshMs(std::size_t deviceIndex) const;
        CollectorStats stats() const;

        /// 同步下发控制命令：读回校验 → 下发 → 写后回读。
        /// 实际收发由该点所属设备的采集线程执行，调用线程只等待结果。
        ControlResult writePoint(std::size_t pointIndex, double engineeringValue);

    private:
        struct PollBlock
        {
            std::uint8_t fc = 0;
            std::uint16_t address = 0;
            std::uint16_t quantity = 0;
            std::vector<std::size_t> pointIndices; ///< 实时库下标，即点表顺序
        };

        struct PollGroup
        {
            int pollMs = 0;
            std::vector<PollBlock> blocks;
        };

        struct DeviceState
        {
            simess::core::DeviceConfig config;
            std::vector<PollGroup> groups;
            std::atomic<bool> online{false};
            std::atomic<std::int64_t> lastRefreshMs{0};
            std::thread worker;
        };

        struct PendingCommand
        {
            std::size_t pointIndex = 0;
            double value = 0.0;
            std::promise<ControlResult> result;
        };

        void buildGroups();
        void runDevice(std::size_t deviceIndex);
        std::vector<const PollBlock*> exchange(SOCKET socket, simess::proto::TcpFrameReader& reader,
                                               std::uint16_t& transactionId, const DeviceState& device,
                                               const std::vector<const PollBlock*>& blocks, bool& disconnected);
        bool transact(SOCKET socket, simess::proto::TcpFrameReader& reader, std::uint16_t transactionId,
                      std::uint8_t unitId, const simess::proto::Bytes& request, simess::proto::Bytes& response);
        ControlResult executeControl(const DeviceState& device, SOCKET socket, simess::proto::TcpFrameReader& reader,
                                     std::uint16_t& transactionId, std::size_t pointIndex, double value);
        void drainCommands(std::size_t deviceIndex, SOCKET socket, simess::proto::TcpFrameReader& reader,
                           std::uint16_t& transactionId);
        void handleResponse(const PollBlock& block, const simess::proto::Bytes& pdu, std::int64_t timestampMs);
        void markQuality(const std::vector<const PollBlock*>& blocks, simess::core::Quality quality);
        bool sleepInterruptible(int milliseconds);
        void countTimeout(std::uint64_t count);

        std::vector<simess::core::PointDef> points_;
        simess::core::RealtimeStore& store_;
        CollectorOptions options_;
        std::vector<std::unique_ptr<DeviceState>> devices_;
        std::atomic<bool> running_{false};
        mutable std::mutex statsMutex_;
        CollectorStats stats_;
        std::mutex commandMutex_;
        std::vector<std::unique_ptr<PendingCommand>> commands_;
        bool wsaStarted_ = false;
    };
}

#endif // SIMESS_WS_COLLECTOR_H

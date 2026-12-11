#ifndef SIMESS_WS_SLAVE_MODEL_H
#define SIMESS_WS_SLAVE_MODEL_H

#include <cstdint>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

#include "simess/core/point_table.h"
#include "simess/proto/modbus.h"

namespace simess::sim
{
    /// 一个从站的四个地址区映像，只映射点表用到的地址，未映射地址返回异常码 02
    struct RegisterBank
    {
        static constexpr std::size_t kAddressCount = 65536;

        std::vector<std::uint16_t> inputRegisters = std::vector<std::uint16_t>(kAddressCount, 0);
        std::vector<std::uint16_t> holdingRegisters = std::vector<std::uint16_t>(kAddressCount, 0);
        std::vector<std::uint8_t> coils = std::vector<std::uint8_t>(kAddressCount, 0);
        std::vector<std::uint8_t> discreteInputs = std::vector<std::uint8_t>(kAddressCount, 0);

        std::vector<std::uint8_t> mappedInput = std::vector<std::uint8_t>(kAddressCount, 0);
        std::vector<std::uint8_t> mappedHolding = std::vector<std::uint8_t>(kAddressCount, 0);
        std::vector<std::uint8_t> mappedCoil = std::vector<std::uint8_t>(kAddressCount, 0);
        std::vector<std::uint8_t> mappedDiscrete = std::vector<std::uint8_t>(kAddressCount, 0);
    };

    /// 异常注入开关，由场景脚本驱动
    struct FaultInjection
    {
        bool forceException = false;   ///< 对所有请求返回指定异常码
        std::uint8_t exceptionCode = 0;
        bool rejectWrites = false;     ///< 写命令返回成功但映像不变，模拟拒动
        bool silent = false;           ///< 收到请求不响应，模拟设备无响应
        int delayMs = 0;               ///< 响应前延迟，由服务器层读取
        bool dropConnections = false;  ///< 服务器层断开全部连接
    };

    class SlaveModel
    {
    public:
        /// 按点表建立各从站映像并初始化遥测初值
        SlaveModel(const simess::core::PointTable& table, std::uint32_t seed);

        /// 处理一条请求 PDU；返回空表示不响应（未知从站或注入的静默）
        simess::proto::Bytes handleRequest(std::uint8_t unitId, const simess::proto::Bytes& request);

        /// 推进一次数据演化；相同种子与相同点表产生完全相同的序列
        void tick();

        bool setEngineeringValue(const std::string& pointId, double value);
        bool engineeringValue(const std::string& pointId, double& out) const;

        bool hasUnit(std::uint8_t unitId) const;
        FaultInjection& faults() { return faults_; }
        const FaultInjection& faults() const { return faults_; }

    private:
        struct DeviceState
        {
            std::string deviceId;
            std::uint8_t unitId = 0;
            RegisterBank bank;
        };

        struct PointRef
        {
            std::size_t deviceIndex = 0;
            std::size_t pointIndex = 0;
        };

        const simess::core::PointDef& point(const PointRef& ref) const { return points_[ref.pointIndex]; }
        RegisterBank& bankOf(const PointRef& ref) { return devices_[ref.deviceIndex].bank; }
        const RegisterBank& bankOf(const PointRef& ref) const { return devices_[ref.deviceIndex].bank; }

        std::size_t deviceIndexFor(std::uint8_t unitId) const;
        void markMapped(const simess::core::PointDef& pt, RegisterBank& bank) const;
        void initializePoint(const simess::core::PointDef& pt, RegisterBank& bank) const;
        double readEngineering(const simess::core::PointDef& pt, const RegisterBank& bank) const;
        void writeEngineering(const simess::core::PointDef& pt, RegisterBank& bank, double value) const;

        std::vector<DeviceState> devices_;
        std::vector<simess::core::PointDef> points_;
        std::unordered_map<std::string, PointRef> pointsById_;
        std::unordered_map<std::uint8_t, std::size_t> indexByUnit_;
        std::mt19937 random_;
        FaultInjection faults_;
    };
}

#endif // SIMESS_WS_SLAVE_MODEL_H

#ifndef SIMESS_WS_POINT_TABLE_H
#define SIMESS_WS_POINT_TABLE_H

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace simess::core
{
    enum class Protocol { ModbusTcp, ModbusRtu };

    enum class DataType { Bool, Bit, Int16, UInt16, Int32, UInt32, Float32, Float64 };

    /// 多寄存器数据的字节序；None 表示该类型不跨寄存器
    enum class ByteOrder { None, Abcd, Cdab, Badc, Dcba };

    struct DeviceConfig
    {
        std::string deviceId;
        std::string name;
        Protocol protocol = Protocol::ModbusTcp;
        std::string endpoint;
        std::uint8_t unitId = 1;
        int baud = 0;
        char parity = 'N';
        int dataBits = 0;
        int stopBits = 0;
        int pollMs = 0;
        int timeoutMs = 0;
        int retries = 0;
        bool enabled = true;
        int sboMode = 0;
        std::string desc;
    };

    struct PointDef
    {
        std::string pointId;
        std::string deviceId;
        std::string name;
        std::uint8_t fc = 0;
        std::uint32_t address = 0;
        DataType dataType = DataType::UInt16;
        ByteOrder byteOrder = ByteOrder::None;
        int bitIndex = -1;
        double scale = 1.0;
        double offset = 0.0;
        std::string unit;
        int pollMs = 0;
        double deadband = 0.0;
        int archiveS = 0;
        int alarmLevel = 0;
        std::optional<double> limitLolo;
        std::optional<double> limitLo;
        std::optional<double> limitHi;
        std::optional<double> limitHihi;
        bool writable = false;
        std::string desc;
    };

    struct PointTable
    {
        std::vector<DeviceConfig> devices;
        std::vector<PointDef> points;
    };

    struct LoadError
    {
        std::string file;
        int line = 0;       ///< 0 表示不针对具体行
        std::string column; ///< 空表示不针对具体列
        std::string message;

        std::string toString() const;
    };

    struct LoadResult
    {
        PointTable table;
        std::vector<LoadError> errors;

        bool ok() const { return errors.empty(); }
    };

    /// 数据类型占用的寄存器个数；BOOL 按位访问，返回 0
    int registerCount(DataType type);

    /// 加载并校验点表。errors 一次性收集全部问题，不因首条错误中断
    LoadResult loadPointTableFromStrings(std::string_view devicesCsv,
                                         std::string_view pointsCsv,
                                         std::string_view generatedCsv = {});

    LoadResult loadPointTableFromFiles(const std::filesystem::path& devicesPath,
                                       const std::filesystem::path& pointsPath,
                                       const std::filesystem::path& generatedPath = {});
}

#endif // SIMESS_WS_POINT_TABLE_H

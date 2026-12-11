#include "simess/core/point_codec.h"

#include <cmath>
#include <cstring>

namespace simess::core
{
    namespace
    {
        std::uint16_t swapBytes(std::uint16_t value)
        {
            return static_cast<std::uint16_t>((value >> 8) | (value << 8));
        }

        // 字节序约定见 Doc/Modbus协议说明.md 9.2
        void split32(std::uint32_t value, ByteOrder order, std::uint16_t& r0, std::uint16_t& r1)
        {
            const std::uint16_t hi = static_cast<std::uint16_t>(value >> 16);
            const std::uint16_t lo = static_cast<std::uint16_t>(value & 0xFFFF);
            switch (order)
            {
            case ByteOrder::Cdab: r0 = lo; r1 = hi; break;
            case ByteOrder::Badc: r0 = swapBytes(hi); r1 = swapBytes(lo); break;
            case ByteOrder::Dcba: r0 = swapBytes(lo); r1 = swapBytes(hi); break;
            default: r0 = hi; r1 = lo; break;
            }
        }

        std::uint32_t join32(std::uint16_t r0, std::uint16_t r1, ByteOrder order)
        {
            std::uint16_t hi = r0;
            std::uint16_t lo = r1;
            switch (order)
            {
            case ByteOrder::Cdab: hi = r1; lo = r0; break;
            case ByteOrder::Badc: hi = swapBytes(r0); lo = swapBytes(r1); break;
            case ByteOrder::Dcba: hi = swapBytes(r1); lo = swapBytes(r0); break;
            default: break;
            }
            return (static_cast<std::uint32_t>(hi) << 16) | lo;
        }

        // FLOAT64 只按 ABCD 组合
        std::uint64_t join64(const std::uint16_t* registers)
        {
            std::uint64_t value = 0;
            for (int i = 0; i < 4; ++i) value = (value << 16) | registers[i];
            return value;
        }

        void split64(std::uint64_t value, std::uint16_t* registers)
        {
            for (int i = 3; i >= 0; --i)
            {
                registers[i] = static_cast<std::uint16_t>(value & 0xFFFF);
                value >>= 16;
            }
        }
    }

    double decodeRegisterRaw(const PointDef& pt, const std::uint16_t* registers)
    {
        switch (pt.dataType)
        {
        case DataType::Bool:
            return registers[0] ? 1.0 : 0.0;
        case DataType::Bit:
            return ((registers[0] >> pt.bitIndex) & 1u) ? 1.0 : 0.0;
        case DataType::Int16:
            return static_cast<std::int16_t>(registers[0]);
        case DataType::UInt16:
            return registers[0];
        case DataType::Int32:
            return static_cast<std::int32_t>(join32(registers[0], registers[1], pt.byteOrder));
        case DataType::UInt32:
            return join32(registers[0], registers[1], pt.byteOrder);
        case DataType::Float32:
        {
            const std::uint32_t bits = join32(registers[0], registers[1], pt.byteOrder);
            float value = 0.0F;
            std::memcpy(&value, &bits, sizeof(value));
            return value;
        }
        case DataType::Float64:
        {
            const std::uint64_t bits = join64(registers);
            double value = 0.0;
            std::memcpy(&value, &bits, sizeof(value));
            return value;
        }
        }
        return 0.0;
    }

    void encodeRegisterRaw(const PointDef& pt, std::uint16_t* registers, double raw)
    {
        switch (pt.dataType)
        {
        case DataType::Bool:
            registers[0] = raw != 0.0 ? 1 : 0;
            break;
        case DataType::Bit:
        {
            const std::uint16_t mask = static_cast<std::uint16_t>(1u << pt.bitIndex);
            registers[0] = raw != 0.0 ? static_cast<std::uint16_t>(registers[0] | mask)
                                      : static_cast<std::uint16_t>(registers[0] & ~mask);
            break;
        }
        case DataType::Int16:
        case DataType::UInt16:
            registers[0] = static_cast<std::uint16_t>(static_cast<std::int32_t>(std::lround(raw)));
            break;
        case DataType::Int32:
        case DataType::UInt32:
            split32(static_cast<std::uint32_t>(static_cast<std::int64_t>(std::llround(raw))), pt.byteOrder, registers[0],
                    registers[1]);
            break;
        case DataType::Float32:
        {
            const float single = static_cast<float>(raw);
            std::uint32_t bits = 0;
            std::memcpy(&bits, &single, sizeof(bits));
            split32(bits, pt.byteOrder, registers[0], registers[1]);
            break;
        }
        case DataType::Float64:
        {
            std::uint64_t bits = 0;
            std::memcpy(&bits, &raw, sizeof(bits));
            split64(bits, registers);
            break;
        }
        }
    }

    double toEngineering(const PointDef& pt, double raw) { return raw * pt.scale + pt.offset; }

    double fromEngineering(const PointDef& pt, double engineering)
    {
        return (engineering - pt.offset) / pt.scale;
    }
}

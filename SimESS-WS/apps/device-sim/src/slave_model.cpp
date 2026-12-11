#include "slave_model.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace simess::sim
{
    namespace
    {
        using simess::core::ByteOrder;
        using simess::core::DataType;
        using simess::core::PointDef;
        using simess::proto::Bytes;
        using simess::proto::FunctionCode;

        constexpr std::size_t kInvalidIndex = std::numeric_limits<std::size_t>::max();

        double baseForUnit(const std::string& unit)
        {
            if (unit == "V") return 3.65;
            if (unit == "℃") return 25.0;
            if (unit == "%") return 50.0;
            return 0.0;
        }

        double stepForUnit(const std::string& unit)
        {
            if (unit == "V") return 0.002;
            if (unit == "℃") return 0.2;
            if (unit == "%") return 0.1;
            if (unit == "kW") return 1.0;
            return 0.0;
        }

        bool isBitType(DataType type) { return type == DataType::Bool || type == DataType::Bit; }

        bool isCoilFunction(std::uint8_t fc) { return fc == 1 || fc == 5 || fc == 15; }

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

        // FLOAT64 只按 ABCD 组合，M1 不支持其他顺序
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

        Bytes exceptionResponse(std::uint8_t rawFc, std::uint8_t code)
        {
            return Bytes{static_cast<std::uint8_t>(rawFc | 0x80), code};
        }

        void appendBE16(Bytes& out, std::uint16_t value)
        {
            out.push_back(static_cast<std::uint8_t>(value >> 8));
            out.push_back(static_cast<std::uint8_t>(value & 0xFF));
        }
    }

    SlaveModel::SlaveModel(const simess::core::PointTable& table, std::uint32_t seed) : random_(seed)
    {
        std::unordered_map<std::string, std::size_t> indexByDeviceId;
        for (const simess::core::DeviceConfig& dev : table.devices)
        {
            // M1 只模拟 Modbus TCP 从站，RTU 设备留给后续阶段
            if (dev.protocol != simess::core::Protocol::ModbusTcp) continue;
            indexByDeviceId[dev.deviceId] = devices_.size();
            indexByUnit_[dev.unitId] = devices_.size();

            DeviceState state;
            state.deviceId = dev.deviceId;
            state.unitId = dev.unitId;
            devices_.push_back(std::move(state));
        }

        points_ = table.points;
        for (std::size_t i = 0; i < points_.size(); ++i)
        {
            const PointDef& pt = points_[i];
            const auto device = indexByDeviceId.find(pt.deviceId);
            if (device == indexByDeviceId.end()) continue;

            RegisterBank& bank = devices_[device->second].bank;
            markMapped(pt, bank);
            initializePoint(pt, bank);
            pointsById_[pt.pointId] = PointRef{device->second, i};
        }
    }

    std::size_t SlaveModel::deviceIndexFor(std::uint8_t unitId) const
    {
        const auto it = indexByUnit_.find(unitId);
        return it == indexByUnit_.end() ? kInvalidIndex : it->second;
    }

    bool SlaveModel::hasUnit(std::uint8_t unitId) const { return deviceIndexFor(unitId) != kInvalidIndex; }

    void SlaveModel::markMapped(const PointDef& pt, RegisterBank& bank) const
    {
        std::vector<std::uint8_t>* mapped = &bank.mappedHolding;
        std::size_t count = 1;
        if (isCoilFunction(pt.fc))
        {
            mapped = &bank.mappedCoil;
        }
        else if (pt.fc == 2)
        {
            mapped = &bank.mappedDiscrete;
        }
        else if (pt.fc == 4)
        {
            mapped = &bank.mappedInput;
            count = std::max(simess::core::registerCount(pt.dataType), 1);
        }
        else
        {
            count = std::max(simess::core::registerCount(pt.dataType), 1);
        }

        for (std::size_t i = 0; i < count; ++i) (*mapped)[pt.address + i] = 1;
    }

    void SlaveModel::initializePoint(const PointDef& pt, RegisterBank& bank) const
    {
        if (isBitType(pt.dataType)) return;
        if (pt.fc != 3 && pt.fc != 4) return;
        if (stepForUnit(pt.unit) <= 0.0) return;
        writeEngineering(pt, bank, baseForUnit(pt.unit));
    }

    double SlaveModel::readEngineering(const PointDef& pt, const RegisterBank& bank) const
    {
        const bool holding = pt.fc == 3 || pt.fc == 6 || pt.fc == 16;
        const std::vector<std::uint16_t>& registers = holding ? bank.holdingRegisters : bank.inputRegisters;

        double raw = 0.0;
        switch (pt.dataType)
        {
        case DataType::Bool:
            raw = (isCoilFunction(pt.fc) ? bank.coils[pt.address] : bank.discreteInputs[pt.address]) ? 1.0 : 0.0;
            break;
        case DataType::Bit:
            raw = ((registers[pt.address] >> pt.bitIndex) & 1u) ? 1.0 : 0.0;
            break;
        case DataType::Int16:
            raw = static_cast<std::int16_t>(registers[pt.address]);
            break;
        case DataType::UInt16:
            raw = registers[pt.address];
            break;
        case DataType::Int32:
            raw = static_cast<std::int32_t>(join32(registers[pt.address], registers[pt.address + 1], pt.byteOrder));
            break;
        case DataType::UInt32:
            raw = join32(registers[pt.address], registers[pt.address + 1], pt.byteOrder);
            break;
        case DataType::Float32:
        {
            const std::uint32_t bits = join32(registers[pt.address], registers[pt.address + 1], pt.byteOrder);
            float value = 0.0F;
            std::memcpy(&value, &bits, sizeof(value));
            raw = value;
            break;
        }
        case DataType::Float64:
        {
            const std::uint64_t bits = join64(&registers[pt.address]);
            double value = 0.0;
            std::memcpy(&value, &bits, sizeof(value));
            raw = value;
            break;
        }
        }
        return raw * pt.scale + pt.offset;
    }

    void SlaveModel::writeEngineering(const PointDef& pt, RegisterBank& bank, double value) const
    {
        std::vector<std::uint16_t>& registers = (pt.fc == 3 || pt.fc == 6 || pt.fc == 16) ? bank.holdingRegisters
                                                                                         : bank.inputRegisters;
        const double scaled = (value - pt.offset) / pt.scale;

        switch (pt.dataType)
        {
        case DataType::Bool:
        {
            const bool on = scaled != 0.0;
            if (isCoilFunction(pt.fc)) bank.coils[pt.address] = on ? 1 : 0;
            else bank.discreteInputs[pt.address] = on ? 1 : 0;
            break;
        }
        case DataType::Bit:
        {
            const bool on = scaled != 0.0;
            const std::uint16_t mask = static_cast<std::uint16_t>(1u << pt.bitIndex);
            const std::uint16_t current = registers[pt.address];
            registers[pt.address] = on ? static_cast<std::uint16_t>(current | mask)
                                       : static_cast<std::uint16_t>(current & ~mask);
            break;
        }
        case DataType::Int16:
        case DataType::UInt16:
            registers[pt.address] = static_cast<std::uint16_t>(static_cast<std::int32_t>(std::lround(scaled)));
            break;
        case DataType::Int32:
        case DataType::UInt32:
        {
            const std::uint32_t bits = static_cast<std::uint32_t>(static_cast<std::int64_t>(std::llround(scaled)));
            split32(bits, pt.byteOrder, registers[pt.address], registers[pt.address + 1]);
            break;
        }
        case DataType::Float32:
        {
            const float single = static_cast<float>(scaled);
            std::uint32_t bits = 0;
            std::memcpy(&bits, &single, sizeof(bits));
            split32(bits, pt.byteOrder, registers[pt.address], registers[pt.address + 1]);
            break;
        }
        case DataType::Float64:
        {
            std::uint64_t bits = 0;
            std::memcpy(&bits, &scaled, sizeof(bits));
            split64(bits, &registers[pt.address]);
            break;
        }
        }
    }

    simess::proto::Bytes SlaveModel::handleRequest(std::uint8_t unitId, const simess::proto::Bytes& request)
    {
        if (faults_.silent) return {};

        const std::size_t index = deviceIndexFor(unitId);
        if (index == kInvalidIndex) return {}; // 未知从站不响应

        const std::uint8_t rawFc = request.empty() ? 0 : request[0];
        if (faults_.forceException) return exceptionResponse(rawFc, faults_.exceptionCode);
        if (request.empty()) return exceptionResponse(rawFc, 3);

        const simess::proto::PduParseResult parsed = simess::proto::parseRequestPdu(request);
        if (parsed.status != simess::proto::ParseStatus::Ok) return exceptionResponse(rawFc, 3);

        RegisterBank& bank = devices_[index].bank;

        if (const auto* read = std::get_if<simess::proto::ReadRequest>(&parsed.request))
        {
            const bool bits = read->fc == FunctionCode::ReadCoils || read->fc == FunctionCode::ReadDiscreteInputs;
            const std::vector<std::uint8_t>& mapped = bits
                                                          ? (read->fc == FunctionCode::ReadCoils ? bank.mappedCoil
                                                                                                 : bank.mappedDiscrete)
                                                          : (read->fc == FunctionCode::ReadHoldingRegisters
                                                                 ? bank.mappedHolding
                                                                 : bank.mappedInput);
            for (std::uint32_t i = 0; i < read->quantity; ++i)
            {
                if (!mapped[read->address + i]) return exceptionResponse(rawFc, 2);
            }

            Bytes response;
            response.push_back(rawFc);
            if (bits)
            {
                const std::vector<std::uint8_t>& area =
                    read->fc == FunctionCode::ReadCoils ? bank.coils : bank.discreteInputs;
                const std::size_t byteCount = (static_cast<std::size_t>(read->quantity) + 7) / 8;
                response.push_back(static_cast<std::uint8_t>(byteCount));
                for (std::size_t byteIndex = 0; byteIndex < byteCount; ++byteIndex)
                {
                    std::uint8_t packed = 0;
                    for (std::size_t bit = 0; bit < 8; ++bit)
                    {
                        const std::size_t offset = byteIndex * 8 + bit;
                        if (offset >= read->quantity) break;
                        if (area[read->address + offset]) packed = static_cast<std::uint8_t>(packed | (1u << bit));
                    }
                    response.push_back(packed);
                }
            }
            else
            {
                const std::vector<std::uint16_t>& area =
                    read->fc == FunctionCode::ReadHoldingRegisters ? bank.holdingRegisters : bank.inputRegisters;
                response.push_back(static_cast<std::uint8_t>(read->quantity * 2));
                for (std::uint16_t i = 0; i < read->quantity; ++i) appendBE16(response, area[read->address + i]);
            }
            return response;
        }

        if (const auto* writeSingle = std::get_if<simess::proto::WriteSingleRequest>(&parsed.request))
        {
            const bool coil = writeSingle->fc == FunctionCode::WriteSingleCoil;
            const std::vector<std::uint8_t>& mapped = coil ? bank.mappedCoil : bank.mappedHolding;
            if (!mapped[writeSingle->address]) return exceptionResponse(rawFc, 2);

            if (!faults_.rejectWrites)
            {
                if (coil) bank.coils[writeSingle->address] = writeSingle->value == 0xFF00 ? 1 : 0;
                else bank.holdingRegisters[writeSingle->address] = writeSingle->value;
            }

            Bytes response;
            response.push_back(rawFc);
            appendBE16(response, writeSingle->address);
            appendBE16(response, writeSingle->value);
            return response;
        }

        if (const auto* writeMultiple = std::get_if<simess::proto::WriteMultipleRequest>(&parsed.request))
        {
            const bool coils = writeMultiple->fc == FunctionCode::WriteMultipleCoils;
            const std::vector<std::uint8_t>& mapped = coils ? bank.mappedCoil : bank.mappedHolding;
            for (std::uint32_t i = 0; i < writeMultiple->quantity; ++i)
            {
                if (!mapped[writeMultiple->address + i]) return exceptionResponse(rawFc, 2);
            }

            if (!faults_.rejectWrites)
            {
                if (coils)
                {
                    for (std::uint32_t i = 0; i < writeMultiple->quantity; ++i)
                    {
                        const std::uint8_t bit = (writeMultiple->data[i / 8] >> (i % 8)) & 1u;
                        bank.coils[writeMultiple->address + i] = bit;
                    }
                }
                else
                {
                    for (std::uint32_t i = 0; i < writeMultiple->quantity; ++i)
                    {
                        bank.holdingRegisters[writeMultiple->address + i] = static_cast<std::uint16_t>(
                            (writeMultiple->data[i * 2] << 8) | writeMultiple->data[i * 2 + 1]);
                    }
                }
            }

            Bytes response;
            response.push_back(rawFc);
            appendBE16(response, writeMultiple->address);
            appendBE16(response, writeMultiple->quantity);
            return response;
        }

        return exceptionResponse(rawFc, 1);
    }

    void SlaveModel::tick()
    {
        for (const PointDef& pt : points_)
        {
            const double step = stepForUnit(pt.unit);
            if (step <= 0.0 || isBitType(pt.dataType)) continue;
            if (pt.fc != 3 && pt.fc != 4) continue;

            const PointRef ref = pointsById_.at(pt.pointId);
            RegisterBank& bank = devices_[ref.deviceIndex].bank;

            const double base = baseForUnit(pt.unit);
            const double current = readEngineering(pt, bank);
            // 用整数取模映射到 [-1, 1]，避免不同标准库的浮点分布实现影响可复现性
            const double jitter = static_cast<double>(random_() % 2001u) / 1000.0 - 1.0;
            double next = current + jitter * step;

            const double range = std::max(std::fabs(base) * 0.05, step * 10.0);
            double low = base - range;
            double high = base + range;
            if (pt.limitLolo) low = std::max(low, *pt.limitLolo);
            if (pt.limitHihi) high = std::min(high, *pt.limitHihi);
            if (low > high)
            {
                low = base;
                high = base;
            }
            next = std::min(std::max(next, low), high);

            writeEngineering(pt, bank, next);
        }
    }

    bool SlaveModel::setEngineeringValue(const std::string& pointId, double value)
    {
        const auto it = pointsById_.find(pointId);
        if (it == pointsById_.end()) return false;
        writeEngineering(point(it->second), bankOf(it->second), value);
        return true;
    }

    bool SlaveModel::engineeringValue(const std::string& pointId, double& out) const
    {
        const auto it = pointsById_.find(pointId);
        if (it == pointsById_.end()) return false;
        out = readEngineering(point(it->second), bankOf(it->second));
        return true;
    }
}

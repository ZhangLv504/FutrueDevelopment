#include "simess/proto/modbus.h"

namespace simess::proto
{
    namespace
    {
        void appendBE16(Bytes& out, std::uint16_t value)
        {
            out.push_back(static_cast<std::uint8_t>(value >> 8));
            out.push_back(static_cast<std::uint8_t>(value & 0xFF));
        }

        std::uint16_t readBE16(const Bytes& data, std::size_t offset)
        {
            return static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[offset]) << 8) | data[offset + 1]);
        }

        bool isReadFunction(std::uint8_t fc) { return fc >= 1 && fc <= 4; }
        bool isWriteSingle(std::uint8_t fc) { return fc == 5 || fc == 6; }
        bool isWriteMultiple(std::uint8_t fc) { return fc == 15 || fc == 16; }
        bool isBitFunction(std::uint8_t fc) { return fc == 1 || fc == 2 || fc == 5 || fc == 15; }

        PduParseResult incomplete()
        {
            PduParseResult result;
            result.status = ParseStatus::Incomplete;
            return result;
        }

        PduParseResult malformed(std::string message)
        {
            PduParseResult result;
            result.status = ParseStatus::Malformed;
            result.message = std::move(message);
            return result;
        }
    }

    std::uint16_t crc16Modbus(const std::uint8_t* data, std::size_t size)
    {
        std::uint16_t crc = 0xFFFF;
        for (std::size_t i = 0; i < size; ++i)
        {
            crc = static_cast<std::uint16_t>(crc ^ data[i]);
            for (int bit = 0; bit < 8; ++bit)
            {
                crc = (crc & 1) ? static_cast<std::uint16_t>((crc >> 1) ^ 0xA001)
                                : static_cast<std::uint16_t>(crc >> 1);
            }
        }
        return crc;
    }

    std::uint16_t crc16Modbus(const Bytes& data) { return crc16Modbus(data.data(), data.size()); }

    bool encodeReadRequest(FunctionCode fc, std::uint16_t address, std::uint16_t quantity, Bytes& out)
    {
        const std::uint8_t raw = static_cast<std::uint8_t>(fc);
        if (!isReadFunction(raw)) return false;
        const std::uint16_t limit = isBitFunction(raw) ? kMaxReadBits : kMaxReadRegisters;
        if (quantity < 1 || quantity > limit) return false;

        Bytes pdu;
        pdu.push_back(raw);
        appendBE16(pdu, address);
        appendBE16(pdu, quantity);
        out = std::move(pdu);
        return true;
    }

    bool encodeWriteSingleRequest(FunctionCode fc, std::uint16_t address, std::uint16_t value, Bytes& out)
    {
        const std::uint8_t raw = static_cast<std::uint8_t>(fc);
        if (!isWriteSingle(raw)) return false;
        // 线圈只接受 0xFF00 与 0x0000，其他值从站会回异常码 03
        if (raw == 5 && value != 0xFF00 && value != 0x0000) return false;

        Bytes pdu;
        pdu.push_back(raw);
        appendBE16(pdu, address);
        appendBE16(pdu, value);
        out = std::move(pdu);
        return true;
    }

    bool encodeWriteMultipleRequest(FunctionCode fc, std::uint16_t address, std::uint16_t quantity,
                                    const Bytes& data, Bytes& out)
    {
        const std::uint8_t raw = static_cast<std::uint8_t>(fc);
        if (!isWriteMultiple(raw)) return false;

        if (raw == 15)
        {
            if (quantity < 1 || quantity > kMaxWriteBits) return false;
            if (data.size() != (static_cast<std::size_t>(quantity) + 7) / 8) return false;
        }
        else
        {
            if (quantity < 1 || quantity > kMaxWriteRegisters) return false;
            if (data.size() != static_cast<std::size_t>(quantity) * 2) return false;
        }
        // 功能码 + 起始地址 + 数量 + 字节数 共 6 字节，其余是数据
        if (data.size() + 6 > kMaxPduSize) return false;

        Bytes pdu;
        pdu.push_back(raw);
        appendBE16(pdu, address);
        appendBE16(pdu, quantity);
        pdu.push_back(static_cast<std::uint8_t>(data.size()));
        pdu.insert(pdu.end(), data.begin(), data.end());
        out = std::move(pdu);
        return true;
    }

    PduParseResult parseRequestPdu(const Bytes& pdu)
    {
        if (pdu.empty()) return incomplete();
        const std::uint8_t raw = pdu[0];
        if (raw & 0x80) return malformed("请求功能码不应带 0x80");

        if (isReadFunction(raw) || isWriteSingle(raw))
        {
            if (pdu.size() < 5) return incomplete();
            if (pdu.size() > 5) return malformed("读写单点请求长度应为 5 字节");

            const std::uint16_t address = readBE16(pdu, 1);
            const std::uint16_t value = readBE16(pdu, 3);
            if (isReadFunction(raw))
            {
                const std::uint16_t limit = isBitFunction(raw) ? kMaxReadBits : kMaxReadRegisters;
                if (value < 1 || value > limit) return malformed("读数量超出上限");
                PduParseResult result;
                result.status = ParseStatus::Ok;
                result.request = ReadRequest{static_cast<FunctionCode>(raw), address, value};
                return result;
            }

            if (raw == 5 && value != 0xFF00 && value != 0x0000) return malformed("写线圈的值只能是 0xFF00 或 0x0000");
            PduParseResult result;
            result.status = ParseStatus::Ok;
            result.request = WriteSingleRequest{static_cast<FunctionCode>(raw), address, value};
            return result;
        }

        if (isWriteMultiple(raw))
        {
            if (pdu.size() < 6) return incomplete();
            const std::uint16_t address = readBE16(pdu, 1);
            const std::uint16_t quantity = readBE16(pdu, 3);
            const std::size_t byteCount = pdu[5];
            if (pdu.size() < 6 + byteCount) return incomplete();
            if (pdu.size() > 6 + byteCount) return malformed("写多点请求长度与字节数字段不符");

            if (raw == 15)
            {
                if (quantity < 1 || quantity > kMaxWriteBits) return malformed("写线圈数量超出上限");
                if (byteCount != (static_cast<std::size_t>(quantity) + 7) / 8) return malformed("字节数与数量不符");
            }
            else
            {
                if (quantity < 1 || quantity > kMaxWriteRegisters) return malformed("写寄存器数量超出上限");
                if (byteCount != static_cast<std::size_t>(quantity) * 2) return malformed("字节数与数量不符");
            }

            PduParseResult result;
            result.status = ParseStatus::Ok;
            result.request = WriteMultipleRequest{static_cast<FunctionCode>(raw), address, quantity,
                                                  Bytes(pdu.begin() + 6, pdu.begin() + 6 + byteCount)};
            return result;
        }

        return malformed("不支持的功能码 " + std::to_string(raw));
    }

    PduParseResult parseResponsePdu(const Bytes& pdu)
    {
        if (pdu.empty()) return incomplete();
        const std::uint8_t raw = pdu[0];

        if (raw & 0x80)
        {
            if (pdu.size() < 2) return incomplete();
            if (pdu.size() > 2) return malformed("异常响应长度应为 2 字节");
            PduParseResult result;
            result.status = ParseStatus::Ok;
            result.response = ExceptionResponse{static_cast<FunctionCode>(raw & 0x7F), pdu[1]};
            return result;
        }

        if (isReadFunction(raw))
        {
            if (pdu.size() < 2) return incomplete();
            const std::size_t byteCount = pdu[1];
            if (pdu.size() < 2 + byteCount) return incomplete();
            if (pdu.size() > 2 + byteCount) return malformed("读响应长度与字节数字段不符");
            // 寄存器数据必须成对出现，奇数字节说明帧结构已错位
            if (!isBitFunction(raw) && byteCount % 2 != 0) return malformed("寄存器数据字节数必须为偶数");

            PduParseResult result;
            result.status = ParseStatus::Ok;
            result.response = ReadResponse{static_cast<FunctionCode>(raw),
                                           Bytes(pdu.begin() + 2, pdu.begin() + 2 + byteCount)};
            return result;
        }

        if (isWriteSingle(raw) || isWriteMultiple(raw))
        {
            if (pdu.size() < 5) return incomplete();
            if (pdu.size() > 5) return malformed("写响应长度应为 5 字节");
            PduParseResult result;
            result.status = ParseStatus::Ok;
            result.response = WriteResponse{static_cast<FunctionCode>(raw), readBE16(pdu, 1), readBE16(pdu, 3)};
            return result;
        }

        return malformed("不支持的功能码 " + std::to_string(raw));
    }

    bool encodeTcpFrame(std::uint16_t transactionId, std::uint8_t unitId, const Bytes& pdu, Bytes& out)
    {
        if (pdu.empty() || pdu.size() > kMaxPduSize) return false;

        Bytes frame;
        frame.reserve(7 + pdu.size());
        appendBE16(frame, transactionId);
        appendBE16(frame, 0); // 协议标识固定为 0
        appendBE16(frame, static_cast<std::uint16_t>(1 + pdu.size())); // 单元标识 + PDU
        frame.push_back(unitId);
        frame.insert(frame.end(), pdu.begin(), pdu.end());
        out = std::move(frame);
        return true;
    }

    bool encodeRtuFrame(std::uint8_t unitId, const Bytes& pdu, Bytes& out)
    {
        if (pdu.empty() || pdu.size() > kMaxPduSize) return false;

        Bytes frame;
        frame.reserve(3 + pdu.size());
        frame.push_back(unitId);
        frame.insert(frame.end(), pdu.begin(), pdu.end());
        const std::uint16_t crc = crc16Modbus(frame);
        frame.push_back(static_cast<std::uint8_t>(crc & 0xFF)); // CRC 低字节在前
        frame.push_back(static_cast<std::uint8_t>(crc >> 8));
        out = std::move(frame);
        return true;
    }

    std::vector<TcpFrame> TcpFrameReader::feed(const std::uint8_t* data, std::size_t size)
    {
        buffer_.insert(buffer_.end(), data, data + size);
        std::vector<TcpFrame> frames;
        std::size_t offset = 0;

        while (buffer_.size() - offset >= 7)
        {
            const std::uint16_t protocolId = readBE16(buffer_, offset + 2);
            const std::uint16_t length = readBE16(buffer_, offset + 4);
            if (protocolId != 0 || length < 2 || length > 1 + kMaxPduSize)
            {
                // 长度字段不可信时无法继续切帧，只能整段丢弃等待重新同步
                errors_.push_back("MBAP 字段非法（协议标识 " + std::to_string(protocolId) + "，长度 " +
                                  std::to_string(length) + "），丢弃 " + std::to_string(buffer_.size() - offset) + " 字节");
                offset = buffer_.size();
                break;
            }

            const std::size_t frameSize = 6 + length;
            if (buffer_.size() - offset < frameSize) break;

            TcpFrame frame;
            frame.transactionId = readBE16(buffer_, offset);
            frame.unitId = buffer_[offset + 6];
            frame.pdu.assign(buffer_.begin() + offset + 7, buffer_.begin() + offset + frameSize);
            frames.push_back(std::move(frame));
            offset += frameSize;
        }

        buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<std::ptrdiff_t>(offset));
        return frames;
    }

    std::vector<TcpFrame> TcpFrameReader::feed(const Bytes& data) { return feed(data.data(), data.size()); }

    void TcpFrameReader::reset()
    {
        buffer_.clear();
        errors_.clear();
    }

    std::vector<RtuFrame> RtuFrameReader::feed(const std::uint8_t* data, std::size_t size)
    {
        buffer_.insert(buffer_.end(), data, data + size);
        std::vector<RtuFrame> frames;
        std::size_t offset = 0;

        while (buffer_.size() - offset >= 2)
        {
            const std::size_t remaining = buffer_.size() - offset;
            const std::uint8_t rawFc = buffer_[offset + 1];
            std::size_t frameSize = 0;

            if (kind_ == FrameKind::Response)
            {
                if (rawFc & 0x80)
                {
                    frameSize = 4;
                }
                else if (isReadFunction(rawFc))
                {
                    if (remaining < 3) break; // 字节数字段还没到齐
                    frameSize = 3 + buffer_[offset + 2] + 2;
                }
                else if (isWriteSingle(rawFc) || isWriteMultiple(rawFc))
                {
                    frameSize = 8;
                }
                else
                {
                    errors_.push_back("响应功能码非法（" + std::to_string(rawFc) + "），从下一字节重新同步");
                    ++offset;
                    continue;
                }
            }
            else
            {
                if (rawFc >= 1 && rawFc <= 6)
                {
                    frameSize = 8;
                }
                else if (isWriteMultiple(rawFc))
                {
                    if (remaining < 7) break;
                    frameSize = 7 + buffer_[offset + 6] + 2;
                }
                else
                {
                    errors_.push_back("请求功能码非法（" + std::to_string(rawFc) + "），从下一字节重新同步");
                    ++offset;
                    continue;
                }
            }

            if (frameSize > kMaxRtuFrameSize)
            {
                errors_.push_back("候选帧长度 " + std::to_string(frameSize) + " 超出单帧上限，从下一字节重新同步");
                ++offset;
                continue;
            }
            if (remaining < frameSize) break;

            const std::uint16_t expected = crc16Modbus(buffer_.data() + offset, frameSize - 2);
            const std::uint16_t actual = static_cast<std::uint16_t>(
                buffer_[offset + frameSize - 2] | (static_cast<std::uint16_t>(buffer_[offset + frameSize - 1]) << 8));
            if (expected != actual)
            {
                errors_.push_back("CRC 校验失败，从下一字节重新同步");
                ++offset;
                continue;
            }

            RtuFrame frame;
            frame.unitId = buffer_[offset];
            frame.pdu.assign(buffer_.begin() + offset + 1, buffer_.begin() + offset + frameSize - 2);
            frames.push_back(std::move(frame));
            offset += frameSize;
        }

        // 等待中的字节只会是不足一帧的半帧，候选帧长度已限制在单帧上限内，缓冲不会无限增长
        buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<std::ptrdiff_t>(offset));
        return frames;
    }

    std::vector<RtuFrame> RtuFrameReader::feed(const Bytes& data) { return feed(data.data(), data.size()); }

    void RtuFrameReader::reset()
    {
        buffer_.clear();
        errors_.clear();
    }
}

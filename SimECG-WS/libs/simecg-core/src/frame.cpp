#include "simecg/core/frame.h"

#include "simecg/core/byte_io.h"

// 报文协议编解码实现，所有方向的规则都集中在本文件：
//   信封：6 Byte 固定头 + payloadLength Byte 报文体 + 4 Byte CRC32，多字节字段统一小端
//   波形体：21 Byte 固定头（sequence / firstSampleIndex / channelCount / samplesPerChannel）
//           + 交织的 int16 样本
//   命令体：kCommandBodySize = 5 Byte（4 Byte requestId + 1 Byte 结果码）
// 编码原则：先做字段自洽性校验，不合法返回空 vector；解码原则：长度 → 同步字/版本/类型
// → 长度一致性 → 载荷 → CRC32，任一不过即整包拒绝。
namespace simecg::core
{
    // 将 Packet 序列化为整包字节流：固定信封头 + 载荷 + CRC32，多字节字段统一小端。
    std::vector<std::uint8_t> encodePacket(const Packet& packet)
    {
        // 1) 字段自洽性校验：同步字、版本、类型、载荷上限，任一不合法都返回空 vector
        if (packet.magic != kMagic)
        {
            return {};
        }
        if (packet.protocolVersion != kProtocolVersion)
        {
            return {};
        }
        if (!isValidMessageType(packet.type))
        {
            return {};
        }
        if (packet.payload.size() > kMaxPayloadSize)
        {
            return {};
        }

        // 2) 固定信封头按协议顺序写入 6 Byte：magic 2 + type 1 + version 1 + length 2
        //    length 由载荷实际字节数推导，调用方填写的 packet.length 不参与编码
        std::vector<std::uint8_t> data;
        data.reserve(kHeaderSize + packet.payload.size() + kCrcSize);
        data.push_back(packet.magic[0]);
        data.push_back(packet.magic[1]);
        data.push_back(static_cast<std::uint8_t>(packet.type));
        data.push_back(packet.protocolVersion);
        appendLittleEndian<std::uint16_t>(data, static_cast<std::uint16_t>(packet.payload.size()));

        // 3) 报文体原样追加：内部字段的字节序由各自的编码函数负责
        data.insert(data.end(), packet.payload.begin(), packet.payload.end());

        // 4) CRC 覆盖 [0, 头 + 载荷末尾)，校验值自身不计入，按小端追加 4 Byte
        const std::uint32_t crc32 = calcCrc32(data.data(), data.size());
        appendLittleEndian<std::uint32_t>(data, crc32);

        return data;
    }

    // 从整包字节流还原 Packet：长度、同步字、版本、类型、CRC 任一校验失败都返回 nullopt。
    std::optional<Packet> decodePacket(const std::vector<std::uint8_t>& rawData)
    {
        // 1) 长度不足最小报文时直接拒绝，避免后续按下标取字节越界
        if (rawData.size() < kMinPacketSize)
        {
            return std::nullopt;
        }

        // 2) 同步字、类型、版本是最便宜的校验，放在最前面，错包不再继续解析
        if (rawData[0] != kMagic[0] || rawData[1] != kMagic[1])
        {
            return std::nullopt;
        }
        const auto type = static_cast<MessageType>(rawData[2]);
        if (!isValidMessageType(type))
        {
            return std::nullopt;
        }
        if (rawData[3] != kProtocolVersion)
        {
            return std::nullopt;
        }

        // 3) 读取 16 位载荷长度，与整包长度做一致性校验：先用减法防溢出，再比对字段
        std::size_t offset = 4;
        const std::uint16_t payloadLength = readLittleEndian<std::uint16_t>(rawData, offset);
        const std::size_t actualPayloadLength = rawData.size() - kMinPacketSize;
        if (actualPayloadLength > kMaxPayloadSize || payloadLength != actualPayloadLength)
        {
            return std::nullopt;
        }

        // 4) 一次性拷贝载荷，避免逐字节 push_back 反复扩容
        Packet packet;
        packet.magic = {rawData[0], rawData[1]};
        packet.type = type;
        packet.protocolVersion = rawData[3];
        packet.length = payloadLength;
        packet.payload.assign(rawData.begin() + static_cast<std::ptrdiff_t>(offset),
                              rawData.begin() +
                                  static_cast<std::ptrdiff_t>(offset + payloadLength));
        offset += payloadLength;

        // 5) CRC 覆盖 [0, 帧尾之前)，读出的值只用于比对，不参与计算
        packet.crc32 = readLittleEndian<std::uint32_t>(rawData, offset);
        const std::uint32_t expectedCrc = calcCrc32(rawData.data(), rawData.size() - kCrcSize);
        if (packet.crc32 != expectedCrc)
        {
            return std::nullopt;
        }

        return packet;
    }

    // 将 WaveformFrame 编码为波形报文体：21 Byte 固定头 + 交织的小端 int16 样本。
    std::vector<std::uint8_t> encodeWaveformBody(const WaveformFrame& frame)
    {
        // 1) 字段自洽性校验：通道数只接受 1 或 3、单通道样本数至少 1、样本总数与乘积一致
        if (frame.channelCount != 1 && frame.channelCount != 3)
        {
            return {};
        }
        if (frame.samplesPerChannel == 0)
        {
            return {};
        }
        const std::uint64_t expectedSamples =
            static_cast<std::uint64_t>(frame.channelCount) * frame.samplesPerChannel;
        if (frame.samples.size() != expectedSamples)
        {
            return {};
        }

        // 2) 报文体总长 = 固定头 + 样本数 × 2，超过载荷上限直接拒绝
        const std::uint64_t bodySize =
            kWaveformBodyHeaderSize + expectedSamples * sizeof(std::int16_t);
        if (bodySize > kMaxPayloadSize)
        {
            return {};
        }

        // 3) 写 21 Byte 固定头：sequence 8 + firstSampleIndex 8 + channelCount 1 + samplesPerChannel 4
        std::vector<std::uint8_t> out;
        out.reserve(static_cast<std::size_t>(bodySize));
        appendLittleEndian<std::uint64_t>(out, frame.sequence);
        appendLittleEndian<std::uint64_t>(out, frame.firstSampleIndex);
        out.push_back(frame.channelCount);
        appendLittleEndian<std::uint32_t>(out, frame.samplesPerChannel);

        // 4) 样本按容器顺序（采样时刻优先，通道交织）逐个写为小端 int16
        for (const std::int16_t sample : frame.samples)
        {
            appendLittleEndian<std::int16_t>(out, sample);
        }

        return out;
    }

    // 从波形报文体还原 WaveformFrame：长度不足、字段不一致或越界都返回 nullopt。
    std::optional<WaveformFrame> decodeWaveformBody(const std::vector<std::uint8_t>& payload)
    {
        // 1) 固定头都不够时直接拒绝，避免下面按固定偏移读字段时越界
        if (payload.size() < kWaveformBodyHeaderSize)
        {
            return std::nullopt;
        }

        // 2) 读出 21 Byte 固定头
        std::size_t offset = 0;
        WaveformFrame frame;
        frame.sequence = readLittleEndian<std::uint64_t>(payload, offset);
        frame.firstSampleIndex = readLittleEndian<std::uint64_t>(payload, offset);
        frame.channelCount = payload[offset++];
        frame.samplesPerChannel = readLittleEndian<std::uint32_t>(payload, offset);

        // 3) 字段合法性：通道数只接受 1 或 3、单通道样本数至少 1
        if (frame.channelCount != 1 && frame.channelCount != 3)
        {
            return std::nullopt;
        }
        if (frame.samplesPerChannel == 0)
        {
            return std::nullopt;
        }

        // 4) 报文体总长必须恰好等于 固定头 + 通道数 × 单通道样本数 × 2（用 64 位防乘法溢出）
        const std::uint64_t sampleCount =
            static_cast<std::uint64_t>(frame.channelCount) * frame.samplesPerChannel;
        const std::uint64_t expectedSize =
            kWaveformBodyHeaderSize + sampleCount * sizeof(std::int16_t);
        if (expectedSize != payload.size() || expectedSize > kMaxPayloadSize)
        {
            return std::nullopt;
        }

        // 5) 逐个小端读回 int16 样本，总数已在第 4 步确认不越界
        frame.samples.resize(static_cast<std::size_t>(sampleCount));
        for (std::size_t i = 0; i < frame.samples.size(); ++i)
        {
            frame.samples[i] = readLittleEndian<std::int16_t>(payload, offset);
        }

        return frame;
    }

    // 将 WaveformFrame 打包为完整波形报文：波形报文体作为信封载荷。
    std::vector<std::uint8_t> encodeWaveformPacket(const WaveformFrame& frame)
    {
        // 1) 先编码波形报文体：返回空说明波形字段不合法，直接透传失败
        std::vector<std::uint8_t> payload = encodeWaveformBody(frame);
        if (payload.empty())
        {
            return {};
        }

        // 2) 套上统一信封：type = WaveformFrame，length 与 CRC32 由 encodePacket 重算
        Packet packet;
        packet.type = MessageType::WaveformFrame;
        packet.payload = std::move(payload);
        return encodePacket(packet);
    }

    // 从 Packet 中校验类型并解析波形报文体。
    std::optional<WaveformFrame> decodeWaveformPacket(const Packet& packet)
    {
        // 1) 类型必须是波形帧，命令等其它报文不进入波形解析
        if (packet.type != MessageType::WaveformFrame)
        {
            return std::nullopt;
        }

        // 2) 交给报文体解析器完成字段与长度校验
        return decodeWaveformBody(packet.payload);
    }

    // 将命令报文体打包为完整命令报文：信封 type 取命令类型，载荷为 kCommandBodySize Byte。
    std::vector<std::uint8_t> encodeCommandPacket(MessageType type, const CommandBody& command)
    {
        // 1) 只允许命令类报文（Hello / Ack / Status / Error），WaveformFrame 走 encodeWaveformPacket
        if (!isCommandType(type))
        {
            return {};
        }

        // 2) 结果码必须是 Ok ~ Busy 内的已定义值，避免把越界枚举写到线上让对端无法解释
        if (!isValidResultCode(command.result))
        {
            return {};
        }

        // 3) 载荷按协议顺序写：requestId 小端 4 Byte，再追 1 Byte 结果码；整包 6 + 5 + 4 = 15 Byte
        Packet packet;
        packet.type = type;
        packet.payload.reserve(kCommandBodySize);
        appendLittleEndian<std::uint32_t>(packet.payload, command.requestId);
        packet.payload.push_back(static_cast<std::uint8_t>(command.result));
        return encodePacket(packet);
    }

    // 从 Packet 中校验类型并解析命令报文体（4 Byte requestId + 1 Byte 结果码）。
    std::optional<CommandBody> decodeCommandBody(const Packet& packet)
    {
        // 1) 类型必须是命令类，且载荷长度必须恰好等于 kCommandBodySize；长度不符直接整包拒绝
        if (!isCommandType(packet.type) || packet.payload.size() != kCommandBodySize)
        {
            return std::nullopt;
        }

        // 2) 先读 4 Byte 小端 requestId，结果码紧随其后占 1 Byte，按偏移取单字节而非再按 uint32 读
        std::size_t offset = 0;
        CommandBody command;
        command.requestId = readLittleEndian<std::uint32_t>(packet.payload, offset);
        command.result = static_cast<ResultCode>(packet.payload[offset]);

        // 3) 保留值 5~255 的语义未定义，在这里拦掉，避免越界结果码流到上层状态机
        if (!isValidResultCode(command.result))
        {
            return std::nullopt;
        }
        return command;
    }
} // namespace simecg::core
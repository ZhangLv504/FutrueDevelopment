// 帧编解码自测：覆盖统一信封、命令报文 v2（requestId + 结果码）与波形报文体的正常往返和异常拒绝。
// 自包含的 CHECK 宏，不依赖测试框架；由 CTest 以 simecg-core-tests 运行，失败数决定进程退出码。

#include <cstdint>
#include <cstdio>
#include <vector>

#include "simecg/core/frame.h"

using namespace simecg::core;

namespace
{
    int g_checks = 0;
    int g_failures = 0;

    // 记录一次断言结果：失败时打印表达式与位置，继续跑完其余用例
    void check(bool condition, const char* expression, const char* file, int line)
    {
        ++g_checks;
        if (condition)
        {
            return;
        }
        ++g_failures;
        std::printf("FAIL %s:%d  %s\n", file, line, expression);
    }

#define CHECK(condition) check((condition), #condition, __FILE__, __LINE__)

    // 构造一份合法波形帧：3 通道 × 4 样本，样本含正负值以覆盖有符号小端写读
    WaveformFrame makeWaveformFrame()
    {
        WaveformFrame frame;
        frame.sequence = 42;
        frame.firstSampleIndex = 1000;
        frame.channelCount = 3;
        frame.samplesPerChannel = 4;
        frame.samples = {1, -1, 300, -300, 32767, -32768, 0, 7, -7, 256, -256, 1234};
        return frame;
    }

    // 命令报文体长度应为 4 Byte requestId 加 1 Byte 结果码，协议版本保持 1
    void testCommandPacketLayout()
    {
        CHECK(kCommandBodySize == 5);
        CHECK(kProtocolVersion == 1);

        CommandBody command;
        command.requestId = 0x11223344;
        command.result = ResultCode::Ok;

        const std::vector<std::uint8_t> bytes = encodeCommandPacket(MessageType::Hello, command);
        CHECK(bytes.size() == 15);
        if (bytes.size() != 15)
        {
            return;
        }

        // 逐字节核对线上布局：信封头 6 Byte + requestId 小端 4 Byte + 结果码 1 Byte + CRC32 4 Byte
        CHECK(bytes[0] == 0xA5 && bytes[1] == 0x5A);
        CHECK(bytes[2] == static_cast<std::uint8_t>(MessageType::Hello));
        CHECK(bytes[3] == kProtocolVersion);
        CHECK(bytes[4] == 5 && bytes[5] == 0);
        CHECK(bytes[6] == 0x44 && bytes[7] == 0x33 && bytes[8] == 0x22 && bytes[9] == 0x11);
        CHECK(bytes[10] == 0);

        const std::optional<Packet> packet = decodePacket(bytes);
        CHECK(packet.has_value());
        if (!packet)
        {
            return;
        }
        CHECK(packet->type == MessageType::Hello);
        CHECK(packet->payload.size() == kCommandBodySize);

        const std::optional<CommandBody> decoded = decodeCommandBody(*packet);
        CHECK(decoded.has_value());
        if (!decoded)
        {
            return;
        }
        CHECK(decoded->requestId == 0x11223344);
        CHECK(decoded->result == ResultCode::Ok);
    }

    // Ok ~ Busy 每个结果码都能按原值往返，且 Ack / Error 两种命令类型都接受结果码
    void testCommandResultRoundTrip()
    {
        for (int i = 0; i <= static_cast<int>(ResultCode::Busy); ++i)
        {
            CommandBody command;
            command.requestId = 7;
            command.result = static_cast<ResultCode>(i);

            const MessageType type = (i % 2 == 0) ? MessageType::Ack : MessageType::Error;
            const std::vector<std::uint8_t> bytes = encodeCommandPacket(type, command);
            CHECK(bytes.size() == 15);

            const std::optional<Packet> packet = decodePacket(bytes);
            CHECK(packet.has_value());
            if (!packet)
            {
                continue;
            }
            const std::optional<CommandBody> decoded = decodeCommandBody(*packet);
            CHECK(decoded.has_value());
            if (!decoded)
            {
                continue;
            }
            CHECK(decoded->requestId == 7);
            CHECK(decoded->result == static_cast<ResultCode>(i));
        }
    }

    // 编码拒绝非命令类型（含波形帧与已取消的 4/5）和越界结果码
    void testEncodeCommandRejectsInvalid()
    {
        CommandBody command;
        command.requestId = 1;

        CHECK(encodeCommandPacket(MessageType::WaveformFrame, command).empty());
        CHECK(encodeCommandPacket(MessageType::Invalid, command).empty());
        CHECK(encodeCommandPacket(static_cast<MessageType>(4), command).empty());
        CHECK(encodeCommandPacket(static_cast<MessageType>(5), command).empty());
        CHECK(encodeCommandPacket(static_cast<MessageType>(8), command).empty());

        command.result = static_cast<ResultCode>(5);
        CHECK(encodeCommandPacket(MessageType::Hello, command).empty());
        command.result = static_cast<ResultCode>(255);
        CHECK(encodeCommandPacket(MessageType::Hello, command).empty());

        command.result = ResultCode::Unsupported;
        CHECK(encodeCommandPacket(MessageType::Hello, command).size() == 15);
    }

    // 解码拒绝旧版 4 Byte 载荷、长度不符、越界结果码与波形帧类型
    void testDecodeCommandRejectsMalformed()
    {
        Packet packet;
        packet.type = MessageType::Hello;

        // 旧版 4 Byte 命令体（只有 requestId）不应再被接受
        packet.payload = {1, 0, 0, 0};
        CHECK(!decodeCommandBody(packet).has_value());

        // 多 1 Byte 的 6 Byte 载荷同样拒绝
        packet.payload = {1, 0, 0, 0, 0, 0};
        CHECK(!decodeCommandBody(packet).has_value());

        // 5 Byte 但结果码落在保留区 5~255，拒绝而非透传
        packet.payload = {1, 0, 0, 0, 5};
        CHECK(!decodeCommandBody(packet).has_value());
        packet.payload = {1, 0, 0, 0, 255};
        CHECK(!decodeCommandBody(packet).has_value());

        // 边界值 Busy 合法
        packet.payload = {1, 0, 0, 0, static_cast<std::uint8_t>(ResultCode::Busy)};
        const std::optional<CommandBody> decoded = decodeCommandBody(packet);
        CHECK(decoded.has_value() && decoded->result == ResultCode::Busy);

        // 波形帧不作为命令解析
        const std::vector<std::uint8_t> waveBytes = encodeWaveformPacket(makeWaveformFrame());
        const std::optional<Packet> wavePacket = decodePacket(waveBytes);
        CHECK(wavePacket.has_value());
        if (wavePacket)
        {
            CHECK(!decodeCommandBody(*wavePacket).has_value());
            CHECK(decodeWaveformPacket(*wavePacket).has_value());
        }
    }

    // 报文类型与结果码分类函数：波形帧不算命令，4/5/8 等未定义值非法
    void testMessageTypeClassification()
    {
        CHECK(static_cast<std::uint8_t>(MessageType::WaveformFrame) == 1);
        CHECK(static_cast<std::uint8_t>(MessageType::Hello) == 2);
        CHECK(static_cast<std::uint8_t>(MessageType::Ack) == 3);
        CHECK(static_cast<std::uint8_t>(MessageType::Status) == 6);
        CHECK(static_cast<std::uint8_t>(MessageType::Error) == 7);

        CHECK(isValidMessageType(MessageType::WaveformFrame));
        CHECK(isValidMessageType(MessageType::Hello));
        CHECK(isValidMessageType(MessageType::Ack));
        CHECK(isValidMessageType(MessageType::Status));
        CHECK(isValidMessageType(MessageType::Error));
        CHECK(!isValidMessageType(MessageType::Invalid));
        CHECK(!isValidMessageType(static_cast<MessageType>(4)));
        CHECK(!isValidMessageType(static_cast<MessageType>(5)));
        CHECK(!isValidMessageType(static_cast<MessageType>(8)));
        CHECK(!isValidMessageType(static_cast<MessageType>(255)));

        CHECK(!isCommandType(MessageType::WaveformFrame));
        CHECK(isCommandType(MessageType::Hello));
        CHECK(isCommandType(MessageType::Ack));
        CHECK(isCommandType(MessageType::Status));
        CHECK(isCommandType(MessageType::Error));
        CHECK(!isCommandType(MessageType::Invalid));
        CHECK(!isCommandType(static_cast<MessageType>(4)));
        CHECK(!isCommandType(static_cast<MessageType>(5)));

        CHECK(isValidResultCode(ResultCode::Ok));
        CHECK(isValidResultCode(ResultCode::InvalidState));
        CHECK(isValidResultCode(ResultCode::BadParam));
        CHECK(isValidResultCode(ResultCode::Unsupported));
        CHECK(isValidResultCode(ResultCode::Busy));
        CHECK(!isValidResultCode(static_cast<ResultCode>(5)));
        CHECK(!isValidResultCode(static_cast<ResultCode>(255)));
    }

    // 信封解码：协议版本不匹配、篡改 CRC、截断或错同步字都整包拒绝
    void testPacketVersionAndCrc()
    {
        CommandBody command;
        command.requestId = 1;
        const std::vector<std::uint8_t> valid =
            encodeCommandPacket(MessageType::Hello, command);
        CHECK(decodePacket(valid).has_value());

        std::vector<std::uint8_t> wrongVersion = valid;
        wrongVersion[3] = 2;
        CHECK(!decodePacket(wrongVersion).has_value());

        std::vector<std::uint8_t> badCrc = valid;
        badCrc.back() ^= 0xFF;
        CHECK(!decodePacket(badCrc).has_value());

        std::vector<std::uint8_t> truncated = valid;
        truncated.pop_back();
        CHECK(!decodePacket(truncated).has_value());

        std::vector<std::uint8_t> badMagic = valid;
        badMagic[0] = 0x00;
        CHECK(!decodePacket(badMagic).has_value());
    }

    // 波形报文：3 通道 × 4 样本完整往返，字段与样本值逐一相等
    void testWaveformRoundTrip()
    {
        const WaveformFrame frame = makeWaveformFrame();
        const std::vector<std::uint8_t> bytes = encodeWaveformPacket(frame);
        CHECK(!bytes.empty());

        const std::optional<Packet> packet = decodePacket(bytes);
        CHECK(packet.has_value());
        if (!packet)
        {
            return;
        }
        const std::optional<WaveformFrame> decoded = decodeWaveformPacket(*packet);
        CHECK(decoded.has_value());
        if (!decoded)
        {
            return;
        }
        CHECK(decoded->sequence == frame.sequence);
        CHECK(decoded->firstSampleIndex == frame.firstSampleIndex);
        CHECK(decoded->channelCount == frame.channelCount);
        CHECK(decoded->samplesPerChannel == frame.samplesPerChannel);
        CHECK(decoded->samples == frame.samples);
    }

    // 波形报文编码：非法通道数、零样本数或样本数不匹配都返回空 vector
    void testWaveformEncodeRejectsInvalid()
    {
        WaveformFrame frame = makeWaveformFrame();
        frame.channelCount = 2;
        CHECK(encodeWaveformPacket(frame).empty());

        frame = makeWaveformFrame();
        frame.samplesPerChannel = 0;
        CHECK(encodeWaveformPacket(frame).empty());

        frame = makeWaveformFrame();
        frame.samples.pop_back();
        CHECK(encodeWaveformPacket(frame).empty());
    }
} // namespace

// 依次执行全部用例，打印检查总数与失败数，有失败时返回非 0 供 CTest 判定
int main()
{
    testCommandPacketLayout();
    testCommandResultRoundTrip();
    testEncodeCommandRejectsInvalid();
    testDecodeCommandRejectsMalformed();
    testMessageTypeClassification();
    testPacketVersionAndCrc();
    testWaveformRoundTrip();
    testWaveformEncodeRejectsInvalid();

    std::printf("checks=%d failures=%d\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
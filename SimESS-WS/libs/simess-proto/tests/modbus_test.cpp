#include "simess/proto/modbus.h"

#include <cstdio>
#include <string>
#include <variant>

using namespace simess::proto;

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

    Bytes fromHex(const std::string& text)
    {
        Bytes out;
        int high = -1;
        for (char c : text)
        {
            int value = -1;
            if (c >= '0' && c <= '9') value = c - '0';
            else if (c >= 'A' && c <= 'F') value = c - 'A' + 10;
            else if (c >= 'a' && c <= 'f') value = c - 'a' + 10;
            else continue;

            if (high < 0)
            {
                high = value;
            }
            else
            {
                out.push_back(static_cast<std::uint8_t>(high * 16 + value));
                high = -1;
            }
        }
        return out;
    }

    // CRC 测试向量取自 Doc/Modbus协议说明.md 第 12 节
    void testCrcVectors()
    {
        struct Vector
        {
            const char* frame;
            std::uint16_t crc;
        };
        const Vector vectors[] = {
            {"01 03 00 00 00 0A", 0xCDC5},
            {"01 04 00 00 00 02", 0xCB71},
            {"01 01 00 00 00 08", 0xCC3D},
            {"01 02 00 00 00 08", 0xCC79},
            {"01 05 00 00 FF 00", 0x3A8C},
            {"01 05 00 00 00 00", 0xCACD},
            {"01 06 00 01 00 03", 0x0B98},
            {"01 0F 00 00 00 08 01 FF", 0xD5BE},
            {"01 10 00 01 00 02 04 00 01 00 02", 0x62E2},
            {"01 03 02 00 01", 0x8479},
            {"01 03 04 00 01 00 02", 0x322A},
            {"01 83 02", 0xF1C0},
        };
        for (const Vector& vector : vectors) CHECK(crc16Modbus(fromHex(vector.frame)) == vector.crc);
    }

    void testEncodeRequests()
    {
        Bytes pdu;

        CHECK(encodeReadRequest(FunctionCode::ReadHoldingRegisters, 0, 10, pdu));
        CHECK(pdu == fromHex("03 00 00 00 0A"));

        CHECK(!encodeReadRequest(FunctionCode::ReadHoldingRegisters, 0, 126, pdu));
        CHECK(!encodeReadRequest(FunctionCode::ReadHoldingRegisters, 0, 0, pdu));
        CHECK(!encodeReadRequest(FunctionCode::ReadCoils, 0, 2001, pdu));
        CHECK(encodeReadRequest(FunctionCode::ReadCoils, 0, 2000, pdu));
        CHECK(!encodeReadRequest(FunctionCode::WriteSingleCoil, 0, 1, pdu));

        CHECK(encodeWriteSingleRequest(FunctionCode::WriteSingleCoil, 0, 0xFF00, pdu));
        CHECK(pdu == fromHex("05 00 00 FF 00"));
        CHECK(!encodeWriteSingleRequest(FunctionCode::WriteSingleCoil, 0, 0x0001, pdu));
        CHECK(encodeWriteSingleRequest(FunctionCode::WriteSingleRegister, 1, 3, pdu));
        CHECK(pdu == fromHex("06 00 01 00 03"));

        CHECK(encodeWriteMultipleRequest(FunctionCode::WriteMultipleRegisters, 1, 2, fromHex("00 01 00 02"), pdu));
        CHECK(pdu == fromHex("10 00 01 00 02 04 00 01 00 02"));
        CHECK(!encodeWriteMultipleRequest(FunctionCode::WriteMultipleRegisters, 1, 2, fromHex("00 01"), pdu));
        CHECK(!encodeWriteMultipleRequest(FunctionCode::WriteMultipleRegisters, 0, 124, Bytes(248, 0), pdu));
        CHECK(encodeWriteMultipleRequest(FunctionCode::WriteMultipleCoils, 0, 8, fromHex("FF"), pdu));
        CHECK(pdu == fromHex("0F 00 00 00 08 01 FF"));
    }

    void testEncodeFrames()
    {
        Bytes pdu;
        CHECK(encodeReadRequest(FunctionCode::ReadHoldingRegisters, 0, 10, pdu));

        Bytes tcp;
        CHECK(encodeTcpFrame(1, 1, pdu, tcp));
        CHECK(tcp == fromHex("00 01 00 00 00 06 01 03 00 00 00 0A"));

        Bytes rtu;
        CHECK(encodeRtuFrame(1, pdu, rtu));
        CHECK(rtu == fromHex("01 03 00 00 00 0A C5 CD"));

        CHECK(!encodeTcpFrame(1, 1, Bytes(), tcp));
        CHECK(!encodeRtuFrame(1, Bytes(kMaxPduSize + 1, 0), rtu));
    }

    void testParseResponse()
    {
        const PduParseResult read = parseResponsePdu(fromHex("03 02 00 01"));
        CHECK(read.status == ParseStatus::Ok);
        CHECK(std::holds_alternative<ReadResponse>(read.response));
        const ReadResponse& readResponse = std::get<ReadResponse>(read.response);
        CHECK(readResponse.fc == FunctionCode::ReadHoldingRegisters);
        CHECK(readResponse.data == fromHex("00 01"));

        const PduParseResult exception = parseResponsePdu(fromHex("83 02"));
        CHECK(exception.status == ParseStatus::Ok);
        CHECK(std::holds_alternative<ExceptionResponse>(exception.response));
        const ExceptionResponse& exceptionResponse = std::get<ExceptionResponse>(exception.response);
        CHECK(exceptionResponse.fc == FunctionCode::ReadHoldingRegisters);
        CHECK(exceptionResponse.exceptionCode == 2);

        const PduParseResult write = parseResponsePdu(fromHex("06 00 01 00 03"));
        CHECK(write.status == ParseStatus::Ok);
        CHECK(std::holds_alternative<WriteResponse>(write.response));
        const WriteResponse& writeResponse = std::get<WriteResponse>(write.response);
        CHECK(writeResponse.address == 1);
        CHECK(writeResponse.value == 3);

        CHECK(parseResponsePdu(fromHex("03 02 00 01 00")).status == ParseStatus::Malformed);
        CHECK(parseResponsePdu(fromHex("03 03 00 01 00")).status == ParseStatus::Malformed);
        CHECK(parseResponsePdu(fromHex("03 04 00 01")).status == ParseStatus::Incomplete);
        CHECK(parseResponsePdu(fromHex("63 02")).status == ParseStatus::Malformed);
        CHECK(parseResponsePdu(Bytes()).status == ParseStatus::Incomplete);
    }

    void testParseRequest()
    {
        const PduParseResult read = parseRequestPdu(fromHex("03 00 00 00 0A"));
        CHECK(read.status == ParseStatus::Ok);
        CHECK(std::holds_alternative<ReadRequest>(read.request));
        const ReadRequest& readRequest = std::get<ReadRequest>(read.request);
        CHECK(readRequest.fc == FunctionCode::ReadHoldingRegisters);
        CHECK(readRequest.address == 0);
        CHECK(readRequest.quantity == 10);

        const PduParseResult write = parseRequestPdu(fromHex("10 00 01 00 02 04 00 01 00 02"));
        CHECK(write.status == ParseStatus::Ok);
        CHECK(std::holds_alternative<WriteMultipleRequest>(write.request));
        const WriteMultipleRequest& writeRequest = std::get<WriteMultipleRequest>(write.request);
        CHECK(writeRequest.address == 1);
        CHECK(writeRequest.quantity == 2);
        CHECK(writeRequest.data == fromHex("00 01 00 02"));

        CHECK(parseRequestPdu(fromHex("03 00 00 00 7E")).status == ParseStatus::Malformed);
        CHECK(parseRequestPdu(fromHex("05 00 00 00 01")).status == ParseStatus::Malformed);
        CHECK(parseRequestPdu(fromHex("83 02")).status == ParseStatus::Malformed);
        CHECK(parseRequestPdu(fromHex("10 00 01 00 02 04 00 01")).status == ParseStatus::Incomplete);
    }

    void testTcpReader()
    {
        const Bytes frame = fromHex("00 01 00 00 00 06 01 03 00 00 00 0A");

        TcpFrameReader reader;
        std::vector<TcpFrame> frames = reader.feed(frame);
        CHECK(frames.size() == 1);
        CHECK(frames.front().transactionId == 1);
        CHECK(frames.front().unitId == 1);
        CHECK(frames.front().pdu == fromHex("03 00 00 00 0A"));

        // 逐字节喂入，验证半帧等待
        reader.reset();
        std::size_t count = 0;
        for (std::uint8_t byte : frame) count += reader.feed(&byte, 1).size();
        CHECK(count == 1);

        // 粘包：两帧一次到达
        reader.reset();
        Bytes two = frame;
        two.insert(two.end(), frame.begin(), frame.end());
        frames = reader.feed(two);
        CHECK(frames.size() == 2);
        CHECK(reader.errors().empty());

        // 长度字段非法时整段丢弃
        reader.reset();
        CHECK(reader.feed(fromHex("00 01 00 00 FF FF 01 03")).empty());
        CHECK(!reader.errors().empty());

        // 协议标识非 0
        reader.reset();
        CHECK(reader.feed(fromHex("00 01 00 01 00 06 01 03 00 00 00 0A")).empty());
        CHECK(!reader.errors().empty());
    }

    void testRtuReader()
    {
        const Bytes frame = fromHex("01 03 02 00 01 79 84");

        RtuFrameReader reader(FrameKind::Response);
        std::vector<RtuFrame> frames = reader.feed(frame);
        CHECK(frames.size() == 1);
        CHECK(frames.front().unitId == 1);
        CHECK(frames.front().pdu == fromHex("03 02 00 01"));

        reader.reset();
        std::size_t count = 0;
        for (std::uint8_t byte : frame) count += reader.feed(&byte, 1).size();
        CHECK(count == 1);

        // 载荷里出现一帧合法 RTU 帧的前缀时，不能被切成两帧
        Bytes embedded;
        CHECK(encodeRtuFrame(1, fromHex("03 06 01 03 02 00 01 79"), embedded));
        reader.reset();
        frames = reader.feed(embedded);
        CHECK(frames.size() == 1);
        CHECK(reader.errors().empty());
        const PduParseResult parsed = parseResponsePdu(frames.front().pdu);
        CHECK(parsed.status == ParseStatus::Ok);
        CHECK(std::get<ReadResponse>(parsed.response).data == fromHex("01 03 02 00 01 79"));

        // 坏 CRC 后接有效帧：丢弃坏帧并重新同步
        reader.reset();
        Bytes mixed = fromHex("01 03 02 00 01 00 00");
        mixed.insert(mixed.end(), frame.begin(), frame.end());
        frames = reader.feed(mixed);
        CHECK(frames.size() == 1);
        CHECK(frames.front().pdu == fromHex("03 02 00 01"));
        CHECK(!reader.errors().empty());

        // 半帧等待：长度不够时不产出帧，也不记错误
        reader.reset();
        CHECK(reader.feed(fromHex("01 03 02 00")).empty());
        CHECK(reader.errors().empty());
        frames = reader.feed(fromHex("01 79 84"));
        CHECK(frames.size() == 1);

        // 请求方向
        RtuFrameReader requestReader(FrameKind::Request);
        const std::vector<RtuFrame> requestFrames = requestReader.feed(fromHex("01 03 00 00 00 0A C5 CD"));
        CHECK(requestFrames.size() == 1);
        const PduParseResult request = parseRequestPdu(requestFrames.front().pdu);
        CHECK(request.status == ParseStatus::Ok);
        CHECK(std::holds_alternative<ReadRequest>(request.request));
    }
}

int main()
{
    testCrcVectors();
    testEncodeRequests();
    testEncodeFrames();
    testParseResponse();
    testParseRequest();
    testTcpReader();
    testRtuReader();

    std::printf("checks=%d failures=%d\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

#ifndef SIMESS_WS_MODBUS_H
#define SIMESS_WS_MODBUS_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace simess::proto
{
    using Bytes = std::vector<std::uint8_t>;

    enum class FunctionCode : std::uint8_t
    {
        ReadCoils = 1,
        ReadDiscreteInputs = 2,
        ReadHoldingRegisters = 3,
        ReadInputRegisters = 4,
        WriteSingleCoil = 5,
        WriteSingleRegister = 6,
        WriteMultipleCoils = 15,
        WriteMultipleRegisters = 16,
    };

    /// 单次请求的数量上限，超限会被从站以异常码 03 拒绝
    inline constexpr std::uint16_t kMaxReadBits = 2000;
    inline constexpr std::uint16_t kMaxReadRegisters = 125;
    inline constexpr std::uint16_t kMaxWriteBits = 1968;
    inline constexpr std::uint16_t kMaxWriteRegisters = 123;

    /// PDU 最大长度（功能码 1 + 数据 252）
    inline constexpr std::size_t kMaxPduSize = 253;
    /// RTU ADU 最大长度（地址 1 + PDU 253 + CRC 2）
    inline constexpr std::size_t kMaxRtuFrameSize = 256;

    /// CRC-16/MODBUS：poly 0xA001（反射），init 0xFFFF，低字节在前上线路
    std::uint16_t crc16Modbus(const std::uint8_t* data, std::size_t size);
    std::uint16_t crc16Modbus(const Bytes& data);

    // ---- 请求 ----

    struct ReadRequest
    {
        FunctionCode fc = FunctionCode::ReadHoldingRegisters;
        std::uint16_t address = 0;
        std::uint16_t quantity = 0;
    };

    struct WriteSingleRequest
    {
        FunctionCode fc = FunctionCode::WriteSingleRegister;
        std::uint16_t address = 0;
        std::uint16_t value = 0; ///< 线圈只能是 0xFF00 或 0x0000
    };

    struct WriteMultipleRequest
    {
        FunctionCode fc = FunctionCode::WriteMultipleRegisters;
        std::uint16_t address = 0;
        std::uint16_t quantity = 0;
        Bytes data; ///< 线圈按位打包，寄存器每项 2 字节高字节在前
    };

    using Request = std::variant<ReadRequest, WriteSingleRequest, WriteMultipleRequest>;

    /// 编码请求 PDU；功能码与数量不合法时返回 false 且不修改 out
    bool encodeReadRequest(FunctionCode fc, std::uint16_t address, std::uint16_t quantity, Bytes& out);
    bool encodeWriteSingleRequest(FunctionCode fc, std::uint16_t address, std::uint16_t value, Bytes& out);
    bool encodeWriteMultipleRequest(FunctionCode fc, std::uint16_t address, std::uint16_t quantity,
                                    const Bytes& data, Bytes& out);

    // ---- 响应 ----

    struct ReadResponse
    {
        FunctionCode fc = FunctionCode::ReadHoldingRegisters;
        Bytes data; ///< 读位为按位打包的原始字节，读寄存器为高字节在前的原始字节
    };

    struct WriteResponse
    {
        FunctionCode fc = FunctionCode::WriteSingleRegister;
        std::uint16_t address = 0;
        std::uint16_t value = 0; ///< 写单点为写入值，写多点为数量
    };

    struct ExceptionResponse
    {
        FunctionCode fc = FunctionCode::ReadHoldingRegisters; ///< 请求功能码，不含 0x80
        std::uint8_t exceptionCode = 0;
    };

    using Response = std::variant<ReadResponse, WriteResponse, ExceptionResponse>;

    enum class ParseStatus
    {
        Ok,         ///< 解析成功
        Incomplete, ///< 字节不足，等待更多数据
        Malformed,  ///< 字段非法，调用方应丢弃并重新同步
    };

    struct PduParseResult
    {
        ParseStatus status = ParseStatus::Incomplete;
        Request request;     ///< 仅 parseRequestPdu 且 Ok 时有效
        Response response;   ///< 仅 parseResponsePdu 且 Ok 时有效
        std::string message; ///< Malformed 时的原因
    };

    PduParseResult parseRequestPdu(const Bytes& pdu);
    PduParseResult parseResponsePdu(const Bytes& pdu);

    // ---- 帧封装 ----

    /// MBAP + PDU；PDU 超长时返回 false
    bool encodeTcpFrame(std::uint16_t transactionId, std::uint8_t unitId, const Bytes& pdu, Bytes& out);
    /// 地址 + PDU + CRC；PDU 超长时返回 false
    bool encodeRtuFrame(std::uint8_t unitId, const Bytes& pdu, Bytes& out);

    struct TcpFrame
    {
        std::uint16_t transactionId = 0;
        std::uint8_t unitId = 0;
        Bytes pdu;
    };

    struct RtuFrame
    {
        std::uint8_t unitId = 0;
        Bytes pdu;
    };

    enum class FrameKind
    {
        Request,  ///< 从站方向解析，主站发出的帧
        Response, ///< 主站方向解析，从站返回的帧
    };

    /// TCP 流式切帧：按 MBAP 长度字段切分，处理粘包与拆包
    class TcpFrameReader
    {
    public:
        std::vector<TcpFrame> feed(const std::uint8_t* data, std::size_t size);
        std::vector<TcpFrame> feed(const Bytes& data);

        /// 被丢弃的字节及原因，供上层计数与告警
        const std::vector<std::string>& errors() const { return errors_; }
        void reset();

    private:
        Bytes buffer_;
        std::vector<std::string> errors_;
    };

    /// RTU 流式切帧：无长度字段，靠帧结构推断长度并用 CRC 确认，失败时从下一字节重新同步
    class RtuFrameReader
    {
    public:
        explicit RtuFrameReader(FrameKind kind) : kind_(kind) {}

        std::vector<RtuFrame> feed(const std::uint8_t* data, std::size_t size);
        std::vector<RtuFrame> feed(const Bytes& data);

        const std::vector<std::string>& errors() const { return errors_; }
        void reset();

    private:
        FrameKind kind_;
        Bytes buffer_;
        std::vector<std::string> errors_;
    };
}

#endif // SIMESS_WS_MODBUS_H

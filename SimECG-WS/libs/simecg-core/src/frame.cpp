#include "simecg/core/frame.h"

#include <ios>
#include <iostream>
#include <ostream>
#include <array>
#include <cstdint>
#include <type_traits>

namespace simecg::core
{
    namespace
    {
        /**
         * @brief 将整型数值转换为小端序（Little-Endian）字节数组
         *        低位字节在前，高位字节在后（例如 0x1234 -> {0x34, 0x12}）
         *
         * @tparam T 整型类型（支持有符号与无符号整数）
         * @param value 待转换的数值
         * @return std::array<std::uint8_t, sizeof(T)> 转换后的字节数组
         */
        template <typename T>
        constexpr std::array<std::uint8_t, sizeof(T)> toLittleEndianBytes(T value)
        {
            static_assert(std::is_integral_v<T>, "T must be an integral type");

            // 转为等宽无符号类型，避免有符号负数右移时发生符号扩展或未定义行为
            using U = std::make_unsigned_t<T>;
            U uval = static_cast<U>(value);

            std::array<std::uint8_t, sizeof(T)> out{};
            for (std::size_t i = 0; i < sizeof(T); ++i)
            {
                // 从低位字节开始依次提取并顺序存入数组
                out[i] = static_cast<std::uint8_t>((uval >> (i * 8)) & 0xFF);
            }
            return out;
        }

        /**
         * @brief 将整型数值转换为大端序（Big-Endian / 网络字节序）字节数组
         *        高位字节在前，低位字节在后（例如 0x1234 -> {0x12, 0x34}）
         *
         * @tparam T 整型类型（支持有符号与无符号整数）
         * @param value 待转换的数值
         * @return std::array<std::uint8_t, sizeof(T)> 转换后的字节数组
         */
        template <typename T>
        constexpr std::array<std::uint8_t, sizeof(T)> toBigEndianBytes(T value)
        {
            static_assert(std::is_integral_v<T>, "T must be an integral type");

            // 转为等宽无符号类型，确保右移为逻辑右移（高位补 0）
            using U = std::make_unsigned_t<T>;
            U uval = static_cast<U>(value);

            std::array<std::uint8_t, sizeof(T)> out{};
            for (std::size_t i = 0; i < sizeof(T); ++i)
            {
                // 从低位字节开始提取，逆序填入数组末尾，最终形成高位在前的布局
                out[sizeof(T) - 1 - i] = static_cast<std::uint8_t>((uval >> (i * 8)) & 0xFF);
            }
            return out;
        }

        template <typename T>
        T readLittleEndian(const std::vector<std::uint8_t>& buf, std::size_t& offset)
        {
            static_assert(std::is_integral_v<T>, "T must be an integral type");
            using U = std::make_unsigned_t<T>;

            U uval = 0;
            for (std::size_t i = 0; i < sizeof(T); ++i)
            {
                uval |= static_cast<U>(buf[offset + i]) << (i * 8);
            }
            offset += sizeof(T);
            return static_cast<T>(uval);
        }

        template <typename T>
        T readBigEndian(const std::vector<std::uint8_t>& buf, std::size_t& offset)
        {
            static_assert(std::is_integral_v<T>, "T must be an integral type");
            using U = std::make_unsigned_t<T>;

            U uval = 0;
            for (std::size_t i = 0; i < sizeof(T); ++i)
            {
                uval = static_cast<U>((uval << 8) | buf[offset + i]);
            }
            offset += sizeof(T);
            return static_cast<T>(uval);
        }
    }

    /// 编码：将 Frame 结构体序列化为小端字节流
    std::vector<std::uint8_t> encodeFrame(const Frame& frame)
    {
        std::vector<std::uint8_t> data;
        // 当前 data 的索引
        int pos = 0;

        // 帧同步字
        // 字节数组没有大小端之分，按数组下标顺序直接写入和读取即可。
        // 字节序（大端/小端）只针对多字节数值类型（如 uint16_t、uint32_t、uint64_t、float）。std::array<std::uint8_t, 2> 本质上是两个独立的单字节，无论协议约定大端还是小端，它在线缆上的顺序永远是：
        //  第 0 字节：magic[0] → 0xA5
        //  第 1 字节：magic[1] → 0x5A
        if (frame.magic[0] != 0xA5 || frame.magic[1] != 0x5A)
        {
            std::cout << "magic error";
            return data;
        }
        data.push_back(frame.magic[0]);
        data.push_back(frame.magic[1]);

        // 协议版本号
        if (frame.protocolVersion != kProtocolVersion)
        {
            std::cout << "protocol version is error";
            return {};
        }
        data.push_back(frame.protocolVersion);

        // 序号
        auto byteSeq = toLittleEndianBytes(frame.sequent);
        data.insert(data.end(), byteSeq.begin(), byteSeq.end());

        // 采样起点
        auto byteFirstSampleIdx = toLittleEndianBytes(frame.sequent);
        data.insert(data.end(), byteFirstSampleIdx.begin(), byteFirstSampleIdx.end());

        // 通道数
        data.push_back(frame.channelCount);

        // 样本数
        auto byteSamplesPerChannel = toLittleEndianBytes(frame.samplesPerChannel);
        data.insert(data.end(), byteSamplesPerChannel.begin(), byteSamplesPerChannel.end());

        // 载荷长度
        auto bytePayloadLength = toLittleEndianBytes(frame.payloadLength);
        data.insert(data.end(), bytePayloadLength.begin(), bytePayloadLength.end());

        // 当前帧载荷
        data.insert(data.end(), frame.payload.begin(), frame.payload.end());

        // CRC校验
        auto byteCrc32 = toLittleEndianBytes(frame.crc32);
        data.insert(data.end(), byteCrc32.begin(), byteCrc32.end());

        return data;
    }

    /// 解码：从字节流解析为 Frame（校验失败或长度不足时返回 std::nullopt）
    std::optional<Frame> decodeFrame(const std::vector<std::uint8_t>& rawData)
    {
        Frame frame;

        //
        appendLittleEndian(rawData, frame.sequent);
    }
}

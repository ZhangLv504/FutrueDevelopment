#ifndef SIMECG_WS_BYTE_IO_H
#define SIMECG_WS_BYTE_IO_H

// 字节序与校验工具：小端整型与字节流互转、CRC-32 计算。
// 供 frame.cpp 的报文编解码与上层流式解帧共用，全部内联在头文件中，跨目标只保留一份实现。

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

namespace simecg::core
{
    /**
     * @brief 把整型数值拆成小端字节序列（低位字节在前）。
     * @tparam T 整型类型
     * @param value 待拆分的数值
     * @return 长度为 sizeof(T) 的小端字节数组
     */
    template <typename T>
    constexpr std::array<std::uint8_t, sizeof(T)> toLittleEndianBytes(T value)
    {
        static_assert(std::is_integral_v<T>, "T must be an integral type");

        // 先转等宽无符号类型：有符号负数右移是算术右移，会带出符号位，结果不可移植
        using U = std::make_unsigned_t<T>;
        U uval = static_cast<U>(value);

        std::array<std::uint8_t, sizeof(T)> out{};
        for (std::size_t i = 0; i < sizeof(T); ++i)
        {
            // 从低位字节开始逐字节提取，按下标顺序排列天然就是小端布局
            out[i] = static_cast<std::uint8_t>((uval >> (i * 8)) & 0xFF);
        }
        return out;
    }

    /**
     * @brief 把多字节整数按小端追加到字节流末尾。
     * @tparam T 整型类型
     * @param out   目标字节流，结果追加在其末尾
     * @param value 待写入的数值
     */
    template <typename T>
    void appendLittleEndian(std::vector<std::uint8_t>& out, T value)
    {
        const auto bytes = toLittleEndianBytes(value);
        out.insert(out.end(), bytes.begin(), bytes.end());
    }

    /**
     * @brief 从字节数组读取一个小端整数并推进 offset。
     * @tparam T 整型类型
     * @param buf    字节数组首地址
     * @param offset 读取起点（相对 buf），读取成功后前进 sizeof(T)
     * @return 按小端还原出的数值
     * @pre 调用方需保证 offset 之后仍有 sizeof(T) 字节可读，本函数不做越界检查
     */
    template <typename T>
    T readLittleEndian(const std::uint8_t* buf, std::size_t& offset)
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

    /**
     * @brief 从 std::vector 字节流读取一个小端整数并推进 offset。
     * @tparam T 整型类型
     * @param buf    源字节流
     * @param offset 读取起点，读取成功后前进 sizeof(T)
     * @return 按小端还原出的数值
     * @pre 调用方需保证 offset 之后仍有 sizeof(T) 字节可读
     */
    template <typename T>
    T readLittleEndian(const std::vector<std::uint8_t>& buf, std::size_t& offset)
    {
        return readLittleEndian<T>(buf.data(), offset);
    }

    /**
     * @brief 编译期生成 CRC-32 查找表。
     *
     * 采用 IEEE 802.3 反射算法，多项式 0xEDB88320，
     * 即 CRC-32/ISO-HDLC（poly=0x04C11DB7 的反射形式）所需的逐字节表。
     *
     * @return 256 项查表数组
     */
    constexpr std::array<std::uint32_t, 256> generateCrc32Table() noexcept
    {
        std::array<std::uint32_t, 256> table{};
        for (std::uint32_t i = 0; i < 256; ++i)
        {
            std::uint32_t crc = i;
            for (int bit = 0; bit < 8; ++bit)
            {
                crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320U) : (crc >> 1);
            }
            table[i] = crc;
        }
        return table;
    }

    /// 编译期生成的 256 项 CRC-32 查表数组：calcCrc32 每字节查一次，省掉运行时逐位移位
    inline constexpr auto kCrc32Table = generateCrc32Table();

    /**
     * @brief 计算区间 [data, data + length) 的 CRC-32。
     * @param data   输入字节首地址
     * @param length 输入字节数
     * @return CRC-32/ISO-HDLC 结果（自检：ASCII "123456789" 应得 0xCBF43926）
     */
    inline std::uint32_t calcCrc32(const std::uint8_t* data, std::size_t length) noexcept
    {
        std::uint32_t crc = 0xFFFFFFFFU;
        for (std::size_t i = 0; i < length; ++i)
        {
            const std::uint8_t index = static_cast<std::uint8_t>((crc ^ data[i]) & 0xFFU);
            crc = (crc >> 8) ^ kCrc32Table[index];
        }
        return crc ^ 0xFFFFFFFFU;
    }
} // namespace simecg::core

#endif // SIMECG_WS_BYTE_IO_H
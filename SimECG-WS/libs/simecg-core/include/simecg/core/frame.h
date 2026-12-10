#ifndef SIMECG_WS_FRAME_H
#define SIMECG_WS_FRAME_H

#include <array>
#include <optional>
#include <vector>

namespace simecg::core
{
    // ============================================================================
    // 协议基础常量定义
    // 使用 inline constexpr（C++17）确保头文件被多个 .cpp 包含时全局仅有一份实例（避免 ODR 违规）
    // ============================================================================

    /// 帧同步字（Magic），固定 4 字节 ASCII "MSIM"，用于流式数据中的帧头定位与防误连(0x4D 0x53 0x49 0x4D)
    inline constexpr std::array<std::uint8_t, 2> kMagic = {0xA5, 0x5A};

    /// 当前协议版本号，从 1 开始递增（0 保留为非法/未初始化值）
    inline constexpr std::uint8_t  kProtocolVersion = 1;

    /// 帧尾校验码长度（字节），采用 CRC32
    inline constexpr size_t   kCrcSize         = 4;

	/// 固定帧头序列化长度（字节）：2 + 1 + 8 + 8 + 1 + 4 + 4 = 28
	inline constexpr std::size_t kHeaderSize = 28;

	/// 整帧最小长度（空载荷时）：帧头 + 帧尾 = 32 字节
	inline constexpr std::size_t kMinFrameSize = kHeaderSize + kCrcSize;

	/// 单帧载荷最大允许长度（64 KB），防止错包或恶意数据导致解析器分配超大内存
	inline constexpr std::uint32_t kMaxPayloadSize  = 64 * 1024;

	/// 当前通道帧数据
	struct ChannelMetaData
	{
		std::uint8_t channel = 0;			///< 通道数
		std::uint64_t offset = 0;			///< 偏移
		std::vector<std::uint8_t> data;		///< 当前帧数据
	};

	/// 帧结构
    struct Frame
    {
        std::array<uint8_t, 2> magic = kMagic;              ///< 帧同步字
        std::uint8_t protocolVersion = kProtocolVersion;    ///< 协议版本号
		std::uint64_t sequent = 0;							///< 序号
		std::uint64_t firstSampleIndex = 0;					///< 采样起点
		std::uint8_t channelCount = 0;						///< 通道数
		std::uint32_t samplesPerChannel = 0;				///< 样本数
		std::uint32_t payloadLength = 0;					///< 载荷长度
		std::vector<std::uint8_t> payload;					///< 当前帧载荷
		std::uint32_t crc32 = 0;							///< CRC校验
    };

	/// 编码：将 Frame 结构体序列化为小端字节流
	std::vector<std::uint8_t> encodeFrame(const Frame& frame);

	/// 解码：从字节流解析为 Frame（校验失败或长度不足时返回 std::nullopt）
	std::optional<Frame> decodeFrame(const std::vector<std::uint8_t>& rawData);

}
#endif //SIMECG_WS_FRAME_H
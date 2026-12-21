#ifndef SIMECG_WS_FRAME_H
#define SIMECG_WS_FRAME_H

// 报文协议编解码模块：统一信封（同步字 + 类型 + 版本 + 长度 + 载荷 + CRC32）+ 波形帧/命令报文体。
// 线上格式统一小端；本头文件只声明契约，实现见 frame.cpp，交互规则见 docs/architecture/arch-sim与ws交互方案.md。

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace simecg::core
{
    // ============================================================================
    // 协议基础常量定义
    // 常量被编解码实现与两个可执行目标的流式解帧共用，集中一处避免两端各自硬编码
    // ============================================================================

    /// 报文同步字（Magic），固定 2 Byte（0xA5 0x5A），用于流式数据中的报文头定位与防误连
    inline constexpr std::array<std::uint8_t, 2> kMagic = {0xA5, 0x5A};

    /// 当前协议版本号（0 保留为非法/未初始化值；开发阶段报文体调整不递增版本）
    inline constexpr std::uint8_t kProtocolVersion = 1;

    /// 帧尾校验码长度（Byte），采用 CRC32，位于载荷之后，自身不参与校验计算
    inline constexpr std::size_t kCrcSize = 4;

    /// 固定信封头长度（Byte）：magic 2 + type 1 + protocolVersion 1 + length 2 = 6
    inline constexpr std::size_t kHeaderSize = 6;

    /// 整包最小长度（空载荷时，Byte）：信封头 + 帧尾 = 10
    inline constexpr std::size_t kMinPacketSize = kHeaderSize + kCrcSize;

    /// 单包载荷最大允许长度（Byte）：受 16 位 length 字段限制最大 65535，同时限制解码时的内存分配
    inline constexpr std::uint32_t kMaxPayloadSize = 65535;

    /// 波形报文体固定头长度（Byte）：8 + 8 + 1 + 4 = 21，样本区紧跟在固定头之后
    inline constexpr std::size_t kWaveformBodyHeaderSize = 21;

    /// 命令报文体长度（Byte）：requestId 4 + 结果码 1
    inline constexpr std::size_t kCommandBodySize = 5;

    /// 采样率（Hz）：每通道每秒采样点数，250 Hz 对应单样本逻辑时长 4 ms
    inline constexpr std::size_t kSampleRating = 250;

    /// 每拍（每帧）单通道样本数：4 个 sample，配合 250 Hz 得到 16 ms 的打包/发送节拍
    inline constexpr std::size_t kSamplesPerTick = 4;

    // ============================================================================
    // 报文类型、结果码与信封结构定义
    // 枚举取值直接决定线上字节与收发判定，信封结构是两类报文体的公共外壳，故集中成节
    // ============================================================================

    /// 报文类型枚举：统一信封 type 字段（第 3 Byte），接收端据此决定报文体按波形还是命令解析
    /// 原 Start(4)、Stop(5) 已取消，编号空出不复用以防与旧抓包混淆；Status(6) 保留但本阶段不用
    enum class MessageType : std::uint8_t
    {
        Invalid       = 0,   ///< 保留值，默认构造得到的即非法类型，解码时整包拒绝
        WaveformFrame = 1,   ///< 连续波形数据帧：不逐帧应答，丢帧由 sequence 与采样索引连续性检测
        Hello         = 2,   ///< 握手请求：仅请求方（sim）发送，携带新分配的 requestId
        Ack           = 3,   ///< 通用应答：回填所应答请求的 requestId，并用结果码表示成功或失败
        Status        = 6,   ///< 设备/会话状态查询或上报：本阶段保留不用，收到时回 Ack(Unsupported)
        Error         = 7,   ///< 不可恢复错误通知：携带错误结果码，发出后双方关闭连接
    };

    /// 命令结果码枚举：命令报文体第 5 Byte 的 result 字段，Ok 表示成功，其余值表示失败原因
    /// 取值 5~255 保留未定义，解码时按非法结果码拒绝
    enum class ResultCode : std::uint8_t
    {
        Ok           = 0,   ///< 成功；请求类命令的报文体固定填此值，接收方忽略
        InvalidState = 1,   ///< 当前状态不允许该命令；本阶段未使用
        BadParam     = 2,   ///< 字段非法，如载荷长度与报文类型不符
        Unsupported  = 3,   ///< 不支持的类型或协议版本，如收到保留的 Status 或未知报文类型
        Busy         = 4,   ///< 内部忙，暂时无法处理该请求；本阶段未使用
    };

    /**
     * @brief 判断报文类型是否为已定义的 5 种类型之一。
     * @param type 待判断的报文类型
     * @return WaveformFrame、Hello、Ack、Status、Error 返回 true；Invalid、已取消的 4/5
     *         以及其他未定义值返回 false
     */
    inline bool isValidMessageType(MessageType type) noexcept
    {
        switch (type)
        {
            case MessageType::WaveformFrame:
            case MessageType::Hello:
            case MessageType::Ack:
            case MessageType::Status:
            case MessageType::Error:
                return true;
            default:
                return false;
        }
    }

    /**
     * @brief 判断报文类型是否为命令类（Hello、Ack、Status、Error），波形帧不算。
     * @param type 待判断的报文类型
     * @return 命令类返回 true；WaveformFrame、Invalid 以及已取消的 4/5 等未定义值返回 false
     */
    inline bool isCommandType(MessageType type) noexcept
    {
        switch (type)
        {
            case MessageType::Hello:
            case MessageType::Ack:
            case MessageType::Status:
            case MessageType::Error:
                return true;
            default:
                return false;
        }
    }

    /**
     * @brief 判断结果码是否在已定义范围（Ok ~ Busy）内，Ok 也算合法。
     * @param code 待判断的结果码
     * @return 数值在 [Ok, Busy] 内返回 true；5~255 的保留值返回 false
     */
    inline bool isValidResultCode(ResultCode code) noexcept
    {
        // 底层为无符号类型，下界恒满足，只需与最大值 Busy 比较即可排除保留值
        return static_cast<std::uint8_t>(code) <= static_cast<std::uint8_t>(ResultCode::Busy);
    }

    /// 统一报文信封（固定 6 Byte 头 + 变长载荷 + 4 Byte CRC32 帧尾）
    ///
    /// 线上布局（多字节字段全小端，偏移相对整包起点）：
    ///   [0..1]     magic              2 Byte   固定 A5 5A
    ///   [2]        type               1 Byte   MessageType，Invalid 非法
    ///   [3]        protocolVersion    1 Byte   当前为 kProtocolVersion（1）
    ///   [4..5]     length             2 Byte   载荷字节数 N，最多 65535
    ///   [6..6+N)   payload            N Byte   报文体，结构由 type 决定
    ///   [6+N..)    crc32              4 Byte   覆盖 [0, 6+N)，自身不计入
    ///
    /// @note 结构体内存布局与线上格式无关，编解码必须逐字段序列化，禁止整体 memcpy
    struct Packet
    {
        std::array<std::uint8_t, 2> magic = kMagic;          ///< 帧同步字，固定 A5 5A，解码时逐字节校验
        MessageType type = MessageType::Invalid;             ///< 报文类型，决定载荷按哪种报文体解析
        std::uint8_t protocolVersion = kProtocolVersion;     ///< 协议版本号，与当前版本不等即整包拒绝
        std::uint16_t length = 0;                            ///< 载荷字节数（编码时由 payload.size() 重算）
        std::vector<std::uint8_t> payload;                   ///< 报文体字节；解码时长度已与 length 核对一致
        std::uint32_t crc32 = 0;                             ///< 帧尾 CRC32（编码时重算，解码时回填）
    };

    // ============================================================================
    // 波形报文体与命令报文体定义
    // 两种报文体共用上面的信封，但字段布局与校验规则完全不同，各自成组避免混用
    // ============================================================================

    /// 波形帧逻辑结构（对应 type == WaveformFrame 的报文体）
    ///
    /// 报文体布局（多字节字段全小端）：
    ///   [0..7]    sequence            8 Byte   帧序号，单调递增
    ///   [8..15]   firstSampleIndex    8 Byte   本帧首采样点的全局索引
    ///   [16]      channelCount        1 Byte   通道数，只接受 1 或 3
    ///   [17..20]  samplesPerChannel   4 Byte   单通道样本数，至少为 1
    ///   [21..)    samples             交织的 16 位有符号小端样本：ch0[t0], ch1[t0], ...
    struct WaveformFrame
    {
        std::uint64_t sequence = 0;              ///< 帧序号（单调递增，用于丢包与乱序检测）
        std::uint64_t firstSampleIndex = 0;      ///< 本帧首个采样点的全局索引
        std::uint8_t channelCount = 0;           ///< 通道数，只接受 1 或 3，须与采集配置一致
        std::uint32_t samplesPerChannel = 0;     ///< 单通道样本数，至少为 1，上限由载荷长度约束
        std::vector<std::int16_t> samples;       ///< 交织样本，长度 = channelCount × samplesPerChannel
    };

    /// 命令报文体（kCommandBodySize = 5 Byte）：请求流水号 + 结果码，用于异步请求配对与成败判定
    ///
    /// 线上布局（小端）：[0..3] requestId（4 Byte），[4] result（1 Byte，取值见 ResultCode）
    struct CommandBody
    {
        std::uint32_t requestId = 0;          ///< 请求流水号（0 保留为无效或无需应答，重试沿用原值）
        ResultCode result = ResultCode::Ok;   ///< 结果码：请求类命令固定填 Ok，Ack/Error 用它表示结果
    };

    // ============================================================================
    // 统一信封编解码接口
    // 只处理信封层（头、length、CRC32），不解释载荷内容，供所有报文类型复用
    // ============================================================================

    /**
     * @brief 将 Packet 序列化为整包字节流，重算 length 与 CRC32。
     * @param packet 待编码报文；要求 magic、protocolVersion、type 合法
     * @return 整包字节流；任一字段非法时返回空 vector
     * @pre   packet.payload.size() <= kMaxPayloadSize
     * @note  多字节字段统一小端，length 取 payload.size()，CRC 覆盖 [0, 头 + 载荷末尾)
     */
    std::vector<std::uint8_t> encodePacket(const Packet& packet);

    /**
     * @brief 从整包字节流解析出 Packet。
     * @param rawData 完整报文（信封头 + 载荷 + CRC32）
     * @return 解析成功的报文；长度不足、同步字/版本/类型不符、长度不一致或 CRC 不符时
     *         返回 std::nullopt
     */
    std::optional<Packet> decodePacket(const std::vector<std::uint8_t>& rawData);

    // ============================================================================
    // 波形报文体编解码接口
    // 处理 21 Byte 固定头与交织的 int16 样本，只负责报文体与整包两层的互转
    // ============================================================================

    /**
     * @brief 将 WaveformFrame 编码为波形报文体（21 Byte 固定头 + 交织样本）。
     * @param frame 波形帧；要求 channelCount 为 1 或 3、samplesPerChannel >= 1、
     *              samples.size() == channelCount × samplesPerChannel
     * @return 报文体字节流；字段不合法或超过 kMaxPayloadSize 时返回空 vector
     * @note  多字节字段与样本统一小端
     */
    std::vector<std::uint8_t> encodeWaveformBody(const WaveformFrame& frame);

    /**
     * @brief 将波形报文体解析为 WaveformFrame。
     * @param payload 报文体字节流（不含信封头与 CRC）
     * @return 解析成功的波形帧；长度不足、字段不一致或越界时返回 std::nullopt
     * @note  校验 payload.size() == kWaveformBodyHeaderSize + channelCount × samplesPerChannel × 2
     */
    std::optional<WaveformFrame> decodeWaveformBody(const std::vector<std::uint8_t>& payload);

    /**
     * @brief 将 WaveformFrame 打包为完整波形报文（信封 + 波形报文体）。
     * @param frame 波形帧
     * @return 整包字节流；波形报文体不合法时返回空 vector
     */
    std::vector<std::uint8_t> encodeWaveformPacket(const WaveformFrame& frame);

    /**
     * @brief 从 Packet 中校验类型并解析波形报文体。
     * @param packet 已通过 decodePacket 的报文
     * @return 解析成功的波形帧；type 不是 WaveformFrame 或报文体不合法时返回 std::nullopt
     */
    std::optional<WaveformFrame> decodeWaveformPacket(const Packet& packet);

    // ============================================================================
    // 命令报文编解码接口
    // 命令体固定 kCommandBodySize（5 Byte），与波形报文体的长度校验分离，避免互相放行
    // ============================================================================

    /**
     * @brief 将命令报文体打包为完整命令报文（信封 + 4 Byte requestId + 1 Byte 结果码）。
     * @param type    命令类型，只接受 Hello、Ack、Status、Error
     * @param command 命令报文体；result 必须是 Ok ~ Busy 的合法结果码
     * @return 整包字节流（15 Byte = 6 Byte 头 + kCommandBodySize 5 Byte + 4 Byte CRC32）；
     *         type 不是命令类或结果码非法时返回空 vector
     * @note  载荷为固定 5 Byte 命令体（4 Byte requestId + 1 Byte 结果码），协议版本保持 1
     */
    std::vector<std::uint8_t> encodeCommandPacket(MessageType type, const CommandBody& command);

    /**
     * @brief 从 Packet 中校验类型并解析命令报文体。
     * @param packet 已通过 decodePacket 的报文
     * @return 解析成功的命令报文体；type 不是命令类型、载荷不是 kCommandBodySize 或结果码不在
     *         Ok ~ Busy 内时返回 std::nullopt
     */
    std::optional<CommandBody> decodeCommandBody(const Packet& packet);

} // namespace simecg::core

#endif // SIMECG_WS_FRAME_H
#ifndef SIMECG_WS_SESSION_H
#define SIMECG_WS_SESSION_H

// 单连接会话模块：持有一条客户端连接，驱动异步读循环，按协议解析上行数据。
// 所有回调都在 socket 所属 io_context 线程内执行，本类内部不加锁。

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

#include "asio.hpp"
#include "simecg/core/frame.h"

/**
 * @brief 一条已建立的 TCP 连接，负责握手、接收解帧，并在握手完成后推送波形帧。
 *
 * 生命周期：由 SimServer 通过 std::make_shared 创建并存入会话表；读循环内部用
 *           shared_from_this 延长自身存活，直到读取出错才释放。
 * 线程模型：所有成员只在 socket 所属 io_context 线程内访问，内部不加锁；
 *           跨线程调用需由调用方派发到该 io_context。
 * 错误处理：读取出错或连续重同步超过上限时关闭 socket 并停止续读，不向上抛异常。
 */
class Session : public std::enable_shared_from_this<Session>
{
public:
    /**
     * @brief 构造会话并接管一个已 accept 的连接。
     * @param socket 已建立的 socket（移动入，构造后调用方不再持有）
     * @param id     会话编号，仅用于日志与问题追踪
     */
    explicit Session(asio::ip::tcp::socket socket, std::uint64_t id);

    /**
     * @brief 启动读循环，挂起第一个异步读操作。
     * @pre  对象必须已由 shared_ptr 持有，否则回调里的 shared_from_this 会抛异常
     * @post 成功返回后有且仅有一个异步读处于挂起状态
     */
    void start();

    /**
     * @brief 构造一条 Hello 握手命令报文并分配请求流水号。
     * @note  编码为统一信封格式的 15 Byte 整包（信封头 6 Byte + 命令体 5 Byte + CRC32 4 Byte），
     *        命令体为 requestId 4 Byte 加结果码 1 Byte（请求固定为 Ok）；经 doWrite 交给异步写，
     *        对端按 MessageType 分发到命令报文体解析。
     */
    void sendHello();

    /**
     * @brief 查询本会话是否已收到 Hello 的 Ack，即是否允许开始推送波形。
     * @return 已进入可推送状态返回 true；仍在等握手或握手失败返回 false
     * @note  仅表示收到过 Ack，尚未校验 requestId 匹配与 result == Ok
     */
    bool isRecvAckToSend() const;

    /**
     * @brief 把一条已编码的完整报文加入写队列；握手未完成时直接丢弃。
     * @param bytes 完整报文（如 encodeWaveformPacket 的输出）；空 vector 不发送
     * @note  只入队不阻塞；由 io_context 线程按入队顺序串行写出
     */
    void pushFrame(std::vector<std::uint8_t> bytes);

private:
    /// 第一阶段：精确读取 6 B 固定信封头，读到后转入 handleHeader 校验
    void doReadHeader();

    /// 校验当前 header_：合法则准备整包缓冲并读包体，非法则进入滑动重同步
    void handleHeader();

    /// 在当前 6 B 窗口内滑动寻找下一个同步字起点，补读缺失字节后重新校验
    void resyncHeader();

    /// 校验 header_ 字段；合法时输出整包长度并返回 true
    bool parseHeader(std::size_t& totalLen) const;

    /// 第二阶段：精确读取整包剩余字节（载荷 + CRC），解码后回到读头状态
    void doReadBody(std::size_t totalLen);

    /// 关闭底层 socket；忽略重复关闭等错误
    void closeSocket();

    /**
     * @brief 异步写出一个完整报文：队列空则立即发起写，否则排队等前一条写完。
     * @param bytes 待发送字节；所有权移交队列，写完前一直有效
     * @note  同一时刻至多一个 async_write 在途，避免多个报文的字节在 TCP 流上交错
     */
    void doWrite(std::vector<uint8_t> bytes);

    /// 写出队头报文，完成后弹出并续写队内下一条
    void flushWriteQueue();

    /// 取下一个请求流水号，自增并跳过 0（0 保留给「无需应答」的通知）
    std::uint32_t nextRequestId();

    /// 按报文类型更新握手/会话状态；非预期方向的报文保持状态并丢弃
    void onHandleRecvPacket(const std::optional<simecg::core::Packet>& packet);

    /// 连续丢弃字节上限：超过该值仍无法重新对齐同步字则断开连接，防止垃圾流无限消耗
    static constexpr std::size_t kMaxDiscardBytes = 4096;

    asio::ip::tcp::socket socket_;                  ///< 连接句柄，仅 io_context 线程访问
    std::uint64_t id_;                              ///< 会话编号，构造后不再变更
    std::array<std::uint8_t, simecg::core::kHeaderSize> header_; ///< 固定信封头缓冲，每次从头读满
    std::vector<std::uint8_t> frame_;               ///< 当前帧整包缓冲，按 totalLen 调整并复用容量
    std::size_t discardedBytes_ = 0;                ///< 当前连续重同步丢弃的字节数，解析成功一帧后清零
    std::vector<std::uint8_t> buffer_;              ///< 发送暂存区：当前只由 sendHello 编码整包，随即整份拷贝给 doWrite
    std::uint32_t nextRequestId_ = 0;               ///< 请求流水号游标，仅 io_context 线程自增
    std::deque<std::vector<std::uint8_t>> writeQueue_;  ///< 待写报文队列，队头即当前在途 async_write 的缓冲
    bool isHelloAck_ = false;                           ///< 是否已收到 Hello 的 Ack，true 时才推送波形帧
};

#endif // SIMECG_WS_SESSION_H
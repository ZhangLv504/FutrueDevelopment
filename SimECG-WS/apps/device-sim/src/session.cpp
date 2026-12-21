#include "session.h"

#include <cstring>
#include <iostream>

#include "simecg/core/frame.h"
#include "simecg/core/byte_io.h"

// 构造会话：接管已 accept 的连接，编号只用于日志与问题追踪。
Session::Session(asio::ip::tcp::socket socket, std::uint64_t id)
    : socket_(std::move(socket))
    , id_(id)
{
}

// 启动读循环：先挂起固定 6 B 信封头的异步读。
void Session::start()
{
    doReadHeader();
}

// 第一阶段：精确读取 6 B 固定信封头，读到后交给 handleHeader 校验。
void Session::doReadHeader()
{
    // 1) 异步操作挂起期间持有自身引用，防止对象提前析构
    auto self = shared_from_this();

    // 2) 精确读满固定头：半包由 async_read 内部处理，缓冲区固定 6 B，不存在零长度读
    asio::async_read(socket_, asio::buffer(header_.data(), header_.size()),
        [this, self](const asio::error_code& ec, std::size_t)
        {
            if (ec)
            {
                if (ec != asio::error::operation_aborted)
                {
                    std::cout << "会话[" << id_ << "] 读取报文头出错："
                              << ec.message() << std::endl;
                }
                self->closeSocket();
                return;
            }

            self->handleHeader();
        });
}

// 校验 6 B 头部：合法则按帧长读取包体，非法则滑动窗口尝试重新同步。
void Session::handleHeader()
{
    std::size_t totalLen = 0;
    if (!parseHeader(totalLen))
    {
        resyncHeader();
        return;
    }

    // 此前若丢弃过垃圾字节，这里说明已重新对齐，清零计数便于下一次容错
    if (discardedBytes_ > 0)
    {
        std::cout << "会话[" << id_ << "] 重同步成功，丢弃 "
                  << discardedBytes_ << " 字节" << std::endl;
        discardedBytes_ = 0;
    }

    // 按实际帧长准备整包缓冲：先拷入已读的 6 B 头，再读剩余字节
    frame_.resize(totalLen);
    std::memcpy(frame_.data(), header_.data(), simecg::core::kHeaderSize);
    doReadBody(totalLen);
}

// 校验当前 header_ 字段：同步字、类型、版本、长度全部合法才返回 true。
bool Session::parseHeader(std::size_t& totalLen) const
{
    // 1) 依次校验最便宜的字段：同步字、报文类型、协议版本
    if (header_[0] != simecg::core::kMagic[0] ||
        header_[1] != simecg::core::kMagic[1])
    {
        return false;
    }

    const auto type = static_cast<simecg::core::MessageType>(header_[2]);
    if (!simecg::core::isValidMessageType(type))
    {
        return false;
    }

    if (header_[3] != simecg::core::kProtocolVersion)
    {
        return false;
    }

    // 2) 读取载荷长度并校验整包长度不超过协议上限
    std::size_t offset = 4;
    const auto payloadLen =
        simecg::core::readLittleEndian<std::uint16_t>(header_.data(), offset);
    totalLen = simecg::core::kMinPacketSize + payloadLen;

    constexpr std::size_t kMaxPacketSize =
        simecg::core::kMinPacketSize + simecg::core::kMaxPayloadSize;
    return totalLen <= kMaxPacketSize;
}

// 当前 6 B 头部非法时，在窗口内直接跳到下一个可能的同步字起点并补读缺失字节。
void Session::resyncHeader()
{
    // 1) 在 header_[1..5] 中找下一个可能的同步字首字节 0xA5；
    //    找不到则整个 6 B 窗口全部丢弃，重新读满一个头
    std::size_t shift = simecg::core::kHeaderSize;
    for (std::size_t i = 1; i < simecg::core::kHeaderSize; ++i)
    {
        if (header_[i] == simecg::core::kMagic[0])
        {
            shift = i;
            break;
        }
    }

    // 2) 连续丢弃超过上限说明对端协议不匹配或数据持续异常，此时才断开连接
    if (discardedBytes_ + shift > kMaxDiscardBytes)
    {
        std::cout << "会话[" << id_ << "] 连续丢弃 "
                  << (discardedBytes_ + shift)
                  << " 字节仍无法同步，关闭连接" << std::endl;
        closeSocket();
        return;
    }
    discardedBytes_ += shift;

    // 3) 保留窗口内剩余字节并前移，再补读 shift 个字节重新凑满 6 B 头
    const std::size_t kept = simecg::core::kHeaderSize - shift;
    if (kept > 0)
    {
        std::memmove(header_.data(), header_.data() + shift, kept);
    }

    auto self = shared_from_this();
    asio::async_read(socket_,
        asio::buffer(header_.data() + kept, shift),
        [this, self](const asio::error_code& ec, std::size_t)
        {
            if (ec)
            {
                if (ec != asio::error::operation_aborted)
                {
                    std::cout << "会话[" << id_ << "] 重同步补读出错："
                              << ec.message() << std::endl;
                }
                self->closeSocket();
                return;
            }

            self->handleHeader();
        });
}

// 第二阶段：精确读取当前帧剩余字节（载荷 + CRC），解码后回到读头状态。
void Session::doReadBody(std::size_t totalLen)
{
    auto self = shared_from_this();

    // totalLen 至少为 kMinPacketSize（10 B），扣除 6 B 头后仍至少 4 B，不会出现零长度读
    asio::async_read(socket_,
        asio::buffer(frame_.data() + simecg::core::kHeaderSize,
                     totalLen - simecg::core::kHeaderSize),
        [this, self](const asio::error_code& ec, std::size_t)
        {
            if (ec)
            {
                if (ec != asio::error::operation_aborted)
                {
                    std::cout << "会话[" << id_ << "] 读取报文体出错："
                              << ec.message() << std::endl;
                }
                self->closeSocket();
                return;
            }

            const auto packet = simecg::core::decodePacket(self->frame_);
            if (!packet)
            {
                // 头部合法且整包字节已收齐，CRC/长度校验失败视为损坏帧：
                // 丢弃本帧即可，字节流边界仍然对齐，继续读下一帧
                std::cout << "会话[" << id_ << "] 报文校验失败，已丢弃" << std::endl;
            }
            else
            {
                // 1) 整包通过校验后按类型分发；非法帧不进入状态机，只记日志
                onHandleRecvPacket(packet);
            }

            // 2) 报文处理可能已关闭连接（如收到 Error），此时不再续挂读操作
            if (self->socket_.is_open())
            {
                self->doReadHeader();
            }
        });
}

// 关闭底层 socket，不向上抛异常。
void Session::closeSocket()
{
    asio::error_code ignored;
    socket_.close(ignored);
}

// 异步写出一段字节：一次 async_write 保证把整段写完（内部会循环），
// 但缓冲区必须在完成处理器触发前一直有效。
void Session::doWrite(std::vector<uint8_t> bytes)
{
    bool writeInProgress = !writeQueue_.empty();
    writeQueue_.push_back(std::move(bytes));

    if (!writeInProgress)
    {
        flushWriteQueue();
    }
}

// 写出写队列队头的报文，完成后弹出并续写队内下一条。
void Session::flushWriteQueue()
{
    // 与读循环一样，挂起期间用 self 保住会话对象
    auto self = shared_from_this();

    asio::async_write(socket_, asio::buffer(writeQueue_.front()),
        [this, self](const asio::error_code& ec, std::size_t)
        {
            if (ec)
            {
                std::cout << "会话[" << id_ << "] 写出报文出错："
                          << ec.message() << std::endl;
                self->closeSocket();
                return;
            }

            // 当前包已完整写出，弹出队头
            writeQueue_.pop_front();

            // 如果队列里还有后续报文，继续写下一条
            if (!writeQueue_.empty())
            {
                flushWriteQueue();
            }
        });
}

// 构造一条 Hello 握手命令报文并分配请求流水号，编码后经 doWrite 交给异步写。
void Session::sendHello()
{
    // 1) 填充命令报文体：Hello 是建连后第一条命令，对端据此确认协议版本并回 Ack 带同一流水号
    simecg::core::CommandBody command;
    command.requestId = nextRequestId();

    // 2) 编码为统一信封整包：type = Hello，15 Byte = 6 Byte 信封头 + 5 Byte 命令体
    //    （4 Byte requestId + 1 Byte 结果码 Ok）+ 4 Byte CRC32
    buffer_ = simecg::core::encodeCommandPacket(simecg::core::MessageType::Hello, command);

    // 3) 交给异步写：注意这里是整份拷贝，doWrite 内部的缓冲区生命周期问题见其注释
    doWrite(buffer_);
}

// 查询是否已收到 Hello 的 Ack(Ok)。
bool Session::isRecvAckToSend() const
{
    return isHelloAck_;
}

// 握手完成后把编码好的波形帧交给写队列，未握手完成则丢弃。
void Session::pushFrame(std::vector<std::uint8_t> bytes)
{
    // 1) 未收到 Ack 或空报文不推送：避免波形帧混进握手阶段，也避免无意义的零字节写
    if (!isHelloAck_ || bytes.empty())
    {
        return;
    }

    // 2) 复用写队列：队列空时立即发起 async_write，否则排队等前一条写完
    doWrite(std::move(bytes));
}

// 取下一个请求流水号：自增并跳过 0。
std::uint32_t Session::nextRequestId()
{
    // 0 保留给「无效 / 无需应答」的通知，回绕到 0 时跳到 1，避免下游把它当成有效请求号
    if (++nextRequestId_ == 0)
    {
        nextRequestId_ = 1;
    }
    return nextRequestId_;
}

// 分发已解码的上行报文：当前只把 Ack 当作握手完成标志，其余类型忽略或断开。
void Session::onHandleRecvPacket(const std::optional<simecg::core::Packet>& packet)
{
    // 1) 空包或未定义类型直接丢弃；非法头部已在解帧阶段处理
    if (!packet)
    {
        return;
    }

    if (!simecg::core::isValidMessageType(packet->type))
    {
        return;
    }

    // 2) 按类型分发：每个 case 必须 break，否则会穿透到 Ack 分支误置握手完成标志
    switch (packet->type)
    {
    case simecg::core::MessageType::Ack:
        // TODO(联调前): 校验 requestId 与本会话 Hello 一致且 result == Ok 后再置位
        isHelloAck_ = true;
        break;
    case simecg::core::MessageType::Error:
        // 对端宣告不可恢复错误：关闭连接，读循环随之停止
        isHelloAck_ = false;
        closeSocket();
        break;
    case simecg::core::MessageType::WaveformFrame:
    case simecg::core::MessageType::Hello:
    case simecg::core::MessageType::Status:
    case simecg::core::MessageType::Invalid:
    default:
        // 非预期方向的报文：保持当前状态并丢弃（Status 后续需回 Ack(Unsupported)）
        break;
    }
}

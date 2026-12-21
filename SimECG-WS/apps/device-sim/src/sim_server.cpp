#include "sim_server.h"

#include <iostream>

#include "sample_timer.h"
#include "session.h"
// 显式包含协议头：本文件直接使用 WaveformFrame 与帧编解码接口，不依赖 session.h 的间接包含
#include "simecg/core/frame.h"

// 构造时建立监听：acceptor_ 的构造函数依次完成 open、set_option、bind、listen。
SimServer::SimServer(asio::io_context& io, const asio::ip::tcp::endpoint& endpoint)
    : acceptor_(io, endpoint)
    , sampleTimer_(io, [this]{onSampleTick();})
{
    // 在 io.run() 之前挂起首个 accept，事件循环一启动就能接入连接
    doAccept();

    sampleTimer_.start();
}

// 空实现：acceptor_ 在析构函数体结束后析构，按 RAII 关闭监听套接字。
SimServer::~SimServer()
{
}

// 挂起一次异步 accept，为每条新连接创建 Session 并入表，然后继续等待下一条。
void SimServer::doAccept()
{
    // 用 endl 而不是 "\n"：立即 flush，连接过程才能在控制台实时看到
    // std::cout << "进入 doAccept()" << std::endl;

    acceptor_.async_accept(
        [this](const asio::error_code& ec,
            asio::ip::tcp::socket socket)
        {
            // 1) accept 失败只打印并返回：当前不重试，监听到此停住
            if (ec)
            {
                std::cout << "接受连接失败："
                          << ec.message() << std::endl;
                return;
            }

            // 2) 记录对端地址便于排障
            //    NOTE: 对端已发 RST 时 remote_endpoint() 抛 system_error 而不是返回错误码，
            //    异常会穿过本处理器冒到 io.run() 外面；main 里没有 try 包裹，等价于整进程终止。
            //    接入正式链路前应改为 try/catch 后直接关闭这条连接（不 doAccept 续挂也无妨，外层会续）
            auto endpoint = socket.remote_endpoint();
            std::string ip = endpoint.address().to_string();
            unsigned short port = endpoint.port();
            std::cout << "客户端连接成功[" << ip << ":" << port << "]" << std::endl;

            // 3) 编号从 1 开始递增，Session 接管 socket 并立即入表：
            //    表里这份 shared_ptr 保证对象在异步读期间不会被提前析构
            //    TODO: 目前没有任何路径 erase，连接断开后条目会一直留在表里，
            //    Session 也永远不会析构（长跑必然泄漏 fd 与内存）。需要在读出错时回调
            //    SimServer 摘除，或改用 weak_ptr + 定期清理
            const auto id = ++nextId_;
            auto session = std::make_shared<Session>(std::move(socket), id);
            sessions_.emplace(id, session);

            // 4) 先起读循环再发 Hello，确保对端回包时已有读操作在途
            session->start();
            session->sendHello();

            // 5) 递归挂起下一次 accept，保持同时可接入多条连接
            doAccept();
        });

    // 挂起是异步的，这里返回时 accept 尚未完成
    // std::cout << "退出 doAccept()" << std::endl;
}

// 每个 16 ms 采样拍推进逻辑时间线，并向已完成握手的会话推送一帧波形。
void SimServer::onSampleTick()
{
    // 1) 逻辑时间线无条件推进：无连接或未握手时采样照走，断连缺口由索引跳变体现
    const auto firstIndex = nextSampleIndex_;
    const auto samples = simecg::core::kSamplesPerTick;

    nextSampleIndex_ += samples;
    const auto seq = nextSequence_++;

    // 2) 没有会话（尚未有客户端）或会话尚未收到 Ack：本拍只推进时间线，不生成字节
    //    用 find 而非 at：表为空时 at 会抛 std::out_of_range，直接终止进程
    const auto it = sessions_.find(nextId_);
    if (it == sessions_.end() || !it->second->isRecvAckToSend())
    {
        return;
    }

    // 3) 按当前起始索引生成 4 个样本/通道，填入波形帧固定头与交织样本区
    simecg::core::WaveformFrame frame;
    frame.sequence          = seq;
    frame.firstSampleIndex  = firstIndex;
    frame.channelCount      = waveformGenerator_.channelCount();
    frame.samplesPerChannel = samples;
    waveformGenerator_.generate(firstIndex, samples, frame.samples);

    // 4) 套统一信封编码为整包；字段非法时返回空 vector，只记日志不发送
    auto packet = simecg::core::encodeWaveformPacket(frame);
    if (packet.empty())
    {
        std::cout << "波形帧编码失败 seq=" << seq << std::endl;
        return;
    }

    // 5) 整包移交会话写队列：握手未完成时由 pushFrame 内部丢弃，不在本函数判断
    it->second->pushFrame(std::move(packet));
}

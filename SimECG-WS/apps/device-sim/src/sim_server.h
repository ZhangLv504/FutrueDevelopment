#ifndef SIMECG_WS_SIM_SERVER_H
#define SIMECG_WS_SIM_SERVER_H

// 监听端模块：绑定本地端口、接受多条客户端连接，并为每条连接创建独立的 Session。
// 所有回调都在构造时传入的 io_context 线程内执行，连接表不加锁。

#include <unordered_map>

#include "asio.hpp"
#include "sample_timer.h"
#include "session.h"
#include "waveform_generator.h"

/**
 * @brief TCP 监听器，只负责 accept 循环与连接表维护，不参与具体协议交互。
 *
 * 生命周期：由调用方（当前是 main 中的栈对象）持有，必须比 io_context::run() 活得久；
 *           它持有的 Session 通过 std::shared_ptr 管理，连接断开后需主动摘除才会释放。
 * 线程模型：acceptor_ 与 sessions_ 只在 io_context 线程内访问，内部不加锁；
 *           跨线程使用需由调用方派发到该 io_context。
 * 错误处理：accept 失败只打印错误并返回，当前不会重新挂起 accept，监听就此停住。
 */
class SimServer
{
public:
    /**
     * @brief 在指定端点建立监听，并立即挂起第一个 accept。
     * @param io       事件循环，必须比本对象活得久
     * @param endpoint 监听地址与端口；端口被占用等错误由 asio 抛 system_error
     */
    explicit SimServer(asio::io_context& io, const asio::ip::tcp::endpoint& endpoint);

    /// 空实现：acceptor_ 在析构函数体结束后析构，按 RAII 关闭监听套接字
    ~SimServer();

private:
    /// 挂起一次异步 accept；每接受一条连接后递归挂起下一次
    void doAccept();

    /// 采样拍回调：推进逻辑时间线，并向已完成握手的会话推送一帧波形
    void onSampleTick();

private:
    asio::ip::tcp::acceptor acceptor_;   ///< 监听套接字，构造时完成 open/bind/listen

    /// 连接表：id → Session。断开后条目不会自动移除，长期运行会累积，待补摘除逻辑。
    std::unordered_map<std::uint64_t, std::shared_ptr<Session>> sessions_;

    std::uint64_t nextId_ = 0;           ///< 连接编号发号器，从 1 开始递增

    SampleTimer sampleTimer_;           ///< 16 ms 打包节拍定时器，构造时启动并驱动 onSampleTick

    WaveformGenerator waveformGenerator_{WaveformGenerator::Config{}};  ///< 波形数据源，按采样索引确定性生成
    std::uint64_t nextSequence_ = 0;    ///< 下一帧帧序号，每帧 +1，断开不重置
    std::uint64_t nextSampleIndex_ = 0; ///< 下一帧首样本的全局索引，每拍 + kSamplesPerTick，断开不重置
};

#endif // SIMECG_WS_SIM_SERVER_H

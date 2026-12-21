#ifndef SIMECG_WS_SAMPLETIMER_H
#define SIMECG_WS_SAMPLETIMER_H

// 采样节拍定时器模块：以固定 16 ms 周期驱动 SimServer 的采样/打包回调。
// 所有操作必须在持有 timer_ 的 io_context 线程内调用，内部不加锁。

#include <chrono>
#include <functional>

#include "asio.hpp"

/**
 * @brief 固定节拍的 steady_timer 封装，到期后每拍调用一次回调。
 *
 * 生命周期：由 SimServer 持有，必须比 io_context 活得久；stop() 后对象仍可再次 start()。
 * 线程模型：跨线程调用 start()/stop() 需由调用方派发到构造时传入的 io_context。
 * 错误处理：等待被 cancel() 取消时回调收到 operation_aborted，静默返回，不触发业务回调。
 */
class SampleTimer
{
public:
    /// 定时到点执行的无参回调；为空时到点不做任何事（调用前判空）
    using Callback = std::function<void()>;

    /**
     * @brief 绑定 io_context 并计算节拍周期（kSamplesPerTick × 1000 / kSampleRating = 16 ms）。
     * @param io 事件循环，必须比本对象活得久
     * @param cb 到点回调；允许为空
     */
    explicit SampleTimer(asio::io_context& io, Callback cb = nullptr);

    /**
     * @brief 启动周期定时：首次等待一个周期后，按固定节拍持续触发回调。
     * @post 已在运行时调用无副作用，保证同一时刻至多一个 async_wait 挂起
     */
    void start();

    /**
     * @brief 停止周期定时：取消在途等待，不再触发回调。
     * @post 未运行时调用无副作用
     */
    void stop();

private:
    /// 挂起一次 async_wait；到期后重设下一次到期时间、执行回调并递归续挂
    void scheduleNext();

    asio::steady_timer timer_;                  ///< 节拍定时器，按 expires_at 累加保持固定节拍
    std::chrono::milliseconds interval_{0};     ///< 节拍周期（ms），构造时由采样率与每拍样本数算出
    bool running_{false};                       ///< 是否处于周期运行中；stop() 后为 false，回调据此忽略取消
    Callback callback_;                         ///< 到点业务回调；可能为空，调用前需判空
};

#endif // SIMECG_WS_SAMPLETIMER_H
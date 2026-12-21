#include "sample_timer.h"

#include "simecg/core/frame.h"

// 构造节拍定时器：按每拍样本数与采样率计算节拍周期（250 Hz、每拍 4 个样本 → 16 ms）。
SampleTimer::SampleTimer(asio::io_context& io, Callback cb)
    : timer_(io)
    , callback_(std::move(cb))
{
    interval_ = std::chrono::milliseconds(
        simecg::core::kSamplesPerTick * 1000 / simecg::core::kSampleRating
        );
}

// 启动周期定时：首次等待一个完整周期后进入固定节拍循环。
void SampleTimer::start()
{
    // 1) 已在运行则不重复启动，避免同时挂起两个 async_wait
    if (running_)
    {
        return;
    }

    // 2) 首次用 expires_after 从当前时刻起算一个周期；后续续拍由 scheduleNext 负责
    running_ = true;
    timer_.expires_after(std::chrono::milliseconds(interval_));
    scheduleNext();
}

// 停止周期定时：取消在途等待并清运行标志。
void SampleTimer::stop()
{
    // 未运行时 cancel 无意义，直接返回
    if (!running_)
    {
        return;
    }

    running_ = false;
    timer_.cancel();
}

// 挂起一次异步等待；到期后先重设下一次到期时间，再执行回调并续挂。
void SampleTimer::scheduleNext()
{
    timer_.async_wait([this](const asio::error_code& ec)
    {
        // 1) 被 cancel() 取消（operation_aborted）或已停止：不再续挂，也不触发业务回调
        if (ec || !running_)
        {
            return;
        }

        // 2) 以原到期时间累加固定间隔而非从当前时刻重算，避免周期随回调耗时累积漂移
        timer_.expires_at(timer_.expiry() + interval_);

        // 3) 回调允许为空；判空后再调用，避免抛 std::bad_function_call
        if (callback_)
        {
            callback_();
        }

        scheduleNext();
    });
}
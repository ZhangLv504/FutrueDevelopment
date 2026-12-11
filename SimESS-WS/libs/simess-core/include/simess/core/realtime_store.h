#ifndef SIMESS_WS_REALTIME_STORE_H
#define SIMESS_WS_REALTIME_STORE_H

#include <cstddef>
#include <cstdint>
#include <shared_mutex>
#include <vector>

namespace simess::core
{
    /// 数据质量码
    enum class Quality : std::uint8_t
    {
        NotRefreshed, ///< 尚未收到数据
        Good,         ///< 有效
        Invalid,      ///< 字段非法或地址错误
        CommLost,     ///< 通信中断
        Manual,       ///< 人工置数
        OutOfRange,   ///< 越限
    };

    struct PointValue
    {
        double value = 0.0;
        Quality quality = Quality::NotRefreshed;
        std::int64_t timestampMs = 0; ///< Unix 毫秒
    };

    struct HistorySample
    {
        double value = 0.0;
        std::int64_t timestampMs = 0;
    };

    struct PointUpdate
    {
        std::size_t index = 0;
        double value = 0.0;
        Quality quality = Quality::Good;
        std::int64_t timestampMs = 0;
    };

    /// 实时库：最新值表 + 每点定长环形缓冲；采集线程写，界面与归档线程读
    class RealtimeStore
    {
    public:
        /// historyCapacity 为每点保留的历史样本数，传 0 表示不保留历史
        explicit RealtimeStore(std::size_t pointCount, std::size_t historyCapacity = 600);

        std::size_t pointCount() const { return latest_.size(); }
        std::size_t historyCapacity() const { return capacity_; }

        void update(const PointUpdate& update);
        /// 一次加锁写入一批，减少采集线程的锁开销
        void updateBatch(const std::vector<PointUpdate>& updates);

        PointValue read(std::size_t index) const;
        std::vector<PointValue> readRange(std::size_t begin, std::size_t count) const;

        std::size_t historySize(std::size_t index) const;
        /// 按时间升序返回该点最近的历史样本
        std::vector<HistorySample> history(std::size_t index) const;

    private:
        void applyLocked(const PointUpdate& update);

        mutable std::shared_mutex mutex_;
        std::vector<PointValue> latest_;
        std::vector<HistorySample> history_;
        std::vector<std::size_t> head_;
        std::vector<std::size_t> count_;
        std::size_t capacity_;
    };
}

#endif // SIMESS_WS_REALTIME_STORE_H

#include "simess/core/realtime_store.h"

#include <algorithm>
#include <mutex>

namespace simess::core
{
    RealtimeStore::RealtimeStore(std::size_t pointCount, std::size_t historyCapacity)
        : latest_(pointCount),
          history_(pointCount * historyCapacity),
          head_(pointCount, 0),
          count_(pointCount, 0),
          capacity_(historyCapacity)
    {
    }

    void RealtimeStore::applyLocked(const PointUpdate& update)
    {
        latest_[update.index] = PointValue{update.value, update.quality, update.timestampMs};
        if (capacity_ == 0) return;

        history_[update.index * capacity_ + head_[update.index]] = HistorySample{update.value, update.timestampMs};
        head_[update.index] = (head_[update.index] + 1) % capacity_;
        if (count_[update.index] < capacity_) ++count_[update.index];
    }

    void RealtimeStore::update(const PointUpdate& update)
    {
        if (update.index >= latest_.size()) return;
        std::unique_lock<std::shared_mutex> lock(mutex_);
        applyLocked(update);
    }

    void RealtimeStore::updateBatch(const std::vector<PointUpdate>& updates)
    {
        std::unique_lock<std::shared_mutex> lock(mutex_);
        for (const PointUpdate& update : updates)
        {
            if (update.index < latest_.size()) applyLocked(update);
        }
    }

    PointValue RealtimeStore::read(std::size_t index) const
    {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        return index < latest_.size() ? latest_[index] : PointValue{};
    }

    std::vector<PointValue> RealtimeStore::readRange(std::size_t begin, std::size_t count) const
    {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        std::vector<PointValue> out;
        if (begin >= latest_.size()) return out;
        const std::size_t end = std::min(latest_.size(), begin + count);
        out.assign(latest_.begin() + static_cast<std::ptrdiff_t>(begin), latest_.begin() + static_cast<std::ptrdiff_t>(end));
        return out;
    }

    std::size_t RealtimeStore::historySize(std::size_t index) const
    {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        return index < count_.size() ? count_[index] : 0;
    }

    std::vector<HistorySample> RealtimeStore::history(std::size_t index) const
    {
        std::shared_lock<std::shared_mutex> lock(mutex_);
        std::vector<HistorySample> out;
        if (index >= count_.size() || capacity_ == 0) return out;

        const std::size_t size = count_[index];
        const std::size_t oldest = (head_[index] + capacity_ - size) % capacity_;
        out.reserve(size);
        for (std::size_t i = 0; i < size; ++i)
        {
            out.push_back(history_[index * capacity_ + (oldest + i) % capacity_]);
        }
        return out;
    }
}

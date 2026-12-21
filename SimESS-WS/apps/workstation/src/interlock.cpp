#include "interlock.h"

namespace simess::ws
{
    namespace
    {
        InterlockResult deny(std::string reason)
        {
            InterlockResult result;
            result.reason = std::move(reason);
            return result;
        }
    }

    InterlockResult checkInterlock(const simess::core::PointDef& point, double engineeringValue,
                                    const InterlockContext& context)
    {
        if (!point.writable) return deny("该点不可写");
        if (!context.deviceOnline) return deny("设备通信中断，禁止下发");
        if (context.quality != simess::core::Quality::Good) return deny("目标点数据质量非有效，禁止下发");

        // 设定值范围取该点自身的上下限；控制点通常不配置告警限值，此时不做范围校验
        if (point.limitLo && engineeringValue < *point.limitLo) return deny("设定值低于允许下限");
        if (point.limitHi && engineeringValue > *point.limitHi) return deny("设定值高于允许上限");

        InterlockResult result;
        result.allowed = true;
        return result;
    }
}

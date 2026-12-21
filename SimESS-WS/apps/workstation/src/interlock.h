#ifndef SIMESS_WS_INTERLOCK_H
#define SIMESS_WS_INTERLOCK_H

#include <string>

#include "simess/core/point_table.h"
#include "simess/core/realtime_store.h"

namespace simess::ws
{
    struct InterlockContext
    {
        bool deviceOnline = false;
        simess::core::Quality quality = simess::core::Quality::NotRefreshed;
    };

    struct InterlockResult
    {
        bool allowed = false;
        std::string reason; ///< 拒绝原因；允许时为空
    };

    /// 下发前的闭锁判定。
    /// M1 只覆盖能直接从点表与实时库判定的条件；BMS 故障字、SOC 越限、绝缘、急停与权限
    /// 需要点表补充"命令类别"与"关联点"字段后，在后续阶段加入。
    InterlockResult checkInterlock(const simess::core::PointDef& point, double engineeringValue,
                                    const InterlockContext& context);
}

#endif // SIMESS_WS_INTERLOCK_H

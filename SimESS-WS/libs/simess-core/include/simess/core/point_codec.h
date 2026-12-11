#ifndef SIMESS_WS_POINT_CODEC_H
#define SIMESS_WS_POINT_CODEC_H

#include <cstdint>

#include "simess/core/point_table.h"

namespace simess::core
{
    /// 按点定义从寄存器数组解码原始值；registers 指向该点起始地址对应的寄存器
    /// BOOL 属于位区，不通过寄存器访问，此处按寄存器值是否为 0 处理
    double decodeRegisterRaw(const PointDef& pt, const std::uint16_t* registers);

    /// 把原始值按点定义写入寄存器数组
    void encodeRegisterRaw(const PointDef& pt, std::uint16_t* registers, double raw);

    /// 工程值 = 原始值 × scale + offset
    double toEngineering(const PointDef& pt, double raw);
    double fromEngineering(const PointDef& pt, double engineering);
}

#endif // SIMESS_WS_POINT_CODEC_H

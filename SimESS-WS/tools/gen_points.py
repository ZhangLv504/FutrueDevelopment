#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""生成 SimESS-WS 的批量点表 config/points.generated.csv。

规则集中写在本文件里，不在 CSV 里做模板展开语法：单体电压与模组温度共 3840 个点，
逐行手写既无法评审也无法维护，而模板表达式要自带求值、报错定位与测试。
输出格式与手写 points.csv 完全一致，加载器不区分来源。

用法：
    python tools/gen_points.py [--project-root <SimESS-WS 目录>]
"""

from __future__ import annotations

import argparse
import csv
import sys
from collections import defaultdict
from pathlib import Path

# ---- 生成规则 ----
CLUSTERS = 8            # 每簇一台 BMS，设备号 BMS1..BMS8，点号中的簇号固定为 C1
MODULES = 24
CELLS_PER_MODULE = 16
TEMPS_PER_MODULE = 4

CELL_ADDR_START = 1000  # 单体电压起始地址，占用 1000..1383
TEMP_ADDR_START = 1400  # 模组温度起始地址，占用 1400..1495

HEADER = [
    "point_id", "device_id", "name", "fc", "address", "data_type", "byte_order", "bit_index",
    "scale", "offset", "unit", "poll_ms", "deadband", "archive_s", "alarm_level",
    "limit_lolo", "limit_lo", "limit_hi", "limit_hihi", "writable", "desc",
]

# 与 simess::core::registerCount 保持一致；BOOL 按位访问不占寄存器
REGISTER_COUNT = {
    "BOOL": 0,
    "BIT": 1,
    "INT16": 1,
    "UINT16": 1,
    "INT32": 2,
    "UINT32": 2,
    "FLOAT32": 2,
    "FLOAT64": 4,
}

# 四个地址区各自独立编址，地址号相同但功能码不同时并不冲突
AREA_BY_FC = {
    1: "线圈",
    5: "线圈",
    15: "线圈",
    2: "离散输入",
    3: "保持寄存器",
    6: "保持寄存器",
    16: "保持寄存器",
    4: "输入寄存器",
}

INDEX = {name: i for i, name in enumerate(HEADER)}


def cell_voltage_row(cluster: int, module: int, cell: int) -> list[str]:
    device_id = f"BMS{cluster}"
    address = CELL_ADDR_START + (module - 1) * CELLS_PER_MODULE + (cell - 1)
    return [
        f"{device_id}.C1.M{module:02d}.C{cell:02d}.U",
        device_id,
        f"{cluster}#簇1模组{module}单体{cell}电压",
        "4", str(address), "UINT16", "", "",
        "0.001", "0", "V", "1000", "0.005", "60", "2",
        "2.5", "2.8", "4.2", "4.25", "0", "",
    ]


def module_temperature_row(cluster: int, module: int, sensor: int) -> list[str]:
    device_id = f"BMS{cluster}"
    address = TEMP_ADDR_START + (module - 1) * TEMPS_PER_MODULE + (sensor - 1)
    return [
        f"{device_id}.C1.M{module:02d}.T{sensor:02d}",
        device_id,
        f"{cluster}#簇1模组{module}温度{sensor}",
        "4", str(address), "INT16", "", "",
        "0.1", "0", "℃", "1000", "0.2", "60", "2",
        "", "-10", "45", "55", "0", "",
    ]


def build_rows() -> list[list[str]]:
    rows: list[list[str]] = []
    for cluster in range(1, CLUSTERS + 1):
        for module in range(1, MODULES + 1):
            for cell in range(1, CELLS_PER_MODULE + 1):
                rows.append(cell_voltage_row(cluster, module, cell))
            for sensor in range(1, TEMPS_PER_MODULE + 1):
                rows.append(module_temperature_row(cluster, module, sensor))
    return rows


class Span:
    """一个点占用的地址区间，用于重叠检查。"""

    def __init__(self, point_id: str, device_id: str, start: int, data_type: str, fc: int) -> None:
        self.point_id = point_id
        self.device_id = device_id
        # 位类型不占寄存器，但仍要占一个地址位，避免与相邻地址判成重叠
        self.start = start
        self.end = start + max(REGISTER_COUNT.get(data_type, 1), 1) - 1
        self.area = AREA_BY_FC.get(fc, f"未知功能码{fc}")


def span_from_row(row: list[str]) -> Span:
    return Span(
        row[INDEX["point_id"]],
        row[INDEX["device_id"]],
        int(row[INDEX["address"]]),
        row[INDEX["data_type"]],
        int(row[INDEX["fc"]]),
    )


def read_manual_spans(path: Path) -> list[Span]:
    spans: list[Span] = []
    with path.open("r", encoding="utf-8-sig", newline="") as handle:
        for record in csv.DictReader(handle):
            spans.append(
                Span(
                    record["point_id"],
                    record["device_id"],
                    int(record["address"]),
                    record["data_type"],
                    int(record["fc"]),
                )
            )
    return spans


def find_overlaps(spans: list[Span]) -> list[str]:
    by_area: dict[tuple[str, str], list[Span]] = defaultdict(list)
    for span in spans:
        by_area[(span.device_id, span.area)].append(span)

    problems: list[str] = []
    for (device_id, area), items in sorted(by_area.items()):
        items.sort(key=lambda s: (s.start, s.end))
        widest = items[0]
        for current in items[1:]:
            # 与当前最宽区间比较，区间互相包含时相邻比较会漏判
            if current.start <= widest.end:
                problems.append(
                    f"{device_id} {area}区: {widest.point_id} [{widest.start}-{widest.end}] 与 "
                    f"{current.point_id} [{current.start}-{current.end}] 地址重叠"
                )
            if current.end > widest.end:
                widest = current
    return problems


def describe(rows: list[list[str]]) -> list[str]:
    per_device: dict[str, list[Span]] = defaultdict(list)
    for row in rows:
        per_device[row[INDEX["device_id"]]].append(span_from_row(row))

    lines = []
    for device_id in sorted(per_device, key=lambda name: int(name[3:])):
        spans = sorted(per_device[device_id], key=lambda s: s.start)
        cell_count = sum(1 for s in spans if s.point_id.endswith(".U"))
        temp_count = len(spans) - cell_count
        ranges = []
        begin = spans[0].start
        previous = spans[0].end
        for span in spans[1:]:
            if span.start != previous + 1:
                ranges.append(f"{begin}-{previous}")
                begin = span.start
            previous = span.end
        ranges.append(f"{begin}-{previous}")
        lines.append(
            f"  {device_id}: {len(spans)} 点（单体 {cell_count}，温度 {temp_count}），"
            f"{spans[0].area}区地址区间 {'、'.join(ranges)}"
        )
    return lines


def main() -> int:
    parser = argparse.ArgumentParser(description="生成 SimESS-WS 批量点表")
    parser.add_argument(
        "--project-root",
        type=Path,
        default=Path(__file__).resolve().parent.parent,
        help="SimESS-WS 工程根目录，默认为脚本所在目录的上一级",
    )
    args = parser.parse_args()

    root: Path = args.project_root
    manual_path = root / "config" / "points.csv"
    output_path = root / "config" / "points.generated.csv"

    rows = build_rows()
    spans = [span_from_row(row) for row in rows]
    if manual_path.exists():
        spans += read_manual_spans(manual_path)

    problems = find_overlaps(spans)
    if problems:
        print("地址重叠，未写入文件：", file=sys.stderr)
        for problem in problems:
            print(f"  {problem}", file=sys.stderr)
        return 1

    output_path.parent.mkdir(parents=True, exist_ok=True)
    with output_path.open("w", encoding="utf-8", newline="") as handle:
        writer = csv.writer(handle, lineterminator="\n")
        writer.writerow(HEADER)
        writer.writerows(rows)

    print(f"已生成 {len(rows)} 个点 → {output_path}")
    for line in describe(rows):
        print(line)
    print(f"与手写点表 {manual_path.name} 无地址重叠")
    return 0


if __name__ == "__main__":
    sys.exit(main())

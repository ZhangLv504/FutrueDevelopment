# SimESS-WS 项目进度

更新于 2026-12-12。专题资料从[文档索引](DOC_INDEX.md)进入。演示与验收使用自研设备模拟器生成的合成数据；属于目标指标的数字登记在 [SRS](requirements/req-储能EMS-BMS上位机-SRS.md) 中。

## 交接快照

- **当前阶段**　M1 点表和规约基础。点表加载与 TCP/RTU 规约接口已存在。
- **正在进行**　从少量本地模拟测点串起读取、校验、工程值换算和实时显示。
- **阻塞与注意点**　原进度记录的"设备模拟器及工作站仍为应用骨架"与当前工作区不符，实现范围需重新核对；构建与 CTest 结果未在本次重组中复验。
- **下一步**　核对模拟器与工作站的实际实现范围；重新构建并跑 CTest；按 [M1 实施顺序](architecture/arch-M1-点表与Modbus采集设计.md#9-按本方案动手的顺序) 接通首个运行闭环。

## 实现与构建

- **实现**　[点表加载](../libs/simess-core/include/simess/core/point_table.h)与 [TCP/RTU 规约接口](../libs/simess-proto/include/simess/proto/modbus.h)已存在。项目配置包含 10 个设备、6 条手写点与 3,840 条生成点，本次重组按 `config/` 文件行数核对一致。2026-12-11 记录：单独在临时目录重新生成点表，结果与仓库中的 [生成 CSV](../config/points.generated.csv) 的 SHA-256 一致（本次未复验）。
- **构建与测试**　Windows x64、MSVC、Ninja、Qt 5.15.2，Release 下 `simess-sim`、`simess-ws` 和两个测试目标编译通过；CTest 的 `simess-core-tests`、`simess-proto-tests` 共 2 项均通过（2026-12-12 记录，本次未复验）。

## 里程碑

M1 应用链路仍待接通。M2 告警、SOE、历史库和录波，M3 控制与审计，M4 组态与报表，M5 可选规约与策略继续按 [SRS](requirements/req-储能EMS-BMS上位机-SRS.md#8-里程碑) 推进。[M1 实施顺序](architecture/arch-M1-点表与Modbus采集设计.md#9-按本方案动手的顺序)

## 待核实

- 原进度与 [M1 设计第 0 节](architecture/arch-M1-点表与Modbus采集设计.md#0-从现有代码接续)都写"应用目前是骨架"，但当前工作区的 `apps/device-sim`（`slave_model`、`server`、`scenario`）与 `apps/workstation`（`collector` 731 行，另有 `main_window`、`curve_widget`、`control_panel`、`interlock`、`point_table_model`）已有成规模实现。实现范围与里程碑完成度需重新核对，本次重组未改写这两处表述。
- 工作区的 `apps/workstation` 界面源文件（`main_window`、`curve_widget`、`control_panel`、`interlock`、`point_table_model` 共 10 个文件）不在 `energy` 分支中，分支与工作区是否一致待确认。
- 2026-12-12 记录的构建与 CTest 结果未在本次重组中复验。

## 最近变更

- 2026-12-12　文档重组：原 `Doc/` 下的 SRS、M1 设计与 Modbus 协议说明迁入 `docs/requirements/`、`docs/architecture/` 并加类别前缀；原仓库根 `docs/` 的进度与索引按项目拆分到本目录，根 `docs/` 已移除。重组前快照在 `docs/.backup/20261212-212354/`，旧备份按项目拆分到 `docs/.backup/20261211-140132/`。
- 2026-12-11　重建进度、索引与两套工程文档，核对代码、隔离构建和点表生成结果。

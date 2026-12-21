# SimECG-WS 项目进度

更新于 2026-12-20。专题资料从[文档索引](DOC_INDEX.md)进入。演示与验收使用合成数据与本地模拟对象；属于目标指标的数字登记在 [SRS](requirements/req-模拟心电采集与归档工作站-SRS.md) 中。

## 交接快照

- **当前阶段**　M1 采集显示。[sim 与 ws 交互方案](architecture/arch-sim与ws交互方案.md)第三稿草案（2026-12-20）的**帧层已落地**：5 Byte 命令体（`kProtocolVersion = 1`、`requestId` + `ResultCode result`、`kCommandBodySize = 5`）；device-sim 与 workstation 的持续采样、连续推送逻辑待实施。
- **正在进行**　按交互方案第 5 节改动清单实施 device-sim 与 workstation；帧层已有 `simecg-core-tests` 守护（2026-12-20 通过）。
- **阻塞与注意点**　① 交互方案尚未全部落地：sim 侧仍缺 250 Hz 持续采样定时器、握手后连续推送与 `Status`/未知命令应答，无写队列与断开摘除（发送缓冲已改为 `shared_ptr` 持有，2026-12-20 实测握手包 15 Byte 逐字节正确），`SimServer` 无单会话上限，`remote_endpoint()` 未改带 `error_code` 重载；ws 侧收到 `Hello` 未回 `Ack`，未处理 `WaveformFrame`，未绘图。② `bin/` 下三个目标于 2026-12-20 01:10 后重新构建，CTest 通过；未运行 GUI 做端到端握手验证。③ 登记在索引中的《C++ 注释风格规范》文件缺失，见“待核实”。
- **下一步**　1）评审交互方案第 6 节待决定项；2）落地 sim 的持续采样、握手后推送与单会话约束（第 5 节 device-sim 三行）；3）接通 ws 的 Hello→Ack(Ok)→收帧。

## 实现与构建

- **帧层**　[公共帧接口](../libs/simecg-core/include/simecg/core/frame.h)与[实现](../libs/simecg-core/src/frame.cpp)为当前协议（`kProtocolVersion = 1`）：统一信封（6 Byte 头 + 载荷 + 4 Byte CRC32）与波形、命令两类报文体；`MessageType` 为 `WaveformFrame=1`、`Hello=2`、`Ack=3`、`Status=6`、`Error=7`（`Start`/`Stop` 已取消、编号 4/5 空出不复用）；命令体 5 Byte（`kCommandBodySize`）= `requestId` 4 Byte + `ResultCode result` 1 Byte，结果码 `Ok~Busy` 之外拒绝。后续演进以[sim 与 ws 交互方案](architecture/arch-sim与ws交互方案.md)为准；[帧设计](architecture/arch-帧设计方案.md)描述的 28 B 固定头已过时，仅作历史参考。
- **帧层测试**　[frame_test.cpp](../libs/simecg-core/tests/frame_test.cpp) 挂在 CTest 目标 `simecg-core-tests`（[libs/simecg-core/CMakeLists.txt](../libs/simecg-core/CMakeLists.txt)）：覆盖命令包 15 Byte 逐字节布局、Ok~Busy 往返、旧版 4 Byte 载荷拒绝、越界结果码拒绝、波形帧不算命令类、协议版本/CRC 拒绝与波形帧往返；2026-12-20 运行 102 项检查全部通过。
- **device-sim**　[SimServer](../apps/device-sim/src/sim_server.cpp)已挂起 accept 并为每条连接创建 `Session`；[Session](../apps/device-sim/src/session.cpp)已实现先精确读 6 Byte 头再读整包的异步解帧、非法头滑动重同步，并在入表后调用 `sendHello()` 发 15 Byte 命令包（注释已随 5 Byte 命令体更新）。尚缺：按类型分发（解帧后的 TODO）、250 Hz 持续采样与握手后连续推送、写队列、断开摘除、单会话上限、`remote_endpoint()` 异常处理。`doWrite` 已用 `shared_ptr` 持有发送缓冲并移除了悬垂 FIXME（2026-12-20）。
- **workstation**　[EcgClient](../apps/workstation/src/ecg_client.cpp)已在 `handleReadyRead` 内按信封滑动找帧并调用 `decodePacket`；收到 `Hello` 只发信号到界面文本区，尚未回 `Ack`，也没有波形帧解码与绘图。[MainWindow](../apps/workstation/src/mainwindow.cpp)目前只有 IP/端口输入、连接按钮与文本日志。
- **网络依赖**　[根 CMakeLists](../CMakeLists.txt)定义 `asio` INTERFACE 目标与 `asio::asio` 别名（`third_party/asio`，standalone），[device-sim](../apps/device-sim/CMakeLists.txt)链接 `asio::asio`；上位机保持 Qt 5 Widgets 与 Qt Network。用法见[CMake 知识点](knowledge/kb-CMake相关知识点.md)。

## 里程碑

M1 要求 TCP 采集与连续绘图。M2 记录回放、M3 DICOM 波形导出与本地 C-STORE、M4 可选设备状态读取尚待实现。[需求与验收](requirements/req-模拟心电采集与归档工作站-SRS.md#4-里程碑)

## 待核实

- 《C++ 注释风格规范》文件缺失：索引原链接指向 `FutrueDevelopment/C++注释风格规范.md`，该文件当前不在工作区（2026-12-20 核对），需确认是改名、迁移还是删除；本次已把两套工程索引里的链接降级为文字记录。
- 构建与运行：三个目标（`device-sim.exe`、`simecg-ws.exe`、`simecg-core-tests.exe`）于 2026-12-20 在 MSVC 14.38 下重新构建通过，CTest 1/1 通过；未运行 GUI 验证端到端握手、收帧和断连行为。
- 交互方案第三稿中 device-sim / workstation 两端的交互改动尚未实施，方案第 6 节待决定项也尚未拍板。

## 最近变更

- 2026-12-20　知识点补充（改动前快照 `docs/.backup/20261220-235520/`）：[C++ 相关技术知识点](knowledge/kb-C++相关技术知识点.md) 新增第 9 节“函数对象（可调用对象）有哪几种，`using Callback = std::function<void()>;` 怎么用”：六种可调用形态对照（函数指针、仿函数、lambda、`std::bind`/`std::mem_fn` 结果、`std::function`、模板回调）与五类对象赋给同一 `std::function<void()>` 的示例；lambda 捕获方式与生命周期表；`std::function` 判空与 `std::bad_function_call`、可拷贝限制、SBO 与堆分配实测（MSVC 19.38 x64：`sizeof == 64`，按值捕获 8–48 字节分配 0 次、64 字节 1 次）、拷贝即复制目标；`Notifier` 的 `using Callback = std::function<void()>;` 成员/按值传参 + `std::move`/判空/`clear()` 套路与捕获悬空防范（`shared_from_this`、`weak_ptr`）；C++23 `std::move_only_function` 在 `/std:c++latest` 下可用且空调用为未定义行为。`verify13_function_obj`、`verify14_move_only_function`、`case_function_callback` 在 MSVC 19.38 下编译运行通过（临时目录，未入库），未在 MinGW 复测；文件关键词、引言问题数（八个→九个）与[知识点索引](knowledge/KNOW_INDEX.md)摘要同步更新。

- 2026-12-20　知识点补充（改动前快照 `docs/.backup/20261220-222432/`）：[Asio 相关技术知识点](knowledge/kb-Asio相关技术知识点.md) 新增第 6 节“定时器 `steady_timer` 与 250 Hz 周期采样”：定时器类型对照、取消与重设到期时间语义（`cancel()` / `cancel_one()` / 重设到期时间均让旧等待收到 `operation_aborted`，并返回被取消个数）、`async_wait` 回调触发条件与 `ec` 实测表（到期、从未设到期时间、到期时间已过、等待期间 `cancel()`、重设到期时间、等待期间析构定时器、到期时间已过后再析构、到期后才 `run()`、`run()` 返回后不 `restart` 不执行；并明确回调不会在 `async_wait()` / `cancel()` 内同步执行，`if (ec) return;` 只是快速路径不是生命周期保险）、周期调度 `expires_after` 与 `expires_at` 固定节拍的 Windows 实测对比（4 ms 周期在 `expires_after` 下约 15–16 ms/拍；`expires_at` 总时长贴近理想值但成簇补拍，124 个间隔中 78–92 个小于 1 ms；`timeBeginPeriod(1)` 后约 4.7–5.1 ms/拍），以及 `Sampler` 采样时钟案例（250 Hz、每批 4 点、`sequence` / `firstSampleIndex`、`start`/`stop`；注明工程骨架 `SampleTimer` 为空实现、与示例的对应关系）与 C++20 协程案例；`verify11_timer`、`verify12_timer_when`、两个案例与协程取消验证在 MSVC 19.38 下编译运行通过（临时目录，未入库），未在 MinGW 复测；文件关键词、关联功能/代码、引言与[知识点索引](knowledge/KNOW_INDEX.md)摘要同步更新。

- 2026-12-20　知识点补充（改动前快照 `docs/.backup/20261220-160500/`）：[C++ 相关技术知识点](knowledge/kb-C++相关技术知识点.md) 新增第 8 节，整理 `std::optional` 的基本用法（`std::nullopt`、`has_value`/`operator bool`、`*`/`->`、`value`、`value_or`、`emplace`、`reset`）、空值访问是未定义行为与 `std::bad_optional_access` 的区别，以及把 `std::optional<Packet>` 作为函数参数的四种写法（按值、const 引用、非 const 引用、可空指针）与调用点传参对照；文件关键词、引言问题数（七个→八个）与[知识点索引](knowledge/KNOW_INDEX.md)摘要同步更新。

- 2026-12-20　知识点格式统一（改动前快照 `docs/.backup/20261220-140350/`）：[C++ 相关技术知识点](knowledge/kb-C++相关技术知识点.md) 与 [Asio 相关技术知识点](knowledge/kb-Asio相关技术知识点.md) 改为单 H1 + 每条知识点一个 `##`，每条下补 `**关键词**` 行；原 `### 问题场景/原理与结论/可复用示例/适用条件与限制` 与文件级 `## 问题场景` 改为加粗标签或普通段落，为按 `## ` 边界自动切分做准备。

- 2026-12-20　知识点归并（改动前快照 `docs/.backup/20261220-135723/`）：把 [C++ 相关技术知识点](knowledge/kb-C++相关技术知识点.md) 原第 6 节“Asio 中 socket 与 Session 的关系”、原第 7 节“`async_read_some` 的 `MutableBufferSequence` 与 `ReadToken`”移到 [Asio 相关技术知识点](knowledge/kb-Asio相关技术知识点.md) 第 4、5 节；C++ 篇余下 7 节，原第 8、9 节顺延为第 6、7 节，关键词、问题场景、关联代码与文内交叉引用同步改写；[知识点索引](knowledge/KNOW_INDEX.md) 两行摘要同步。

- 2026-12-20　知识点索引独立（改动前快照 `docs/.backup/20261220-134824/`）：新增[知识点索引](knowledge/KNOW_INDEX.md)，按工具链与构建、C++ 语言与标准库、Asio 网络编程、网络协议与流式解帧四组登记 8 篇知识点（摘要、状态、日期沿用原索引行）；[文档索引](DOC_INDEX.md)中原 8 行知识点合并为一行指向该索引，并在导语补充入口。

- 2026-12-20　帧层落地（5 Byte 命令体，改动前文档快照 `docs/.backup/20261220-012108/`）：`frame.h`/`frame.cpp` 恢复方案编号 `WaveformFrame=1、Hello=2、Ack=3、Status=6、Error=7`，删除 `Start`/`Stop`（编号 4/5 空出不复用）；`kProtocolVersion` 保持 1（开发阶段不升版本）；新增 `kCommandBodySize = 5` 与 `ResultCode` 枚举（替换 `ErrorType`），`CommandBody.result` 占 1 Byte；`isValidMessageType()`/`isCommandType()` 改白名单判断（波形帧不再算命令类，移除语义相反的 `isValidErrorType`/`isErrorType`）；`decodeCommandBody` 按 5 Byte 校验并读 1 Byte `result`、拒绝 5~255 保留值，修复旧版 4 Byte 校验导致的解码失败与越界读；`encodeCommandPacket` 校验结果码；同步字比较改用 `kMagic`；按 cpp-comment-style 补齐/改正两文件注释。新增 `simecg-core-tests`（`libs/simecg-core/tests/frame_test.cpp`，102 项检查通过）；`session.h`/`session.cpp` 中 14 B 命令包注释同步为 15 Byte。交互方案与索引状态同步更新。

- 2026-12-20　文档优化（改动前快照 `docs/.backup/20261220-005502/`）：新设计稿 `architecture/sim和ws交互方案.md` 按命名约定归位为 [arch-sim与ws交互方案.md](architecture/arch-sim与ws交互方案.md)，补齐适用版本、第三稿状态与“尚未落地”边界，第 6 节由“待确认”改为“待决定”并逐条给出当前默认做法；[文档索引](DOC_INDEX.md)新增该方案一行，[帧设计](architecture/arch-帧设计方案.md)状态标为历史（已被取代）；核对 `frame.h`、`session`、`sim_server`、`ecg_client` 与构建产物后，刷新交接快照与“实现与构建”“待核实”两节；因《C++ 注释风格规范》文件缺失，同步把两套工程索引中的链接改为文字记录。

- 2026-12-17　新增[网络流式解帧与状态机设计](knowledge/kb-网络流式解帧与状态机设计.md)：总结 TCP 流式解帧的两种结构（固定读块+环形缓冲、状态机先读固定头再读变长体）、选型标准、头部非法时的有界滑动重同步策略，以及零长度读活锁和缓冲区约束；示例取自 device-sim 的 Session 实现，已在 MSVC 19.38 下编译链接通过，未做运行时样例实测。索引新增一行。

- 2026-12-15　读写内容独立成篇：新增[Asio 读写函数族（同步与异步全表）](knowledge/kb-Asio读写函数族.md)，把 22 个接口（读 8、写 6、指定位置 4、数据报 4）逐个写成"职责 / 原型 / 返回 / 失效条件 / 使用方法 / 注意"六段式，每个接口都给出可直接照抄的代码；[Asio 入门与案例](knowledge/kb-Asio入门与案例.md)第 9 节压缩为选型表加本工程结论，并指向新文档。新文档自带验证记录（`verify9_rw` 13 组用例、`verify10_streambuf` 1 组，MSVC 19.38）与未验证项清单；索引新增一行。

- 2026-12-15　把[Asio 入门与案例](knowledge/kb-Asio入门与案例.md)第 9 节由一张对照表扩写为同步/异步读写全表，分 17 个小节逐个覆盖 `read_some` / `receive` / `async_read_some` / `async_receive` / `asio::read` / `asio::async_read` / `read_until` / `async_read_until` / `write_some` / `send` / `async_write_some` / `async_send` / `asio::write` / `asio::async_write` / `read_at` / `write_at` / `receive_from` / `send_to` 及其异步版，包含缓冲三形态、完成条件、阻塞与非阻塞、错误码判定与项目写法；新增 `verify9_rw` 验证程序（临时目录，未入库），13 组用例在 MSVC 19.38 下通过，据此为 streambuf 读满即读到 EOF、`read_until` 剩余数据、`message_peek` 不消费、非阻塞 `would_block`、`read_at` 偏移读写等结论标注 `[实测]`；索引摘要同步更新。

- 2026-12-15　在[开发环境配置与踩坑](knowledge/kb-开发环境配置与踩坑.md)新增第 3 个问题：Run 中文正常、Debug 中文乱码。实测 `device-sim.exe` 输出为 GBK 字节（`cd cb b3 f6` = "退出"），确认程序输出与 Run 控制台编码一致，根因是 CLion 内置 Debug 控制台按 UTF-8 解码（JetBrains CPP-28938）；记录统一 UTF-8 与 external console 两类解法，并指出「对齐 GBK」方案覆盖不到 Debug；索引摘要同步更新。
- 2026-12-13　新增[开发环境配置与踩坑](knowledge/kb-开发环境配置与踩坑.md)：记录 Build 窗口中文乱码的两阶段成因与两种方案（当前采用对齐 GBK，与根 CMakeLists 第 33–37 行一致），以及 Run 正常、Debug（LLDB）无输出的 stdout 全缓冲成因与 IDE/代码两类解法；已登记索引。
- 2026-12-13　新增[C++ 相关技术知识点](knowledge/kb-C++相关技术知识点.md)：记录 `map::emplace` 插入不可拷贝 socket 的两种报错成因（花括号列表无法推导模板参数、左值触发已删除的拷贝构造）、`insert` 与 `emplace` 的差异、七种写法对照表与 C++17 `try_emplace` 推荐；代码位置核对 [sim_server.h:23](../apps/device-sim/src/sim_server.h) 与 [sim_server.cpp:45](../apps/device-sim/src/sim_server.cpp)；已登记索引。
- 2026-12-14　在[C++ 相关技术知识点](knowledge/kb-C++相关技术知识点.md)补充 Asio 中 socket 与 Session 的关系：组合关系对照、`enable_shared_from_this` 生命周期托管、Acceptor 所有权转移、接收缓冲与发送队列，并结合当前 `clients` 直接持有裸 socket 的现状给出迁移到 `shared_ptr<Session>` 的注意事项；同日补充 `enable_shared_from_this` 的作用、控制块原理、最小用法示例，以及 `std::bad_weak_ptr` 与重复析构的约束；同日新增第 7 个问题，解析 `async_read_some` 的 `MutableBufferSequence`（可写缓冲区序列、scatter-gather）与 `ReadToken`（完成令牌、四种令牌返回值对照、默认令牌），签名与 [basic_stream_socket.hpp:1069](../third_party/asio/include/asio/basic_stream_socket.hpp) 核对一致；索引摘要同步更新。
- 2026-12-12　把架构流程图以 Mermaid 形式加入[Asio 入门与案例](knowledge/kb-Asio入门与案例.md)：分层结构、一次异步操作的跨层流程、同步路径三张图，配套层级对照表与本工程接线说明；图未在本机渲染验证。
- 2026-12-12　新增[Asio 用法流程图](knowledge/kb-Asio入门与案例.html)：架构分层图、一次异步操作跨层流程、9 张流程图与节点对照共 16 节；同日在 [Asio 入门与案例](knowledge/kb-Asio入门与案例.md) 新增"函数和类的详细用法"章节。9 个案例与 8 个验证程序在 MinGW g++ 13.1 与 MSVC cl 19.29.30159（VS2019 16.11）下编译运行结果一致。
- 2026-12-12　新增[Asio 入门与案例](knowledge/kb-Asio入门与案例.md)：7 个案例、9 个源文件，用 MinGW g++ 13.1 编译通过并在 `127.0.0.1:9000` 回环运行；案例 4 解析结果与帧设计方案第 2 节的测试帧一致。案例只在文档中，未加入工程构建。
- 2026-12-12　文档重组：原 `Doc/` 下的 SRS 与帧设计迁入 `docs/requirements/`、`docs/architecture/` 并加类别前缀；原仓库根 `docs/` 的进度、索引、知识点与历史材料按项目拆分到本目录，根 `docs/` 已移除。重组前快照在 `docs/.backup/20261212-212354/`，旧备份按项目拆分到 `docs/.backup/20261211-140132/`。
- 2026-12-12　模拟器端网络选型由原生 Winsock2 改为 standalone Asio：`third_party/asio` 已落位，根 CMakeLists 定义 `asio::asio` INTERFACE 目标，device-sim 链接该目标。新增[CMake 知识点](knowledge/kb-CMake相关知识点.md)并登记索引。Asio 接线尚未编译验证。
- 2026-12-11　重建进度、索引与两套工程文档，核对代码、隔离构建和点表生成结果。原始资料的恢复位置见[历史材料](archive/archive-立项与历史材料.md#恢复位置)。

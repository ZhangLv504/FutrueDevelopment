# sim 与 ws 交互方案

> 适用版本：唯一（SimECG-WS 单版本工程）；适用范围：M1–M4，**单模拟设备、单工作站会话**（见 1.1）。
> 状态：第三稿草案（2026-12-20），待评审；**部分落地**——`simecg-core` 帧层已落地（2026-12-20：`CommandBody` 含 `ResultCode result`、命令体 5 Byte、`kProtocolVersion` 保持 1、新增 `simecg-core-tests`），device-sim 与 workstation 的交互逻辑仍按第 5 节待实施。本稿按真实心电设备“持续采样、持续推送”模型简化：**取消 Start / Pause / Resume / Stop 控制命令**，工作站侧的开始/停止记录与冻结显示均为本地行为。
> 协议字段以 `libs/simecg-core/include/simecg/core/frame.h` 为准；[arch-帧设计方案.md](./arch-帧设计方案.md) 为旧版 28 B 固定头描述，已过时（状态已标为历史）。

## 1. 角色与总约定

| 项 | 约定 |
| --- | --- |
| 通信模型 | 单条 TCP 长连接，全双工；连接由 ws 主动发起 |
| 设备实例 | 一个 `device-sim` 进程 = 一台虚拟心电设备 = 一条采集数据源；监听 `127.0.0.1:9000`，不支持一个进程模拟多台设备 |
| 会话数量 | M1–M4 仅允许 **1 个 ws 会话**；已有活动会话时拒绝新连接（见 1.1） |
| 设备运行模型 | **sim 进程启动即持续采样**：采样时钟 250 Hz 自由运行，`sequence` / `firstSampleIndex` 一直递增，与 ws 是否连接、握手、断开无关。真实床旁心电设备上电后即持续采集，网络连接只决定“有没有人在看”，因此**不提供远程启停采集/推送的控制命令** |
| 握手 | sim 在 accept 并确认无其他活动会话后主动发 `Hello`（设备上线）；ws 回 `Ack(Ok)` 握手完成，sim 随即**自动连续推送** `WaveformFrame`。握手只确认协议版本与双方就绪 |
| 命令报文 | 仅 `Hello` / `Ack`；`Error` 保留用于不可恢复错误。`Status(6)` 保留不用，收到时回 `Ack(Unsupported)`；原 `Start(4)` / `Stop(5)` 已取消，编号空出不复用；不新增 `Pause/Resume` |
| 不需应答报文 | `WaveformFrame` 逐帧不确认；丢帧/缺口由 `sequence` 与 `firstSampleIndex` 连续性检测 |
| 工作站本地功能 | **开始/停止记录**、**暂停/冻结显示**都是 ws 本地 UI 功能，不下发协议命令：冻结只停止刷新曲线（默认继续解析和记录），停止记录只关闭本地记录文件；sim 侧始终连续推送，ws 不需要的帧丢弃即可 |
| 字节序 | 所有多字节字段小端；统一信封格式见第 2.1 节 |

**为什么不要 Start / Pause / Resume / Stop**：结合真实医疗与 SRS：

- 床旁监护/遥测设备上电即持续采集并向中央站自动推流，中央站不会也不能远程“停止监护”；中央站的暂停是**本地冻结显示**，记录的开始/停止是**本地记录操作**。
- 静息 12 导联心电图机的采集由设备端操作员本机触发，完成后上传记录，不是由工作站远程启停的流。
- SRS 明确 M1 是“模拟设备**持续发数**，上位机正确解析并实时绘图”；FR-02 要求断开重连后的采样缺口可识别；FR-04 的“每次采集形成独立记录”是 ws 本地定义记录边界（收到首帧到最后停止记录），不需要设备配合。
- 模拟器要演示的断连、异常报文由 sim 侧场景注入（SRS 对 device-sim 的描述），也不是 ws 控制命令。

### 1.1 单设备单会话约束（M1–M4）

依据：SRS 定位为“为模拟心电设备提供一个桌面采集工作站”，验收场景为 1 台 sim 对 1 个 ws；FR-07 的 Modbus 状态也是“同一模拟设备”的另一个只读接口；上位机只有一个连接入口和单个 `EcgClient`。因此本阶段严格 1:1：

- **sim 侧**：`SimServer` 设 `kMaxSessions = 1`。accept 后先检查活动会话数；已有会话时记录日志（含对端地址）并**立即关闭新连接**，不写入 `sessions_`、不发 Hello，已建立的会话与设备采样均不受影响。超额连接**不回复任何报文**（尚未握手，直接关闭最安全）。
- **ws 侧**：同一时刻只维护一条连接；重复点击连接按钮时，先断开旧连接并清空 `buffer_`、半帧状态与状态机，再发起新连接。
- **运行与推送分离**：设备采样始终运行；连接并完成握手后自动向该连接推送波形；断开只关闭推送，不停止设备采样。
- **会话生命周期**：sim 在读/写出错时立即关闭 socket 并从 `sessions_` 摘除，只有摘除后到达的新连接才会被接受；`sessions_` 不得残留已断开的会话。
- **不在范围**：一设备多工作站（中央监护广播模型）、多设备并发（端口/设备标识/UI 多连接）、远程控制采集（若将来需要，另行升级协议版本），均不属于 M1–M4。

## 2. 报文格式

### 2.1 统一信封（不变）

`6 B 头（magic 2 + type 1 + version 1 + length 2）+ N B 载荷 + 4 B CRC32`，多字节小端。

### 2.2 命令报文体（本版修改）

原 4 B 只有 `requestId`，Ack 无法表达成功/失败或错误原因。在命令报文体末尾加 1 B `result`：

| 偏移 | 宽度 | 字段 | 说明 |
| --- | ---: | --- | --- |
| 0–3 | 4 | `requestId` | 请求流水号，规则见 3.1 |
| 4 | 1 | `result` | 结果码；请求类命令固定填 0，接收方忽略此值 |

- 命令类整包长度 = 6（头）+ 5（载荷）+ 4（CRC）= **15 B**。
- `kProtocolVersion` 保持 **1**：项目仍在开发阶段，sim 与 ws 同仓同步演进，不靠版本号区分旧 4 B 报文。
- 代码影响（已落地，2026-12-20）：新增常量 `kCommandBodySize = 5`；`CommandBody` 增加 `ResultCode result = ResultCode::Ok`；`encodeCommandPacket()` 写 5 B；`decodeCommandBody()` 按 `kCommandBodySize` 校验并读回 1 B `result`，结果码不在 `Ok ~ Busy` 内时返回 `std::nullopt`。

| 值 | 名称 | 含义 |
| ---: | --- | --- |
| 0 | Ok | 成功（请求类命令占位） |
| 1 | InvalidState | 当前状态不允许该命令（保留） |
| 2 | BadParam | 字段非法（如载荷长度不符） |
| 3 | Unsupported | 不支持的类型或协议版本（如收到保留的 `Status` 或未知报文类型） |
| 4 | Busy | 内部忙，暂时无法处理（保留） |
| 5–255 | — | 保留 |

- 请求方收到 `result != 0` 的 Ack：该请求失败，**不重试**；记录日志并提示。
- `Error` 用 `result` 带错误码：`requestId` 填对应请求号（与具体请求无关的连接级错误填 0）；发出 `Error` 后双方关闭连接。

### 2.3 MessageType 使用情况

| 值 | 名称 | 本阶段是否使用 | 说明 |
| ---: | --- | --- | --- |
| 1 | WaveformFrame | 使用 | sim → ws，连续波形帧 |
| 2 | Hello | 使用 | 握手请求，sim → ws，仅此一处请求方为 sim |
| 3 | Ack | 使用 | 应答，ws → sim（未来反向请求时也可由 sim → ws） |
| 4 | （已取消） | 不复用 | 原 Start；编号空出，收到按未知 type 处理 |
| 5 | （已取消） | 不复用 | 原 Stop；同上 |
| 6 | Status | **保留不用** | 收到回 `Ack(Unsupported)`，不改变状态 |
| 7 | Error | 保留 | 不可恢复错误通知，发出后关闭连接 |

不新增 `Pause` / `Resume` 枚举值。`isCommandType()` 只认 `Hello`、`Ack`、`Status`、`Error`，`WaveformFrame` 与原 4/5 均不算命令类；`isValidMessageType()` 只认上表 5 个已定义类型。

## 3. 规则细则

### 3.1 requestId 分配与配对

- **谁分配**：请求方分配，应答方原样回填。M1–M4 只有 sim 发起 `Hello`，由 sim 分配；ws 回 `Ack` 回填同一 id。规则同时写清，便于以后 ws 发起查询类命令时沿用：两端各自维护独立计数器，本端收到的 Ack 只匹配本端未决请求。
- **0 保留**：表示无效 / 无需应答 / 连接级通知（`Error` 的 `requestId=0`）。
- **溢出处理**：每次分配执行 `if (++id == 0) id = 1;`——`uint32` 计到 `0xFFFFFFFF` 后再自增变为 0，直接跳到 1，保证任何合法请求都不会用到 0。sim 的 `Session::nextRequestId()` 已按此实现，ws 将来新增请求方能力时沿用同一规则。
- **唯一性**：一次自增周期是 2^32−1 条命令，单连接实际不可能回绕，视为连接存续期内唯一。
- **重试规则**：超时重发必须沿用原 `requestId`，不重新分配。
- **不匹配的 Ack**：不在本端未决请求表中的请求号，丢弃并记日志，不改状态。
- **重复请求幂等**：接收方保留最近已处理请求的 `(requestId, result)` 记录，重复到达时直接回相同 `result` 的 Ack，不重复执行动作（重复 Hello 不重置 ws 已有数据与基线）。

### 3.2 超时与重试

- **sim**：发出 `Hello` 后等 ws 的 `Ack`，超时 **T = 3 s**（可配置）后用原 `requestId` 重发，最多 2 次；仍无应答则断开连接，回初始状态。
- **ws**：建连后若 **W = 5 s** 内未收到 `Hello`，主动断开（可重试连接）。
- 接收方无论成功失败都及时回 Ack，不重传。
- 波形流阶段无逐帧确认；如需检测“设备静默”，由 ws 本地做接收空闲超时提示（不影响协议状态，见第 6 节）。

### 3.3 状态机

**sim 侧**（设备采样时钟始终运行；状态只表示连接/推送状态）

```mermaid
stateDiagram-v2
    [*] --> WaitHelloAck: accept 且无活动会话，发 Hello
    WaitHelloAck --> Streaming: 收 Ack(Ok)
    WaitHelloAck --> [*]: Ack 失败 / 超时重试耗尽
    Streaming --> [*]: 断开 / Error
```

| 状态 | 收到 / 事件 | 动作 | 次态 |
| --- | --- | --- | --- |
| WaitHelloAck | Ack(Ok) 且 id 匹配 | 开始向本连接连续推送 WaveformFrame | Streaming |
| WaitHelloAck | Ack(result≠0) 或超时重试耗尽 | 断开 | 初始 |
| Streaming | 采样定时器到点 | 持续采样并编码推送 WaveformFrame | Streaming |
| Streaming | Status(6) / 未知 type | 能读出 `requestId` 时回 `Ack(Unsupported)`，不改状态 | Streaming |
| Streaming | 不匹配的 Ack / 非法帧 | 丢弃并记日志 / 滑动重同步 | Streaming |
| 任意 | 断开 / 收到 Error | 关闭推送，清会话缓冲；**设备采样时间线继续推进** | 初始 |

**ws 侧**

```mermaid
stateDiagram-v2
    [*] --> WaitHello: TCP 已连接
    WaitHello --> Streaming: 收 Hello，回 Ack(Ok)
    WaitHello --> [*]: 5 s 未收到 Hello / 断开
    Streaming --> Streaming: 收 WaveformFrame（解析、显示、按需记录）
    Streaming --> [*]: 断开 / Error
```

| 状态 | 收到 / 事件 | 动作 | 次态 |
| --- | --- | --- | --- |
| WaitHello | Hello(id) | 清缓冲与连续性基线，回 `Ack(Ok)` | Streaming |
| WaitHello | 其它命令 | 回 `Ack(InvalidState)` | WaitHello |
| WaitHello | 5 s 内未收到 Hello | 断开 | 初始 |
| Streaming | WaveformFrame | 校验并解码；更新连续性基线；交显示；若本地在记录中则写入当前记录；**不回 Ack** | Streaming |
| Streaming | 重复 Hello（同 id 重试） | 幂等再回 `Ack(Ok)`，不清空已有数据与基线 | Streaming |
| Streaming | 保留命令 / 未知 type | 能读出 `requestId` 时回 `Ack(Unsupported)`，不改状态 | Streaming |
| Streaming | 不匹配的 Ack / 非法帧 | 丢弃并记日志 / 滑动重同步 | Streaming |
| 任意 | 断开 / Error | 当前记录按未完成/带缺口定稿，清缓冲与状态 | 初始 |

ws 的本地动作（开始/停止记录、暂停/冻结显示）只改变本地 UI 与记录状态，**不改变协议状态、不向 sim 发报文**。

### 3.4 连续性与缺口

- sim 采样时钟自由运行，`sequence` 每帧 +1，`firstSampleIndex` 每帧增加 `samplesPerChannel`（250 Hz、批量 N 个样本时增 N）。
- 一次连续推送内 ws 期望二者严格连续；以下情况会产生可识别的缺口，ws 记录缺口（FR-02 / FR-04）：
  - ws 断开后重连：新连接首帧索引比断线前最后一帧跳进一段，代表断线期间设备仍在采样的空白。
  - ws 本地丢弃的帧（如冻结期间若选择不记录）：按索引差计算缺口。
  - sim 场景注入的异常报文/断连。
- 新一次本地“开始记录”以当时收到的第一帧索引为记录起点；设备不补发历史样本。
- 本地“暂停/冻结显示”默认只停刷新、继续接收，不产生缺口；冻结期间是否暂停记录见第 6 节待决定项（默认继续记录）。

### 3.5 非法序列与容错

| 情况 | 处理 |
| --- | --- |
| 信封字段非法 / CRC 失败 | 丢弃该帧并按现有逻辑滑动重同步（`handleReadyRead` 的 `++pos` / `sim` 的 `resyncHeader`） |
| 保留命令（Status(6)）或已取消编号 4/5 | 能读出 `requestId` 时回 `Ack(Unsupported)`，状态不变 |
| 未知 `type`（未来版本新增） | 信封完整且能读出 `requestId` 时回 `Ack(Unsupported)`，否则丢弃；不改变状态 |
| 重复的同 id 请求（Hello 重试） | 幂等：回相同 `result` 的 Ack，不重复执行动作 |
| 非预期方向报文（如 sim 收到 WaveformFrame） | 丢弃并记日志，不崩溃 |

### 3.6 断开与重连

- 任一方断开：清空接收缓冲与半帧状态；本次本地记录按未完成/带缺口处理；双方状态回初始，下次连接重新从 Hello 开始。
- **设备采样不随断连停止**：ws 断开只关闭向该连接的波形推送并释放会话；sim 的采样时钟、`sequence`、`firstSampleIndex` 继续按 250 Hz 推进。重连握手后 sim 从**当前采样时刻**继续推送，ws 以首帧索引相对断线前最后一帧的跳变识别断线缺口（FR-02），不补发历史样本。
- **sim 侧会话摘除**：读/写出错时立即关闭 socket 并把该 Session 从 `sessions_` 摘除（`sim_server.cpp` 现有 TODO 必须补齐）。只有摘除后到达的新连接才会被接受（见 1.1）；遍历会话表前先拷贝 id/`weak_ptr` 列表，避免回调中 `erase` 导致迭代器失效。
- **超额连接**：已有活动会话时新连接按 1.1 直接关闭；ws 在 sim 感知旧连接断开前重连会被拒绝，由 ws 侧重试或等旧会话摘除后再连。旧会话的读空闲超时兜底（如 15 s）属于第 6 节待决定项，当前默认不加。
- **异常隔离**：`accept` 回调不得抛出异常穿透 `io.run()`——`remote_endpoint()` 改用带 `error_code` 的重载并处理错误；accept 失败后仍应按策略续挂 `doAccept()`，否则一个坏连接会让监听永久停摆。
- ws 重复点击连接按钮时，应先断开旧连接并清空 `buffer_` 与状态，再发起新连接。
- **诊断日志**：日志统一带 `会话[id]` 与 `requestId`（例如 `会话[1] 收到 Ack requestId=1 result=Ok，开始推送`）。

### 3.7 版本不符

- 信封第 4 字节与 `kProtocolVersion` 不等：按非法头处理（滑动重同步 / 丢弃）。
- 表现为始终收不到有效 Hello，由 3.2 的等待超时兜底断开；sim 侧记录版本不匹配日志便于排查。
- 若将来需要版本/能力协商或远程控制命令，扩展对应报文体并再次升级协议版本。

## 4. 完整交互时序

| # | 方向 | type | 触发条件 | requestId | result | 动作 | 状态变化 |
| ---: | --- | --- | --- | --- | --- | --- | --- |
| 1 | sim → ws | Hello | accept 且当前无活动会话（见 1.1） | sim 分配 | 0 | ws 清缓冲与连续性基线 | ws WaitHello→Streaming；sim →WaitHelloAck |
| 2 | ws → sim | Ack | 收到 Hello | 回填 Hello 的 id | Ok | sim 匹配未决请求，开始连续推送 | sim WaitHelloAck→Streaming |
| 3 | sim → ws | WaveformFrame × N | 采样定时器到点（设备持续采样） | — | — | ws 校验解码、连续性检查、交显示并按本地记录状态写入 | 不变 |
| 4 | ws 本地 | — | 操作员开始/停止记录、暂停/冻结显示 | — | — | 只改 ws 本地 UI 与记录状态，不发报文 | 协议状态不变 |
| 5 | 断开 | — | 任一方关闭 / 网络中断 / Error | — | — | sim 关闭推送并摘除会话（采样继续）；ws 记录定稿为未完成/带缺口 | 双方回初始 |
| 6 | 重连 | Hello → Ack | ws 重新连接 | 新连接重新分配 | Ok | 新连接首帧索引体现断开期间缺口 | 重新进入 Streaming |

M1 正常链路只有第 1–3 步循环；第 4 步是工作站本地功能；第 5–6 步覆盖 FR-02 的断连重连验证。

## 5. 落地改动清单

| 位置 | 改动 |
| --- | --- |
| `simecg-core/frame.h` | **已完成（2026-12-20）**：新增 `kCommandBodySize = 5` 与 `ResultCode` 枚举；`CommandBody` 增加 `ResultCode result`；`kProtocolVersion` 保持 1；删除 `Start` / `Stop` 枚举（4/5 编号空出不复用），`Status = 6`、`Error = 7` 保持方案编号；`isValidMessageType()` / `isCommandType()` 改为白名单判断，波形帧与原 4/5 不算命令类 |
| `simecg-core/frame.cpp` | **已完成（2026-12-20）**：`encodeCommandPacket` 按 5 B 写 `requestId + result` 并校验结果码；`decodeCommandBody` 按 `kCommandBodySize` 校验、读回 1 B `result` 并拒绝 5~255 保留值；新增 `libs/simecg-core/tests/frame_test.cpp`（CTest 目标 `simecg-core-tests`，2026-12-20 运行 102 项检查全部通过） |
| `device-sim/session` | 待实施：去掉“收到 Start 才开始发帧”的逻辑，握手完成后直接进入连续推送；进程启动即运行 250 Hz 采样定时器（`sequence`/`firstSampleIndex` 从 0 起持续递增，连接断开不重置）；收到 `Status` / 未知命令回 `Ack(Unsupported)`，其余未知帧丢弃；修 `doWrite` 缓冲区悬垂（已改 `shared_ptr` 持有，2026-12-20）并加**每会话写队列**（同一时刻至多一个在途 `async_write`）；`Hello` 超时重试保留 `Session::nextRequestId()` 与最近 `(requestId,result)` 幂等记录 |
| `device-sim/sim_server` | 增加 `kMaxSessions = 1`，accept 后超额连接记录日志并立即关闭，不进入 `sessions_`、不发 Hello；读/写出错时从 `sessions_` 摘除并释放 Session（不触碰采样时钟）；`remote_endpoint()` 改带 `error_code` 重载并捕获异常，accept 失败不得让监听停摆 |
| `device-sim/main` | 保持单设备监听 `127.0.0.1:9000` 硬编码；端口参数化与多设备不在 M1–M4 范围 |
| `workstation/ecg_client` | 保持只发 Ack（回填 Hello 的 id）；`dispatchPacket` 处理 Hello（回 Ack 并进入 Streaming）、Ack 匹配、WaveformFrame 解码与连续性检查；断开/Error 清 `buffer_` 与状态；**无 Start/Pause/Resume/Stop 发送逻辑** |
| `workstation/mainwindow` | 连接按钮保持；开始/停止记录、暂停/冻结显示实现为本地 UI 行为，不向 `EcgClient` 下发协议命令；重复连接前先断开旧连接并清状态 |

## 6. 待决定

每条给出当前默认做法；拍板后把结论写回正文对应小节并从本节删除该行。

| 未决项 | 当前默认做法 | 重新讨论的触发条件 |
| --- | --- | --- |
| 握手超时与重试取值（T = 3 s、重试 2 次、ws 等 Hello 5 s） | 按第 3.2 节初值实现，三个值均可配置 | 联调实测出现误断或等待过久 |
| 结果码集合：是否只保留 `Ok / Unsupported / BadParam` | 枚举保留 0–4 全部定义；收到 `InvalidState`、`Busy` 按失败处理，不重试 | 实现后确认没有分支使用这两个码，再裁剪并同步文档 |
| 半开连接发现：M1–M4 是否加读空闲超时（如 15 s）自动摘除旧会话 | 不加读空闲超时，靠 sim 感知 EOF / 写错误摘除；ws 被拒后重试连接 | 演示中频繁出现 ws 异常掉线后重连被拒 |
| 设备采样时钟起点 | 从 `device-sim` 进程启动且第一个采样定时器触发时开始（`sequence=0`、`firstSampleIndex=0`） | 测试需要可复现的确定起点时，改为固定到“监听就绪时刻” |
| ws 冻结显示期间是否同时暂停记录 | 继续解析、继续记录、只停刷新，不产生缺口 | 产品要求“冻结即暂停记录”时，作为 ws 本地开关实现，并在记录中标注缺口原因 |
| 远程控制命令（如远程启动一次 12 导联采集） | M1–M4 不实现 | 后续版本确需远程控制时，新增命令类型并升级协议版本 |
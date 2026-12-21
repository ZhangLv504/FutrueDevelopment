# SimECG-WS 文档索引

先读[项目进度与交接](PROJECT_PROGRESS.md)确认阶段和验证边界，再打开需求或设计文档。知识点按主题学习与查阅，见[知识点索引](knowledge/KNOW_INDEX.md)。

| 类别 | 文档 | 摘要或关键词 | 状态 | 更新日期 |
| --- | --- | --- | --- | --- |
| 需求 | [模拟心电采集与归档工作站 SRS](requirements/req-模拟心电采集与归档工作站-SRS.md) | TCP 采集、绘图、保存回放、DICOM 波形导出与本地 C-STORE 的需求和验收 | SRS-ECG-001 v0.2 草案，现行开发范围 | 2026-12-12 |
| 架构 | [sim 与 ws 交互方案](architecture/arch-sim与ws交互方案.md) | 单设备单会话 1:1；Hello/Ack 握手与 15 B 命令包（`kProtocolVersion=1`、命令体 `requestId + ResultCode result`、`kCommandBodySize=5`）；sim 启动即 250 Hz 连续采样、握手后连续推送 WaveformFrame，取消 Start/Pause/Resume/Stop；序号与采样索引缺口识别；落地改动清单与待决定项 | 第三稿草案（2026-12-20），帧层已落地（5 Byte 命令体、`kProtocolVersion=1`、`simecg-core-tests` 102 项通过）；device-sim 与 workstation 交互改动待实施 | 2026-12-20 |
| 架构 | [TCP 波形帧设计](architecture/arch-帧设计方案.md) | 旧版 28 B 固定头帧格式、流式接收、序号与采样缺口（仅作设计推演记录） | 历史（已被 [sim 与 ws 交互方案](architecture/arch-sim与ws交互方案.md) 取代）；现行帧格式以 `frame.h` 的统一信封为准 | 2026-12-20 |
| 规范 | C++ 注释风格规范（文件缺失） | 载体分工（.h 类与所有函数声明用 Doxygen、.cpp 只写作用加 `1) 2) 3)` 步骤注释）、行宽 100、标记标签与自检清单 | 链接失效：原链接 `../../C++注释风格规范.md`（即 `FutrueDevelopment/C++注释风格规范.md`）在工作区不存在（2026-12-20 核对），正文待恢复；原记录为 v0.1 草案，与 SimESS-WS 共用 | 2026-12-20 |
| 知识点 | [知识点索引](knowledge/KNOW_INDEX.md) | 开发环境与踩坑、CMake、C++ 语义、Asio 入门与读写函数族、写队列与缓冲区、网络流式解帧，共 8 篇（含 1 篇 HTML 流程图） | 现行；各篇验证状态见知识点索引 | 2026-12-20 |
| 历史 | [立项与旧文档去向](archive/archive-立项与历史材料.md) | DICOM Viewer 构想、早期对话记录、原始备份恢复位置 | 归档，不参与里程碑验收 | 2026-12-12 |

进度变化先更新[项目进度](PROJECT_PROGRESS.md)，只有对应的需求、设计或验收依据变化时才同步专题文档。需求编号在本项目 SRS 内解释。

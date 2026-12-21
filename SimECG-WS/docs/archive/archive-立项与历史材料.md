# 立项与历史材料

## 项目边界

根目录旧 `对话.md` 记录早期行业方向讨论及 DICOM Viewer 立项过程。旧 `SimECG-WS/Doc/SRS.md` 是独立的医学影像阅片工作站构想，涉及影像导入、病例索引、显示测量和影像网络操作。两份原件已归入同一次备份。

当前 SimECG-WS 的开发范围以[模拟心电采集与归档工作站 SRS](../requirements/req-模拟心电采集与归档工作站-SRS.md)为准。它处理合成心电波形、采集记录和 DICOM 波形归档。DICOM Viewer 构想不参与 SimECG-WS 的里程碑验收。

## 恢复位置

2026-12-11 的原始备份已按项目拆分。SimECG-WS 相关原件在 `SimECG-WS/docs/.backup/20261211-140132/`，含根目录 `对话.md` 与 3 份 SimECG-WS 文档；SimESS-WS 相关原件在 `SimESS-WS/docs/.backup/20261211-140132/`，含 3 份文档。两处各带一份 `manifest.json`，记录原相对路径（以仓库根目录为起点）、字节数与 SHA-256。需要回溯时，按原路径定位单个文件并与清单核对。恢复同名路径前先检查该路径是否已有新内容。

2026-12-12 文档重组前的快照在 `SimECG-WS/docs/.backup/20261212-212354/`，覆盖重组涉及的根 `docs/` 文档与 SimECG-WS 原有 `Doc/` 文档。

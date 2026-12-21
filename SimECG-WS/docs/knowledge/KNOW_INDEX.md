# SimECG-WS 知识点索引

面向开发者学习与查阅，按主题分组；需求、架构、规范、进度等交付物见[文档索引](../DOC_INDEX.md)。

## 工具链与构建

| 文档 | 覆盖内容与关键词 | 状态 | 更新日期 |
| --- | --- | --- | --- |
| [CMake INTERFACE 目标与依赖传递关键字](kb-CMake相关知识点.md) | INTERFACE 库、PRIVATE/PUBLIC/INTERFACE 作用域、ALIAS、Asio 接线 | 示例取自本工程，验证步骤尚未实测 | 2026-12-12 |
| [开发环境配置与踩坑](kb-开发环境配置与踩坑.md) | CLion + MSVC 中文乱码的两阶段成因与两种方案（当前对齐 GBK）；Run 正常、Debug 无输出的 stdout 全缓冲；Run 中文正常、Debug 中文乱码的 Run/Debug 通道编码差异（CPP-28938）与统一 UTF-8 解法 | 当前采用对齐 GBK，仅覆盖 Build/Run；现象与解法已记录，未重新实测 | 2026-12-15 |

## C++ 语言与标准库

| 文档 | 覆盖内容与关键词 | 状态 | 更新日期 |
| --- | --- | --- | --- |
| [C++ 相关技术知识点](kb-C++相关技术知识点.md) | map::emplace 插入不可拷贝 socket：花括号列表无法推导模板参数、左值触发拷贝构造报错、insert 与 emplace 差异、try_emplace 推荐；写队列为什么选 `std::deque` 而不是 `std::queue`/`vector`/`list`；按值传参后 `std::move` 入队为何安全、复制发生在调用点（左值/右值/prvalue 复制消除）；`std::optional` 的返回值/判空/取值用法，以及作为函数参数（按值、const 引用、非 const 引用、可空指针）的写法与调用点传参；函数对象六种形态（函数指针、仿函数、lambda、`std::bind`、`std::function`、模板回调）、捕获方式与生命周期、`using Callback = std::function<void()>;` 的成员/传参/判空/释放套路、`std::function` 空调用 `std::bad_function_call` 与 SBO 实测、C++23 `std::move_only_function` | 以本工程客户端表与 `decodePacket()` 返回值为例；第 9 节在 MSVC 19.38 下实测 `verify13_function_obj` / `verify14_move_only_function` / `case_function_callback`，未在 MinGW 复测；写法对照已整理，未重新编译实测 | 2026-12-20 |

## Asio 网络编程

| 文档 | 覆盖内容与关键词 | 状态 | 更新日期 |
| --- | --- | --- | --- |
| [Asio 入门与案例](kb-Asio入门与案例.md) | io_context、buffer 生命周期、strand、取消与超时、C++20 协程；架构流程图（Mermaid）、7 个可编译案例与 API 参考章节；第 9 节只留读写选型表，接口细节转到读写函数族 | 案例与验证程序在 MinGW g++ 13.1 与 MSVC cl 19.29.30159 下编译运行一致；2026-12-15 新增 `verify9_rw` 在 MSVC 19.38 下 13 组读写用例通过，未在 MinGW 复测；Mermaid 未渲染验证 | 2026-12-15 |
| [Asio 相关技术知识点](kb-Asio相关技术知识点.md) | 同一 socket 不能并发 `async_write`（单线程也会字节交错）、每会话写队列（单在途写）写法、发送缓冲区生命周期（引用成员/按值悬垂/`shared_ptr` 或队列持有）；Asio 中 socket 与 Session 的组合关系、生命周期托管、所有权转移、发送队列，以及 `enable_shared_from_this` 的作用与用法；`async_read_some` 的 `MutableBufferSequence` 与 `ReadToken` 含义、四种完成令牌对照；`steady_timer` 类型对照与取消/重设到期时间语义，`async_wait` 回调触发条件与错误码（到期/已过期/从未设时间/取消/重设/析构/未 `run()` 或已 stopped 的实测结果），周期调度 `expires_after` 与 `expires_at` 固定节拍实测对比（Windows 4 ms 周期被放大到约 15.6 ms/拍、`expires_at` 成簇补拍），250 Hz `Sampler` 采样时钟与 C++20 协程案例 | 2026-12-20 整理，结合本工程 `Session::doWrite` 悬垂修复与 250 Hz 采样时钟讨论；写队列示例未编译实测；第 6 节 `verify11_timer`、`verify12_timer_when` 与两个定时器案例在 MSVC 19.38 下编译运行，未在 MinGW 复测；Session 与 `async_read_some` 两节自 C++ 篇移入 | 2026-12-20 |
| [Asio 读写函数族（同步与异步全表）](kb-Asio读写函数族.md) | 22 个读写接口逐个给出职责、原型、传输保证、失效条件与可照抄的用法示例：`read_some`、`receive`、`async_read_some`、`async_receive`、`asio::read`、`asio::async_read`、`read_until`、`async_read_until`、`write_some`、`send`、`async_write_some`、`async_send`、`asio::write`、`async_write`、`read_at`、`write_at`、`async_read_at`、`async_write_at`、`receive_from`、`send_to`、`async_receive_from`、`async_send_to`；含缓冲三形态、完成条件、阻塞模式、错误码判定与帧协议写法 | `verify9_rw` 13 组用例在 MSVC 19.38 下通过；`async_receive` / `async_send` / `async_*_at` / `async_*_from` / `async_*_to` 的运行时行为未实测 | 2026-12-15 |
| [Asio 用法流程图（HTML）](kb-Asio入门与案例.html) | 架构分层图、异步操作跨层流程、9 张流程图、节点与核心 API 对照 | 自包含页面；结构校验通过，未做截图核验 | 2026-12-12 |

## 网络协议与流式解帧

| 文档 | 覆盖内容与关键词 | 状态 | 更新日期 |
| --- | --- | --- | --- |
| [网络流式解帧与状态机设计](kb-网络流式解帧与状态机设计.md) | TCP 粘包与半包、固定读块+环形缓冲与状态机精确读取两种方案对比、先读 6 B 固定头再按长度读变长体、头部非法的有界滑动重同步、零长度读活锁与缓冲区约束 | 示例取自 device-sim 的 Session 实现；MSVC 19.38 编译链接通过，半包/脏字节运行时样例未实测 | 2026-12-17 |

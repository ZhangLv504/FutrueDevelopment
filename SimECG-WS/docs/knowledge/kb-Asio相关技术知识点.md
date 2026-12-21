# 知识点　Asio 相关技术知识点

- **关键词**　asio::async_write、并发写、重叠写、写队列、发送缓冲区生命周期、悬垂引用、shared_ptr、TCP 字节流交错、Session、socket 与 Session、enable_shared_from_this、shared_from_this、控制块、std::bad_weak_ptr、async_accept、async_read_some、MutableBufferSequence、ConstBufferSequence、ReadToken、completion token、async_initiate、use_awaitable、use_future、deferred、scatter-gather I/O、steady_timer、basic_waitable_timer、system_timer、high_resolution_timer、定时器、expires_after、expires_at、expiry、async_wait、cancel、cancel_one、operation_aborted、回调触发时机、定时器析构、周期任务、固定节拍、漂移、采样时钟、Sampler、timeBeginPeriod
- **关联功能**　[Asio 读写函数族（同步与异步全表）](kb-Asio读写函数族.md)（`async_write` 原型与注意事项）、[Asio 入门与案例](kb-Asio入门与案例.md)（`buffer` 生命周期；第 8 节 `steady_timer` 接口清单、第 10 节超时写法）、[C++ 相关技术知识点](kb-C++相关技术知识点.md)（移动语义、`std::deque` 写队列选型）、[sim 与 ws 交互方案](../architecture/arch-sim与ws交互方案.md)（250 Hz 自由运行采样时钟、`sequence` / `firstSampleIndex`）
- **关联代码**　[session.cpp](../../apps/device-sim/src/session.cpp)、[session.h](../../apps/device-sim/src/session.h)、[sim_server.h:23](../../apps/device-sim/src/sim_server.h)、[sim_server.cpp:45](../../apps/device-sim/src/sim_server.cpp)、[sample_timer.h](../../apps/device-sim/src/sample_timer.h)（`SampleTimer` 空骨架）、[basic_stream_socket.hpp:1069](../../third_party/asio/include/asio/basic_stream_socket.hpp)、[steady_timer.hpp](../../third_party/asio/include/asio/steady_timer.hpp)、[basic_waitable_timer.hpp](../../third_party/asio/include/asio/basic_waitable_timer.hpp)

2026-12-20，device-sim 的 `Session::sendHello()` 通过 `doWrite()` 发起异步写。讨论中引出两个问题：
一是发送缓冲原来按值传参，函数返回后局部 `vector` 析构，`async_write` 读到已释放内存，导致工作站收不到 Hello；
二是如果先后调用两次 `sendHello()`，虽然缓冲已经各自用 `shared_ptr` 持有，两次 `async_write` 仍会同时挂起在同一个 socket 上，字节可能交错，同样会让对端解不出帧。此外还整理了两个问题：Asio 中 socket 与 Session 是什么关系（第 4 节），以及 `async_read_some` 的两个模板参数 `MutableBufferSequence` 与 `ReadToken` 分别是什么（第 5 节）。
同日讨论模拟设备的 250 Hz 采样时钟放在 `SimServer` 还是独立的 `Sampler` 类，结论是独立 `Sampler` 持有 `steady_timer`；由此整理了定时器类型、取消语义与周期调度的实测精度（第 6 节）。

## 1. 同一个 socket 上不能同时挂起两个 `async_write`

**关键词**　asio::async_write、并发写、重叠写、字节交错、单线程、async_write_some

`asio::async_write` 的语义是"把整个缓冲区写完，然后回调一次"，内部会循环调用若干次 `async_write_some`。在它完成回调触发之前再发起第二个 `async_write`，两个写操作就重叠在同一个连接上：

- Asio 不保证重叠写之间的顺序，两次报文的字节可能互相穿插；
- 对端按"6 Byte 头 + length + 载荷 + CRC"解帧时，会因同步字或长度错位而丢弃/重同步，看起来就是"服务端发了两次，客户端一个完整包也收不到"；
- 这是**单线程也会发生**的问题：`io_context` 单线程只保证回调不并发执行，但异步操作本身就是挂起后交错推进的，不需要多线程也能重叠。

对比：只有在上一次 `async_write` 的完成回调里再发起下一次写，才保证前一段字节已经全部写入内核。

## 2. 正确做法：每会话写队列，单在途写

**关键词**　写队列、单在途写、enqueue、doWrite、完成回调、std::deque、Session

核心约束只有一条：**任意时刻至多一个在途的 `async_write`**，其余待发数据排队。

```cpp
// 入队：把待发字节的所有权交给队列；只有队列原本为空时才启动写
void Session::enqueue(std::vector<std::uint8_t> bytes)
{
    const bool idle = queue_.empty();
    queue_.push_back(std::move(bytes));
    if (idle)
    {
        doWrite();
    }
}

// 出队：一次只取队首发起 async_write，完成回调里才 pop 并推进下一帧
void Session::doWrite()
{
    auto self = shared_from_this();
    asio::async_write(socket_, asio::buffer(queue_.front()),
        [this, self](const asio::error_code& ec, std::size_t)
        {
            if (ec)
            {
                closeSocket();
                return;
            }
            queue_.pop_front();
            if (!queue_.empty())
            {
                doWrite();
            }
        });
}
```

要点：

- 队列元素在**完成回调里**才能出队，写完成前不能 `pop_front`、不能修改内容；
- `std::deque<std::vector<uint8_t>>` 在两端增删不会移动其余元素，`queue_.front()` 的引用在 `async_write` 期间保持有效；
- 出错时统一关闭连接；本工程的后续版本可再补写失败日志与队列清理。
- 为什么队列选 `std::deque` 而不是 `std::queue` / `vector` / `list`，属于 C++ 标准库容器选型问题，见 [C++ 相关技术知识点](kb-C++相关技术知识点.md) 第 6 节。

## 3. 发送缓冲区的生命周期

**关键词**　发送缓冲区生命周期、悬垂引用、shared_ptr、asio::buffer、按值传参

即使只有一次写，缓冲区也必须活到 `async_write` 的完成回调执行完：

| 写法 | 生命周期 | 结论 |
| --- | --- | --- |
| `doWrite(const std::vector<uint8_t>& bytes)`，实参是调用方成员 `buffer_` | 成员随会话存在 | 只发一次时可用；以后复用或改写 `buffer_` 就会在写中途被覆盖 |
| `doWrite(std::vector<uint8_t> bytes)` 直接传 `asio::buffer(bytes)` | 形参在函数返回时析构 | 悬垂，读到已释放内存；Debug 堆释放后填 `0xDD` 立刻暴露，Release 偶尔像"能成功"，仍是未定义行为 |
| 移入 `shared_ptr` 并由完成回调捕获，或放进写队列持有 | 由持有者延长到写完成 | 推荐 |

本工程当前 `Session::doWrite()` 已改用 `shared_ptr` 持有字节（单次发送正确），写队列尚未实现；在连续推送波形帧之前必须补上，否则连续调用发送函数仍会触发第 1 节的并发写问题。

## 4. Asio 中 socket 与 Session 的关系

**关键词**　Session、socket、组合关系、enable_shared_from_this、shared_from_this、weak_ptr、控制块、std::bad_weak_ptr、async_accept、所有权转移

**问题场景**

SimECG-WS 的 `clients` 表（见 [C++ 相关技术知识点](kb-C++相关技术知识点.md) 问题 1–5）直接保存裸 `asio::ip::tcp::socket`。随着 SimECG-WS 加入异步收发、协议解帧和多次写，需要回答 socket 与常说的 Session 是什么关系、为什么不能只用 socket。

`asio::ip::tcp::socket` 是 Asio 提供的底层 I/O 对象；Session 是开发者自行封装的连接管理类，属于官方示例常用的命名约定。两者是组合关系（Has-a）：一条网络连接对应一个 Session，每个 Session 内部独占一个 socket。

**原理与结论**

| 维度 | `asio::ip::tcp::socket` | Session（自定义类） |
| --- | --- | --- |
| 来源 | Asio 库原生类 | 约定俗成的设计模式，官方示例常用命名 |
| 核心职责 | 执行底层异步读写（`async_read` / `async_write`） | 管理连接生命周期、缓冲区、发送队列、协议解析与业务状态 |
| 状态 | 只维护连接开关，不保存业务状态 | 有状态（鉴权状态、当前帧序号、用户 ID、心跳时间等） |
| 生命周期 | 必须由外部保证在异步回调完成前不被析构 | 通过 `std::enable_shared_from_this` 自我续命 |

**1. 托管异步生命周期（最核心的原因）**

Asio 的异步操作（如 `async_read_some`）会立即返回，回调在未来某个时刻才执行。回调触发前，socket 和读写缓冲区（buffer）绝对不能被销毁，否则会出现悬空引用或崩溃。

Session 继承 `std::enable_shared_from_this<Session>`，发起异步操作时把 `shared_from_this()` 捕获进回调，确保只要还有未完成的异步 I/O，Session 及其内部的 socket 和缓冲区就一定存活；所有回调结束且外部不再持有引用时，Session 自动析构，socket 随之关闭连接。

**2. 所有权转移（Acceptor → Session）**

服务端由 Server 持有 `tcp::acceptor`。每次 `async_accept` 得到新的 `tcp::socket` 后，通过 `std::move(socket)` 把所有权移交给新建的 Session，Server 随即继续监听下一个连接，读写交给该 Session 全权处理。这也复用了 [C++ 相关技术知识点](kb-C++相关技术知识点.md) 中的移动语义结论。

**3. 封装协议与解决并发写问题**

- **收包缓冲与拆包**：TCP 是字节流，socket 不懂"帧"的概念。Session 内部持有接收缓冲区，拼接字节流并调用类似 `decodeFrame` 的逻辑解出完整数据包。
- **发送队列**：Asio 严禁对同一个 socket 同时发起多个未完成的 `async_write`（会导致数据交错）。Session 内部用 `std::deque` 维护发送队列，保证同一时间只有一个 `async_write` 在途，前一个写完在其回调里再发下一个。

**4. `enable_shared_from_this` 的作用与用法**

它解决的是"对象内部如何安全拿到指向自己的 `shared_ptr`"，这是异步回调延长对象寿命的基础。

- **为什么不能直接用 `this`**：裸指针不参与引用计数。若写成 `std::shared_ptr<Session>(this)`，等于用同一地址新建了一个**独立控制块**，与原来的 `shared_ptr` 互不感知，两个控制块各自把对象析构一次，导致重复释放。
- **它做了什么**：`std::enable_shared_from_this<T>` 内部保存一个指向控制块的 `weak_ptr`。当对象由 `std::shared_ptr` 管理时，`shared_from_this()` 从这个 `weak_ptr` 还原出与原 `shared_ptr` **共享同一控制块**的新 `shared_ptr`，引用计数加一。
- **使用步骤**：类 public 继承 `enable_shared_from_this<T>` → 用 `std::make_shared<T>()` 创建对象 → 在成员函数里调用 `shared_from_this()`，并把它捕获进异步回调。

最小示例（暂不涉及网络）：

```cpp
#include <memory>

class Worker : public std::enable_shared_from_this<Worker> {
public:
    void start() {
        auto self = shared_from_this();   // 与持有者共享控制块，引用计数 +1
        // 把 self 捕获进异步回调；回调结束前 Worker 不会被析构
    }
};

auto w = std::make_shared<Worker>();      // 必须由 shared_ptr 管理
w->start();                               // 对象已接管，此处调用才安全
```

几个硬性约束：

- 必须 **public 继承**；private/protected 继承会让控制块无法关联，`shared_from_this()` 抛 `std::bad_weak_ptr`。
- 只能在对象已被 `shared_ptr` 接管之后调用。构造函数里控制块尚未关联，调用会抛 `std::bad_weak_ptr`。
- 栈上对象（`Worker w; w.start();`）同样没有控制块，也会抛 `std::bad_weak_ptr`。
- 不要用 `std::shared_ptr<Worker>(this)` 代替 `shared_from_this()`，这正是上面说的独立控制块问题。

**可复用示例**

```cpp
class Session : public std::enable_shared_from_this<Session>
{
public:
    // 从 Acceptor 接管 socket 的所有权
    explicit Session(asio::ip::tcp::socket socket)
        : socket_(std::move(socket)) {}

    void start() { doRead(); }

private:
    void doRead()
    {
        // 捕获 self，确保回调执行前 Session、socket_ 和 readBuf_ 均有效
        auto self = shared_from_this();
        socket_.async_read_some(
            asio::buffer(readBuf_),
            [this, self](std::error_code ec, std::size_t bytesTransferred)
            {
                if (!ec)
                {
                    // 处理数据 / 协议解帧...
                    doRead();   // 继续下一次读取，维持生命链
                }
                // 出错（如对端断开）时不再发起新异步操作；
                // 回调返回后 self 释放，Session 自动析构并关闭连接
            });
    }

    asio::ip::tcp::socket socket_;       // 底层连接
    std::array<std::uint8_t, 4096> readBuf_;  // 专属读缓冲
    // std::deque<std::vector<std::uint8_t>> writeQueue_;  // 专属写队列
};
```

上面 `doRead()` 里的 `auto self = shared_from_this();` 就是该机制的实际用法：`self` 只负责把引用计数留在回调里续命，`this` 只用于访问成员函数和成员，两者分工不同。

结合本工程的补充：

- 当前 [sim_server.h:23](../../apps/device-sim/src/sim_server.h) 的 `clients` 仍直接持有裸 socket，[sim_server.cpp:45](../../apps/device-sim/src/sim_server.cpp) 接收后立即 `emplace`，尚未引入 Session 层。若改为 Session 模式，map 的值类型应改为 `std::shared_ptr<Session>`，用 `std::make_shared<Session>(std::move(socket))` 创建。
- Session 必须由 `std::shared_ptr` 管理（例如 `make_shared`），不能在栈上创建，否则 `shared_from_this()` 会抛 `std::bad_weak_ptr`；也不要在构造函数里调用它。
- 从 map 中 `erase` 只减少一个 `shared_ptr` 引用；若还有异步操作在途，Session 仍会存活直到回调结束。需要立即断开时应显式调用 `close()` / `cancel()`，不能只靠移除容器元素。
- 容器 key 建议用 IP + 端口或 endpoint，单个 IP 无法区分同一主机的多个连接（与 [C++ 相关技术知识点](kb-C++相关技术知识点.md) 的 key 选型结论一致）。

**适用条件与限制**

- 每一个异步操作都要捕获 `self`；漏掉其中一个，就可能在该操作回调前因无外部引用而提前析构。
- `shared_from_this()` 只能取到由 `shared_ptr` 管理的对象；用 `new` 后裸指针持有、栈对象或构造函数内调用都会抛 `std::bad_weak_ptr`。替代写法 `std::shared_ptr<Session>(this)` 会产生独立控制块并导致重复析构。
- 传给异步操作的 buffer 必须指向 Session 成员或寿命更长的内存，局部临时 buffer 会在回调前销毁。
- 在回调里再次调用 `doRead()` 只是发起下一次异步操作，不是同步递归，不会随连接存活时间线性增长调用栈。
- 若结合 WebSocket（如 Boost.Beast），Session 内部持有的就不再是裸 `tcp::socket`，而是 `beast::websocket::stream<tcp::socket>`，但"由 Session 独占连接对象并托管生命周期与状态"的设计关系不变。

## 5. `async_read_some` 的 `MutableBufferSequence` 与 `ReadToken`

**关键词**　async_read_some、MutableBufferSequence、ConstBufferSequence、ReadToken、completion token、async_initiate、use_awaitable、use_future、deferred、scatter-gather I/O

**问题场景**

第 4 节 的 `doRead()` 里调用了 `socket_.async_read_some(asio::buffer(readBuf_), [this, self](...) {...})`。对照 Asio 源码中该函数的声明（[basic_stream_socket.hpp:1069](../../third_party/asio/include/asio/basic_stream_socket.hpp)），两个模板参数容易混淆：

```cpp
template <typename MutableBufferSequence,
    ASIO_COMPLETION_TOKEN_FOR(void (asio::error_code, std::size_t))
        ReadToken = default_completion_token_t<executor_type>>
auto async_read_some(const MutableBufferSequence& buffers,
    ReadToken&& token = default_completion_token_t<executor_type>())
  -> decltype(
      async_initiate<ReadToken, void (asio::error_code, std::size_t)>(
        declval<initiate_async_receive>(), token,
        buffers, socket_base::message_flags(0)))
{
  return async_initiate<ReadToken, void (asio::error_code, std::size_t)>(
      initiate_async_receive(this), token,
      buffers, socket_base::message_flags(0));
}
```

这两个参数分别定义了"数据读到哪里去"和"读完之后怎么通知你"。

**原理与结论**

**1. `MutableBufferSequence`：可写缓冲区序列**

它是一个概念（Concept），表示一块或多块可写入的内存区域，用来存放从 socket 读进来的数据。

- 为什么叫 Mutable（可写）：读操作要把网络数据写入你的内存，因此内存必须可修改，传 `const` 数组会编译报错。对应的 `async_write_some` 要求 `ConstBufferSequence`（只读即可）。
- 为什么叫 Sequence（序列）：既支持单个缓冲区，也支持多个不连续缓冲区的容器，底层映射到操作系统的 Scatter-Gather I/O（如 Linux 的 `readv`）。例如把包头数组和载荷数组放进一个 `std::array` 一起传，一次系统调用分别填满。
- 通常用 `asio::buffer()` 包装生成。`asio::buffer()` 不拷贝也不拥有内存，只是轻量的"指针 + 长度"视图；异步完成前必须由调用方保证底层内存有效——这正是第 4 节 中 `readBuf_` 要是 Session 成员、且要捕获 `self` 的原因。

**2. `ReadToken`：完成令牌（Completion Token）**

它不是简单的回调函数，而是 Asio 的核心抽象，同时决定两件事：异步操作结束时如何把结果交付给你，以及 `async_read_some` 函数本身的返回值类型（签名中 `-> decltype(async_initiate<...>)` 就是根据 `ReadToken` 推导返回值）。

`ASIO_COMPLETION_TOKEN_FOR(void (asio::error_code, std::size_t))` 约束了这个操作最终产生两个结果：错误码 `error_code` 和实际读到的字节数 `std::size_t`。传入不同的 `ReadToken`，同一个 `async_read_some` 就切换到完全不同的异步编程模型：

| 传入的 ReadToken | 编程模型 | `async_read_some` 返回值 | 使用方式 |
| --- | --- | --- | --- |
| Lambda / 函数对象 | 传统回调 | `void` | `[](error_code ec, size_t n) { ... }` |
| `asio::use_awaitable` | C++20 协程 | `asio::awaitable<std::size_t>` | `size_t n = co_await socket.async_read_some(buf, asio::use_awaitable);` |
| `asio::use_future` | `std::future` | `std::future<std::size_t>` | `auto f = socket.async_read_some(buf, asio::use_future); size_t n = f.get();` |
| `asio::deferred` | 延迟发起 | 惰性操作对象 | 仅组装操作，直到后续 `co_await` 或显式调用时才真正发起 I/O |

**3. 默认值 `default_completion_token_t<executor_type>()`**

若 socket 绑定了带默认令牌的 executor（例如 `asio::use_awaitable_t<>::as_default_on(socket)`），调用时甚至可以省略第二个参数，直接写 `co_await socket.async_read_some(buf)`。默认值让同一份代码既能显式指定令牌，也能继承执行器的默认风格。

**可复用示例**

单个缓冲区（最常见，对应第 4 节 的 `readBuf_`）：

```cpp
std::array<uint8_t, 1024> buf;
socket.async_read_some(asio::buffer(buf), token);
```

多个缓冲区组成的序列（分散读：先填满 header，剩余的自动填入 body）：

```cpp
std::array<asio::mutable_buffer, 2> bufs = {
    asio::buffer(headerBuf),
    asio::buffer(bodyBuf)
};
socket.async_read_some(bufs, token);
```

`token` 换成上表四种令牌即可切换模型；本项目当前用的是第一种——Lambda 回调。

**适用条件与限制**

- 一个值得注意的点：`async_read_some` 是"读到一些"就返回，不保证读满缓冲区，回调里的 `bytesTransferred` 可能小于缓冲区容量。要读满指定字节数需用 `asio::async_read`；要解出一帧需像第 4 节 那样在 Session 里自行拼接缓冲区并拆包。
- `asio::buffer()` 返回的视图不延长底层内存的寿命；若传入局部临时 buffer 而未捕获持有它的对象（如第 4 节 的 `self`），回调执行时内存已失效。
- 表格中的返回值类型基于 Asio 的 completion token 机制，实际类型由 `async_initiate` 与令牌共同决定；编译期用 `decltype` 推导，手写类型容易出错。
- 多缓冲区序列依赖平台对 Scatter-Gather I/O 的支持；各缓冲区的填充顺序与容量由系统实现决定，不能假设"先填满第一个再填第二个"的严格次序。

## 6. 定时器 `steady_timer` 与 250 Hz 周期采样

**关键词**　steady_timer、basic_waitable_timer、system_timer、high_resolution_timer、定时器、expires_after、expires_at、expiry、async_wait、cancel、cancel_one、operation_aborted、周期任务、固定节拍、漂移、采样时钟、Sampler、timeBeginPeriod

**问题场景**

讨论模拟设备采样时钟放在 `SimServer` 还是独立的 `Sampler` 类时，方案定为：`Sampler` 持有一个 `asio::steady_timer`，间隔 4 ms（250 Hz），每拍到点生成一批样本（每通道 1 个或 4 个点），更新 `sequence` / `firstSampleIndex`，再挂下一拍；`SimServer` 只负责监听与连接，不碰采样。工程里已建了对应骨架 `SampleTimer`（[sample_timer.h](../../apps/device-sim/src/sample_timer.h)，2026-12-20 只有空构造函数，成员尚未实现）；本节示例按讨论时的叫法写 `Sampler`，落地时把示例成员搬进 `SampleTimer` 即可。落地前要弄清三件事：定时器有哪些类型与接口、取消与重设到期时间的语义，以及 4 ms 周期在 Windows 上实际能跑成什么样。`steady_timer` 的接口清单另见[Asio 入门与案例](kb-Asio入门与案例.md)第 8 节，超时的三种写法见同篇第 10.3 节；本节只写与周期采样直接相关的结论和案例。

**原理与结论**

**1. 用哪种定时器**

| 类型 | 时钟 | 结论 |
| --- | --- | --- |
| `asio::steady_timer` | `std::chrono::steady_clock` | 默认选择。单调时钟，不受用户调整系统时间影响，超时与周期任务都用它 `[源码]` |
| `asio::system_timer` | `std::chrono::system_clock` | 对应墙上时间；系统时间被调整时到期时刻跟着提前或推后 `[源码]` |
| `asio::high_resolution_timer` | `std::chrono::high_resolution_clock` | 标准允许该时钟是 `system_clock` 或 `steady_clock` 的别名（MSVC 上是 `steady_clock`），不保证单调，跨平台不如 `steady_timer` 稳妥 `[源码]` |
| `asio::deadline_timer` | 旧式时间类型 | 旧接口，新代码不用 |

前三个都是 `basic_waitable_timer<Clock>` 的别名（`steady_timer.hpp`、`system_timer.hpp`、`high_resolution_timer.hpp`），接口完全一致，换类型只需换别名。

**2. 接口与取消语义**（MSVC 19.38、Asio 1.38.2）

| 操作 | 行为 |
| --- | --- |
| `expires_after(d)` / `expires_at(tp)` | 重设到期时间，返回被取消的等待数：首次调用返回 0；挂了 2 个等待时再调用返回 2 `[实测]` |
| `async_wait(h)` | 到期或被取消时回调，处理器签名 `void(const asio::error_code&)`。同一定时器可同时挂多个等待，到期时全部以成功触发（2 个等待实测 `ok=2`）`[实测]` |
| `cancel()` | 取消全部挂起等待并返回个数；处理器收到 `operation_aborted`；`expiry()` 保持原值不变，之后可重新 `expires_after` + `async_wait` `[实测]` |
| `cancel_one()` | 只取消一个等待：2 个等待中 1 个收到 `operation_aborted`、1 个正常到期 `[实测]` |
| 重设到期时间 | 再调 `expires_after` / `expires_at` 会立即取消旧等待，旧处理器收到 `operation_aborted` `[实测]` |
| 没有挂起等待时 | 定时器不阻止 `io.run()` 返回：构造 `steady_timer(io, 50ms)` 但不调 `async_wait`，`io.run()` 立刻返回 `[实测]` |
| `io.run()` 返回之后 | `io_context` 处于 stopped，再挂新的等待必须先 `io.restart()`，否则 `io.run()` 直接返回、回调永远不执行 `[实测]` |

```cpp
asio::io_context io;
asio::steady_timer timer(io);
timer.expires_after(std::chrono::seconds(2));
timer.async_wait([](const asio::error_code& ec) {
    if (ec == asio::error::operation_aborted) { return; }  // 被 cancel 或被重设到期时间
    if (ec) { return; }
    // 到期处理
});
timer.cancel();  // 在别处取消：上面的处理器会收到 operation_aborted
io.run();
```

**3. 周期调度：用 `expires_at` 固定节拍，不要用 `expires_after` 重挂**

- `expires_after(4ms)` 每次都在回调里从"现在"重新起算，实际周期 = 4 ms + 回调耗时 + 唤醒误差，误差逐拍累积。
- `expires_at(nextTick_)` 用绝对时刻：启动时定 `nextTick_ = now + period`，每拍 `nextTick_ += period`，回调耗时不会推后下一拍。

这个差别在 Windows 上被系统时钟粒度放大。本机实测（2026-12-20，Windows，MSVC 19.38，Asio 1.38.2，周期 4 ms）：

| 写法 | 场景 | 实测总耗时 | 理想值 |
| --- | --- | --- | --- |
| `expires_after(4ms)` 重挂 | 125 拍，回调无耗时 | 1875–1989 ms（约 15–16 ms/拍） | 500 ms |
| `expires_at` 4 ms 固定节拍 | 125 拍，回调无耗时 | 505–511 ms | 500 ms |
| `expires_after(4ms)` 重挂 | 80 拍，回调忙等 3 ms | 1277–1283 ms | 320 ms |
| `expires_at` 4 ms 固定节拍 | 80 拍，回调忙等 3 ms | 326–330 ms | 320 ms |
| 先 `timeBeginPeriod(1)` 再 `expires_after(4ms)` 重挂 | 125 拍，回调无耗时 | 589–637 ms | 500 ms |

- Windows 默认时钟粒度约 15.6 ms（`Sleep(4)` 20 次平均 15.3–16.4 ms，调用 `timeBeginPeriod(1)` 后降到约 5.5 ms）`[实测]`。`expires_after(4ms)` 每次都被补到下一个系统节拍，于是 4 ms 周期变成约 15.6 ms/拍，250 Hz 实际掉到约 64 Hz。
- `expires_at` 用绝对时刻，醒来时若已越过几个 4 ms 节拍，就把这几拍连续触发（补拍）：125 拍的 124 个间隔里 78–92 个小于 1 ms，最长 16.7–26.6 ms `[实测]`。所以**总时长与样本索引是对的，但回调成簇到达，不是均匀每 4 ms 一次**；无连接时没有影响，有连接推送时对端会在同一瞬间连着收到 3–4 帧。
- `timeBeginPeriod(1)` 能把 `expires_after` 从约 15.6 ms/拍压到约 4.7–5.1 ms/拍，但仍慢于理想值，且会改变整个系统的时钟节拍与功耗，不建议作为默认依赖。固定节拍写法不依赖它，长期平均仍是 250 Hz。
- 若回调本身耗时接近或超过周期，`expires_at` 的补拍会连续追很多拍。业务不允许补拍时，在回调里统计落后拍数，超过上限就把 `nextTick_` 直接对齐到当前时刻之后；代价是 `firstSampleIndex` 出现跳变，应按缺口上报。

**4. `async_wait` 回调什么时候触发、`ec` 是什么**（MSVC 19.38、Asio 1.38.2）

| 情形 | 回调是否执行 | `ec` | 实测 |
| --- | --- | --- | --- |
| 到达 `expiry()`（`expires_after` / `expires_at` 设定的时间） | 是 | 成功（`!ec`） | `[实测]` |
| 从未设到期时间（构造后 `expiry()` 是时钟纪元起点，早于当前时间） | 是，尽快投递到 `io_context` | 成功 | `[实测]`：`expiry() < now`，`io.run()` 后 0 ms 内执行 |
| 到期时间已过：`expires_at` 传过去时刻、`expires_after(0ms)`，或到期时 `io.run()` 还没跑、之后才跑 | 是，尽快投递 | 成功 | `[实测]`：均 0 ms 内执行 |
| 等待期间调用 `cancel()` | 是，投递 | `operation_aborted` | `[实测]`：返回值 1，`cancel()` 返回后由 `run()` 执行 |
| 等待期间调用 `cancel_one()`（挂了多个等待时） | 被取消的那个执行 | `operation_aborted`，其余正常到期 | `[实测]`（见本节第 2 点） |
| 等待期间重设 `expires_at` / `expires_after` | 旧等待以取消结束，新等待按新时间执行 | 旧 `operation_aborted`，新成功 | `[实测]`：重设返回 1；旧 `operation_aborted`，新 `ok`（设 30 ms，实测 31–39 ms 触发） |
| 等待期间定时器析构（对象销毁、作用域结束） | 是，前提是 `io_context` 之后仍在 `run()` | `operation_aborted` | `[实测]`：挂 10 s 等待、析构后 `run()`，0 ms 内以 `operation_aborted` 执行 |
| 到期时间已过但 `io.run()` 没运行，期间定时器被析构 | 是 | `operation_aborted`（不是成功） | `[实测]`：设 20 ms、睡 60 ms 后析构，仍为 `operation_aborted` |
| 到期时间已过但 `io.run()` 没运行，定时器仍存活，之后才 `run()` | 是 | 成功 | `[实测]`：设 20 ms、睡 60 ms 后 `run()`，立即 `ok` |
| 等待挂上后 `io.run()` 已经返回（stopped），或根本没人调 `io.run()` | 否，直到 `io.restart()` + `io.run()` | — | `[实测]`：直接再 `run()` 不执行回调；`restart()` 后执行 |

- **回调不会在 `async_wait()` / `cancel()` / `expires_*()` 调用内部同步执行**。即使到期时间已过或刚被取消，处理器也是投递到 `io_context` 的队列，等当前处理器返回后由 `io.run()` 所在线程依次执行；实测顺序始终是 `after_async_wait;` → `after_cancel;` → `handler;` `[实测]`。`async_wait()` 本身立即返回，Asio 不会自己开线程，只有正在执行 `io.run()` / `io.poll()` 的线程才会跑回调。
- **析构触发回调的机制**：`basic_waitable_timer` 析构等价于先 `cancel()`，挂起的等待以 `operation_aborted` 入队。前提是 `io_context` 还活着且之后仍会 `run()`；若 `io_context` 也随之析构或不再 `run()`，处理器不会执行。
- **`ec` 只说明这次等待怎么结束，不能说明 `this` 还活着**。析构路径上 `ec == operation_aborted`，所以把 `if (ec) return;` 放在回调最前面，能保证这条路径不碰成员；但它是快速路径，不是生命周期保险——对象是否会在回调执行前被销毁取决于持有方式（如多线程 `run()`、回调已入队后又被其他回调销毁等），不能靠 `ec` 的值去推断。要安全访问成员，仍按第 4 节：对象由 `shared_ptr` 管理并在回调里捕获 `shared_from_this()`；或者像本节的 `Sampler` 一样，让对象在栈上活过 `io.run()`。

```cpp
void onTick(const asio::error_code& ec)
{
    if (ec) return;   // 快速路径：cancel / 重设到期时间 / 定时器析构都走这里，不碰任何成员
    // 只有成功到期才走到这里：此时才访问对象成员并续下一拍
    nextTick_ += period_;
    // ...
    arm();
}
```

**可复用示例**

编译命令（MSVC x64 Native Tools 命令行；MinGW 把 `/D` 换成 `-D`、`/I` 换成 `-I`）：

```bash
cl /EHsc /std:c++17 /utf-8 /D ASIO_STANDALONE /D WIN32_LEAN_AND_MEAN /D NOMINMAX ^
   /D _WIN32_WINNT=0x0601 /I <工程>\third_party\asio\include case_timer_sampler.cpp ^
   /link ws2_32.lib mswsock.lib
```

案例 1：250 Hz 采样时钟 `Sampler`（每批 4 个点，25 批后自行停止）

```cpp
#include <asio.hpp>
#include <chrono>
#include <cstdint>
#include <functional>
#include <iostream>

using SteadyClock = std::chrono::steady_clock;

class Sampler
{
public:
    struct Batch
    {
        std::uint32_t sequence;          // 逻辑帧序号，从 0 起每批 +1
        std::uint64_t firstSampleIndex;  // 本批第一个采样点的索引，每批 + 每通道样本数
        std::uint16_t channel0[4];       // 示例只演示一个通道
    };
    using Callback = std::function<void(const Batch&)>;

    Sampler(asio::io_context& io, std::chrono::milliseconds period,
            std::uint32_t samplesPerBatch, Callback onBatch)
        : timer_(io), period_(period), samplesPerBatch_(samplesPerBatch),
          onBatch_(std::move(onBatch))
    {
    }

    void start()
    {
        running_ = true;
        nextTick_ = SteadyClock::now() + period_;  // 第一拍在 now + 4 ms
        arm();
    }

    void stop()
    {
        running_ = false;
        timer_.cancel();                           // 挂起的处理器收到 operation_aborted
    }

    std::uint32_t sequence() const { return sequence_; }
    std::uint64_t nextSampleIndex() const { return nextSampleIndex_; }

private:
    void arm()
    {
        timer_.expires_at(nextTick_);
        timer_.async_wait([this](const asio::error_code& ec) { onTick(ec); });
    }

    void onTick(const asio::error_code& ec)
    {
        if (ec) return;                            // stop() 取消：结束，不再续拍
        Batch batch{};
        batch.sequence = sequence_++;
        batch.firstSampleIndex = nextSampleIndex_;
        for (std::uint32_t i = 0; i < samplesPerBatch_ && i < 4; ++i)
        {
            batch.channel0[i] = static_cast<std::uint16_t>(batch.firstSampleIndex + i);
        }
        nextSampleIndex_ += samplesPerBatch_;
        nextTick_ += period_;                      // 固定节拍推进，不依赖回调耗时
        if (onBatch_) onBatch_(batch);
        if (running_) arm();                       // 回调里可能已经调用了 stop()
    }

    asio::steady_timer timer_;
    std::chrono::milliseconds period_;
    std::uint32_t samplesPerBatch_;
    Callback onBatch_;
    SteadyClock::time_point nextTick_{};
    std::uint32_t sequence_ = 0;
    std::uint64_t nextSampleIndex_ = 0;
    bool running_ = false;
};

int main()
{
    asio::io_context io;
    int count = 0;
    Sampler* self = nullptr;  // 回调里停止：对象构造完成后才能拿到地址
    Sampler sampler(io, std::chrono::milliseconds(4), 4,
        [&](const Sampler::Batch& b) {
            if (count < 3)
            {
                std::cout << "seq=" << b.sequence << " first=" << b.firstSampleIndex
                          << " ch0[0]=" << b.channel0[0] << " ch0[3]=" << b.channel0[3] << "\n";
            }
            if (++count == 25) self->stop();       // 25 批 × 4 ms = 100 ms
        });
    self = &sampler;

    const auto start = SteadyClock::now();
    sampler.start();
    io.run();  // 定时器在续拍期间始终有工作；stop() 取消后 run() 返回
    const auto ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(SteadyClock::now() - start).count();
    std::cout << "batches=" << count << " nextSeq=" << sampler.sequence()
              << " nextSample=" << sampler.nextSampleIndex() << " elapsed=" << ms << "ms\n";
    return 0;
}
```

实测输出（耗时 101–112 ms，波动来自系统时钟粒度）：

```text
seq=0 first=0 ch0[0]=0 ch0[3]=3
seq=1 first=4 ch0[0]=4 ch0[3]=7
seq=2 first=8 ch0[0]=8 ch0[3]=11
batches=25 nextSeq=25 nextSample=100 elapsed=110ms
```

接入工程时的分工：`main` 先构造 `Sampler`（工程骨架名 `SampleTimer`），再把引用交给 `SimServer`，监听就绪后调一次 `sampler.start()`；`Sampler` 的 `onBatch_` 只把批次交给“当前已握手会话”的写队列，没有连接时什么都不做，但 `sequence` 与 `firstSampleIndex` 照常推进（对应[sim 与 ws 交互方案](../architecture/arch-sim与ws交互方案.md)的“设备采样自由运行”）。`Sampler` 不依赖任何 socket，可以单独运行和测试。

案例 2：C++20 协程版（把上面的 `/std:c++17` 换成 `/std:c++20`）

```cpp
#include <asio.hpp>
#include <chrono>
#include <iostream>

asio::awaitable<void> sample_clock(int batches)
{
    const auto period = std::chrono::milliseconds(4);
    asio::steady_timer timer(co_await asio::this_coro::executor);
    auto next = std::chrono::steady_clock::now() + period;
    for (int i = 0; i < batches; ++i)
    {
        timer.expires_at(next);
        co_await timer.async_wait(asio::use_awaitable);  // 被 cancel 时抛 system_error
        std::cout << "seq=" << i << " first=" << (i * 4) << "\n";
        next += period;
    }
}

// 不想处理异常时：用 as_tuple 拿到 error_code，取消时返回 operation_aborted 而不是抛异常
asio::awaitable<void> wait_once_no_throw(asio::steady_timer& timer)
{
    auto [ec] = co_await timer.async_wait(asio::as_tuple(asio::use_awaitable));
    if (ec == asio::error::operation_aborted)
    {
        co_return;
    }
}

int main()
{
    asio::io_context io;
    asio::co_spawn(io, sample_clock(5), asio::detached);
    io.run();

    // 取消场景：到期前 cancel，co_await 以 operation_aborted 正常返回而不是抛异常
    io.restart();
    asio::steady_timer t(io, std::chrono::seconds(10));
    asio::steady_timer stopper(io, std::chrono::milliseconds(20));
    stopper.async_wait([&](const asio::error_code&) { t.cancel(); });  // 20 ms 后取消 t
    asio::co_spawn(io, wait_once_no_throw(t), asio::detached);
    io.run();
    std::cout << "coroutine done\n";
    return 0;
}
```

实测：`seq=0..4` 依次输出，随后 `coroutine done`；被取消时 `use_awaitable` 的 `co_await` 抛 `asio::system_error`（`code().value() == 995`，`== asio::error::operation_aborted` 成立）`[实测]`。

**适用条件与限制**

- `Sampler` 与各 `Session` 必须共用同一个 `io_context`（单线程 `io.run()`），回调天然串行，`sequence_` / `nextSampleIndex_` 与写队列都不需要加锁；若多线程 `run()`，定时器的 `expires_at` / `cancel` 与 `onTick` 要绑到同一个 `strand`，跨线程调 `start()` / `stop()` 也要经 `asio::post` 投递。
- 定时器对象必须活到回调执行完：`Sampler` 由 `main` 栈上持有且析构晚于 `io.run()`；若改用 `shared_ptr` 并把回调用于异步写（`async_write`），处理器里要捕获 `shared_from_this()`（见第 4 节）。
- 回调里只做轻量工作（生成样本、推进序号、入写队列），不要做同步写或长耗时计算，否则补拍会滚雪球。
- `start()` 显式调用，不放进构造函数；`stop()` 在回调内、回调外调用都安全（回调内调用时 `cancel()` 已经没有挂起等待，靠 `running_` 阻止续拍）。
- 示例只模拟单通道、每批 4 点；多通道时按[帧设计方案](../architecture/arch-帧设计方案.md)的通道交错顺序填样本，`firstSampleIndex` 每批的增量是“每通道样本数”，不是样本总数。
- Windows 上 `expires_after` 的真实间隔受系统时钟粒度限制；本节数据只在 Windows + MSVC 19.38 + Asio 1.38.2 下实测，未在 MinGW 与类 Unix 平台复测。
- 协程版需要 C++20（MSVC `/std:c++20`）；被取消时 `use_awaitable` 抛 `asio::system_error`，`as_tuple(use_awaitable)` 改为返回 `(error_code)`。

**验证记录**（2026-12-20，Windows，MSVC 19.38 / VS2022 17.8，Asio 1.38.2；程序位于临时目录，不在工程内）

| 程序 | 覆盖内容 |
| --- | --- |
| `verify11_timer` | 单次定时、多等待者同时到期、`cancel()` / `cancel_one()` / 重设到期时间的 `operation_aborted` 与返回值、`expiry()` 取消后不变、无等待时 `run()` 立即返回、`io.restart()` 必要性、`expires_after` 各周期与 `expires_at` 4 ms 节拍的实际间隔、回调忙等 3 ms 下的对比、`timeBeginPeriod(1)`、`Sampler` 25 批停止 |
| `verify12_timer_when` | 第 4 点的触发条件与 `ec`：从未设到期时间、`expires_at` 过去时刻、`expires_after(0ms)`、等待期间 `cancel()`、重设到期时间（旧 `operation_aborted` + 新 `ok`）、等待期间析构定时器、到期时间已过后再析构、到期时间已过后才 `run()`、`run()` 返回后不 `restart` 不执行、回调非同步执行（调用与回调的先后顺序） |
| `case_timer_sampler` | 案例 1 原样编译运行：`seq` 0→24、`nextSample=100`、25 批约 101–112 ms |
| `case_timer_coro` | 案例 2 原样编译运行（`/std:c++20`）：协程版 5 拍输出与 `as_tuple` 取消路径 |
| `verify_coro_cancel` | `use_awaitable` 被 `cancel()` 时抛 `asio::system_error`，`code() == operation_aborted`（995）|

`verify11_timer` 要点数值见上文各表；`verify12_timer_when` 逐项输出见第 4 点各行的实测列；`case_timer_sampler`、`case_timer_coro`、`verify_coro_cancel`、`verify12_timer_when` 只在 MSVC 19.38 下编译运行，未在 MinGW 复测。

# 知识点　Asio 入门与案例

- **关键词**　Asio、standalone、io_context、buffer、read_some、receive、async_read、read_until、read_at、async_write、write_some、send_to、receive_from、message_peek、non_blocking、would_block、strand、cancel、steady_timer、operation_aborted、协程、TCP
- **关联功能**　[帧设计方案](../architecture/arch-帧设计方案.md)、[CMake INTERFACE 目标与依赖传递关键字](kb-CMake相关知识点.md)、[Asio 读写函数族（同步与异步全表）](kb-Asio读写函数族.md)、[Asio 用法流程图（HTML）](kb-Asio入门与案例.html)

## 问题场景

SimECG-WS 的模拟设备端要用 standalone Asio 发 TCP 波形帧（`third_party/asio`，版本 1.38.2）。工程目前只完成了 CMake 接线（`asio::asio` INTERFACE 目标），收发代码尚未实现。上手 Asio 需要先分清几组容易混的接口：同步与异步、`read_some` 与 `async_read`、缓冲区生命周期、取消与超时、多线程下的串行保证。本文把最小概念和 7 个可编译案例放在一起，案例只依赖 `third_party/asio/include`，不改动工程代码。

## 原理与结论

### 1. io_context 是事件循环

所有异步操作都挂在同一个 `io_context` 上，回调只在 `io.run()` 运行期间执行。没有待处理的工作时 `run()` 返回，所以想让服务端一直运行，就必须有未完成的异步操作（例如一个正在监听的 `acceptor`）。同步接口也需要一个 `io_context` 作为执行上下文，`socket` 与 `acceptor` 的构造函数都要它。

### 2. buffer 只是视图，不持有内存

`asio::buffer(x)` 不拷贝数据，只描述一段内存。被包装的内存必须在整个异步操作期间有效且不被改写，因此异步读写用的缓冲区要放在成员变量或由 `shared_ptr` 持有的对象里，不能是回调返回后就销毁的局部数组。回调参数里的 `n` 是实际字节数，回写时要用 `asio::buffer(buf, n)` 限定范围。

### 3. read_some 与 async_read 的区别

`read_some` / `async_read_some` 读到至少 1 字节就返回，`async_read` 读满整个缓冲区才回调，分段到达的字节由 Asio 内部拼接。帧格式是"定长头 + 变长体"时，用 `async_read` 先读固定长度头、再按头里的长度读载荷，不必自己处理 TCP 分段。写方向同理：`async_write` 写满才回调，`async_write_some` 写出一部分就回调。

### 4. 错误处理的两种风格

传入 `asio::error_code&` 时不抛异常，由调用方判断；不传时出错会抛 `asio::system_error`，协程里 `co_await` 走的就是这条路径。两种风格不要混用。取消表现为 `asio::error::operation_aborted`，对端正常关闭表现为 `asio::error::eof`（`message()` 为 `End of file`）。

### 5. 回调与对象生命周期

异步回调可能在对象销毁之后才触发。常见做法是让会话类继承 `std::enable_shared_from_this`，并在发起操作时把 `shared_from_this()` 捕获进 lambda，使对象活到回调执行完。`socket` 或 `acceptor` 析构会关闭对应连接。

### 6. 多线程与 strand

多个线程同时 `run()` 同一个 `io_context` 时，回调可能并行执行。同一连接的读写要串行，就用 `asio::make_strand(executor)` 建一个 strand，并用 `asio::bind_executor(strand, handler)` 把该连接的回调都绑上去。

### 7. 协程写法需要 C++20

`asio::awaitable<T>` 配合 `co_await`、`asio::use_awaitable` 可以把异步流程写成顺序代码，用 `asio::co_spawn` 启动。当前工程 `CMAKE_CXX_STANDARD` 为 17，用协程前要先提到 20。

## 架构流程图

本节与 [Asio 用法流程图（HTML）](kb-Asio入门与案例.html) 同源：HTML 版另有 9 张用法流程图，本节只保留架构分层、一次异步操作的跨层流程与同步路径，方便在纯 Markdown 环境里阅读。层级与类型名取自工程内 `third_party/asio/include/asio`（Asio 1.38.2）。图用 Mermaid 绘制，未在本机渲染验证；图中的信息在下方表格里都有文字版。

### 1. 分层结构

```mermaid
flowchart TB
    subgraph APP["应用层（本工程代码）"]
        A1["apps/device-sim：会话、帧编解码、出帧定时器"]
    end
    subgraph API["公共 API 层（asio 头文件）"]
        B1["I/O 对象：basic_socket / basic_stream_socket / basic_socket_acceptor / basic_waitable_timer"]
        B2["自由函数：read / write / async_read / async_write / connect / read_until"]
        B3["缓冲区：buffer / mutable_buffer / const_buffer / dynamic_buffer"]
        B4["完成令牌：async_result / async_initiate / detached / use_awaitable / redirect_error / as_tuple / cancel_after"]
        B5["执行器：any_io_executor / strand / post / dispatch / defer / executor_work_guard"]
        B6["关联对象：associated_executor / associated_allocator / associated_cancellation_slot"]
    end
    subgraph IMPL["实现层（asio/detail 头文件）"]
        C1["执行上下文与服务：execution_context / io_context / use_service / service_registry"]
        C2["调度：scheduler / scheduler_operation / op_queue / handler_work"]
        C3["I/O 服务：io_object_impl 加 win_iocp_socket_service / reactive_socket_service / io_uring_socket_service"]
        C4["平台适配：socket_ops / reactor（epoll / kqueue / select）/ win_iocp_io_context"]
    end
    subgraph OS["平台层"]
        D1["Windows：IOCP 加 Winsock2（ws2_32、mswsock）"]
        D2["POSIX：epoll / kqueue / select；可选 io_uring"]
    end
    APP --> API
    API --> IMPL
    IMPL --> OS
```

`basic_socket` 内部只持有一个 `impl_`，它的类型由编译期宏决定：Windows 默认是 `basic_io_object<win_iocp_socket_service<Protocol>, Executor>`，其他平台是 `reactive_socket_service` 或 `io_uring_socket_service`。[源码]

### 2. 一次异步操作穿过各层

```mermaid
flowchart TD
    S1["1 应用层发起<br/>socket.async_read_some(buffer, token)"] --> S2["2 I/O 对象层<br/>initiate_async_receive 调用 async_initiate"]
    S2 --> S3["3 令牌层<br/>async_result 把令牌换成处理器"]
    S3 --> S4["4 实现层<br/>impl_.get_service() 交给具体服务"]
    S4 --> S5["5 平台层<br/>Winsock2 提交请求，IOCP 完成通知"]
    S5 --> S6["6 调度层<br/>scheduler 排队，strand 串行，handler_work 保活"]
    S6 --> S7["7 事件循环<br/>io.run() 线程执行处理器"]
    S7 --> S8["8 回到应用层<br/>处理数据并发起下一个操作"]
```

| 步骤 | 节点 | 核心 API 或类型 | 作用 | 证据 |
| --- | --- | --- | --- | --- |
| 1 | 应用层发起 | `socket.async_read_some(asio::buffer(buf_), token)` | 立即返回，不等待结果 | [实测] |
| 2 | I/O 对象层 | `initiate_async_receive`、`asio::async_initiate` | 把操作交给令牌机制 | [源码] |
| 3 | 令牌层 | `asio::async_result<CompletionToken, Signatures...>` | 把回调、awaitable、tuple、detached 展开成处理器 | [实测] |
| 4 | 实现层 | `impl_.get_service()`、`win_iocp_socket_service` | 取得平台对应的 socket 服务 | [源码] |
| 5 | 平台层 | `ws2_32`、`mswsock`、IOCP | 提交请求并等待完成通知 | [源码] |
| 6 | 调度层 | `scheduler`、`scheduler_operation`、`op_queue`、`handler_work`、`asio::bind_executor` | 排队、串行化、保证处理器存活 | [源码] |
| 7 | 事件循环 | `io.run()` | 在 `run()` 的线程上执行处理器，返回已执行数量 | [实测] |
| 8 | 回到应用层 | `doRead()`、`asio::post` | 处理数据并发起下一个操作 | [实测] |

### 3. 同步路径

```mermaid
flowchart TD
    T1["1 应用层调用同步成员<br/>socket.read_some(buffer, ec)"] --> T2["2 服务层直接调用系统调用<br/>impl_.get_service() 经 socket_ops"]
    T2 --> T3["3 返回字节数与 ec<br/>不经过 scheduler，也不需要 io.run()"]
```

同步路径阻塞当前线程，直到有数据或出错；`asio::read` / `asio::write` 只是在此基础上循环调用成员函数。[实测]

### 4. 层级与代表类型对照

| 层级 | 代表类型或函数 | 头文件 | 作用 | 证据 |
| --- | --- | --- | --- | --- |
| 公共 API：I/O 对象 | `basic_socket`、`basic_stream_socket`、`basic_socket_acceptor`、`basic_waitable_timer` | `basic_socket.hpp` 等 | 对外接口，内部持有 `impl_` | [源码] |
| 公共 API：自由函数 | `read`、`write`、`async_read`、`async_write`、`connect`、`read_until` | `read.hpp`、`write.hpp`、`connect.hpp`、`read_until.hpp` | 组合操作：读满、写满、依次尝试端点 | [源码] |
| 公共 API：缓冲区 | `buffer`、`mutable_buffer`、`const_buffer`、`dynamic_buffer` | `buffer.hpp` | 描述内存，不拷贝 | [源码] |
| 公共 API：令牌 | `async_result`、`async_initiate`、`detached`、`use_awaitable`、`redirect_error`、`as_tuple`、`cancel_after` | `async_result.hpp` 等 | 把完成令牌展开成处理器或协程结果 | [实测] |
| 公共 API：执行器 | `any_io_executor`、`strand`、`io_context::executor_type`、`post`、`dispatch`、`defer`、`executor_work_guard` | `any_io_executor.hpp`、`strand.hpp`、`io_context.hpp`、`post.hpp` 等 | 决定处理器在哪里、何时执行 | [实测] |
| 公共 API：关联对象 | `associated_executor`、`associated_allocator`、`associated_cancellation_slot` | 同名头文件 | 让处理器继承执行器、分配器与取消槽 | [源码] |
| 实现层：上下文与服务 | `execution_context`、`io_context : execution_context`、`use_service`、`service_registry` | `execution_context.hpp`、`io_context.hpp` | 注册并按类型取得服务 | [源码] |
| 实现层：调度 | `scheduler`、`scheduler_operation`、`op_queue`、`handler_work` | `detail/scheduler.hpp` 等 | 排队、取操作、保证处理器存活 | [源码] |
| 实现层：I/O 服务 | `io_object_impl`、`win_iocp_socket_service`、`reactive_socket_service`、`io_uring_socket_service` | `basic_io_object.hpp`、`detail/*.hpp` | 把接口转成平台调用 | [源码] |
| 实现层：平台适配 | `socket_ops`、`reactor`、`epoll_reactor`、`kqueue_reactor`、`select_reactor`、`win_iocp_io_context` | `detail/socket_ops.hpp`、`detail/reactor.hpp` 等 | 封装各平台的事件机制 | [源码] |
| 平台层 | IOCP、Winsock2、epoll、kqueue、select、io_uring | 系统头文件 | 真正的 I/O 与事件通知 | [源码] |

### 5. 本工程的接线

- header-only：`SimECG-WS/third_party/asio/include` 只提供头文件，工程不编译 Asio 源文件。[源码]
- 根 `CMakeLists.txt` 定义 `asio` INTERFACE 目标与 `asio::asio` 别名，传递头文件路径、`ASIO_STANDALONE`、`WIN32_LEAN_AND_MEAN`、`NOMINMAX`，以及 Windows 下的 `ws2_32` 与 `mswsock`；`apps/device-sim` 链接该目标。[源码]
- 平台服务由 `asio/detail/config.hpp` 的宏决定：未定义 `ASIO_DISABLE_IOCP` 时启用 `ASIO_HAS_IOCP`；POSIX 下按 `ASIO_HAS_EPOLL`、`ASIO_HAS_KQUEUE`、`ASIO_HAS_IO_URING` 选择。[源码]
- 未定义 `_WIN32_WINNT` 时 Asio 会给出 `#warning` 并假定以 Windows 7 为目标；工程 `CMakeLists.txt` 目前没有定义该宏。[实测]

## 函数和类的详细用法

本章把 7 个案例里出现的类与函数扩成可直接查阅的 API 手册，并补充实际开发常用的相邻接口。依据是工程内 `third_party/asio`（Asio 1.38.2 standalone）与 C++17；C++20 协程单列在第 12 节。

**证据标记**

- `[实测]`　本机编译并运行验证，MinGW g++ 13.1 与 MSVC cl 19.29.30159（VS2019 16.11，x64）结果一致。
- `[源码]`　依据 `third_party/asio/include/asio` 的声明或注释，未单独运行。
- `[未实测]`　未在本机验证，使用前自行确认。

**阅读顺序**　1–4 是基础（上下文、执行器、缓冲区、错误）；5–8 是 I/O 对象；9–11 是收发与生命周期；12 是协程；13–16 是速查、更正与工程对照。

**教学案例与正式实现的区别**　案例是单文件演示，允许阻塞 `connect`/`accept`、忽略 CRC 与序号缺口；正式实现（`apps/device-sim`）的要求见第 15 节。

### 1. 执行上下文 io_context

**作用**　事件循环。异步操作挂到它上面，回调只在 `run()` 运行期间执行；同步接口也需要它作为执行上下文。

**构造函数**

| 形式 | 说明 |
| --- | --- |
| `io_context()` | 默认构造 |
| `explicit io_context(int concurrency_hint)` | 提示实现内部的并发规模 `[源码]` |
| `io_context(allocator_arg_t, const Allocator&)` | 指定内部对象的分配器 `[源码]` |

**成员函数**

| 函数 | 功能 | 适用场景 |
| --- | --- | --- |
| `std::size_t run()` | 阻塞运行事件循环，直到没有工作或被 `stop()`；返回已执行的处理器数量 `[实测]` | 服务端主循环 |
| `std::size_t run_one()` | 阻塞直到执行完一个处理器 `[源码]` | 需要逐个推进时 |
| `std::size_t poll()` | 不阻塞，执行所有就绪处理器 `[实测]` | 嵌入已有事件循环 |
| `std::size_t poll_one()` | 不阻塞，最多执行一个就绪处理器 `[源码]` | 同上 |
| `void stop()` | 让所有 `run()`/`run_one()` 尽快返回 `[实测]` | 退出程序 |
| `bool stopped() const` | 是否处于停止状态 `[实测]` | 判断是否需要 `restart()` |
| `void restart()` | 清除停止状态，使 `run()` 可再次工作 `[实测]` | 复用上下文 |
| `executor_type get_executor() noexcept` | 取得关联执行器 `[源码]` | 构造 I/O 对象、投递任务 |

**运行特性**

- `run()` 可以被多个线程同时调用，处理器可能并行执行 `[实测]`。
- 正常退出后 `stopped()` 为 `true`，再次 `run()`/`poll()` 会立即返回，必须先 `restart()` `[实测]`。空上下文 `poll()` 返回 0 也会进入停止状态，之后即使有就绪处理器也返回 0 `[实测]`。
- 处理器抛出的异常会从 `run()` 传播出来；头文件说明捕获后可重新调用 `run()`，无需 `restart()` `[源码]` `[实测]`。
- 不要在已经调用 `run()` 的线程里再调用 `run()`/`run_one()`，可能死锁 `[源码]`。

**生命周期与资源管理**　`io_context` 析构时会销毁尚未调用的处理器，因此把 `shared_ptr` 绑进处理器即可让连接对象随上下文一起释放 `[源码]`。I/O 对象必须比它所属的 `io_context` 活得久。

**常见错误**

```cpp
asio::io_context io;
asio::steady_timer timer(io, std::chrono::seconds(1));
timer.async_wait([](const asio::error_code&) {});
// 错误：没有调用 io.run()，回调永远不会执行
```

```cpp
asio::io_context io;
io.poll();            // 返回 0，并让 io 进入 stopped 状态
asio::post(io, []{});
io.poll();            // 错误：仍返回 0，处理器没被执行；应先 io.restart()
```

**项目用途**　`apps/device-sim` 用一个 `io_context` 驱动全部连接与出帧定时器；退出时先 `stop()` 再析构。

### 2. 执行器、strand 与任务投递

#### 2.1 执行器

每个 I/O 对象都有一个关联执行器，决定它的处理器在哪里运行。

- `asio::ip::tcp::socket` 的默认执行器类型是 `asio::any_io_executor`（`basic_stream_socket<Protocol, Executor = any_io_executor>`）`[源码]`。
- `io_context::executor_type` 是 `io_context::basic_executor_type<std::allocator<void>, 0>` `[源码]`。
- 用 `socket.get_executor()` 取执行器；`asio::make_strand(socket.get_executor())` 的返回类型与 `asio::strand<socket::executor_type>` 一致 `[实测]`。

#### 2.2 strand

**作用**　把一组处理器串行化。多个线程同时 `run()` 同一个 `io_context` 时，同一连接的读写回调可能并行；绑定到同一个 strand 后就不会交错。

| 接口 | 功能 | 适用场景 |
| --- | --- | --- |
| `asio::make_strand(ex)` | 由执行器创建 strand `[实测]` | 每个连接一个 strand |
| `asio::strand<Executor>` | strand 类型，可显式写出 `[实测]` | 成员变量声明 |
| `strand.get_inner_executor()` | 取回内层执行器 `[源码]` | 需要原执行器时 |
| `asio::bind_executor(strand, handler)` | 让处理器在指定 strand 上执行 `[实测]` | 异步操作的回调 |

```cpp
class Session : public std::enable_shared_from_this<Session>
{
public:
    explicit Session(asio::ip::tcp::socket socket)
        : strand_(asio::make_strand(socket.get_executor())), socket_(std::move(socket)) {}

    void doRead()
    {
        auto self = shared_from_this();
        socket_.async_read_some(asio::buffer(buf_),
            asio::bind_executor(strand_,  // 读回调与写回调共用同一个 strand
                [this, self](const asio::error_code& ec, std::size_t n) {
                    if (!ec) { doWrite(n); }
                }));
    }

    asio::strand<asio::ip::tcp::socket::executor_type> strand_;
    asio::ip::tcp::socket socket_;
    std::array<char, 1024> buf_{};
};
```

**注意事项**　strand 只保证"绑到它上面的处理器"串行；跨连接的共享状态（例如实时库）需要另外的串行保证，不同 strand 之间仍可能并行。

#### 2.3 post / dispatch / defer

| 函数 | 作用 | 是否可能在返回前执行 |
| --- | --- | --- |
| `asio::post(ex, f)` / `asio::post(f, ex)` | 排队执行 `f` | 否 `[实测]` |
| `asio::dispatch(ex, f)` | 执行 `f` | 是，若当前线程已在该执行器上 `[实测]` |
| `asio::defer(ex, f)` | 排队执行 `f`，语义偏向"稍后" | 否 `[实测]` |

**原型与参数**　`post(const Executor& ex, NullaryToken&& token)`、`post(ExecutionContext& ctx, token)`、`post(Function&& f, const Executor& ex, token)` `[源码]`。参数是执行器（或上下文）与一个无参可调用对象；返回值是完成令牌的结果，通常忽略。

**运行特性**

- `post` 可从任意线程调用，4 线程共投递 2000 次全部执行 `[实测]`。
- `dispatch` 在 `io_context` 线程内调用时会内联执行，可能造成重入；需要避免重入时用 `post`。

```cpp
asio::io_context io;
asio::post(io, [&] { /* 在事件循环线程执行 */ });
asio::dispatch(io, [&] { /* 可能立刻执行 */ });
```

**常见错误**　在处理器里用 `dispatch` 递归投递导致栈增长；把 `post` 当作"立刻执行"。

#### 2.4 executor_work_guard

**作用**　让 `io_context` 在没有待处理操作时也不退出 `run()`，常用于"先启动线程，稍后再投递任务"。

| 成员 | 功能 |
| --- | --- |
| `asio::make_work_guard(io)` | 创建 guard `[实测]` |
| `get_executor()` | 取关联执行器 `[源码]` |
| `owns_work()` | 是否仍持有工作 `[实测]` |
| `reset()` | 释放工作，`run()` 可以返回 `[实测]` |

```cpp
asio::io_context io;
auto guard = asio::make_work_guard(io);  // 持有期间 run() 不返回
std::thread t([&] { io.run(); });
// ... 稍后投递任务 ...
guard.reset();  // 放行
t.join();
```

**常见错误**　guard 作用域过长导致 `run()` 永不返回；忘记 `reset()` 就 `join()` 造成死锁。

### 3. 缓冲区

#### 3.1 asio::buffer

**作用**　把一段内存描述成缓冲区，**不拷贝数据** `[源码]`。Asio 1.38.2 中这些重载都返回单个 `mutable_buffer` 或 `const_buffer` `[源码]`。

| 重载 | 返回 | 说明 |
| --- | --- | --- |
| `buffer(T* data, std::size_t n)` | `mutable_buffer` / `const_buffer` | 指针加长度，最常用 `[实测]` |
| `buffer(std::array<T, N>&)` | `mutable_buffer` | `[实测]` |
| `buffer(std::vector<T>&)` | `mutable_buffer` | 容器扩容会让缓冲区失效 `[源码]` |
| `buffer(std::string&)` | `mutable_buffer` | 文本协议用 `[实测]` |
| `buffer(std::string_view)` | `const_buffer` | `[实测]` |
| `buffer(T (&)[N])` | `mutable_buffer` / `const_buffer` | C 数组 `[源码]` |
| `buffer(x, max_size_in_bytes)` | 同上 | 限制最大长度 `[源码]` |

**运行特性**　不拷贝、不持有内存；被包装的内存在整个异步操作期间必须有效且不被改写。`std::vector` 扩容、`std::string` 追加都会让已有缓冲区失效 `[源码]`。

**常见错误**

```cpp
// 错误：缓冲区是临时对象，回调执行时已经失效
socket.async_read_some(asio::buffer(std::array<char, 64>{}), handler);

// 正确：缓冲区由对象持有，生命周期覆盖异步操作
class Session {
    std::array<char, 1024> buf_;  // 成员变量
};

// 错误：回写时用整个缓冲区，把没读到的字节也发出去
asio::async_write(socket, asio::buffer(buf_), handler);
// 正确：只写实际收到的 n 字节
asio::async_write(socket, asio::buffer(buf_, n), handler);
```

#### 3.2 buffer_size / buffer_copy

- `std::size_t buffer_size(const BufferSequence& b)`：缓冲区总字节数 `[实测]`。
- `std::size_t buffer_copy(target, source)`：拷贝，受目标长度限制 `[实测]`（8 字节源拷到 4 字节目标得到 4 字节）。

#### 3.3 dynamic_buffer 与 read_until

`asio::dynamic_buffer(std::string&)` / `asio::dynamic_buffer(std::vector<T>&)` 把容器包装成可增长缓冲区，配合 `read_until` / `async_read_until` 按分隔符读取 `[实测]`。

```cpp
std::string storage;
std::size_t n = asio::read_until(socket, asio::dynamic_buffer(storage), '\n', ec);
// n 是到分隔符为止的字节数；storage 里可能还有多读进来的数据 [实测]
```

**项目用途**　二进制帧不要用 `std::string`；帧头用 `std::array<std::uint8_t, 28>`，载荷用 `std::vector<std::uint8_t>`，与案例 4 一致。

### 4. 错误处理

#### 4.1 类型

- `asio::error_code` 就是 `std::error_code`，`asio::system_error` 就是 `std::system_error`，`asio::error_category` 就是 `std::error_category` `[源码]`。
- Asio 自己的类别：`asio::system_category()` / `asio::error::get_system_category()`、`asio::error::get_misc_category()`、`asio::error::get_netdb_category()` `[源码]`。

#### 4.2 两种风格

| 风格 | 写法 | 出错表现 |
| --- | --- | --- |
| 传 `error_code` | `socket.read_some(asio::buffer(buf), ec)` | 不抛异常，检查 `ec` `[实测]` |
| 不传 | `socket.read_some(asio::buffer(buf))` | 抛 `asio::system_error` `[源码]` |
| 协程 | `co_await socket.async_read_some(..., asio::use_awaitable)` | 抛 `asio::system_error` `[实测]` |

两种风格不要混用：既不检查 `ec` 又不捕获异常，错误会被吞掉。

#### 4.3 常用错误码

| 错误 | 本机实测的类别与值 | 含义 |
| --- | --- | --- |
| `asio::error::eof` | `asio.misc`，2 | 对端正常关闭 `[实测]` |
| `asio::error::operation_aborted` | `asio.system`，995 | 被 `cancel()` 或 `cancel_after` 取消 `[实测]` |
| `asio::error::bad_descriptor` | `asio.system`，10009 | 挂起写期间 `close()` `[实测]` |
| 1236（ERROR_CONNECTION_ABORTED） | `asio.system` | 挂起读期间 `close()` 或析构 `[实测]` |
| `asio::error::connection_refused` | 系统类别 | 连接被拒绝 `[源码]` |
| `asio::error::connection_reset` | 系统类别 | 连接被重置 `[源码]` |
| `asio::error::timed_out` | 系统类别 | 系统层超时 `[源码]` |
| `asio::error::host_not_found` | netdb 类别 | 名字解析失败 `[源码]` |

**判断方式**　先判断 `if (ec)`，需要区分时再比较枚举；不要比较 `ec.value()`，它随平台变化（本机同时出现 995、10053、1236）`[实测]`。也不要拿 `ec.message()` 做逻辑判断。

```cpp
if (ec == asio::error::eof) {
    // 对端正常关闭：属于正常结束
} else if (ec) {
    // 其他错误：记录 ec.message() 并按协议错误处理
}
```

**项目用途**　模拟器需要区分"上位机正常断开"（`eof`）、"主动取消或超时"（`operation_aborted`）与"其他错误"（记日志并断开）。

### 5. 地址、端点与名字解析

#### 5.1 address

| 接口 | 说明 |
| --- | --- |
| `asio::ip::make_address(const char*)` / `(const std::string&)` / `(string_view)` | 字符串转地址，失败抛异常 `[源码]` |
| `asio::ip::make_address(str, ec)` | 失败时 `ec` 置位并返回默认地址 `[实测]` |
| `address_v4::any()` / `loopback()` / `broadcast()` | 常用地址 `[源码]` |
| `address::to_string()` / `is_v4()` / `is_v6()` / `is_loopback()` | 取值与判断 `[源码]` |

#### 5.2 endpoint

```cpp
asio::ip::tcp::endpoint ep(asio::ip::make_address("127.0.0.1"), 9000);
ep.address().to_string();  // "127.0.0.1" [实测]
ep.port();                // 9000 [实测]
ep.protocol();            // tcp [实测]
```

`asio::ip::tcp` 提供 `v4()`、`v6()`，以及 `socket`、`acceptor`、`resolver`、`endpoint` 四个 typedef `[源码]`。

#### 5.3 resolver

| 函数 | 原型要点 | 返回 |
| --- | --- | --- |
| `resolve` | `resolve(host, service, [flags], [ec])` | `results_type`（端点序列）`[实测]` |
| `resolve` | `resolve(protocol, host, service, ...)` | 同上 `[源码]` |
| `resolve` | `resolve(endpoint, [ec])` | 反向解析 `[源码]` |
| `async_resolve` | `async_resolve(host, service, token)` | 处理器签名 `(error_code, results_type)` `[实测]` |
| `cancel` | `cancel()` | 取消未完成的解析 `[源码]` |

```cpp
asio::ip::tcp::resolver resolver(io);
auto results = resolver.resolve("localhost", "9000", ec);  // 本机返回 2 条，首个为 [::1]:9000 [实测]
asio::async_connect(socket, results, handler);            // 依次尝试每个端点
```

**常见错误**　把 `results` 当成单个端点；硬编码 IP 导致换环境失败。

**项目用途**　模拟器与上位机都在本机，直接用 `make_address("127.0.0.1")`；接真实设备时再引入 resolver。

### 6. 套接字 asio::ip::tcp::socket

**作用**　面向连接的字节流套接字，类型为 `basic_stream_socket<tcp, any_io_executor>` `[源码]`。

**构造函数**

| 形式 | 说明 |
| --- | --- |
| `socket(io_context&)` | 绑定执行上下文 `[实测]` |
| `socket(const executor_type&)` | 绑定执行器 `[源码]` |
| `socket(socket&&)` | 移动构造；不可拷贝 `[源码]` |

**成员函数**

| 分组 | 函数 | 功能 | 适用场景 |
| --- | --- | --- | --- |
| 状态 | `open(protocol[, ec])` | 打开底层描述符 | 手工控制打开顺序 |
| 状态 | `assign(protocol, native_handle[, ec])` | 接管已有描述符 | 与原生代码互操作 |
| 状态 | `is_open()` | 是否已打开 `[实测]` | 关闭后校验 |
| 状态 | `native_handle()` | 取原生句柄 | 调用系统 API |
| 连接 | `connect(endpoint[, ec])` | 阻塞连接 `[实测]` | 简单客户端 |
| 连接 | `async_connect(endpoint, token)` | 异步连接，处理器 `(error_code)` `[实测]` | 正式实现 |
| 读 | `read_some(buffers[, ec])` | 阻塞读，收到至少 1 字节返回 `[实测]` | 手工控制读取量 |
| 读 | `async_read_some(buffers, token)` | 异步读，处理器 `(error_code, size_t)` `[实测]` | 流式接收 |
| 读 | `receive(buffers[, flags][, ec])` | 带标志读，如 `message_peek` `[源码]` | 需要 `MSG_PEEK` 时 |
| 读 | `async_receive(buffers[, flags], token)` | 异步带标志读 `[源码]` | 同上 |
| 写 | `write_some(buffers[, ec])` | 阻塞写，至少写出 1 字节 `[源码]` | 手工控制写入量 |
| 写 | `async_write_some(buffers, token)` | 异步写，处理器 `(error_code, size_t)` `[实测]` | 流式发送 |
| 写 | `send(buffers[, flags][, ec])` | 带标志写 `[源码]` | 同上 |
| 写 | `async_send(buffers[, flags], token)` | 异步带标志写 `[源码]` | 同上 |
| 端点 | `local_endpoint([ec])` / `remote_endpoint([ec])` | 本端与对端地址 `[源码]` | 日志与诊断 |
| 选项 | `set_option(option[, ec])` / `get_option(option[, ec])` | 设置与读取套接字选项 `[实测]` | `tcp::no_delay` 等 |
| 控制 | `io_control(command[, ec])` | 例如 `socket_base::bytes_readable` `[实测]` | 查询可读字节 |
| 控制 | `available([ec])` | 可读字节数 `[实测]` | 决定是否再读 |
| 控制 | `non_blocking(bool)` | 切换非阻塞模式 `[源码]` | 与原生代码混用 |
| 等待 | `wait(wait_type[, ec])` | 阻塞等待可读、可写或出错 `[源码]` | 同步程序 |
| 等待 | `async_wait(wait_type, token)` | 异步等待，处理器 `(error_code)` `[实测]` | 事件通知 |
| 关闭 | `shutdown(what[, ec])` | 关闭发送或接收方向 `[实测]` | 优雅关闭 |
| 关闭 | `close([ec])` | 关闭描述符并取消挂起操作 `[实测]` | 立即断开 |
| 关闭 | `cancel([ec])` | 取消挂起操作，描述符保持打开 `[实测]` | 超时 |
| 关闭 | `release([ec])` | 交出原生句柄，套接字变为未打开 `[实测]` | 移交所有权 |
| 执行器 | `get_executor()` | 取关联执行器 `[实测]` | 建 strand |

**运行特性**

- 同步成员（`connect`、`read_some`、`write_some`、`receive`、`send`、`wait`）阻塞当前线程；异步成员立即返回，处理器在 `io_context` 线程上执行 `[实测]`。
- 线程安全：不同对象安全，同一对象不安全 `[源码]`。同一 socket 不要在多个线程里同时发起操作。
- `read_some`/`write_some` 不保证读满或写满；需要读满或写满时用自由函数 `asio::read`/`asio::write`。22 个读写接口的原型与用法见[Asio 读写函数族](kb-Asio读写函数族.md)。

**生命周期与资源管理**　套接字析构会关闭连接 `[源码]`。挂起异步操作期间析构或 `close()`，处理器会收到错误码而不是 `operation_aborted`（第 10 节）`[实测]`。移动构造后原对象不可再用。

**常见错误**

```cpp
// 错误：拷贝套接字（不可拷贝）
asio::ip::tcp::socket a(io), b = a;

// 正确：移动
asio::ip::tcp::socket b(std::move(a));

// 错误：close 之后继续读写
socket.close(ec);
socket.read_some(asio::buffer(buf), ec);  // 会得到错误
```

**项目用途**　模拟器为每个上位机连接建一个 socket；整帧发送用 `asio::async_write`；注入断连用 `shutdown` 加 `close`。

### 7. 接受器 asio::ip::tcp::acceptor

**作用**　监听端口并接受连接。

**构造函数**

| 形式 | 说明 |
| --- | --- |
| `acceptor(io_context&)` | 只创建，未打开 `[源码]` |
| `acceptor(io_context&, const protocol_type&)` | 打开指定协议，不绑定不监听 `[源码]` |
| `acceptor(io_context&, const endpoint_type&, bool reuse_addr = true)` | 等价于 `open` + `set_option(reuse_address)` + `bind` + `listen(max_listen_connections)` `[源码]` |
| `acceptor(io_context&, const protocol_type&, const native_handle_type&)` | 接管已有原生接受器 `[源码]` |
| `acceptor(const executor_type&, ...)` | 以上各形式对应的执行器版本 `[源码]` |
| `acceptor(acceptor&&)` | 移动构造 `[源码]` |

**成员函数**

| 函数 | 功能 | 适用场景 |
| --- | --- | --- |
| `open(protocol[, ec])` | 打开 `[源码]` | 手工流程 |
| `bind(endpoint[, ec])` | 绑定地址端口 `[源码]` | 手工流程 |
| `listen(backlog = socket_base::max_listen_connections[, ec])` | 开始监听 `[源码]` | 手工流程 |
| `accept()` | 阻塞接受并返回新 socket `[源码]` | 简单同步程序 |
| `accept(peer[, ec])` | 阻塞接受到已有 socket `[实测]` | 同步程序 |
| `accept(peer, peer_endpoint[, ec])` | 同时取对端地址 `[源码]` | 需要对端信息 |
| `async_accept(token)` | 异步接受，处理器 `(error_code, socket)` `[实测]` | 正式实现 |
| `async_accept(peer, token)` | 异步接受到已有 socket，处理器 `(error_code)` `[实测]` | 复用 socket 对象 |
| `async_accept(peer, peer_endpoint, token)` | 异步接受并取对端地址 `[源码]` | 同上 |
| `async_accept(ex, token)` / `async_accept(ctx, token)` | 指定新 socket 的执行器 `[源码]` | 跨上下文 |
| `close([ec])` / `cancel([ec])` | 关闭或取消接受 `[源码]` | 退出 |
| `is_open()` / `local_endpoint([ec])` | 状态与本端地址 `[源码]` | 诊断 |
| `wait(wait_type[, ec])` / `async_wait(wait_type, token)` | 等待可接受连接 `[源码]` | 事件通知 |
| `get_executor()` | 取执行器 `[源码]` | 建 strand |

**常见错误**

- 在 `async_accept` 回调里同步调用 `accept()`，会阻塞事件循环。
- 接受失败后不再重新发起 `async_accept`，服务端就停止接受新连接。
- 以为 `reuse_address` 默认关闭；实际默认 `true` `[源码]`。

**项目用途**　模拟器监听固定端口，接受上位机连接后把 socket 交给会话对象，再立即发起下一次 `async_accept`。

### 8. 定时器 asio::steady_timer

**作用**　基于单调时钟的定时器，不受系统时间调整影响，适合做超时与周期任务。

**构造函数**

| 形式 | 说明 |
| --- | --- |
| `steady_timer(io_context&)` | 未设到期时间 `[实测]` |
| `steady_timer(io_context&, const duration&)` | 指定相对时长 `[实测]` |
| `steady_timer(io_context&, const time_point&)` | 指定绝对时间点 `[源码]` |

**成员函数**

| 函数 | 功能 | 返回值 |
| --- | --- | --- |
| `expires_after(duration)` | 重新设到期时间 | 被取消的等待数 `[实测]` |
| `expires_at(time_point)` | 设绝对到期时间 | 被取消的等待数 `[源码]` |
| `async_wait(token)` | 到期或被取消时回调，处理器 `(error_code)` | — `[实测]` |
| `wait([ec])` | 阻塞等待到期 | — `[源码]` |
| `cancel()` | 取消所有等待 | 被取消的等待数 `[实测]` |
| `cancel_one()` | 取消一个等待 | 被取消的等待数 `[源码]` |
| `expiry()` | 当前到期时间点 | — `[实测]` |
| `get_executor()` | 取执行器 | — `[源码]` |

**运行特性**

- 重复等待必须重新调用 `expires_after`/`expires_at`；1.38.2 的 `basic_waitable_timer` 没有 `restart()` `[源码]`。
- 被取消的等待，其回调收到 `asio::error::operation_aborted` `[实测]`。
- `cancel()` 之后 `expiry()` 仍是原先设定的时间，不会变成过去时间 `[实测]`。
- 第一次 `expires_after` 返回 0；已有两个等待时再调用返回 2 `[实测]`。

```cpp
asio::steady_timer timer(io);
timer.expires_after(std::chrono::seconds(2));  // 2 秒后到期
timer.async_wait([](const asio::error_code& ec) {
    if (ec == asio::error::operation_aborted) { return; }  // 被取消
    // 到期处理
});
```

**常见错误**　把定时器放在回调里构造，回调结束时已销毁；忘记在等待前重设到期时间；用 `system_clock` 定时器做超时（系统时间调整会误触发）。

**项目用途**　250 Hz 出帧节奏、读写超时、心跳与重连间隔。

### 9. 读写函数族

22 个读写接口的原型、传输保证、失效条件与可照抄的用法示例已独立成篇：[Asio 读写函数族（同步与异步全表）](kb-Asio读写函数族.md)。本节只留选型依据与结论。

| 这一次要多少字节 | 用哪个 | 说明 |
| --- | --- | --- |
| 有多少收多少 | `read_some` / `receive` / `async_read_some` / `async_receive` | 至少 1 字节，剩下自己循环 |
| 读满定长块 | `asio::read` / `asio::async_read`（常配 `transfer_exactly`） | 内部循环，TCP 分段自动拼接 |
| 读到分隔符 | `read_until` / `async_read_until` | 返回值含分隔符，多读的部分归调用方 |
| 写满一块 | `asio::write` / `asio::async_write` | 写前必须确认没有第二个写并发 |
| 按偏移读写 | `read_at` / `write_at` | 只适用随机访问文件，套接字不满足该 concept |
| 收发一个报文 | `receive_from` / `send_to` | 数据报专用，边界由协议保证 |

三条容易记错的规则：`async_read_some` / `async_write_some` 只有成员函数，`asio::async_read_some` 编译不过 `[实测]`；`asio::read` / `asio::write` 只有自由函数；`basic_streambuf` 与 `dynamic_buffer` 重载的"读满"等于读到 EOF `[实测]`。

**本工程直接用到的结论**

- 帧头用 `asio::async_read` 读满 28 字节，载荷按 `payloadLength` 用 `transfer_exactly` 再读一次。
- 整帧发送走 `asio::async_write` 加发送队列；在回调之前不得再发起第二个写，否则两帧字节交错。
- 载荷里可能出现 `A5 5A`，不能用 `read_until` 找同步字；也不用 streambuf 读满读定长块。

### 10. 关闭、取消与超时

#### 10.1 四个操作的对比

| 操作 | 作用 | 描述符 | 挂起操作的结果 | 之后能否继续用 |
| --- | --- | --- | --- | --- |
| `shutdown(what[, ec])` | 关闭发送或接收方向 | 保持打开 | 不取消挂起操作 | 另一方向仍可用 `[实测]` |
| `cancel([ec])` | 取消挂起的异步操作 | 保持打开 | `operation_aborted` `[实测]` | 可以继续收发 `[实测]` |
| `close([ec])` | 关闭描述符并取消挂起操作 | 关闭 | 见 10.2 `[实测]` | 需重新 `open` 或 `connect` |
| `release([ec])` | 交出原生句柄 | 移交给调用方 | 有挂起操作时本机返回 `operation_not_supported`，挂起读以 `operation_aborted` 结束 `[实测]` | 不能再用 Asio 操作 |

`shutdown` 的方向取值是 `shutdown_receive`、`shutdown_send`、`shutdown_both` `[源码]`。头文件建议优雅关闭时先 `shutdown()` 再 `close()` `[源码]`。

#### 10.2 实测错误码（Windows，MinGW 与 MSVC 一致）

| 场景 | 处理器收到的错误 |
| --- | --- |
| 挂起读 + `cancel()` | `operation_aborted`（995）`[实测]` |
| 挂起读 + `close()` | 1236，类别 `asio.system`，不等于任何 `asio::error` 枚举 `[实测]` |
| 挂起读 + 套接字析构 | 同上，1236 `[实测]` |
| 挂起读 + `release()` | `operation_aborted`（995），且 `release()` 自身返回 `operation_not_supported` `[实测]` |
| 无挂起操作时 `release()` | 成功，`is_open()` 变为 `false`，句柄有效 `[实测]` |
| 挂起写 + `close()` | `bad_descriptor`（10009）`[实测]` |
| 对端 `shutdown` + `close` | `eof`（2，类别 `asio.misc`）`[实测]` |

**与头文件注释的差异**　`basic_socket::close()` 的注释写"挂起的异步操作会以 `asio::error::operation_aborted` 结束" `[源码]`，本机实测得到的是 1236 与 `bad_descriptor`。因此不要用 `ec == asio::error::operation_aborted` 判断"连接结束"，统一用 `if (ec)`；只有 `cancel()` 与 `cancel_after` 才稳定给出 `operation_aborted`。

```cpp
// 正确：任何错误都算连接结束
socket_.async_read_some(asio::buffer(buf_), [this, self](const asio::error_code& ec, std::size_t n) {
    if (ec) {
        close();  // eof、1236、bad_descriptor 都走这里
        return;
    }
    handle(n);
});
```

#### 10.3 超时的三种写法

| 写法 | 做法 | 证据 |
| --- | --- | --- |
| 定时器 + `cancel()` | 另起 `steady_timer`，到期调用 `socket.cancel()`（案例 5） | `[实测]` |
| `asio::cancel_after` | `socket.async_read_some(buf, asio::cancel_after(300ms, handler))` | `[实测]` |
| 逐操作取消 | `asio::cancellation_signal` 加 `slot()`，按 `cancellation_type` 发出 `terminal`、`partial`、`total` | `[源码]` `[未实测]` |

```cpp
socket.async_read_some(asio::buffer(buf),
    asio::cancel_after(std::chrono::milliseconds(300),
        [](const asio::error_code& ec, std::size_t n) {
            // 超时得到 operation_aborted，n 为 0 [实测]
        }));
```

**项目用途**　模拟器注入断连用 `shutdown` 加 `close`；读写超时优先用 `cancel_after`，比手工定时器少一层状态。

### 11. 异步处理器与完成令牌

#### 11.1 处理器签名

| 异步操作 | 处理器签名 |
| --- | --- |
| `async_read_some` / `async_write_some` / `async_read` / `async_write` | `(const asio::error_code&, std::size_t)` `[实测]` |
| `async_connect` | `(const asio::error_code&)` `[实测]` |
| `async_accept(peer, token)` | `(const asio::error_code&)` `[实测]` |
| `async_accept(token)` | `(const asio::error_code&, socket)` `[实测]` |
| `async_wait`（定时器） | `(const asio::error_code&)` `[实测]` |
| `async_wait(wait_type, token)`（套接字） | `(const asio::error_code&)` `[实测]` |
| `async_resolve` | `(const asio::error_code&, results_type)` `[实测]` |

#### 11.2 生命周期模式

处理器可能在对象销毁后才被调用，标准做法是 `shared_from_this()` 加捕获：

```cpp
void doRead()
{
    auto self = shared_from_this();  // 让对象活到回调执行完
    socket_.async_read_some(asio::buffer(buf_),
        [this, self](const asio::error_code& ec, std::size_t n) { /* ... */ });
}
```

**常见错误**　只捕获 `this`；把缓冲区放在栈上；处理器里做阻塞操作（会卡住整个事件循环）；处理器抛异常不捕获，异常会从 `run()` 抛出 `[实测]`。

#### 11.3 完成令牌

| 令牌 | 作用 | 证据 |
| --- | --- | --- |
| 默认处理器 | 回调风格 | `[实测]` |
| `asio::detached` | 不关心结果，异常无人观察 | `[实测]` |
| `asio::use_awaitable` | 配合协程，出错抛 `asio::system_error` | `[实测]` |
| `asio::redirect_error(token, ec)` | 错误写入 `ec`，不抛异常 | `[实测]` |
| `asio::as_tuple(token)` | 返回 `std::tuple<error_code, size_t>` | `[实测]` |
| `asio::cancel_after(timeout, token)` | 给操作加超时 | `[实测]` |
| `asio::bind_executor(strand, handler)` | 指定处理器在哪个 strand 执行 | `[实测]` |

### 12. C++20 协程（需 `/std:c++20` 或 `-std=c++20`）

**类型与入口**

| 接口 | 说明 |
| --- | --- |
| `asio::awaitable<T, Executor = any_io_executor>` | 协程返回类型 `[源码]` |
| `asio::co_spawn(ex, awaitable<T>, token)` | 启动协程；完成签名 `void(std::exception_ptr, T)` `[源码]` |
| `asio::co_spawn(ctx, f, token)` | 接受上下文与返回 awaitable 的函数 `[源码]` |
| `asio::use_awaitable` | 让异步操作可 `co_await` `[实测]` |
| `asio::detached` | 丢弃结果 `[实测]` |
| `co_await asio::this_coro::executor` | 取当前协程的执行器 `[实测]` |
| `co_await asio::this_coro::cancellation_state` / `reset_cancellation_state` / `throw_if_cancelled` | 取消状态 `[源码]` `[未实测]` |

**三种错误写法**

```cpp
// 1. 抛异常（默认）
try {
    std::size_t n = co_await socket.async_read_some(asio::buffer(buf), asio::use_awaitable);
} catch (const asio::system_error& e) { /* ... */ }

// 2. 错误写入 ec，不抛 [实测]
asio::error_code ec;
std::size_t n = co_await socket.async_read_some(
    asio::buffer(buf), asio::redirect_error(asio::use_awaitable, ec));

// 3. 结构化绑定 [实测]
auto [ec2, n2] = co_await socket.async_read_some(
    asio::buffer(buf), asio::as_tuple(asio::use_awaitable));
```

**与回调写法的对照**　回调写法需要 `shared_from_this` 与链式 `doRead`/`doWrite`；协程写法是顺序循环，生命周期由协程帧保证，但仍要保证 `socket` 与缓冲区在协程存活期间有效。

**工程现状**　`SimECG-WS/CMakeLists.txt` 是 `CMAKE_CXX_STANDARD 17`，用协程需先提到 20。本节内容在 MSVC `/std:c++20` 与 MinGW `-std=c++20` 下都编译运行通过 `[实测]`。

### 13. 线程安全与常见错误速查

| 对象或操作 | 是否线程安全 | 依据 |
| --- | --- | --- |
| 同一个 socket 的并发操作 | 不安全 | `[源码]` |
| 不同 socket 之间 | 安全 | `[源码]` |
| 多线程同时 `io_context::run()` | 安全 | `[实测]` |
| 跨线程 `asio::post` | 安全 | `[实测]` |
| 同一 strand 上的处理器 | 串行，不并行 | `[实测]` |
| `asio::buffer` 包装的内存 | 不拷贝，需自行保证有效期 | `[源码]` |

**常见错误清单**

1. 忘记调用 `io.run()`，回调永不执行。
2. `poll()` 或 `run()` 正常退出后未 `restart()` 就复用上下文。
3. 异步操作使用栈上缓冲区或已释放的 `this`。
4. 回写时用整个缓冲区而不是 `asio::buffer(buf, n)`。
5. 把 `read_some` 当成读满。
6. 忽略 `ec`，只看 `n`。
7. 只判断 `operation_aborted` 来识别连接结束（本机 `close()` 会给出 1236 或 `bad_descriptor`）。
8. 在处理器里做阻塞操作或同步 `accept()`。
9. 多线程 `run()` 却让多个连接共享无保护状态。
10. 以为 `work_guard` 会自动释放，导致 `run()` 不返回。

### 14. 对原文的补充与更正

1. **原文"取消表现为 `asio::error::operation_aborted`"**　对 `cancel()` 与 `cancel_after` 成立；`close()` 与析构在本机给出 1236 与 `bad_descriptor`，见第 10.2 节 `[实测]`。
2. **原文"异步回调可能在对象销毁之后才触发"**　更准确的说法是：对象可能在回调执行前被销毁，因此要把 `shared_ptr` 带进回调。
3. **原文"socket 或 acceptor 析构会关闭对应连接"**　成立，但挂起操作收到的是错误码而非 `operation_aborted` `[实测]`。
4. **原文"多个线程同时 run() 时回调可能并行"**　成立；并行时需要 strand，见第 2.2 节 `[实测]`。
5. **原文编译命令的 `-pthread`**　MinGW 下加 `-pthread` 时，构造 `steady_timer` 会让进程以退出码 3 终止；不加则正常 `[实测]`。案例 6 不含定时器所以能跑；工程若同时用定时器与线程，MinGW 下不要加 `-pthread`，MSVC 不受该问题影响 `[实测]`。
6. **原文"未验证：MSVC 编译"**　已过期：2026-12-12 用 VS2019 16.11（cl 19.29.30159，x64）编译并运行全部 9 个案例与本章验证程序，结果与 MinGW 一致。原文该行保留未改，以本节为准。
7. **原文"read_some 读到至少 1 字节就返回"**　准确；本章补充了与 `asio::read` 的实测对比。

### 15. 教学案例与正式工程实现的对照（SimECG-WS）

**Asio 的使用范围**　按工程现状，Asio 只用于 `apps/device-sim`（目标 `simecg-sim`），上位机保持 Qt 5 Widgets 与 Qt Network。模拟器的 CMake 注释写明它要"生成可复现的多通道心电波形，通过 TCP 分批发送，支持注入断连与异常报文"。

| 方面 | 教学案例 | 正式实现要求 |
| --- | --- | --- |
| 连接 | 阻塞 `connect` 或 `accept` | 全异步：`async_accept` 加 `async_connect` |
| 读取 | 一次 `async_read` 头加一次载荷 | 同上，但要先校验长度与同步字，再分配内存 |
| 校验 | 只查同步字 | CRC-32/ISO-HDLC、序号连续性、采样缺口处理（见帧设计方案第 2、4 节） |
| 发送 | 一次 `async_write` | 按 250 Hz 批量出帧，节奏由 `steady_timer` 控制 |
| 生命周期 | `shared_from_this` | 同上，并保证 `io_context` 最后析构 |
| 并发 | 单线程或 4 线程加 strand | 每个连接一个 strand；共享状态另加保护 |
| 错误 | 打印 `ec.message()` | 区分 `eof`、取消与协议错误，记录并按策略重连 |
| 超时 | 定时器加 `cancel()` | 优先 `asio::cancel_after` |
| 配置 | 硬编码端口与地址 | 从配置读取，保留 `127.0.0.1` 默认值 |

**推荐骨架（伪代码，尚未实现）**

```cpp
class FrameSender : public std::enable_shared_from_this<FrameSender>
{
public:
    void start() { scheduleNext(); }

private:
    void scheduleNext()
    {
        auto self = shared_from_this();
        timer_.expires_after(std::chrono::milliseconds(100));  // 250 Hz 下每帧 25 个采样点
        timer_.async_wait([this, self](const asio::error_code& ec) {
            if (ec) { return; }                 // 被取消
            const auto frame = buildFrame();    // 28 字节头 + 载荷 + CRC
            asio::async_write(socket_, asio::buffer(frame),
                asio::bind_executor(strand_, [this, self](const asio::error_code& e, std::size_t) {
                    if (e) { close(); return; }
                    scheduleNext();
                }));
        });
    }

    asio::ip::tcp::socket socket_;
    asio::strand<asio::ip::tcp::socket::executor_type> strand_;
    asio::steady_timer timer_;
};
```

### 16. 本章验证记录

**验证程序**（位于临时目录，不在工程内）

| 程序 | 覆盖内容 |
| --- | --- |
| `verify1_semantics` | `read_some` / `read` / `transfer_at_least`、`write` 写满、`shutdown` 得到 `eof`、`close` / `cancel` / `release` |
| `verify2_context` | `run()` 返回值、`work_guard`、`post` / `dispatch` / `defer` 内联行为、`stop` 与 `restart`、`poll`、处理器异常 |
| `verify3_misc` | strand 串行、`no_delay`、resolver、`read_until`、`string_view` 缓冲区、`async_read` 完成条件、定时器返回值 |
| `verify4_close` | `close()`、析构、对端关闭、`cancel()` 的错误码 |
| `verify5_stop` | `stop()` 与 `restart()` 的逐步行为 |
| `verify6_extras` | `async_read_until`、`async_wait`、`bytes_readable`、`buffer_copy`、跨线程 `post`、`cancel_after`、`make_address` 错误、endpoint 取值 |
| `verify7_coro`（C++20） | `redirect_error`、`as_tuple`、`this_coro::executor`、定时器 `co_await`、`detached` |
| `verify8_shutdown` | 挂起读期间 `shutdown(send)` 不取消读、接收方向仍可用；挂起读期间 `release()` 的错误码 |
| `verify9_rw`（2026-12-15，MSVC 19.38） | `read_some` 分段返回、`read` 读满、`transfer_at_least` / `transfer_exactly`、`read` / `async_read` 的 streambuf 重载读到 EOF、`read_until` 的剩余数据、`async_read_some`、`async_write` / `async_write_some` 20 万字节、`receive` 的 `message_peek`、非阻塞 `would_block`、`send_to` / `receive_from`、多缓冲区 `read_some`、`read_at` / `write_at`。逐项结果见[读写函数族](kb-Asio读写函数族.md#验证记录) |

**编译命令**

```bash
# MinGW g++ 13.1
g++ -std=c++17 -DASIO_STANDALONE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0601 \
    -I <工程>/third_party/asio/include verify.cpp -lws2_32 -lmswsock -o verify.exe

# MSVC（VS2019 16.11，x64）
cl /nologo /EHsc /std:c++17 /utf-8 /D ASIO_STANDALONE /D WIN32_LEAN_AND_MEAN /D NOMINMAX \
   /D _WIN32_WINNT=0x0601 /I <工程>/third_party/asio/include verify.cpp /link ws2_32.lib mswsock.lib
```

协程程序把 `c++17` 换成 `c++20`（MSVC 为 `/std:c++20`）。

**结果**　7 个验证程序与 9 个案例在两套工具链下全部编译通过并运行，输出逐项一致；关键数值见各节 `[实测]` 标注。2026-12-15 追加的 `verify9_rw` 只在 MSVC 19.38（VS2022 17.8）下编译运行，13 组用例全部通过，未在 MinGW 下复测。

**未验证项**

- `cancellation_signal` 逐操作取消、`this_coro::cancellation_state`、`reset_cancellation_state`、`throw_if_cancelled`。
- `native_non_blocking` 对异步操作的实际影响。
- 数据报超长时的 `message_size` 截断行为、0 字节报文。
- 类 Unix 平台、真实设备与跨网段通信；跨网段场景下 `write_some` 部分写出的真实比例。

## 可复用示例

编译命令（MinGW g++ 13.1 实测，案例 7 用 `-std=c++20`，案例 6 追加 `-pthread`）：

```bash
g++ -std=c++17 -DASIO_STANDALONE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0601 \
    -I <工程>/third_party/asio/include case.cpp -lws2_32 -lmswsock -o case.exe
```

`_WIN32_WINNT` 不定义时 Asio 会给出 `#warning` 并假定以 Windows 7 为目标；工程 `CMakeLists.txt` 目前没有定义这个宏。MSVC 下把 `-D` 换成 `/D`、`-I` 换成 `/I`，`ws2_32` 与 `mswsock` 由工程的 `asio::asio` 目标传递。各案例都监听 `127.0.0.1:9000`，需要逐个运行。

### 案例 1：io_context 与定时器

```cpp
// 编译：g++ -std=c++17 -DASIO_STANDALONE -DWIN32_LEAN_AND_MEAN -DNOMINMAX \
//       -I <工程>/third_party/asio/include case1_timer.cpp -lws2_32 -lmswsock -o case1_timer.exe
#include <asio.hpp>
#include <chrono>
#include <iostream>

int main()
{
    asio::io_context io;  // 事件循环对象：所有异步操作都挂在它上面

    asio::steady_timer timer(io, std::chrono::seconds(1));  // 单调时钟定时器，1 秒后到期

    timer.async_wait([](const asio::error_code& ec) {  // 到期或被取消时回调；ec 非空表示被取消
        if (ec) {
            std::cout << "定时器被取消：" << ec.message() << "\n";
            return;
        }
        std::cout << "1 秒到\n";
    });

    io.run();  // 阻塞运行事件循环，直到没有待处理的工作；不调用它，回调永远不会执行
    std::cout << "没有待处理工作，run() 返回\n";
    return 0;
}
```

### 案例 2：同步 TCP 服务端与客户端

服务端：

```cpp
// 编译：g++ -std=c++17 -DASIO_STANDALONE -DWIN32_LEAN_AND_MEAN -DNOMINMAX \
//       -I <工程>/third_party/asio/include case2_sync_server.cpp -lws2_32 -lmswsock -o case2_sync_server.exe
#include <asio.hpp>
#include <array>
#include <iostream>
#include <string>

int main()
{
    asio::io_context io;  // 同步接口同样需要一个 io_context 作为执行上下文

    // 监听 127.0.0.1:9000；该构造函数默认开启地址复用，重启时不必等旧连接超时
    asio::ip::tcp::acceptor acceptor(
        io, asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), 9000));

    asio::ip::tcp::socket socket(io);  // 与对端通信的套接字
    acceptor.accept(socket);           // 阻塞，直到有客户端连入

    std::array<char, 256> buf{};  // 接收缓冲区，read_some 最多填满它
    asio::error_code ec;          // 传入 error_code 时不抛异常，由调用方判断
    const std::size_t n = socket.read_some(asio::buffer(buf), ec);  // 阻塞读，收到至少 1 字节就返回
    if (ec) {
        std::cout << "读取失败：" << ec.message() << "\n";
        return 1;
    }
    std::cout << "收到 " << n << " 字节：" << std::string(buf.data(), n);

    asio::write(socket, asio::buffer(buf, n), ec);  // 阻塞写，写满整个缓冲区才返回
    if (ec) {
        std::cout << "回写失败：" << ec.message() << "\n";
        return 1;
    }

    socket.shutdown(asio::ip::tcp::socket::shutdown_both, ec);  // 通知对端不再收发；关闭阶段的错误可忽略
    return 0;
}
```

客户端（案例 3、6、7 的服务端也用它验证回声）：

```cpp
// 编译：g++ -std=c++17 -DASIO_STANDALONE -DWIN32_LEAN_AND_MEAN -DNOMINMAX \
//       -I <工程>/third_party/asio/include case2_sync_client.cpp -lws2_32 -lmswsock -o case2_sync_client.exe
#include <asio.hpp>
#include <array>
#include <iostream>
#include <string>

int main()
{
    asio::io_context io;

    asio::ip::tcp::socket socket(io);
    asio::error_code ec;
    // 阻塞连接；失败时 ec 记录原因（例如 connection refused），不抛异常
    socket.connect(asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), 9000), ec);
    if (ec) {
        std::cout << "连接失败：" << ec.message() << "\n";
        return 1;
    }

    const std::string msg = "hello asio\n";
    asio::write(socket, asio::buffer(msg), ec);  // 阻塞写，写完全部字节才返回
    if (ec) {
        std::cout << "发送失败：" << ec.message() << "\n";
        return 1;
    }

    std::array<char, 256> buf{};
    const std::size_t n = socket.read_some(asio::buffer(buf), ec);  // 阻塞读回声
    if (ec) {
        std::cout << "读取失败：" << ec.message() << "\n";
        return 1;
    }
    std::cout << "回声 " << n << " 字节：" << std::string(buf.data(), n);
    return 0;
}
```

### 案例 3：异步 echo 服务端

```cpp
// 编译：g++ -std=c++17 -DASIO_STANDALONE -DWIN32_LEAN_AND_MEAN -DNOMINMAX \
//       -I <工程>/third_party/asio/include case3_async_echo.cpp -lws2_32 -lmswsock -o case3_async_echo.exe
#include <asio.hpp>
#include <array>
#include <iostream>
#include <memory>

// 一个连接的全部状态。用 shared_ptr 保证回调触发时对象仍然存活
class Session : public std::enable_shared_from_this<Session>
{
public:
    explicit Session(asio::ip::tcp::socket socket) : socket_(std::move(socket)) {}

    void start() { doRead(); }

private:
    void doRead()
    {
        auto self = shared_from_this();  // 把自身带进回调，防止回调执行前对象被销毁
        socket_.async_read_some(asio::buffer(buf_),  // 读到一批数据就回调，不保证读满缓冲区
            [this, self](const asio::error_code& ec, std::size_t n) {
                if (ec) {
                    std::cout << "连接结束：" << ec.message() << "\n";
                    return;  // 对端关闭或出错，结束该会话
                }
                doWrite(n);
            });
    }

    void doWrite(std::size_t n)
    {
        auto self = shared_from_this();
        asio::async_write(socket_, asio::buffer(buf_, n),  // 写完全部 n 字节才回调
            [this, self](const asio::error_code& ec, std::size_t /*written*/) {
                if (ec) {
                    std::cout << "回写失败：" << ec.message() << "\n";
                    return;
                }
                doRead();  // 写完继续等下一批数据
            });
    }

    asio::ip::tcp::socket socket_;
    std::array<char, 1024> buf_{};
};

class Server
{
public:
    Server(asio::io_context& io, const asio::ip::tcp::endpoint& endpoint)
        : acceptor_(io, endpoint)  // 构造即开始监听
    {
        doAccept();
    }

private:
    void doAccept()
    {
        acceptor_.async_accept([this](const asio::error_code& ec, asio::ip::tcp::socket socket) {
            if (ec) {
                std::cout << "接受连接失败：" << ec.message() << "\n";
                return;
            }
            std::make_shared<Session>(std::move(socket))->start();
            doAccept();  // 立即准备接受下一个连接
        });
    }

    asio::ip::tcp::acceptor acceptor_;
};

int main()
{
    asio::io_context io;
    Server server(io, asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), 9000));
    std::cout << "异步 echo 服务端已启动\n";
    io.run();  // 一直运行，直到 acceptor 被关闭
    return 0;
}
```

### 案例 4：先读定长帧头，再按长度读载荷

服务端按[帧设计方案](../architecture/arch-帧设计方案.md)第 2 节的 28 字节头解析字段，校验长度后再分配载荷缓冲区：

```cpp
// 编译：g++ -std=c++17 -DASIO_STANDALONE -DWIN32_LEAN_AND_MEAN -DNOMINMAX \
//       -I <工程>/third_party/asio/include case4_frame_server.cpp -lws2_32 -lmswsock -o case4_frame_server.exe
#include <asio.hpp>
#include <array>
#include <cstdint>
#include <iostream>
#include <memory>
#include <vector>

namespace
{
    // 与 arch-帧设计方案.md 第 2 节一致的常量
    constexpr std::size_t kHeaderSize = 28;          // 固定头长度（字节）
    constexpr std::size_t kCrcSize = 4;              // 帧尾 CRC 长度（字节）
    constexpr std::uint32_t kMaxPayload = 64 * 1024; // 载荷上限，防止错包导致超大分配

    std::uint32_t readLe32(const std::uint8_t* p)  // 小端读取 4 字节无符号数
    {
        return static_cast<std::uint32_t>(p[0]) |
               (static_cast<std::uint32_t>(p[1]) << 8) |
               (static_cast<std::uint32_t>(p[2]) << 16) |
               (static_cast<std::uint32_t>(p[3]) << 24);
    }

    std::uint64_t readLe64(const std::uint8_t* p)  // 小端读取 8 字节无符号数
    {
        return static_cast<std::uint64_t>(readLe32(p)) |
               (static_cast<std::uint64_t>(readLe32(p + 4)) << 32);
    }
}

class FrameReader : public std::enable_shared_from_this<FrameReader>
{
public:
    explicit FrameReader(asio::ip::tcp::socket socket) : socket_(std::move(socket)) {}

    void start() { readHeader(); }

private:
    void readHeader()
    {
        auto self = shared_from_this();
        // async_read 保证读满 28 字节才回调；TCP 分段由 Asio 内部拼接
        asio::async_read(socket_, asio::buffer(header_),
            [this, self](const asio::error_code& ec, std::size_t /*n*/) {
                if (ec) {
                    std::cout << "读帧头失败：" << ec.message() << "\n";
                    return;
                }
                if (header_[0] != 0xA5 || header_[1] != 0x5A) {  // 同步字不对，按错包处理
                    std::cout << "同步字错误，停止解析\n";
                    return;
                }
                payloadLength_ = readLe32(header_.data() + 24);  // 偏移 24 起的 4 字节是载荷长度
                if (payloadLength_ > kMaxPayload) {             // 先校验再分配内存
                    std::cout << "载荷长度越界：" << payloadLength_ << "\n";
                    return;
                }
                body_.resize(payloadLength_ + kCrcSize);  // 载荷加 CRC 一起读
                readBody();
            });
    }

    void readBody()
    {
        auto self = shared_from_this();
        asio::async_read(socket_, asio::buffer(body_),
            [this, self](const asio::error_code& ec, std::size_t /*n*/) {
                if (ec) {
                    std::cout << "读载荷失败：" << ec.message() << "\n";
                    return;
                }
                std::cout << "版本=" << static_cast<int>(header_[2])
                          << " 序号=" << readLe64(header_.data() + 3)
                          << " 起始采样索引=" << readLe64(header_.data() + 11)
                          << " 通道数=" << static_cast<int>(header_[19])
                          << " 每通道样本数=" << readLe32(header_.data() + 20)
                          << " 载荷字节数=" << payloadLength_ << "\n";
                readHeader();  // 继续读下一帧
            });
    }

    asio::ip::tcp::socket socket_;
    std::array<std::uint8_t, kHeaderSize> header_{};
    std::vector<std::uint8_t> body_;
    std::uint32_t payloadLength_ = 0;
};

int main()
{
    asio::io_context io;
    asio::ip::tcp::acceptor acceptor(
        io, asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), 9000));

    acceptor.async_accept([&acceptor](const asio::error_code& ec, asio::ip::tcp::socket socket) {
        if (ec) {
            std::cout << "接受连接失败：" << ec.message() << "\n";
            return;
        }
        std::make_shared<FrameReader>(std::move(socket))->start();
    });

    std::cout << "帧接收服务端已启动\n";
    io.run();
    return 0;
}
```

客户端分两次写出帧设计方案里的 42 字节测试帧，验证接收端按长度拼接：

```cpp
// 编译：g++ -std=c++17 -DASIO_STANDALONE -DWIN32_LEAN_AND_MEAN -DNOMINMAX \
//       -I <工程>/third_party/asio/include case4_frame_client.cpp -lws2_32 -lmswsock -o case4_frame_client.exe
#include <asio.hpp>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <thread>
#include <vector>

int main()
{
    // 帧设计方案第 2 节给出的单通道测试帧：帧头 28 字节 + 载荷 10 字节 + CRC 4 字节
    const std::vector<std::uint8_t> frame = {
        0xA5, 0x5A, 0x01, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x64, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x05, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x01, 0x00, 0xFF, 0xFF, 0xFF, 0x7F, 0x00, 0x80,
        0xB5, 0x8C, 0x99, 0xE2};

    asio::io_context io;
    asio::ip::tcp::socket socket(io);
    asio::error_code ec;
    socket.connect(asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), 9000), ec);
    if (ec) {
        std::cout << "连接失败：" << ec.message() << "\n";
        return 1;
    }

    // 故意拆成两次写：第一次只发 10 字节，接收端仍应拼出完整帧头
    asio::write(socket, asio::buffer(frame.data(), 10), ec);
    if (ec) {
        std::cout << "发送失败：" << ec.message() << "\n";
        return 1;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(200));  // 模拟网络分段
    asio::write(socket, asio::buffer(frame.data() + 10, frame.size() - 10), ec);
    if (ec) {
        std::cout << "发送失败：" << ec.message() << "\n";
        return 1;
    }

    std::cout << "已发送 " << frame.size() << " 字节\n";
    std::this_thread::sleep_for(std::chrono::milliseconds(300));  // 等服务端打印后再退出
    return 0;
}
```

### 案例 5：读超时与取消

对端接受连接后一直不发数据，2 秒后用定时器取消读操作。连接超时是同一套写法：把 `async_connect` 换成读操作即可。

```cpp
// 编译：g++ -std=c++17 -DASIO_STANDALONE -DWIN32_LEAN_AND_MEAN -DNOMINMAX \
//       -I <工程>/third_party/asio/include case5_read_timeout.cpp -lws2_32 -lmswsock -o case5_read_timeout.exe
#include <asio.hpp>
#include <array>
#include <chrono>
#include <iostream>

int main()
{
    asio::io_context io;

    // 服务端：接受连接后不做任何事，模拟"对端不响应"
    asio::ip::tcp::acceptor acceptor(
        io, asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), 9000));
    asio::ip::tcp::socket server_socket(io);
    acceptor.async_accept(server_socket, [](const asio::error_code& ec) {  // 接受后不读也不写
        if (ec) {
            std::cout << "接受连接失败：" << ec.message() << "\n";
        }
    });

    asio::ip::tcp::socket client(io);
    asio::error_code ec;
    client.connect(asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), 9000), ec);
    if (ec) {
        std::cout << "连接失败：" << ec.message() << "\n";
        return 1;
    }

    std::array<char, 64> buf{};
    asio::steady_timer timer(io);
    timer.expires_after(std::chrono::seconds(2));  // 2 秒内没读到数据就取消读操作
    timer.async_wait([&client](const asio::error_code& ec) {
        if (ec) {
            return;  // 定时器自身被取消，说明读已经先结束
        }
        asio::error_code ignore;
        client.cancel(ignore);  // 取消套接字上未完成的异步操作，回调会收到 operation_aborted
    });

    client.async_read_some(asio::buffer(buf),
        [&timer](const asio::error_code& ec, std::size_t n) {
            timer.cancel();  // 读已结束，定时器不必再等
            if (ec == asio::error::operation_aborted) {
                std::cout << "读超时，已取消\n";
            } else if (ec) {
                std::cout << "读取失败：" << ec.message() << "\n";
            } else {
                std::cout << "读到 " << n << " 字节\n";
            }
        });

    io.run();
    return 0;
}
```

### 案例 6：多线程 run() 与 strand

```cpp
// 编译：g++ -std=c++17 -pthread -DASIO_STANDALONE -DWIN32_LEAN_AND_MEAN -DNOMINMAX \
//       -I <工程>/third_party/asio/include case6_strand_echo.cpp -lws2_32 -lmswsock -o case6_strand_echo.exe
#include <asio.hpp>
#include <array>
#include <iostream>
#include <memory>
#include <thread>
#include <vector>

// 多个线程同时 run() 同一个 io_context 时，同一连接的回调可能并发执行。
// 把该连接的读写都绑到同一个 strand 上，回调就会串行执行。
class Session : public std::enable_shared_from_this<Session>
{
public:
    explicit Session(asio::ip::tcp::socket socket)
        : strand_(asio::make_strand(socket.get_executor())), socket_(std::move(socket))
    {
    }

    void start() { doRead(); }

private:
    void doRead()
    {
        auto self = shared_from_this();
        socket_.async_read_some(asio::buffer(buf_),
            asio::bind_executor(strand_,  // 让这个回调在 strand 上执行
                [this, self](const asio::error_code& ec, std::size_t n) {
                    if (ec) {
                        std::cout << "连接结束：" << ec.message() << "\n";
                        return;
                    }
                    doWrite(n);
                }));
    }

    void doWrite(std::size_t n)
    {
        auto self = shared_from_this();
        asio::async_write(socket_, asio::buffer(buf_, n),
            asio::bind_executor(strand_,  // 读回调和写回调共用同一个 strand，不会交错
                [this, self](const asio::error_code& ec, std::size_t /*written*/) {
                    if (ec) {
                        std::cout << "回写失败：" << ec.message() << "\n";
                        return;
                    }
                    doRead();
                }));
    }

    asio::strand<asio::ip::tcp::socket::executor_type> strand_;
    asio::ip::tcp::socket socket_;
    std::array<char, 1024> buf_{};
};

int main()
{
    asio::io_context io;
    asio::ip::tcp::acceptor acceptor(
        io, asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), 9000));

    acceptor.async_accept([&acceptor](const asio::error_code& ec, asio::ip::tcp::socket socket) {
        if (ec) {
            std::cout << "接受连接失败：" << ec.message() << "\n";
            return;
        }
        std::make_shared<Session>(std::move(socket))->start();
    });

    // 4 个线程同时跑同一个事件循环；不加 strand 时同一连接的回调可能并行
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i) {
        threads.emplace_back([&io] { io.run(); });
    }
    for (auto& t : threads) {
        t.join();
    }
    return 0;
}
```

### 案例 7：C++20 协程 echo 服务端

```cpp
// 编译：g++ -std=c++20 -DASIO_STANDALONE -DWIN32_LEAN_AND_MEAN -DNOMINMAX \
//       -I <工程>/third_party/asio/include case7_coroutine_echo.cpp -lws2_32 -lmswsock -o case7_coroutine_echo.exe
#include <asio.hpp>
#include <asio/co_spawn.hpp>
#include <asio/detached.hpp>
#include <asio/use_awaitable.hpp>
#include <array>
#include <exception>
#include <iostream>

// 一个连接的读写循环；出错时以异常形式从 co_await 抛出
asio::awaitable<void> session(asio::ip::tcp::socket socket)
{
    std::array<char, 1024> buf{};
    try {
        for (;;) {
            const std::size_t n = co_await socket.async_read_some(asio::buffer(buf), asio::use_awaitable);
            co_await asio::async_write(socket, asio::buffer(buf, n), asio::use_awaitable);
        }
    } catch (const asio::system_error& e) {
        std::cout << "连接结束：" << e.what() << "\n";
    }
}

// 持续接受连接；每连入一个就派生一个协程去处理
asio::awaitable<void> listener(asio::ip::tcp::acceptor& acceptor)
{
    for (;;) {
        asio::ip::tcp::socket socket = co_await acceptor.async_accept(asio::use_awaitable);
        asio::co_spawn(acceptor.get_executor(), session(std::move(socket)), asio::detached);
    }
}

int main()
{
    asio::io_context io;
    asio::ip::tcp::acceptor acceptor(
        io, asio::ip::tcp::endpoint(asio::ip::make_address("127.0.0.1"), 9000));

    asio::co_spawn(io, listener(acceptor),
        [](std::exception_ptr e) {  // 协程抛出的异常交到这里
            if (!e) {
                return;
            }
            try {
                std::rethrow_exception(e);
            } catch (const std::exception& ex) {
                std::cout << "监听协程异常：" << ex.what() << "\n";
            }
        });

    std::cout << "协程 echo 服务端已启动\n";
    io.run();
    return 0;
}
```

## 验证记录

2026-12-12 在本机实测，工具链为 MinGW g++ 13.1（`E:/Software/Qt/Tools/mingw1310_64`），头文件取自工程 `SimECG-WS/third_party/asio/include`（Asio 1.38.2）。

- **编译**　9 个源文件全部通过，案例 1–6 用 `-std=c++17`，案例 7 用 `-std=c++20`，案例 6 追加 `-pthread`。
- **案例 1**　输出 `1 秒到` 与 `没有待处理工作，run() 返回`。
- **案例 2**　服务端打印 `收到 11 字节：hello asio`，客户端打印 `回声 11 字节：hello asio`。
- **案例 3、6、7**　客户端均收到 11 字节回声；案例 6 的服务端还打印了 `连接结束：End of file`。案例 3 与 7 的服务端日志在进程被结束前没有刷新出来，未捕获。
- **案例 4**　客户端分两次写出 42 字节测试帧，服务端解析出 `版本=1 序号=7 起始采样索引=100 通道数=1 每通道样本数=5 载荷字节数=10`，与帧设计方案第 2 节的测试帧一致；客户端断开后服务端打印 `读帧头失败：End of file`。
- **案例 5**　输出 `读超时，已取消`。
- **未验证**　MSVC 编译、跨网段与真实设备、类 Unix 平台、协程案例在 MSVC C++20 下的行为。

## 已知限制与坑

- 包含顺序：`#include <asio.hpp>` 必须出现在 `<windows.h>` 之前，否则 Winsock 头冲突；工程已通过 `WIN32_LEAN_AND_MEAN` 与 `NOMINMAX` 降低冲突面。
- 案例 4 只演示按长度读取与同步字检查，没有做 CRC 校验、序号缺口处理和流式重同步，完整规则见[帧设计方案](../architecture/arch-帧设计方案.md)第 4 节。
- 案例 4 与案例 5 为了简化流程用了阻塞的 `connect` 和 `accept`；工程实现时应统一走异步，避免阻塞事件循环。
- 案例 6 的 strand 只覆盖单个连接；跨连接的共享状态（例如实时库）需要另外的串行保证。
- 所有案例只写在本文档里，没有加入工程构建。

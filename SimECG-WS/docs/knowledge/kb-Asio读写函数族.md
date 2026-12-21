# 知识点　Asio 读写函数族（同步与异步全表）

- **关键词**　Asio、read_some、receive、async_read_some、async_receive、asio::read、asio::async_read、read_until、async_read_until、write_some、send、async_write_some、async_send、asio::write、async_write、read_at、write_at、async_read_at、async_write_at、receive_from、send_to、async_receive_from、async_send_to、transfer_at_least、transfer_exactly、streambuf、dynamic_buffer、message_peek、message_size、non_blocking
- **关联功能**　[Asio 入门与案例](kb-Asio入门与案例.md)（概念、架构图、案例）、[帧设计方案](../architecture/arch-帧设计方案.md)（帧的读写顺序）、[CMake INTERFACE 目标](kb-CMake相关知识点.md)（Asio 接线）

## 问题场景

SimECG-WS 的模拟器要按帧发数、上位机要按帧收数，两者都要回答同一组问题：这一次调用能保证拿到多少字节？没拿够怎么办？缓冲区什么时候可以复用？Asio 的读写接口有 22 个，名字相近、语义差别很大——`read_some` 与 `asio::read` 只差一个命名空间，行为却是"返回已到的字节"与"等到读满"两种。本文按"读 / 写 / 指定位置 / 数据报"四组把 22 个接口全部列出，每个都给出原型、传输保证、失效条件和**可直接照抄的使用方法**。

## 原理与结论

### 三层结构决定"保证多少字节"

| 层次 | 接口 | 一次调用保证 | 谁在循环 |
| --- | --- | --- | --- |
| 单次操作 | `read_some`、`receive`、`write_some`、`send` 及异步版 | 至少 1 字节（可能远少于请求量） | 调用方自己 |
| 组合操作 | `asio::read`、`asio::write`、`read_until` 及异步版 | 读满缓冲区 / 写满缓冲区 / 命中匹配条件 | Asio 内部 |
| 指定位置 | `asio::read_at`、`asio::write_at` 及异步版 | 从给定偏移读满或写满 | Asio 内部 |

选错层次的后果很具体：用单次操作读 28 字节帧头会读到半个头；用组合操作读一条没有结束条件的流会一直卡住。**先确定"我要多少字节"，再选层次**，这是选接口的唯一标准。

### 同步与异步的语义一一对应

| 同步 | 异步 | 处理器参数 |
| --- | --- | --- |
| `read_some` | `async_read_some` | `(ec, size_t)` |
| `receive` | `async_receive` | `(ec, size_t)` |
| `asio::read` | `asio::async_read` | `(ec, size_t)` |
| `read_until` | `async_read_until` | `(ec, size_t)` |
| `write_some` | `async_write_some` | `(ec, size_t)` |
| `send` | `async_send` | `(ec, size_t)` |
| `asio::write` | `async_write` | `(ec, size_t)` |
| `read_at` | `async_read_at` | `(ec, size_t)` |
| `write_at` | `async_write_at` | `(ec, size_t)` |
| `receive_from` | `async_receive_from` | `(ec, size_t)` |
| `send_to` | `async_send_to` | `(ec, size_t)` |

迁移时只换调用形态，不换算法。**注意命名空间归属**：`async_read_some` / `async_write_some` 只有成员函数，写 `asio::async_read_some` 直接编译失败（`C2039`）`[实测]`；`asio::read` / `asio::write` 只有自由函数，socket 上没有同名成员。

### 三条铁律

- **先判 `ec` 再用 `n`**。出错时 `n` 不可靠，任何 `ec` 都按"连接结束"处理（`eof`、`bad_descriptor`、1236 都属于这一类）。
- **异步缓冲区必须活到回调**。成员数组、`shared_ptr` 持有的容器都行；`std::vector::resize` / `push_back` 引发的重新分配会让指针失效。
- **同一方向同时只能有一个操作在途**。读和写可以并行；两个读、两个 `async_write` 都不行——后者会让两帧字节交错。

## 快速查表

| 接口 | 归属 | 传输保证 | 适用设备 | 证据 |
| --- | --- | --- | --- | --- |
| 1 · `read_some` | socket 成员 | 至少 1 字节 | 流式 | `[实测]` |
| 2 · `receive` | socket 成员 | 至少 1 字节，可带标志 | 流式 / 数据报 | `[实测]` |
| 3 · `async_read_some` | socket 成员 | 至少 1 字节 | 流式 | `[实测]` |
| 4 · `async_receive` | socket 成员 | 至少 1 字节，可带标志 | 流式 / 数据报 | `[源码]` |
| 5 · `asio::read` | 自由函数 | 读满（受完成条件约束） | 流式 | `[实测]` |
| 6 · `asio::async_read` | 自由函数 | 读满 | 流式 | `[实测]` |
| 7 · `read_until` | 自由函数 | 读到分隔符，含分隔符 | 流式 | `[实测]` |
| 8 · `async_read_until` | 自由函数 | 同上 | 流式 | `[实测]` |
| 9 · `write_some` | socket 成员 | 至少写出 1 字节 | 流式 | `[源码]` |
| 10 · `send` | socket 成员 | 同上，可带标志 | 流式 / 数据报 | `[源码]` |
| 11 · `async_write_some` | socket 成员 | 同上 | 流式 | `[实测]` |
| 12 · `async_send` | socket 成员 | 同上，可带标志 | 流式 / 数据报 | `[源码]` |
| 13 · `asio::write` | 自由函数 | 写满 | 流式 | `[实测]` |
| 14 · `async_write` | 自由函数 | 写满 | 流式 | `[实测]` |
| 15 · `read_at` | 自由函数 | 从偏移读满 | 随机访问设备 | `[实测]` |
| 16 · `async_read_at` | 自由函数 | 同上 | 随机访问设备 | `[源码]` |
| 17 · `write_at` | 自由函数 | 从偏移写满 | 随机访问设备 | `[实测]` |
| 18 · `async_write_at` | 自由函数 | 同上 | 随机访问设备 | `[源码]` |
| 19 · `receive_from` | 数据报成员 | 一个完整报文 | UDP / 原始套接字 | `[实测]` |
| 20 · `async_receive_from` | 数据报成员 | 同上 | UDP / 原始套接字 | `[源码]` |
| 21 · `send_to` | 数据报成员 | 一个完整报文 | UDP / 原始套接字 | `[实测]` |
| 22 · `async_send_to` | 数据报成员 | 同上 | UDP / 原始套接字 | `[源码]` |

下文第 1–22 小节与表中编号一一对应，每节按"职责 / 原型 / 参数 / 返回 / 失效条件 / 使用方法 / 注意"展开（异步条目没有返回值与失效条件两段，处理器形参的含义写在"参数"段的 `token` 里）。示例统一写成最小成员函数的形态（体内缩进 4 空格），并沿用以下约定：

```cpp
using tcp = asio::ip::tcp;
using udp = asio::ip::udp;

// 示例中出现的成员：
//   io_      所属的 asio::io_context，已在运行
//   sock_    已 connect 成功的 tcp::socket
//   socket_  UDP 或 TCP 套接字，已 open（并 bind）
//   file_    已打开的 random_access_file
//   ec       局部 asio::error_code，每个函数里现声明
```

### 参数类型速查

22 个接口的参数只有下面这些形态；各小节的"参数"段只写该接口特有的部分。

| 参数 | 怎么写（括号里是概念名） | 要点 |
| --- | --- | --- |
| `buffers`（读） | `asio::buffer(x)`，x 为 `std::array`、`std::vector`、数组；切片用 `asio::buffer(ptr, n)`；多块用 `std::array<asio::mutable_buffer, 2>`（`MutableBufferSequence`） | 可写视图，不拷贝数据；异步完成前底层内存必须有效；`buffer(x, n)` 的 n 是**字节数** |
| `buffers`（写） | 同上，源数据只读（`ConstBufferSequence`） | 同样只是视图，发送完成前不能释放或改动 |
| `s` / `d` | `sock_`、`file_` 等流对象或设备对象 | socket 不满足随机访问概念，`*_at` 不能传 socket |
| `ec` | 先声明局部 `asio::error_code ec;`，作为最后一个实参传入 | 输出参数，失败原因写在这里；不传 `ec` 的重载失败时抛 `asio::system_error` |
| `flags` | `0` 或 `message_peek`、`message_do_not_route` 等位掩码 | 只影响本次调用；传 `0` 等价于不带 `flags` 的版本 |
| `condition` | `asio::transfer_all()`、`transfer_at_least(n)`、`transfer_exactly(n)` 或自定义 `size_t(ec, done)` 函数对象 | 返回下一次最多再传多少字节，返回 0 即结束 |
| `token` | lambda、`std::bind`、`asio::use_future`、`asio::use_awaitable` 等 | 传 lambda 时签名为 `void(const asio::error_code&, std::size_t)`：前者是错误码，后者是字节数 |
| `offset` | `std::uint64_t`，从文件开头算的字节偏移 | 随每次操作携带，不依赖设备的顺序读写位置 |
| `delim` | `'\n'`、`"\r\n"`、`std::regex` 或自定义 `MatchCondition` | 匹配到分隔符的部分（含分隔符）计入返回的字节数 |
| `sender_endpoint` | 先声明 `udp::endpoint from;` 再传入（`endpoint_type&`） | 输出参数，回填对端地址；异步时须活到回调 |
| `destination` | `udp::endpoint(addr, port)`（`const endpoint_type&`） | 异步版内部会拷贝一份，可传临时对象 |

## 一、读

### 1. read_some

**职责**　单次读，内核里有多少可读字节就返回多少。

**原型**

```cpp
template <typename MutableBufferSequence>
std::size_t read_some(const MutableBufferSequence& buffers);
template <typename MutableBufferSequence>
std::size_t read_some(const MutableBufferSequence& buffers, asio::error_code& ec);
```

**参数**
- `buffers`　可写缓冲区序列，`asio::buffer(buf)` 把数组或容器包成视图传入，不拷贝数据；单次调用最多写满它的总长度。
- `ec`（带 `ec` 的重载）　错误码输出参数，返回后先判它再用返回值；不传 `ec` 的重载失败时抛 `asio::system_error`。

**返回**　实际读到的字节数，`1 ≤ n ≤ buffer_size`（缓冲区总长为 0 时返回 0，没有意义，不要这么用）。

**失效条件**　对端关闭给 `eof`；被 `cancel()` 或超时取消给 `operation_aborted`；句柄已关闭给 `bad_descriptor`。

**使用方法**

```cpp
// 场景：把新到的字节交给流式解析器，不假设任何帧边界
void Session::pumpOnce()
{
    std::array<std::uint8_t, 4096> buf{};
    asio::error_code ec;

    const std::size_t n = sock_.read_some(asio::buffer(buf), ec);
    if (ec) { onError(ec); return; }    // eof 也走这里
    parser_.feed(buf.data(), n);         // n 可能是 1，也可能是 4096
}
```

**注意**　本机验证：对端分两次各发 5 字节，`read_some(64 字节缓冲)` 第一次只返回 5，耗时 0 ms `[实测]`。单次操作永远不代表应用层边界。

### 2. receive

**职责**　`read_some` 的带标志版本，可"只看不取"。

**原型**

```cpp
template <typename MutableBufferSequence>
std::size_t receive(const MutableBufferSequence& buffers);
template <typename MutableBufferSequence>
std::size_t receive(const MutableBufferSequence& buffers,
    socket_base::message_flags flags);
template <typename MutableBufferSequence>
std::size_t receive(const MutableBufferSequence& buffers,
    socket_base::message_flags flags, asio::error_code& ec);
```

**参数**
- `buffers`　可写缓冲区序列，同 `read_some`（`asio::buffer(magic)`、`asio::buffer(readBuf_)`）。
- `flags`　`socket_base::message_flags` 位掩码：`message_peek` 只看不取、`message_out_of_band` 读带外数据、`message_do_not_route` 只走本地链路、`message_end_of_record` 记录边界；传 `0` 等价于 `read_some`。
- `ec`（三参重载）　错误码输出参数。

**flags 取值**　`message_peek`（查看不消费）、`message_out_of_band`（带外数据）、`message_do_not_route`（只走本地网络）、`message_end_of_record`（记录边界，SCTP 类）`[源码]`。

**使用方法**

```cpp
// 场景：先探一眼协议头，再决定按什么格式读
void Session::probeThenRead()
{
    std::array<char, 4> magic{};
    asio::error_code ec;

    // 1) peek 只看不消费，判完魔数数据还在缓冲里
    const std::size_t peeked = sock_.receive(asio::buffer(magic),
        tcp::socket::message_peek, ec);
    if (ec) { onError(ec); return; }
    if (peeked < 2) { close(); return; }                                // 连魔数都不够
    if (magic[0] != '\xA5' || magic[1] != '\x5A') { close(); return; }  // 不是本协议

    // 2) flags 传 0 时等价于 read_some
    const std::size_t n = sock_.receive(asio::buffer(readBuf_), 0, ec);
    if (ec) { onError(ec); return; }
    parser_.feed(readBuf_.data(), n);
}
```

**注意**　`message_peek` 确实不消费数据：本机先 `receive(..., message_peek)` 拿到 5 字节，紧接着普通 `receive` 仍拿到同样的 5 字节 `[实测]`。用 `0` 当 `flags` 时语义与 `read_some` 完全一致，工程里没必要为了"看起来更底层"而选它。

### 3. async_read_some

**职责**　单次读的异步版，回调一次，参数是这一次读到的字节数。

**原型**

```cpp
template <typename MutableBufferSequence, typename ReadToken>
auto async_read_some(const MutableBufferSequence& buffers, ReadToken&& token);
```

**参数**
- `buffers`　可写缓冲区序列（`asio::buffer(readBuf_)`），只是视图：异步操作完成前这块内存必须有效，所以用成员数组或 `shared_ptr` 持有的容器，不能用局部数组。
- `token`　完成令牌，示例传 lambda。lambda 的两个形参：`ec` 是本次读的错误码（`eof`、`operation_aborted`、`bad_descriptor` 都按连接结束处理）；`n` 是**这一次**实际读到的字节数（`1 ≤ n ≤ 缓冲区长度`），可能远小于请求量。捕获列表里的 `self` 用来保活对象，`this` 用来访问成员。

**处理器**　`void(const asio::error_code&, std::size_t)`

**使用方法**

```cpp
// 场景：会话类的读循环，读完立刻挂下一次
void Session::doRead()
{
    auto self = shared_from_this();           // 回调用它保命，防止对象提前析构
    sock_.async_read_some(asio::buffer(readBuf_),
        [this, self](const asio::error_code& ec, std::size_t n)
        {
            if (ec) { close(); return; }      // 任何错误都算连接结束
            parser_.feed(readBuf_.data(), n); // 交给解析器拼帧
            doRead();                         // 保证同时只有一个读在途
        });
}
```

**注意**　本机用同样的 5+5 分段输入，`async_read_some` 挂起后 0 ms 就带着 5 字节回调 `[实测]`，剩下 5 字节要等下一次操作。`readBuf_` 必须是成员或由 `shared_ptr` 持有，不能是局部数组。

### 4. async_receive

**职责**　`async_read_some` 的带标志版本。

**原型**

```cpp
template <typename MutableBufferSequence, typename ReadToken>
auto async_receive(const MutableBufferSequence& buffers, ReadToken&& token);
template <typename MutableBufferSequence, typename ReadToken>
auto async_receive(const MutableBufferSequence& buffers,
    socket_base::message_flags flags, ReadToken&& token);
```

**参数**
- `buffers`　可写缓冲区序列（`asio::buffer(magic_)`），回调完成前保持有效。
- `flags`（三参重载）　`socket_base::message_flags`，取值同同步版 `receive`；`message_peek` 只探不取，数据留给后续读操作。
- `token`　完成令牌，lambda 签名 `void(const asio::error_code& ec, std::size_t n)`：`ec` 错误码；`n` 本次读到的字节数。

**使用方法**

```cpp
// 场景：异构协议接入，先异步 peek 4 字节判断魔数，再按分支读
void Session::probeMagic()
{
    auto self = shared_from_this();
    sock_.async_receive(asio::buffer(magic_), tcp::socket::message_peek,
        [this, self](const asio::error_code& ec, std::size_t n)
        {
            if (ec || n < 4) { close(); return; }
            chooseReader(magic_);     // 数据没被消费，后续读还能拿到
        });
}
```

**注意**　标志位只影响"这一次系统调用怎么处理数据"，不会改变 `io_context` 调度，因此异步版里用 `message_peek` 没有任何线程风险。

### 5. asio::read

**职责**　**读满**缓冲区（或满足完成条件），内部循环调用 `read_some`。

**原型**

```cpp
template <typename SyncReadStream, typename MutableBufferSequence>
std::size_t read(SyncReadStream& s, const MutableBufferSequence& buffers);
template <typename SyncReadStream, typename MutableBufferSequence>
std::size_t read(SyncReadStream& s, const MutableBufferSequence& buffers,
    asio::error_code& ec);
template <typename SyncReadStream, typename MutableBufferSequence>
std::size_t read(SyncReadStream& s, const MutableBufferSequence& buffers,
    CompletionCondition condition, asio::error_code& ec);

// 另有两组重载：basic_streambuf 与 DynamicBuffer_v2
template <typename SyncReadStream, typename Allocator>
std::size_t read(SyncReadStream& s, basic_streambuf<Allocator>& b, asio::error_code& ec);
template <typename SyncReadStream, typename DynamicBuffer_v2>
std::size_t read(SyncReadStream& s, DynamicBuffer_v2 buffers, asio::error_code& ec);
```

**参数**
- `s`　满足 `SyncReadStream` 的流对象（已连接的 `tcp::socket` 等）；UDP socket 不满足该概念。
- `buffers`　可写缓冲区序列（`asio::buffer(header)`）；它只划定"最多读多少"，实际读多少由完成条件决定。
- `condition`（三参重载）　完成条件：`asio::transfer_all()` 读满整个缓冲区（默认）、`asio::transfer_at_least(n)` 累计至少 n 字节、`asio::transfer_exactly(n)` 累计恰好 n 字节，或自定义 `std::size_t(ec, bytes_transferred)`，返回 0 即结束。
- `b`（streambuf / DynamicBuffer 重载）　`asio::streambuf` 或 `asio::dynamic_buffer(v)`；这类缓冲区没有固定上界，默认完成条件等价于"读到对端关闭（EOF）"。
- `ec`　错误码输出参数；streambuf 重载下正常读到对端关闭也会得到 `asio::error::eof`。

**返回**　累计传输字节数；出错时返回值可能小于请求量，必须同时判 `ec`。

**使用方法**

```cpp
// 场景：定长帧的几种读法——读满 / 至少 N / 恰好 N / 读进 streambuf
void Session::readBlocks()
{
    asio::error_code ec;

    // 1) 读满定长帧头（28 字节）
    std::array<std::uint8_t, 28> header{};
    const std::size_t n = asio::read(sock_, asio::buffer(header), ec);
    if (ec) { onError(ec); return; }
    if (n != header.size()) { onShortRead(n); return; }  // 正常情况下 n == 28

    // 2) 只要求"至少 4 字节"，够用就走
    std::array<char, 16> buf{};
    const std::size_t got = asio::read(sock_, asio::buffer(buf),
        asio::transfer_at_least(4), ec);
    if (ec) { onError(ec); return; }

    // 3) 恰好读 payloadLen 字节，缓冲区可以比它大
    std::vector<std::uint8_t> payload(payloadLen_);
    asio::read(sock_, asio::buffer(payload),
        asio::transfer_exactly(payloadLen_), ec);

    // 4) 直接读进 streambuf——注意等价于"读到对端关闭"
    asio::streambuf sb;
    const std::size_t total = asio::read(sock_, sb, ec);  // ec 通常是 eof
}
```

**注意**　本机实测：5+5 分段输入下 `read(10 字节)` 会等满 10 字节再返回，耗时 216 ms，内容 `AAAAABBBBB` `[实测]`。**`basic_streambuf` 与 `dynamic_buffer` 重载的"读满"等于读到 EOF**：对端发 7 字节后关闭，`asio::read(sock, sb)` 返回 7、`ec` 为 `End of file`、耗时 109 ms `[实测]`。要读定长块就用 `MutableBufferSequence` 重载。

### 6. async_read

**职责**　`asio::read` 的异步版，**处理器只被调用一次**。

**原型**

```cpp
template <typename AsyncReadStream, typename MutableBufferSequence, typename ReadToken>
auto async_read(AsyncReadStream& s, const MutableBufferSequence& buffers, ReadToken&& token);
template <typename AsyncReadStream, typename MutableBufferSequence, typename ReadToken>
auto async_read(AsyncReadStream& s, const MutableBufferSequence& buffers,
    CompletionCondition condition, ReadToken&& token);
// 另有 basic_streambuf 与 DynamicBuffer_v1/v2 重载
```

**参数**
- `s`　满足 `AsyncReadStream` 的流对象（已连接的 `sock_`）。
- `buffers`　可写缓冲区序列（`asio::buffer(header_)`、`asio::buffer(payload_)`）；回调执行前内存必须有效，期间不能 `resize` 或释放。
- `condition`（四参重载）　完成条件，取值同同步版 `asio::read`；不传时为 `asio::transfer_all()`，读满 `buffers` 的总长度才回调。
- `token`　完成令牌，lambda 签名 `void(const asio::error_code& ec, std::size_t n)`：`ec` 错误码；`n` 是**整次操作累计**的字节数（多次内部 `async_read_some` 之和），不是某一次的结果。

**处理器**　`void(const asio::error_code&, std::size_t)`，`n` 是累计字节数，不是某次 `read_some` 的结果 `[源码]`。

**使用方法**

```cpp
// 场景：帧协议的标准读法——读满头，按头里的长度读载荷
void Session::readHeader()
{
    auto self = shared_from_this();
    asio::async_read(sock_, asio::buffer(header_),
        [this, self](const asio::error_code& ec, std::size_t)
        {
            if (ec) { close(); return; }
            const auto payloadLen = decodePayloadLength(header_);   // 取帧头 24–27 字节
            if (payloadLen == 0 || payloadLen > kMaxPayloadSize) { close(); return; }
            payload_.resize(payloadLen);
            asio::async_read(sock_, asio::buffer(payload_),
                asio::transfer_exactly(payloadLen),
                [this, self](const asio::error_code& ec2, std::size_t)
                {
                    if (ec2) { close(); return; }
                    onFrame(header_, payload_);
                    readHeader();          // 回到帧头，继续下一帧
                });
        });
}
```

**注意**　本机验证：`asio::async_read(sock, sb, ...)` 对 7 字节输入回调一次、`n = 7`、`ec` 为 `End of file` `[实测]`。异步版挂起期间缓冲区不能被 `resize`；先定容再读，或者用 `shared_ptr<std::vector<...>>` 传给处理器。

### 7. read_until

**职责**　读到分隔符（或自定义匹配条件成立）为止。

**原型**

```cpp
template <typename SyncReadStream, typename Allocator>
std::size_t read_until(SyncReadStream& s, basic_streambuf<Allocator>& b, char delim,
    asio::error_code& ec);
// 分隔符还支持 std::string_view、std::regex，以及自定义 MatchCondition
// 缓冲区还支持 MutableBufferSequence 与 DynamicBuffer_v1/v2
```

**参数**
- `s`　`SyncReadStream` 流对象（`sock_`）。
- `b`　`basic_streambuf`（示例为 `asio::streambuf`），读到的数据追加到它的写端；另有 `MutableBufferSequence` 与 `dynamic_buffer` 重载。
- `delim`　分隔条件：`char`（`'\n'`）、`std::string_view`（`"\r\n"`）、`std::regex`，或自定义 `MatchCondition`（对缓冲区迭代器返回"是否命中 + 命中位置"）。
- `ec`　错误码输出参数；分隔符出现前对端就关闭时给 `eof`。

**返回**　到分隔符结束（**含分隔符**）的字节数。

**使用方法**

```cpp
// 场景：文本行协议，一行一条命令
void Session::readCommandLine()
{
    asio::error_code ec;
    asio::streambuf sb;
    const std::size_t n = asio::read_until(sock_, sb, '\n', ec);
    if (ec && ec != asio::error::eof) { onError(ec); return; }

    std::istream is(&sb);        // 用标准流接口取数据，streambuf 的读指针会随之前进
    std::string line;
    std::getline(is, line);      // 取走一行（不含 '\n'），剩余数据留在 sb 里
    handleLine(line);            // 不要再调用 sb.consume(n)，否则会多吃 n 字节
}
```

若不想引入 `std::istream`，就直接在 `sb.data()` 上解析，处理完再手动释放：

```cpp
void Session::readCommandLineRaw()
{
    asio::error_code ec;
    asio::streambuf sb;
    const std::size_t n = asio::read_until(sock_, sb, '\n', ec);
    if (ec && ec != asio::error::eof) { onError(ec); return; }

    std::string line(asio::buffers_begin(sb.data()),
        asio::buffers_begin(sb.data()) + n);
    sb.consume(n);               // 只有这条路径需要手动 consume
    handleLine(line);
}
```

**注意**　两种取数据的路径**只能选一个**：`std::istream` 会自己推进读指针（`basic_streambuf` 的 `size()` 就是 `pptr() - gptr()`），此时再 `consume(n)` 会额外丢掉 n 字节 `[实测]`——本机在 streambuf 里放 `a\nb\nc\n`（6 字节），`getline` 后 `size()` 是 4，再 `consume(2)` 只剩 2，`b\n` 被白吃掉。另一组本机验证（对端一次发 `a;b;c;` 共 6 字节）`[实测]`：`read_until(sock, sb, ';')` 返回 2（即 `a` 加 `;`），`sb.size()` 是 6——**一次系统调用会把 6 字节全读进来**，走裸内存路径 `consume(2)` 之后剩 4 字节 `b;c;`。"多读的部分归调用方管理"是这里最容易漏的一步。

### 8. async_read_until

**职责**　`read_until` 的异步版。

**原型**

```cpp
template <typename AsyncReadStream, typename Allocator, typename ReadToken>
auto async_read_until(AsyncReadStream& s, basic_streambuf<Allocator>& b,
    char delim, ReadToken&& token);
// 同样支持 string_view / regex / 自定义 MatchCondition 与动态缓冲
```

**参数**
- `s`　`AsyncReadStream` 流对象（`sock_`）。
- `b`　`basic_streambuf`（成员 `buf_`；也可 `dynamic_buffer`）；操作期间不要对它 `prepare` 或提前 `consume`。
- `delim`　分隔条件，取值同 `read_until`（`char` / `string_view` / `regex` / `MatchCondition`）。
- `token`　完成令牌，lambda 签名 `void(const asio::error_code& ec, std::size_t n)`：`ec` 错误码；`n` 是 `b` 读区里到分隔符为止（**含分隔符**）的字节数，与同步版返回值一致 `[源码]`，`b` 中可能还留着同一次读进来的多余数据。

**使用方法**

```cpp
// 场景：命令行终端，收到整行再解析
void Shell::readLine()
{
    auto self = shared_from_this();
    asio::async_read_until(sock_, buf_, '\n',
        [this, self](const asio::error_code& ec, std::size_t n)
        {
            if (ec) { close(); return; }
            std::istream is(&buf_);
            std::string line;
            std::getline(is, line);       // 取走一行，buf_ 的读指针自动前进
            dispatch(line);
            readLine();                    // 继续下一行
        });
}
```

**注意**　用 `std::istream` 读时**不要**再补一次 `consume(n)`：streambuf 的 `size()` 是 `pptr() - gptr()`，`getline` 已经推进了 `gptr`，再 `consume` 会把后面 n 字节数据吃掉 `[实测]`（本机 `a\nb\nc\n` 场景下 `b\n` 就是这样丢的）。只有绕过 `istream`、直接在 `data()` 上解析的写法才需要手动 `consume`。

## 二、写

### 9. write_some

**职责**　单次写，只保证送出一部分。

**原型**

```cpp
template <typename ConstBufferSequence>
std::size_t write_some(const ConstBufferSequence& buffers, asio::error_code& ec);
```

**参数**
- `buffers`　可读缓冲区序列，示例用 `asio::buffer(bytes.data() + written, bytes.size() - written)` 按游标切片；只做视图，写出完成前 `bytes` 不能失效或改动。
- `ec`　错误码输出参数。

**返回**　实际写出的字节数，可能远小于请求量。

**使用方法**

```cpp
// 场景：自己控制循环，把整块数据推完
void Session::writeFrame(const Frame& frame)
{
    const std::vector<std::uint8_t> bytes = encodeFrame(frame);
    asio::error_code ec;
    std::size_t written = 0;
    while (written < bytes.size())
    {
        const std::size_t n = sock_.write_some(
            asio::buffer(bytes.data() + written, bytes.size() - written), ec);
        if (ec) { onError(ec); return; }
        written += n;                // 游标推进，绝不假设 n 等于剩余长度
    }
}
```

**注意**　`n == 0` 且无错误在实现上可能出现（内核缓冲瞬时满），要配合超时或退让，不要写成忙等死循环。

### 10. send

**职责**　`write_some` 的带标志版本。

**原型**

```cpp
template <typename ConstBufferSequence>
std::size_t send(const ConstBufferSequence& buffers);
template <typename ConstBufferSequence>
std::size_t send(const ConstBufferSequence& buffers, socket_base::message_flags flags);
template <typename ConstBufferSequence>
std::size_t send(const ConstBufferSequence& buffers,
    socket_base::message_flags flags, asio::error_code& ec);
```

**参数**
- `buffers`　可读缓冲区序列（`asio::buffer(payload, 5)`，第二个实参是**字节数**不是元素个数）。
- `flags`　`socket_base::message_flags` 位掩码：`message_do_not_route`（只走本地链路）、`message_out_of_band`（带外数据）、`message_end_of_record`（SCTP 类）；传 `0` 等价于 `write_some`。
- `ec`（三参重载）　错误码输出参数。

**使用方法**

```cpp
// 场景：需要显式指定"不走路由"，只在本地链路发
void Session::sendNoRoute()
{
    const char payload[] = "HELLO";
    asio::error_code ec;
    const std::size_t n = sock_.send(asio::buffer(payload, 5),
        tcp::socket::message_do_not_route, ec);
    if (ec) { onError(ec); return; }
    if (n != 5) { onPartialWrite(n); }   // 部分写出，交给循环处理
}
```

**注意**　TCP 上可用的标志很少（`message_do_not_route`、`message_out_of_band`），日常发送直接用 `asio::write` 更省事。

### 11. async_write_some

**职责**　单次写的异步版，回调里的 `n` 只是这一次写出去多少。

**原型**

```cpp
template <typename ConstBufferSequence, typename WriteToken>
auto async_write_some(const ConstBufferSequence& buffers, WriteToken&& token);
```

**参数**
- `buffers`　可读缓冲区序列，示例是从 `offset_` 起的 `out_` 切片；回调和后续重试完成前 `out_` 不能修改或扩容。
- `token`　完成令牌，lambda 签名 `void(const asio::error_code& ec, std::size_t n)`：`ec` 错误码；`n` 只是**这一次**写出去的字节数，要自己 `offset_ += n` 推进游标，没写完就再调一次。

**使用方法**

```cpp
// 场景：自己维护游标，异步地一段段推完
void Session::writeChunk()
{
    auto self = shared_from_this();
    sock_.async_write_some(asio::buffer(out_.data() + offset_, out_.size() - offset_),
        [this, self](const asio::error_code& ec, std::size_t n)
        {
            if (ec) { close(); return; }
            offset_ += n;
            if (offset_ < out_.size()) { writeChunk(); }   // 没写完继续
            else { offset_ = 0; onSent(); }
        });
}
```

**注意**　本机用 200,000 字节测时这一次回调就写满了全部（`n = 200000`）`[实测]`，但这只是本机回环、内核缓冲够大的结果，**不能当作保证**。跨网段必须按 `n` 推进游标。

### 12. async_send

**职责**　`async_write_some` 的带标志版本。

**原型**

```cpp
template <typename ConstBufferSequence, typename WriteToken>
auto async_send(const ConstBufferSequence& buffers, WriteToken&& token);
template <typename ConstBufferSequence, typename WriteToken>
auto async_send(const ConstBufferSequence& buffers,
    socket_base::message_flags flags, WriteToken&& token);
```

**参数**
- `buffers`　可读缓冲区序列（`asio::buffer(packet_)`），回调完成前保持有效。
- `flags`（三参重载）　`socket_base::message_flags` 位掩码，如 `message_do_not_route`。
- `token`　完成令牌，lambda 签名 `void(const asio::error_code& ec, std::size_t n)`：`ec` 错误码；`n` 为本次发出的字节数，数据报整包发出即等于报文长度。

**使用方法**

```cpp
// 场景：UDP 单包发送带"不路由"标志
void Heartbeat::sendPacket()
{
    auto self = shared_from_this();
    socket_.async_send(asio::buffer(packet_), udp::socket::message_do_not_route,
        [this, self](const asio::error_code& ec, std::size_t n)
        {
            if (ec) { onError(ec); return; }
            if (n != packet_.size()) { onPartialDatagram(n); }  // 数据报要么整包要么失败
        });
}
```

**注意**　数据报的 `send` / `send_to` 是"整包语义"：要么全部发出，要么返回错误，不存在"写了一半继续写"的情况；出现 `n < size` 说明报文被协议栈截断，属于错误而非正常部分写。

### 13. asio::write

**职责**　**写满**缓冲区，内部循环调用 `write_some`。

**原型**

```cpp
template <typename SyncWriteStream, typename ConstBufferSequence>
std::size_t write(SyncWriteStream& s, const ConstBufferSequence& buffers,
    asio::error_code& ec);
template <typename SyncWriteStream, typename ConstBufferSequence>
std::size_t write(SyncWriteStream& s, const ConstBufferSequence& buffers,
    CompletionCondition condition, asio::error_code& ec);
// 另有 basic_streambuf 与 DynamicBuffer_v2 重载
```

**参数**
- `s`　满足 `SyncWriteStream` 的流对象（已连接的 `sock_`）。
- `buffers`　可读缓冲区序列（`asio::buffer(frameBytes)`）或 `basic_streambuf`（示例二；该重载会把写出的字节从 `sb` 里 `consume` 掉）。
- `condition`（三参重载）　完成条件，默认 `asio::transfer_all()` 写满，也可 `asio::transfer_at_least(n)` / `asio::transfer_exactly(n)`。
- `ec`　错误码输出参数。

**使用方法**

```cpp
// 场景一：整帧一次写完
void Session::sendFrameOnce(const Frame& frame)
{
    const std::vector<std::uint8_t> frameBytes = encodeFrame(frame);
    asio::error_code ec;
    const std::size_t n = asio::write(sock_, asio::buffer(frameBytes), ec);
    if (ec) { onError(ec); return; }
    if (n != frameBytes.size()) { onPartialWrite(n); }
}

// 场景二：先拼进 streambuf 再一次发出（会被 consume，发完即空）
void Session::sendHeaderAndPayload(const Frame& frame)
{
    asio::streambuf sb;
    std::ostream os(&sb);
    os.write(reinterpret_cast<const char*>(frame.header.data()), frame.header.size());
    os.write(reinterpret_cast<const char*>(frame.payload.data()), frame.payload.size());

    asio::error_code ec;
    asio::write(sock_, sb, ec);      // 返回后 sb 已被消费
    if (ec) { onError(ec); }
}
```

**注意**　本机验证：`asio::write(sock, buffer(200000 字节))` 一次调用写完 200,000 字节，对端按长度读回全部内容 `[实测]`。`basic_streambuf` 重载会把写过的字节 `consume` 掉，写完后缓冲为空 `[源码]`——想复用同一块数据就别用这个重载。

### 14. async_write

**职责**　`asio::write` 的异步版，全部写完才回调一次。

**原型**

```cpp
template <typename AsyncWriteStream, typename ConstBufferSequence, typename WriteToken>
auto async_write(AsyncWriteStream& s, const ConstBufferSequence& buffers, WriteToken&& token);
```

**参数**
- `s`　满足 `AsyncWriteStream` 的流对象（`sock_`）。
- `buffers`　可读缓冲区序列（`asio::buffer(queue_.front())`）；回调执行前队首元素必须留在队列里，不能提前出队或改动内容。
- `token`　完成令牌，lambda 签名 `void(const asio::error_code& ec, std::size_t n)`：`ec` 错误码；`n` 是全部写完后累计的字节数（正常等于缓冲区总长），整次写完才回调一次。

**使用方法**

```cpp
// 场景：发送队列，保证帧不交错
void Session::enqueue(std::vector<std::uint8_t> bytes)
{
    const bool idle = queue_.empty();
    queue_.push_back(std::move(bytes));      // 帧边界由队列元素保证
    if (idle) { doWrite(); }                  // 只有队列空时才发起写
}

void Session::doWrite()
{
    auto self = shared_from_this();
    asio::async_write(sock_, asio::buffer(queue_.front()),
        [this, self](const asio::error_code& ec, std::size_t)
        {
            if (ec) { close(); return; }
            queue_.pop_front();
            if (!queue_.empty()) { doWrite(); }   // 串行推进
        });
}
```

**注意**　**这是本组最致命的坑**：`async_write` 内部会分多次 `async_write_some`，在它回调之前再发起第二个 `async_write`，两块数据的字节就会交错，对端收到的是乱码而不是两条完整帧。队首元素必须在回调里才出队。本机 200,000 字节实测 `n = 200000` `[实测]`。

## 三、指定位置读写

### 15. read_at

**职责**　从设备指定偏移读满，多次并发读写互不影响位置。

**前置**　设备必须建模 `SyncRandomAccessReadDevice`：`asio::random_access_file`、`asio::stream_file`、`windows::random_access_handle` 等。**套接字不满足该 concept**，`read_at(socket, ...)` 编译不过。

**原型**

```cpp
template <typename SyncRandomAccessReadDevice, typename MutableBufferSequence>
std::size_t read_at(SyncRandomAccessReadDevice& d, std::uint64_t offset,
    const MutableBufferSequence& buffers, asio::error_code& ec);
```

**参数**
- `d`　满足 `SyncRandomAccessReadDevice` 的设备：`asio::random_access_file`、`asio::stream_file`、`windows::random_access_handle` 等；socket 不满足。
- `offset`　`std::uint64_t`，从文件开头算起的字节偏移；每次调用自带，不依赖也不改变设备的顺序读写位置。
- `buffers`　可写缓冲区序列（`asio::buffer(samples)`），由内部循环读满。
- `ec`　错误码输出参数。

**使用方法**

```cpp
// 场景：按索引回读采集记录里的第 3 个样本块
void Player::readBlock(std::size_t index)
{
    asio::error_code ec;
    asio::random_access_file file(io_);
    file.open("record.bin", asio::random_access_file::read_only, ec);
    if (ec) { onError(ec); return; }

    const std::uint64_t offset = kFileHeaderSize + index * kBlockStride;
    std::vector<std::int16_t> samples(kSamplesPerBlock);
    const std::size_t n = asio::read_at(file, offset, asio::buffer(samples), ec);
    if (ec) { onError(ec); return; }
    if (n != samples.size() * sizeof(std::int16_t)) { onTruncatedRecord(n); }
    deliver(samples);
}
```

### 16. async_read_at

**职责**　`read_at` 的异步版，偏移随每次操作携带，因此可以安全地并发多个读。

**原型**

```cpp
template <typename AsyncRandomAccessReadDevice, typename MutableBufferSequence,
    typename ReadToken>
auto async_read_at(AsyncRandomAccessReadDevice& d, std::uint64_t offset,
    const MutableBufferSequence& buffers, ReadToken&& token);
```

**参数**
- `d`　满足 `AsyncRandomAccessReadDevice` 的设备（成员 `file_`）。
- `offset`　`std::uint64_t`，文件内起始字节偏移；偏移随每次操作携带，所以多个异步读可以并发。
- `buffers`　可写缓冲区序列（`asio::buffer(buf_)`），回调前不能 `resize`。
- `token`　完成令牌，lambda 签名 `void(const asio::error_code& ec, std::size_t n)`：`ec` 错误码；`n` 本次读到的累计字节数。

**使用方法**

```cpp
// 场景：回放界面按需预读下一个块，不阻塞 UI 线程
void Player::prefetchNext()
{
    auto self = shared_from_this();
    const std::uint64_t offset = kFileHeaderSize + nextBlock_ * kBlockStride;
    buf_.resize(kSamplesPerBlock);
    asio::async_read_at(file_, offset, asio::buffer(buf_),
        [this, self](const asio::error_code& ec, std::size_t n)
        {
            if (ec) { onError(ec); return; }
            nextBlock_++;
            deliver(buf_, n);
        });
}
```

### 17. write_at

**职责**　从指定偏移写满。

**原型**

```cpp
template <typename SyncRandomAccessWriteDevice, typename ConstBufferSequence>
std::size_t write_at(SyncRandomAccessWriteDevice& d, std::uint64_t offset,
    const ConstBufferSequence& buffers, asio::error_code& ec);
```

**参数**
- `d`　满足 `SyncRandomAccessWriteDevice` 的设备（`asio::random_access_file` 等）。
- `offset`　`std::uint64_t`，写入起始偏移（从文件开头算）；超过文件尾时中间区域成为空洞，读出为 0。
- `buffers`　可读缓冲区序列（`asio::buffer(placeholder)`、`asio::buffer(block_)`），由内部循环写满。
- `ec`　错误码输出参数。

**使用方法**

```cpp
// 场景一：新记录先写占位头，样本边采边追加
void Recorder::createRecord()
{
    asio::error_code ec;
    file_.open("record.bin", asio::random_access_file::read_write |
        asio::random_access_file::create |
        asio::random_access_file::truncate, ec);
    if (ec) { onError(ec); return; }

    std::array<std::uint8_t, 64> placeholder{};   // 头部字段待采集结束后回填
    asio::write_at(file_, 0, asio::buffer(placeholder), ec);
    if (ec) { onError(ec); }
}

// 场景二：把第 k 块样本写到固定偏移
void Recorder::writeBlock(std::size_t k)
{
    asio::error_code ec;
    const std::uint64_t offset = kFileHeaderSize + k * kBlockStride;
    asio::write_at(file_, offset, asio::buffer(block_), ec);
    if (ec) { onError(ec); }
}
```

**注意**　本机验证（`random_access_file`，在偏移 5 处写 `HELLO`）`[实测]`：`write_at(f, 5, buffer("HELLO", 5))` 返回 5；重新以只读打开后 `read_at(f, 5, ...)` 返回 5、内容 `HELLO`；偏移 0–4 保持文件空洞（读出为 0）。

### 18. async_write_at

**职责**　`write_at` 的异步版，偏移随每次操作携带，可并发多个写。

**原型**

```cpp
template <typename AsyncRandomAccessWriteDevice, typename ConstBufferSequence,
    typename WriteToken>
auto async_write_at(AsyncRandomAccessWriteDevice& d, std::uint64_t offset,
    const ConstBufferSequence& buffers, WriteToken&& token);
```

**参数**
- `d`　满足 `AsyncRandomAccessWriteDevice` 的设备（`file_`）。
- `offset`　`std::uint64_t`，写入起始偏移；随每次操作携带，可并发多个写。
- `buffers`　可读缓冲区序列（`asio::buffer(*holder)`）；内存必须活到回调，示例用 `holder` 这个 `shared_ptr` 保住它。
- `token`　完成令牌，lambda 签名 `void(const asio::error_code& ec, std::size_t n)`：`ec` 错误码；`n` 累计写出的字节数。

**使用方法**

```cpp
// 场景：采集线程攒够一块就异步落盘，写盘不阻塞收发
void Recorder::flushBlock(const std::vector<std::int16_t>& block)
{
    auto self = shared_from_this();
    const std::uint64_t offset = kFileHeaderSize + blockIndex_ * kBlockStride;
    auto holder = std::make_shared<std::vector<std::int16_t>>(block);  // 缓冲区活到回调

    asio::async_write_at(file_, offset, asio::buffer(*holder),
        [this, self, holder](const asio::error_code& ec, std::size_t)
        {
            if (ec) { markIncomplete(ec); return; }
            blockIndex_++;
        });
}
```

**注意**　`holder` 必须被处理器捕获，否则 `block` 的副本在函数返回时析构，写操作悬空。

## 四、数据报

### 19. receive_from

**职责**　收一个 UDP 报文，同时拿到对端地址。

**原型**

```cpp
template <typename MutableBufferSequence>
std::size_t receive_from(const MutableBufferSequence& buffers, endpoint_type& sender_endpoint);
template <typename MutableBufferSequence>
std::size_t receive_from(const MutableBufferSequence& buffers, endpoint_type& sender_endpoint,
    socket_base::message_flags flags, asio::error_code& ec);
```

**参数**
- `buffers`　可写缓冲区序列（`asio::buffer(buf)`），长度按最大报文准备，报文超长部分会被截断丢弃。
- `sender_endpoint`　`endpoint_type&` 输出参数，成功后回填发送方的 IP 与端口，用 `from.address()` / `from.port()` 取。
- `flags`（四参重载）　`socket_base::message_flags` 位掩码，传 `0` 即可。
- `ec`（四参重载）　错误码输出参数；`ec` 为空而 `n == 0` 表示收到的是空报文。

**使用方法**

```cpp
// 场景：设备状态广播的接收端，谁发来都收
void StatusListener::listenOn9100()
{
    asio::error_code ec;
    udp::socket s(io_, udp::endpoint(udp::v4(), 9100));

    std::array<char, 1500> buf{};     // 按最大报文准备，避免截断
    udp::endpoint from;
    const std::size_t n = s.receive_from(asio::buffer(buf), from, 0, ec);
    if (ec) { onError(ec); return; }
    if (n == 0) { onEmptyDatagram(from); return; }  // 0 字节是合法报文，不是断连
    handlePacket(buf.data(), n, from.address().to_string(), from.port());
}
```

**注意**　本机验证（同一 socket 自发自收）`[实测]`：`send_to` 返回 4，`receive_from` 返回 4，`sender_endpoint.port()` 是 9321。**`n == 0` 且 `ec` 为空表示收到空报文**，判断"有没有数据"要看 `ec` 而不是 `n` `[源码]`。

### 20. async_receive_from

**职责**　`receive_from` 的异步版，处理器的第二个参数是报文长度，对端地址通过引用参数回填。

**原型**

```cpp
template <typename MutableBufferSequence, typename ReadToken>
auto async_receive_from(const MutableBufferSequence& buffers, endpoint_type& sender_endpoint,
    ReadToken&& token);
```

**参数**
- `buffers`　可写缓冲区序列（`asio::buffer(buf_)`），回调前保持有效。
- `sender_endpoint`　`endpoint_type&` 输出参数（成员 `sender_`），回调触发时已被回填为对端地址；必须活到回调，不能传局部变量。
- `token`　完成令牌，lambda 签名 `void(const asio::error_code& ec, std::size_t n)`：`ec` 错误码；`n` 为收到的报文长度。（另有带 `flags` 的四参重载 `async_receive_from(buffers, sender_endpoint, flags, token)`，`flags` 含义同 `receive_from`。）

**使用方法**

```cpp
// 场景：持续接收广播，收完立刻挂下一次
void StatusListener::doReceive()
{
    auto self = shared_from_this();
    socket_.async_receive_from(asio::buffer(buf_), sender_,
        [this, self](const asio::error_code& ec, std::size_t n)
        {
            if (ec) { onError(ec); return; }  // 收包出错一般可重试，看业务
            handle(buf_.data(), n, sender_);  // sender_ 已被回填
            doReceive();
        });
}
```

### 21. send_to

**职责**　向指定端点发一个 UDP 报文，不需要 `connect`。

**原型**

```cpp
template <typename ConstBufferSequence>
std::size_t send_to(const ConstBufferSequence& buffers, const endpoint_type& destination);
template <typename ConstBufferSequence>
std::size_t send_to(const ConstBufferSequence& buffers, const endpoint_type& destination,
    socket_base::message_flags flags, asio::error_code& ec);
```

**参数**
- `buffers`　可读缓冲区序列（`asio::buffer("DISCOVER", 8)`，第二个实参是字节数），内容是一个完整报文。
- `destination`　`const endpoint_type&` 目标端点（IP + 端口），如广播地址 `255.255.255.255:9100`；不需要先 `connect`。
- `flags`（四参重载）　`socket_base::message_flags` 位掩码，传 `0` 即可。
- `ec`（四参重载）　错误码输出参数。

**使用方法**

```cpp
// 场景：给局域网广播地址发设备发现包
void Discovery::broadcastProbe()
{
    asio::error_code ec;
    udp::socket s(io_);
    s.open(udp::v4());
    s.set_option(asio::socket_base::broadcast(true));

    const auto target = udp::endpoint(asio::ip::make_address("255.255.255.255"), 9100);
    const std::size_t n = s.send_to(asio::buffer("DISCOVER", 8), target, 0, ec);
    if (ec) { onError(ec); return; }
    if (n != 8) { onShortDatagram(n); }  // 数据报不期望部分发送
}
```

### 22. async_send_to

**职责**　`send_to` 的异步版。

**原型**

```cpp
template <typename ConstBufferSequence, typename WriteToken>
auto async_send_to(const ConstBufferSequence& buffers, const endpoint_type& destination,
    WriteToken&& token);
template <typename ConstBufferSequence, typename WriteToken>
auto async_send_to(const ConstBufferSequence& buffers, const endpoint_type& destination,
    socket_base::message_flags flags, WriteToken&& token);
```

**参数**
- `buffers`　可读缓冲区序列（`asio::buffer(payload_)`），回调完成前保持有效。
- `destination`　`const endpoint_type&` 目标端点；异步版内部会把端点拷贝一份存进操作对象，传临时 `udp::endpoint` 也安全 `[源码]`。
- `flags`（四参重载）　`socket_base::message_flags` 位掩码，含义同 `send_to`。
- `token`　完成令牌，lambda 签名 `void(const asio::error_code& ec, std::size_t n)`：`ec` 错误码（如目标不可达时的 `network_unreachable`）；`n` 恒等于报文长度，正常不用判。

**使用方法**

```cpp
// 场景：定时心跳，发完再挂定时器
void Heartbeat::sendOnce()
{
    auto self = shared_from_this();
    const auto target = udp::endpoint(asio::ip::make_address("127.0.0.1"), 9101);
    socket_.async_send_to(asio::buffer(payload_), target,
        [this, self](const asio::error_code& ec, std::size_t)
        {
            if (ec) { onError(ec); return; }
            scheduleNext();          // 下个周期
        });
}
```

**注意**　`async_send_to` 的处理器参数是 `(ec, size_t)`，但 `size_t` 恒等于报文长度；真正需要关注的是 `ec`（例如目标不可达时的 `network_unreachable`）。

## 五、模板参数怎么写（看到 `template <typename X>` 该传什么）

前面 22 个原型里反复出现的 `template <typename MutableBufferSequence, typename ReadToken>` 这类写法，**不是要你填的两个类型，而是对实参的概念约束**（concept）。调用时尖括号里一个字都不用写，编译器从括号里的实参反推；你要做的只是"把实参写成符合这个名字的东西"。例如：

```cpp
sock_.async_read_some(asio::buffer(readBuf_), [this, self](const asio::error_code& ec, std::size_t n) { ... });
//                     └── 实参 1 推出 MutableBufferSequence = asio::mutable_buffer
//                                                   └── 实参 2 推出 ReadToken = 这个 lambda 的闭包类型
```

### 全表：原型里出现过的模板参数名

按类别分四张短表写，每行按"约束什么 / 能传什么 / 别传什么"看。

**缓冲区**

| 名字 | 约束的是什么 | 能传什么；**别**传什么 |
| --- | --- | --- |
| `MutableBufferSequence` | 可写缓冲区序列，读接口装数据用 | 传 `asio::buffer(可写对象)` 的结果，对象如 `std::array<char, N>`、`std::vector<std::uint8_t>`、`char buf[N]`，多块用 `std::array<asio::mutable_buffer, 2>`；**别**传裸数组/容器（漏了 `asio::buffer`），**别**对 `const` 数组或 `const std::string` 读 |
| `ConstBufferSequence` | 可读缓冲区序列，写接口的数据源 | 传 `asio::buffer(对象)`，对象可为 const 容器、`std::string`、字面量 `asio::buffer("HELLO", 5)`，多块用 `std::array<asio::const_buffer, 2>`；同样必须先包 `asio::buffer` |
| `DynamicBuffer_v1` / `DynamicBuffer_v2` | 能自动扩容的缓冲区对象 | 传 `asio::dynamic_buffer(vec)` 或 `asio::dynamic_buffer(str)` 返回的包装对象，`asio::streambuf` 走 v1；**别**直接传 `std::vector` / `std::string` 本身 |
| `Allocator` | `basic_streambuf` 内部用的内存分配器 | 不用管：`asio::streambuf` 就是 `asio::basic_streambuf<std::allocator<char>>`；真要换才写 `asio::basic_streambuf<MyAllocator> sb;` |

**完成条件、匹配条件与令牌**

| 名字 | 约束的是什么 | 能传什么；**别**传什么 |
| --- | --- | --- |
| `ReadToken` / `WriteToken` | 完成令牌：异步完成后怎么通知你 | 传 lambda、`std::bind`、函数对象、`asio::use_future`、`asio::use_awaitable`、`asio::detached`（见下一小节）；**别**把成员函数名直接塞进去，lambda 形参必须与 `(ec, n)` 对上 |
| `CompletionCondition` | 组合操作（`asio::read` / `async_read` 等）什么时候停 | 传 `asio::transfer_all()`（默认）、`asio::transfer_at_least(n)`、`asio::transfer_exactly(n)`，或自定义函数对象 `std::size_t(ec, done)`（返回 0 结束）；**别**直接传整数 `4` |
| `MatchCondition` | `read_until` 怎么判命中分隔符 | 通常不手写：`char`、`std::string_view`、`std::regex` 已够用；自定义时写仿函数 `std::pair<iterator, bool> operator()(begin, end)` |

**流与设备**

| 名字 | 约束的是什么 | 能传什么；**别**传什么 |
| --- | --- | --- |
| `SyncReadStream` / `SyncWriteStream` | 支持同步 `read_some` / `write_some` 的流 | 传已连接的 `asio::ip::tcp::socket`、`asio::ssl::stream<tcp::socket>`、`asio::local::stream_protocol::socket`、`asio::readable_pipe`、`asio::writable_pipe`、`windows::stream_handle`；**别**传 `udp::socket`（没有 `read_some`）和 `asio::streambuf`（那是缓冲区，不是流） |
| `AsyncReadStream` / `AsyncWriteStream` | 支持异步读写的流 | 同上 |
| `SyncRandomAccessReadDevice` / `SyncRandomAccessWriteDevice` | 支持按偏移读写的随机访问设备 | 传 `asio::random_access_file`、`asio::stream_file`、`windows::random_access_handle`；**别**传 socket，`read_at(sock_, ...)` 编译不过 |
| `AsyncRandomAccessReadDevice` / `AsyncRandomAccessWriteDevice` | 同上，异步版 | 同上 |

**地址**

| 名字 | 约束的是什么 | 能传什么；**别**传什么 |
| --- | --- | --- |
| `endpoint_type` | 数据报接口的对端地址类型 | UDP 套接字下就是 `asio::ip::udp::endpoint`，如 `udp::endpoint(asio::ip::make_address("127.0.0.1"), 9101)`；**别**传 `sockaddr_in` 或 `"ip:port"` 字符串 |

### MutableBufferSequence / ConstBufferSequence 怎么写

```cpp
// 1) 单块：容器或数组 → 用 asio::buffer(...) 包一层视图再传
std::array<std::uint8_t, 4096> readBuf_;
sock_.async_read_some(asio::buffer(readBuf_), token);        // 推导为 asio::mutable_buffer
std::vector<std::uint8_t> out_;
asio::async_write(sock_, asio::buffer(out_), token);          // 推导为 asio::mutable_buffer，可变视图也能当只读序列用
asio::async_write(sock_, asio::buffer("HELLO", 5), token);    // 字面量也能写，第二个实参是字节数

// 2) 只取容器的一段切片：buffer(指针, 字节数)
sock_.async_write_some(
    asio::buffer(out_.data() + offset_, out_.size() - offset_), token);

// 3) 多块（分散读 / 聚集写）：元素本身就是 buffer，数组外不再包 buffer
std::array<char, 4> head{};
std::array<char, 4> body{};
std::array<asio::mutable_buffer, 2> bufs = {asio::buffer(head), asio::buffer(body)};
sock_.read_some(bufs, ec);       // 一次调用最多填满两块，共 8 字节（本机实测返回 8）
```

要点：

- 编译器推出来的 `MutableBufferSequence` / `ConstBufferSequence` 是 `asio::mutable_buffer` / `asio::const_buffer`（或它们组成的数组），**不是**你的容器类型。`asio::buffer(x)` 只返回"指针 + 长度"的轻量视图，不拷贝数据，所以异步完成前 `x` 必须活着、不能 `resize`、不能是局部变量。
- 常见编译错误对照：`sock_.read_some(readBuf_, ec);` 少了 `asio::buffer` → 不满足概念；`sock_.read_some(asio::buffer(constBuf), ec);` 把只读内存拿去接数据 → `const_buffer` 不能当 `mutable_buffer`；`asio::buffer(vec.begin(), vec.size())` 传了迭代器 → 不是指针，改 `asio::buffer(vec)` 或 `asio::buffer(vec.data(), vec.size() * sizeof(vec[0]))`。

### ReadToken / WriteToken 怎么写

第二个实参写什么，`ReadToken` 就被推导成什么。同一次 `async_read_some` 的几种合法写法：

```cpp
// 写法 A：lambda（项目里统一用这种）
sock_.async_read_some(asio::buffer(readBuf_),
    [this, self](const asio::error_code& ec, std::size_t n)
    {
        if (ec) { close(); return; }
        parser_.feed(readBuf_.data(), n);
        doRead();
    });

// 写法 B：成员函数 + std::bind
// 成员函数签名必须是 void Session::onRead(const asio::error_code&, std::size_t)
sock_.async_read_some(asio::buffer(readBuf_),
    std::bind(&Session::onRead, this,
              asio::placeholders::error,
              asio::placeholders::bytes_transferred));

// 写法 C：use_future，在同步代码里拿结果
std::future<std::size_t> f =
    sock_.async_read_some(asio::buffer(readBuf_), asio::use_future);
const std::size_t n = f.get();   // 失败时抛 asio::system_error
```

| 你在实参里写 | 处理器怎么被调用 / 结果去哪 | 适用场景 |
| --- | --- | --- |
| lambda | 直接调用，两个形参就是 `(ec, n)`；形参可以写 `const asio::error_code&` 或按值 `asio::error_code`，但个数和顺序不能改 | 默认选择；捕获 `[this, self]` 或 `[this, self, buf]` 保活对象和缓冲区 |
| `std::bind(&Session::onRead, this, asio::placeholders::error, asio::placeholders::bytes_transferred)` | 调到成员函数或自由函数 `void f(const asio::error_code&, std::size_t)` | 处理函数已经写成普通成员函数时 |
| 函数对象 / 函数指针 | 同签名调用 | 无状态回调 |
| `asio::detached` | 不回调，错误静默丢弃 | 发完不管（如 UDP 心跳广播） |
| `asio::use_future` | 返回 `std::future<std::size_t>`，`get()` 得到 `n`，出错抛 `asio::system_error` | 想同步等待结果；`get()` 会阻塞，注意 `io_context` 要在别的线程跑 |
| `asio::use_awaitable` | 在 `asio::awaitable<T>` 协程里 `std::size_t n = co_await sock_.async_read_some(asio::buffer(readBuf_), asio::use_awaitable);`，出错抛 `asio::system_error` | C++20 协程；要拿 `error_code` 不抛异常则写 `co_await sock_.async_read_some(asio::buffer(readBuf_), asio::as_tuple(asio::use_awaitable))` |

要点：

- **处理器签名固定为 `void(const asio::error_code&, std::size_t)`**（第 5 节的"处理器"一行就是这个）。lambda 写成 `(std::size_t n)` 少一个参数、或把两个参数顺序调换，都会在模板实例化时报一长串错误，先看签名对不对。
- `ReadToken&& token` 是转发引用：lambda / `std::bind` 对象会被移动或拷贝进内部操作对象，生命周期由 Asio 管到回调执行完；但 **lambda 捕获的东西不归 Asio 管**，捕获的 `this`、缓冲区指针得自己保证活到回调。
- `asio::detached`、`asio::use_future`、`asio::use_awaitable` 都在 `asio.hpp` 里，名字写在 `asio::` 下；不需要额外头文件。
- 一句话记法：**尖括号里的名字不用写，看圆括号里的实参**——缓冲区一律套 `asio::buffer(...)`，异步的最后一个实参一律是一个签名为 `(ec, n)` 的 lambda（或用表里其他 token 替代）。

## 缓冲区、完成条件与阻塞模式

### 缓冲区的三种形态

| 形态 | 类型 | 谁管内存 | 适合 |
| --- | --- | --- | --- |
| 缓冲区序列 | `asio::mutable_buffer` / `const_buffer` 或其数组 | 调用方，`asio::buffer(x)` 只做视图 | 定长数据：帧头、样本块 |
| `basic_streambuf` | `asio::streambuf` | streambuf 自己，自动扩容 | 变长数据、按分隔符读、组装待发 |
| 动态缓冲 v2 | `asio::dynamic_buffer(vector/string)` | 被包装的容器 | 想直接用 `std::vector<std::uint8_t>` |

`streambuf` 的两套接口构成完整生命周期 `[源码]`：

- **裸内存路径**：`prepare(n)` 拿可写区域 → 交给读操作 → `commit(n)` 把实际读到的 `n` 字节变成"已读数据" → 处理完 `consume(n)` 释放。手工写 `async_read_some(sock, sb.prepare(1024))` 时，`commit` 必须按处理器里的实际字节数做，否则 streambuf 里会出现未初始化垃圾。
- **标准流路径**：`std::istream is(&sb);` 之后 `getline` / `>>` 直接取数据，读指针自动前进，**不要再 `consume`**（`size()` 就是 `pptr() - gptr()`，重复释放会多吃数据）。

`data()` / `size()` 读当前内容；两者返回的对象在下次修改 streambuf 时失效，异步操作期间不能调 `prepare`。

### 完成条件

| 完成条件 | 含义 | 证据 |
| --- | --- | --- |
| `asio::transfer_all()` | 读满 / 写满（默认） | `[源码]` |
| `asio::transfer_at_least(n)` | 累计至少 n 字节就返回 | `[实测]` |
| `asio::transfer_exactly(n)` | 累计恰好 n 字节，可以小于缓冲区大小 | `[实测]` |
| 自定义条件 | `size_t(ec, bytes_transferred)`，返回 0 表示结束 | `[源码]` |

本机两组对照 `[实测]`：`transfer_at_least(4)` 在对端发 4 字节后停住 300 ms 的情况下返回 4、耗时 0 ms；`transfer_exactly(6)` 在对端先发 3 字节、120 ms 后再发 3 字节的情况下返回 6、内容 `AAABBB`。

### 阻塞与非阻塞

```cpp
// 场景：轮询式收数据，暂时没有就跳过，不阻塞线程
void Session::pollNonBlocking()
{
    asio::error_code ec;
    sock_.non_blocking(true);

    const std::size_t n = sock_.read_some(asio::buffer(readBuf_), ec);
    if (ec == asio::error::would_block) { /* 暂时没数据，稍后再试 */ }
    else if (ec) { onError(ec); }
    else { parser_.feed(readBuf_.data(), n); }

    sock_.non_blocking(false);
}
```

| 模式 | 设置方式 | 影响范围 | 用途 |
| --- | --- | --- | --- |
| `non_blocking(bool)` | 同步接口 | 只影响同步读写 | 轮询式收数据 |
| `native_non_blocking(bool)` | 底层句柄 | 同步 + 异步都受影响 | 与原生代码混用（禁止随手设） |

本机验证：非阻塞模式下无数据时 `read_some` 返回 0、`ec == asio::error::would_block` 为真 `[实测]`。错误文本是系统本地化消息，**不能拿 `message()` 做判断**。另有 `sock_.wait(tcp::socket::wait_read, ec)` 可阻塞到"可读就绪"，但不消费数据 `[源码]`。

## 错误码判定

| 错误 | 出现场景 | 处理 |
| --- | --- | --- |
| `asio::error::eof` | 对端正常关闭、`asio::read` 读 streambuf 读到结尾 | 关连接、正常收尾 `[实测]` |
| `asio::error::would_block` | 非阻塞模式下暂无数据 | 稍后重试 `[实测]` |
| `asio::error::try_again` | 同上，另一套错误码体系 | 同 `would_block` `[源码]` |
| `asio::error::operation_aborted` | `cancel()`、`cancel_after` 超时 | 按取消处理 `[实测]` |
| `asio::error::bad_descriptor` | 关闭后继续读写、挂起写期间 `close()` | 视为连接结束 `[实测]` |
| `asio::error::broken_pipe` | 写已断开的连接（Windows） | 视为连接结束 `[源码]` |
| `asio::error::message_size` | 数据报大于接收缓冲区，多余部分被丢弃 | 加大缓冲区 `[未实测]` |

判定规则只有一条：**任何 `ec` 都当连接结束处理**，不要靠枚举白名单判断。`close()` 带来的 1236、`bad_descriptor` 都不等于 `operation_aborted`，只有 `cancel()` 与 `cancel_after` 才稳定给出后者（详见[Asio 入门与案例](kb-Asio入门与案例.md)的关闭与取消一节）。

## 项目用途

帧协议的收发可以完全落在本文的接口上，不需要手写半包逻辑：

- **收**：`asio::async_read(sock, buffer(header28))` 读满帧头 → 校验 `magic`、版本、`payloadLength <= 64 KiB` → `asio::async_read(sock, buffer(payload), transfer_exactly(payloadLen))` 读满载荷 → CRC 校验 → 交付样本。
- **发**：`encodeFrame` 产出一条完整字节流 → 压入发送队列 → 队首用 `asio::async_write` 写满 → 回调里出队再发下一帧。
- **不用 `read_until`**：帧载荷里可能出现 `A5 5A`，按分隔符找边界会把载荷内容误判成帧头。正确做法是"读满头 → 读满载荷"，或自写带重同步的流式解析器（见[帧设计方案](../architecture/arch-帧设计方案.md)第 4 节）。
- **不用 streambuf / dynamic_buffer 读满**：它们的"满"等于 EOF，只适合"读到对端关闭"的场景。
- **命令包（5 字节）**：没有同步字和 CRC，只能按 5 字节对齐切分，读写循环要与帧解析放在同一条流里统一处理。
- **M2 记录文件**：用 `write_at` / `read_at` 按块号直接定位，不必 `seek` 再读。
- **M4 设备状态（Modbus TCP）**：`asio::async_write` 发请求 + `asio::async_read(sock, buffer(resp), transfer_exactly(n))` 收固定长度响应，超时用 `cancel_after`。

## 验证记录

2026-12-15 在本机用 MSVC 19.38（VS2022 17.8，x64）编译运行 `verify9_rw` 与 `verify10_streambuf` 两个程序，头文件取自工程 `SimECG-WS/third_party/asio/include`（Asio 1.38.2）；程序位于临时目录，未加入工程构建。

| 用例 | 结果 |
| --- | --- |
| `read_some`（5+5 分段） | 返回 5，耗时 0 ms |
| `asio::read`（同上，10 字节） | 返回 10，耗时 216 ms，内容 `AAAAABBBBB` |
| `transfer_at_least(4)` | 返回 4，耗时 0 ms |
| `transfer_exactly(6)`（3+3） | 返回 6，内容 `AAABBB` |
| `asio::read` 的 streambuf 重载 | 返回 7，`ec` 为 `End of file`，耗时 109 ms |
| `read_until(';')` | 返回 2，`sb.size()` 为 6，`consume(2)` 后为 4 |
| `asio::async_read` 的 streambuf 重载 | 回调 `n = 7`，`ec` 为 `End of file` |
| `async_read_some` | 回调 `n = 5`，耗时 0 ms |
| `async_write` / `async_write_some`（200,000 字节） | 均为 `n = 200000`，对端收到 200,000 |
| `receive(..., message_peek)` | 返回 5；随后普通 `receive` 仍返回 5 |
| 非阻塞 `read_some` | 返回 0，`ec == would_block` |
| `send_to` / `receive_from` | 各返回 4，回填端口 9321 |
| 多缓冲区 `read_some` | 返回 8（4+4），首缓冲为 `0123` |
| `write_at` / `read_at`（偏移 5） | 各返回 5，内容 `HELLO` |
| `verify10_streambuf`：streambuf 里放 `a\nb\nc\n` | 填充后 `size()` 为 6；`getline` 后为 4；再 `consume(2)` 只剩 2，`b\n` 丢失 |

编译命令：

```bash
# MSVC（VS2022 17.8，x64）
cl /nologo /EHsc /std:c++17 /utf-8 /D ASIO_STANDALONE /D WIN32_LEAN_AND_MEAN /D NOMINMAX \
   /D _WIN32_WINNT=0x0601 /I <工程>/third_party/asio/include verify9_rw.cpp \
   /link ws2_32.lib mswsock.lib
```

**未验证项**

- `async_receive`、`async_send`、`async_read_at`、`async_write_at`、`async_receive_from`、`async_send_to` 的运行时行为（签名与语义取自头文件，标 `[源码]`）。
- `message_size` 截断行为、0 字节 UDP 报文。
- `native_non_blocking` 对异步操作的实际影响。
- MinGW 下的复测；跨网段场景中 `write_some` 部分写出的真实比例。

## 已知限制与坑

- **`asio::read` / `asio::write` 不适用于 UDP**：数据报 socket 没有 `read_some` / `write_some`，不满足流概念，只能用 `receive_from` / `send_to` 一族。
- **只有成员没有自由函数**：`async_read_some`、`async_write_some`、`async_receive`、`async_send`、`receive`、`send`。写成 `asio::async_read_some` 编译报 `C2039` `[实测]`。
- **只有自由函数没有成员**：`asio::read`、`asio::write`、`asio::async_read`、`asio::async_write`、`read_until`、`read_at`、`write_at` 及其异步版。
- **`asio::buffer(x, n)` 的 n 必须是字节数**，不是元素个数；对 `std::vector<std::int16_t>` 要用 `asio::buffer(v)` 或 `asio::buffer(v.data(), v.size() * sizeof(std::int16_t))`。
- 本文所有示例假定 `sock` 已连接、`io` 已在运行；示例只出现在文档里，没有加入工程构建。实际接入见[Asio 入门与案例](kb-Asio入门与案例.md)的案例 4 与案例 5。

# 知识点　网络流式解帧与状态机设计

- **关键词**　TCP 字节流、粘包、半包、流式解帧、固定头、变长体、状态机、定长读、asio::async_read、滑动重同步、零长度读、背压、缓冲区上限、CRC 坏帧
- **关联功能**　[TCP 波形帧设计](../architecture/arch-帧设计方案.md)（帧格式与流式解析约束）、[Asio 读写函数族](kb-Asio读写函数族.md)（`async_read` 语义与缓冲区生命周期）、[Asio 入门与案例](kb-Asio入门与案例.md)（案例 4：先读定长帧头再按长度读载荷）、[device-sim Session 实现](../../apps/device-sim/src/session.cpp)

## 问题场景

TCP 只向应用交付有序字节流，不保留写入边界：发送端一次写入的数据，接收端可能分多次读到；发送端分多次写入的数据，接收端也可能一次读到多帧。因此接收端必须先确定帧边界，再从任意切分的字节块里恢复完整报文。

SimECG-WS 的 `device-sim` 早期使用一个 4096 B 固定数组配合 `async_read_some` 累积数据，再由 `doConvertToPacket()` 查找同步字、等待整包并 `memmove` 压缩。这个写法在遇到协议允许的大包（整包最大 65545 B）时会暴露出两类问题：

1. 半包等待期间 `readBufSize_` 涨满 4096 B，下一次传给 `async_read_some` 的缓冲区长度为 0；零长度读会立即以成功状态返回 0 字节，回调再次续挂，形成 100% CPU 的死循环。
2. 即使没有死循环，固定缓冲区也装不下合法大包，半包永远等不齐。

此外，头部校验失败时是直接断开连接还是在字节流中丢弃字节重新寻找同步字，也需要明确策略。当前 `Session` 已改为“先精确读取固定头，再按长度精确读取变长体”的状态机，并在头部非法时做有界滑动重同步。

## 原理与结论

### 1. 两种常见的流式解帧结构

| 维度 | 固定读块 + 环形缓冲 | 状态机精确读取：先读固定头，再读变长体 |
| --- | --- | --- |
| 核心做法 | `async_read_some` 每次读入 4–16 KB 到环形缓冲，解析循环在缓冲内按协议切帧 | 用 `asio::async_read` 精确读满固定头，校验并通过长度字段算出整包大小，再精确读满剩余字节 |
| 适用流量 | 高频小包、连续大数据流，一次读回调可解多帧 | 固定“头部 + 长度 + 载荷 + 校验”的协议，包率低到中等 |
| 优点 | 系统调用和异步调度少；天然处理粘连与分段；容易在缓冲内扫描同步字重同步 | 状态少、边界清晰；无需环形指针和跨块拼帧；按实际帧长分配内存 |
| 代价 | 读写索引、回绕、跨块、扩容策略复杂，调试成本高 | 每帧至少两次异步调度，极高包率时有额外开销 |
| 内存 | 固定块 + 环形容量，大帧另行处理 | 固定头缓冲 + 当前帧大小，`vector` 容量可跨帧复用 |
| 典型采用方 | muduo、libevent、Netty 的 `LengthFieldBasedFrameDecoder` 累积缓冲思路 | Asio 官方推荐的长度前缀协议写法 |

两者不是替代关系。工业上常见的折中是：传输层用固定读块加环形缓冲，协议层用“先解析头部、再等载荷”的状态机消费缓冲。对当前 SimECG-WS 的 `device-sim`，上行主要是短命令且协议固定为 6 B 头 + 2 B 长度 + 载荷 + 4 B CRC，直接采用状态机精确读取更简单。

### 2. 状态机精确读取的三个阶段

1. **读固定头**：用 `asio::async_read` 精确读满 `kHeaderSize`（当前 6 B）。半包由 Asio 内部循环补齐，调用方缓冲区大小固定且非零。
2. **校验头并确定整包长度**：按代价从低到高校验同步字、报文类型、协议版本、载荷长度，并检查总长不超过协议上限；全部通过后才按 `totalLen` 准备缓冲。
3. **读变长体并解帧**：`frame_.resize(totalLen)`，把已读的 6 B 头拷贝到整包缓冲头部，再用 `asio::async_read` 读取 `totalLen - kHeaderSize` 字节；读满后解码，成功则交付业务分发，最后回到第 1 步读下一帧。

以当前协议为例，最小整包 `kMinPacketSize = 10 B`，扣除 6 B 头后至少还剩 4 B，因此第二阶段请求的字节数永远大于 0，不会出现零长度读。每次只挂起一个读操作，回调捕获 `shared_ptr` 的 `self` 保证会话对象存活，`frame_` 作为成员变量复用容量，不会每帧重新分配。

### 3. 选型判断

**优先选状态机精确读取**：

- 协议是固定的“头部 + 长度字段 + 载荷 + 校验”，且流边界可靠；
- 链路可信，字段或长度异常可以直接断开重连；
- 单连接包率不高，或帧长通常较小、偶有大帧；
- 希望代码简单、内存上限清晰、方便接背压（业务忙时不发起下一次异步读）。

**优先选固定读块 + 环形缓冲**：

- 持续高吞吐数据流，每秒大量小帧，需要一次读取处理多帧以降低调度开销；
- 需要容忍脏数据并在字节流中扫描同步字重新对齐；
- 同一连接混跑多种协议或大量无长度前缀的消息。

### 4. 头部校验失败：断开还是滑动重同步

直接断开实现最简单，也能最快暴露对端协议错误；但在偶发脏字节、重连残留或串流场景下显得不友好。当前实现采用**有界滑动重同步**：

- **读操作出错**（对端关闭、RST、超时等）没有可恢复的字节流，直接关闭连接。
- **6 B 头部字段非法**时，在当前 6 B 窗口的 `header_[1..5]` 中寻找下一个可能的同步字首字节 `0xA5`：找到则把该位置及之后字节前移，只补读缺失的 `shift` 个字节；找不到则丢弃整个 6 B 窗口，重新读满 6 B。
- 累计丢弃字节数超过 `kMaxDiscardBytes`（当前默认 4096 B）仍无法对齐时，才关闭连接，避免遇到完全不对口的协议时无限消耗 CPU 和连接资源。
- 成功解析一帧后打印一次重同步恢复日志并清零丢弃计数；连续垃圾流不会逐字节刷屏。
- **头部合法、整包字节已收齐但 CRC/长度解码失败**时，流边界仍然对齐，只丢弃当前帧并继续读下一帧，不必断开连接。

### 5. 必须避免的坑与工业约束

- **零长度读活锁**：`async_read_some` / `async_read` 的缓冲区长度不能为 0，否则会立即完成并返回 0 字节，回调续挂后形成死循环。状态机固定头长度与非零剩余长度从根上避免；动态缓冲方案必须在发起读之前确认剩余容量大于 0，并兜底处理 `bytesTransferred == 0`。
- **先校验长度再分配**：不能直接信任线上长度字段；必须在分配或等待前校验总长上限，并在计算 `头 + 载荷 + 校验` 时防止溢出。除协议上限外，工业实现还会设置单连接和全局内存上限，防止大量半包造成 OOM。
- **pending 缓冲区不能失效**：异步读挂起期间，传给 Asio 的内存必须保持有效；`std::vector::resize` 等可能重新分配内存的操作只能在没有在途读时做。状态机在读完头、没有在途操作时按 `totalLen` 调整 `frame_`，调整完成后再发起第二次读。
- **同方向只有一个在途操作**：同一连接同一时刻只挂起一个读和一个写；写方向需要发送队列，避免两个 `async_write` 并发导致报文交错，并设置发送队列上限做背压。
- **统一关闭流程**：读错误、重同步超限、空闲超时都走同一收尾：取消在途操作、关闭 socket、通知连接表摘除会话（连接表用 `weak_ptr` 或显式 `erase`，否则对象和 fd 不会释放）。
- **业务背压**：解析出完整帧后如果上层队列积压，应暂缓发起下一次异步读，而不是继续无限读入。

### 6. 当前实现对应关系

- 协议字段与常量：[frame.h](../../libs/simecg-core/include/simecg/core/frame.h)（`kMagic`、`kHeaderSize = 6`、`kMinPacketSize = 10`、`kMaxPayloadSize = 65535`）。
- 单帧编解码：[frame.cpp](../../libs/simecg-core/src/frame.cpp) 的 `decodePacket()`。
- 状态机与重同步：[session.h](../../apps/device-sim/src/session.h)、[session.cpp](../../apps/device-sim/src/session.cpp) 的 `doReadHeader()`、`handleHeader()`、`parseHeader()`、`doReadBody()`、`resyncHeader()`。

## 可复用示例

以下为 [apps/device-sim/src/session.cpp](../../apps/device-sim/src/session.cpp) 当前状态机实现的核心片段，注释按源文件原样保留。

```cpp
// 第一阶段：精确读取 6 B 固定信封头，读到后交给 handleHeader 校验。
void Session::doReadHeader()
{
    // 1) 异步操作挂起期间持有自身引用，防止对象提前析构
    auto self = shared_from_this();

    // 2) 精确读满固定头：半包由 async_read 内部处理，缓冲区固定 6 B，不存在零长度读
    asio::async_read(socket_, asio::buffer(header_.data(), header_.size()),
        [this, self](const asio::error_code& ec, std::size_t)
        {
            if (ec)
            {
                if (ec != asio::error::operation_aborted)
                {
                    std::cout << "会话[" << id_ << "] 读取报文头出错："
                              << ec.message() << std::endl;
                }
                self->closeSocket();
                return;
            }

            self->handleHeader();
        });
}

// 校验 6 B 头部：合法则按帧长读取包体，非法则滑动窗口尝试重新同步。
void Session::handleHeader()
{
    std::size_t totalLen = 0;
    if (!parseHeader(totalLen))
    {
        resyncHeader();
        return;
    }

    // 此前若丢弃过垃圾字节，这里说明已重新对齐，清零计数便于下一次容错
    if (discardedBytes_ > 0)
    {
        std::cout << "会话[" << id_ << "] 重同步成功，丢弃 "
                  << discardedBytes_ << " 字节" << std::endl;
        discardedBytes_ = 0;
    }

    // 按实际帧长准备整包缓冲：先拷入已读的 6 B 头，再读剩余字节
    frame_.resize(totalLen);
    std::memcpy(frame_.data(), header_.data(), simecg::core::kHeaderSize);
    doReadBody(totalLen);
}

// 校验当前 header_ 字段：同步字、类型、版本、长度全部合法才返回 true。
bool Session::parseHeader(std::size_t& totalLen) const
{
    // 1) 依次校验最便宜的字段：同步字、报文类型、协议版本
    if (header_[0] != simecg::core::kMagic[0] ||
        header_[1] != simecg::core::kMagic[1])
    {
        return false;
    }

    const auto type = static_cast<simecg::core::MessageType>(header_[2]);
    if (!simecg::core::isValidMessageType(type))
    {
        return false;
    }

    if (header_[3] != simecg::core::kProtocolVersion)
    {
        return false;
    }

    // 2) 读取载荷长度并校验整包长度不超过协议上限
    std::size_t offset = 4;
    const auto payloadLen =
        simecg::core::readLittleEndian<std::uint16_t>(header_.data(), offset);
    totalLen = simecg::core::kMinPacketSize + payloadLen;

    constexpr std::size_t kMaxPacketSize =
        simecg::core::kMinPacketSize + simecg::core::kMaxPayloadSize;
    return totalLen <= kMaxPacketSize;
}

// 第二阶段：精确读取当前帧剩余字节（载荷 + CRC），解码后回到读头状态。
void Session::doReadBody(std::size_t totalLen)
{
    auto self = shared_from_this();

    // totalLen 至少为 kMinPacketSize（10 B），扣除 6 B 头后仍至少 4 B，不会出现零长度读
    asio::async_read(socket_,
        asio::buffer(frame_.data() + simecg::core::kHeaderSize,
                     totalLen - simecg::core::kHeaderSize),
        [this, self](const asio::error_code& ec, std::size_t)
        {
            if (ec)
            {
                if (ec != asio::error::operation_aborted)
                {
                    std::cout << "会话[" << id_ << "] 读取报文体出错："
                              << ec.message() << std::endl;
                }
                self->closeSocket();
                return;
            }

            const auto packet = simecg::core::decodePacket(self->frame_);
            if (!packet)
            {
                // 头部合法且整包字节已收齐，CRC/长度校验失败视为损坏帧：
                // 丢弃本帧即可，字节流边界仍然对齐，继续读下一帧
                std::cout << "会话[" << id_ << "] 报文校验失败，已丢弃" << std::endl;
            }
            else
            {
                // TODO: 按 packet->type 分发到对应的命令/波形处理；当前仅完成解帧
            }

            self->doReadHeader();
        });
}
```

重同步片段见源文件 `resyncHeader()`：在 6 B 窗口内找下一个 `0xA5` 后前移并补读，累计丢弃超过 `kMaxDiscardBytes` 才关闭连接。

**验证范围**：2026-12-17 在 MSVC 19.38 + Ninja 下执行 `cmake --build` 编译链接通过；尚未用人为构造的半包、粘包、脏字节和坏 CRC 样例做运行时实测。

## 待决定

- 连续丢弃上限当前默认 `kMaxDiscardBytes = 4096` 字节，按现场最坏脏数据长度和日志策略再校准。
- 同步字合法但报文类型或版本非法时，当前默认同样走滑动重同步；若希望更快暴露对端协议错误，可改成直接断开并在规范中统一。
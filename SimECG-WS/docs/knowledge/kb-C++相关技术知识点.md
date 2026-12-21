# 知识点　C++ 相关技术知识点

- **关键词**　map::emplace、try_emplace、insert、std::move、可变参数模板、转发引用、完美转发、移动语义、原地构造、不可拷贝类型、右值引用、移动构造、复制消除、moved-from、asio::ip::tcp::socket、async_write、发送队列、std::deque、std::queue、容器适配器、std::optional、std::nullopt、has_value、value_or、函数对象、可调用对象、函数指针、仿函数、operator()、lambda、捕获列表、std::function、std::bad_function_call、std::bind、std::move_only_function、SBO、模板回调、Callback
- **关联代码**　[sim_server.h:23](../../apps/device-sim/src/sim_server.h)、[sim_server.cpp:45](../../apps/device-sim/src/sim_server.cpp)

2026-12-13，SimECG-WS 的模拟服务端在把新连接加入客户端表时，几种写法分别报错。容器定义为：

```cpp
std::map<std::string, asio::ip::tcp::socket> clients;
```

位置见 [sim_server.h:23](../../apps/device-sim/src/sim_server.h)，当前代码用 `clients.emplace(ip, std::move(socket))`（[sim_server.cpp:45](../../apps/device-sim/src/sim_server.cpp)）。`emplace({ip, std::move(socket)})` 与 `emplace(ip, socket)` 报错的原因不同：前者涉及模板参数推导，后者涉及 socket 的移动语义。

本文档共记录九个问题：问题 1–5 围绕 `map::emplace` 的写法与移动语义，问题 6 讨论写队列为什么选 `std::deque` 而不是 `std::queue`，问题 7 讨论按值传参后用 `std::move` 入队时的移动与复制发生位置，问题 8 整理 `std::optional` 的返回值/取值用法以及作为函数参数传递的几种写法，问题 9 整理函数对象（可调用对象）的种类与 `using Callback = std::function<void()>;` 这种回调别名的用法。原先的“Asio 中 socket 与 Session 的关系”和“`async_read_some` 的两个模板参数”两节已移至 [Asio 相关技术知识点](kb-Asio相关技术知识点.md) 第 4、5 节。

## 1. `emplace({ip, std::move(socket)})`：花括号列表无法推导模板参数

**关键词**　emplace、花括号初始化列表、模板参数推导、转发引用、可变参数模板、std::make_pair

`emplace` 的声明是：

```cpp
template<class... Args>
std::pair<iterator, bool> emplace(Args&&... args);
```

`Args&&...` 是转发引用参数包，通过完美转发把参数交给容器元素的构造函数。对这里的 map，元素类型是 `std::pair<const std::string, asio::ip::tcp::socket>`。

问题在于花括号初始化列表（braced-init-list）本身没有类型，`emplace` 需要根据实参推导 `Args`，无从下手：

```cpp
template<typename T> void func(T&&) {}
func(10);       // 正确，能够推导 T
func({1, 2});   // 错误，无法推导 T
```

显式指定对象类型就可以编译：

```cpp
clients.emplace(std::make_pair(ip, std::move(socket)));
```

因为 `std::make_pair()` 返回明确类型的 `std::pair` 对象。但没有必要额外构造 pair，直接传两个参数即可。

## 2. `emplace(ip, socket)`：左值触发已删除的拷贝构造

**关键词**　emplace、左值、右值、std::move、移动构造、已删除的拷贝构造、asio::ip::tcp::socket

这次模板参数能正常推导，但在构造 map 元素时失败。`socket` 是有名字的变量，属于左值；完美转发保留它的左值属性，最终尝试调用 socket 的拷贝构造函数。

`asio::ip::tcp::socket` 不可拷贝、可以移动，可简化理解为：

```cpp
class Socket {
public:
    Socket(const Socket&) = delete;            // 禁止拷贝构造
    Socket& operator=(const Socket&) = delete; // 禁止拷贝赋值
    Socket(Socket&& other);                    // 允许移动构造
    Socket& operator=(Socket&& other);         // 允许移动赋值
};
```

因此 `emplace(ip, socket)` 会报"调用已删除的拷贝构造函数"。改为 `clients.emplace(ip, std::move(socket))` 后匹配移动构造，即可通过。

注意 `std::move()` 本身不移动任何资源，它只是一次类型转换（转成右值），使对象能够匹配移动构造函数；真正的资源转移发生在移动构造函数里。

## 3. 为什么 `insert({ip, std::move(socket)})` 可以

**关键词**　insert、value_type、重载、花括号初始化列表、emplace 对比

`insert` 存在接收明确元素类型的重载：

```cpp
std::pair<iterator, bool> insert(value_type&& value);
```

`value_type` 就是 `std::pair<const std::string, asio::ip::tcp::socket>`。编译器已经知道参数需要什么类型，花括号可以就地构造出对应的 pair；而 `emplace` 接收可变模板参数，必须自己推导类型。这是两者对花括号列表表现不同的根本原因。

## 4. `emplace` 不等于禁止拷贝和移动

**关键词**　emplace、原地构造、拷贝构造、移动构造、临时对象

常见误解是"`emplace` 能避免所有拷贝和移动"。它只保证**原地构造**：当参数是构造参数时，可以在容器内部直接构造，无需先造临时对象再移动进去：

```cpp
std::map<int, std::string> data;
data.emplace(1, "hello");   // 直接在容器内部构造 string
```

但当对象已经存在时，依然可能需要拷贝或移动：

```cpp
std::string str = "hello";
data.emplace(2, str);             // 拷贝构造
data.emplace(3, std::move(str));  // 移动构造
```

`emplace` 的核心作用是原地构造，而不是禁止拷贝和移动。

## 5. C++17 推荐 `try_emplace`

**关键词**　try_emplace、emplace、key 重复、C++17、资源消耗

`emplace` 在 key 重复时，仍可能先构造临时元素并消耗 socket 的资源。`try_emplace` 保证 key 已存在时不构造、也不移动传入的 socket，因此本项目推荐：

```cpp
clients.try_emplace(ip, std::move(socket));
```

## 6. 写队列为什么选 `std::deque` 而不是 `std::queue`

**关键词**　std::deque、std::queue、容器适配器、写队列、pop_front、clear、引用失效

**问题场景**

2026-12-20，在给 `Session` 设计每会话写队列（见 [Asio 相关技术知识点](kb-Asio相关技术知识点.md) 第 2 节）时，队列类型写成 `std::deque<std::vector<std::uint8_t>>`，需要解释为什么不写成 `std::queue`，以及为什么不选 `vector` 或 `list`。

**原理与结论**

两者不是互斥关系：`std::queue` 是容器适配器，声明等价于 `std::queue<T, std::deque<T>>`，默认底层就是 `std::deque`，功能上完全能实现同样的写队列。直接用 `std::deque` 的原因：

1. **能力相同，去掉一层包装**：`queue.push` 就是 `push_back`，`front`/`pop` 就是 `deque` 的两端操作，操作顺序在代码里一目了然。
2. **`std::queue` 接口受限**：只暴露 `front`、`back`、`push`、`pop`、`empty`、`size`，没有迭代器，也没有 `clear()`；出错清空队列只能循环 `pop()`，调试想查看队列里排了哪些包也不方便，`deque` 可以直接 `clear()` 和遍历。
3. **操作名与语义一致**：尾部追加 `push_back`、取队首 `front`、写完才 `pop_front`，一眼能看出哪一端是发送端。

选 `deque` 而不是其他顺序容器：

| 容器 | 问题 |
| --- | --- |
| `std::vector` | 没有 `pop_front`；头部删除要 `erase(begin())`，O(n) 且可能搬走正被 `async_write` 引用的 `front()` 元素 |
| `std::list` | 每个元素独立分配节点，内存与缓存局部性不如 `deque` |
| `std::deque` | `push_back`、`pop_front` 都是 O(1)，两端增删不移动其余元素，`front()` 的引用在 `async_write` 期间保持有效 |

**可复用示例**

```cpp
std::deque<std::vector<std::uint8_t>> queue_;   // 写队列：尾部入队，队首发送，写完才出队
queue_.push_back(std::move(bytes));             // 入队
asio::buffer(queue_.front());                   // 只引用队首，不提前出队
queue_.pop_front();                             // 必须在 async_write 的完成回调里执行
queue_.clear();                                 // 出错关闭连接时一次清空，std::queue 没有此接口
```

**适用条件与限制**

- 结论基于标准库对 `deque` 与容器适配器的定义（C++11 起一致），与编译器实现无关；`std::queue` 在只需 `push/front/pop` 且不需要清空和遍历的场景下同样正确，选择 `deque` 主要是接口和可读性考虑。
- `std::deque` 两端增删不使其余元素的引用失效，但**中间插入/删除**会使引用失效；写队列只在头尾操作，不要在中途 `erase`。
- `front()` 的引用有效性只到元素被弹出为止，因此 `pop_front()` 必须放在 `async_write` 完成回调里。

## 7. 按值传参后用 `std::move` 入队：局部变量为什么能移动、复制发生在哪

**关键词**　std::move、按值传参、移动构造、moved-from、复制消除、prvalue、写队列

**问题场景**

2026-12-20，`Session::doWrite(std::vector<std::uint8_t> bytes)` 改成写队列实现：

```cpp
bool writeInProgress = !writeQueue_.empty();
writeQueue_.push_back(std::move(bytes));
if (!writeInProgress)
{
    flushWriteQueue();
}
```

疑问是：`bytes` 是函数形参（本质上就是局部变量），函数结束它就要析构，为什么 `push_back(std::move(bytes))` 没问题？这次调用是移动还是复制？

**原理与结论**

1. **`bytes` 确实是局部对象，但移动只转移资源所有权，不依赖对象本身继续存活。**
   `std::vector` 对象本身在栈上只存数据指针、大小、容量；真正存元素的是它管理的堆内存。`std::move(bytes)` 只是把左值 `bytes` 强转成右值引用（`static_cast<std::vector<uint8_t>&&>(bytes)`），本身不搬任何数据；真正的动作发生在 `deque::push_back(T&&)` 重载里：
   - 用 `std::vector` 的**移动构造函数**在队列尾部构造新元素，直接接管 `bytes` 管理的堆内存，O(1)；
   - `bytes` 变成 moved-from 状态，函数返回时它的析构函数不会释放已被接管的堆内存。
   因此数据的所有权已经安全转给 `writeQueue_`，局部变量销毁不会影响队列里的元素。

2. **`std::move` 之后源对象是"有效但未指定状态"（moved-from）。**
   标准只保证可以安全析构、可以重新赋值；本处实现（MSVC/GCC/Clang）都把它置为空壳，所以析构不释放内存。但不要依赖"移走后一定 `empty()`"去写逻辑，移走后也不应再读它的内容。

3. **是否发生复制，取决于调用 `doWrite` 时传的是左值还是右值，而不是函数体内的 `std::move`。**

   | 调用点写法 | 构造形参 `bytes` | 移入 `writeQueue_` | 总计 |
   | --- | --- | --- | --- |
   | `doWrite(buffer_)`（成员左值） | 复制构造（1 次深拷贝） | 移动 | 1 次复制 + 1 次移动 |
   | `doWrite(std::move(buffer_))`（成员右值） | 移动构造 | 移动 | 0 次复制 + 2 次 O(1) 移动 |
   | `doWrite(encodeCommandPacket(...))`（临时对象 / prvalue） | 直接构造形参（C++17 起强制复制消除） | 移动 | 0 次复制 + 1 次移动 |

   `std::move(buffer_)` 之后 `buffer_` 本身也被移空，如果还要继续复用该成员需要重新赋值；若不打算保留这个成员，直接传局部临时对象或右值最省。

**可复用示例**

```cpp
// 方案 A：保留 buffer_ 成员但发送后不再复用，用 std::move 避免复制
buffer_ = simecg::core::encodeCommandPacket(simecg::core::MessageType::Hello, command);
doWrite(std::move(buffer_));

// 方案 B：不需要成员变量，直接用原地构造的临时对象，全程零复制
simecg::core::CommandBody command;
command.requestId = nextRequestId();
doWrite(simecg::core::encodeCommandPacket(simecg::core::MessageType::Hello, command));

// doWrite 内部统一按值接收，再移动入队，字节在写完后由 flushWriteQueue 弹出释放
void Session::doWrite(std::vector<std::uint8_t> bytes)
{
    const bool writeInProgress = !writeQueue_.empty();
    writeQueue_.push_back(std::move(bytes));
    if (!writeInProgress)
    {
        flushWriteQueue();
    }
}
```

**适用条件与限制**

- 结论适用于可移动类型（如 `std::vector`、`std::string`、`std::shared_ptr`）的按值传参 + `std::move` 组合；对自定义类型需确认其移动构造确实转移资源而非退化为拷贝。
- 按值传参从右值构造形参时的零复制依赖 C++17 的复制消除（本项目 `CMAKE_CXX_STANDARD 17`）；C++17 之前标准不强制，是否省略由编译器决定。
- `std::move` 后对象仍会执行析构函数，只是 moved-from 状态析构不释放已转移的资源；moved-from 对象可以重新赋值再使用，但不应在未赋值前读取其值。

## 8. `std::optional`：表示“可能没有值”及作为函数参数传递

**关键词**　std::optional、std::nullopt、has_value、value、value_or、operator*、std::bad_optional_access、decodePacket、按值传参、const 引用传参、非 const 引用传参、可空指针

**问题场景**

2026-12-20，公共帧库 `decodePacket()` / `decodeCommandBody()` 的返回值是 `std::optional<Packet>` / `std::optional<CommandBody>`，`EcgClient::handleReadyRead()` 中先用 `if (!packet)` 判空再用 `*packet` 取值。需要整理：`std::optional` 的基本用法、空值访问的注意事项，以及把 `std::optional<Packet>` 当作函数参数时形参怎么写、调用处怎么传。

**原理与结论**

`std::optional<T>`（C++17，`#include <optional>`）表示“**要么存着一个 T，要么为空**”，常用于返回值表达“可能没有结果”，无需像指针那样引入堆分配或约定 `-1`、空串之类的特殊值。常用操作：

| 操作 | 说明 |
| --- | --- |
| `std::nullopt` | 空值常量，用于构造、赋值或比较空 optional |
| `has_value()` / `operator bool` | 判断是否有值，`if (opt)` 等价于 `if (opt.has_value())` |
| `operator*`、`operator->` | 取内部 T 的引用 / 成员访问；**空时是未定义行为**，必须先判空 |
| `value()` | 有值返回内部 T，空时抛 `std::bad_optional_access` |
| `value_or(default)` | 有值返回内部值，空返回给定默认值，不抛异常 |
| `emplace(args...)` | 原地构造一个 T |
| `reset()` | 清空成 `std::nullopt` |

```cpp
std::optional<int> findIndex(int value)
{
    if (value < 0)
    {
        return std::nullopt;   // 无值
    }
    return value * 2;          // 直接 return T，隐式构造成 optional
}

std::optional<std::string> a;                 // 默认构造即空
std::optional<std::string> b = std::nullopt;  // 显式空
std::optional<std::string> c = "hello";       // 有值（C++17 起可从可隐式转换的类型构造）
a.emplace("world");                           // 原地构造
a.reset();                                    // 清空

if (const auto r = findIndex(5))              // operator bool 判空
{
    std::cout << *r << '\n';                  // 解引用取 T
}
int v = findIndex(-1).value_or(0);            // 空时返回 0
```

**作为函数参数**

按函数是否需要修改 optional、是否需要接管值来选择形参形式：

| 形参写法 | 适用场景 | 说明 |
| --- | --- | --- |
| `const std::optional<Packet>&` | 只读且需要区分“有值 / 无值” | 不拷贝 optional 本身；但传入 `Packet` 左值时会隐式构造临时 optional（拷贝一次 `Packet`） |
| `std::optional<Packet>`（按值） | 要保存、修改或移动接管该值 | 调用方 `std::move` 时零拷贝移入；传左值会拷贝 |
| `std::optional<Packet>&`（非 const 引用） | 函数内可能 `reset()` 或改值 | 只能传左值，不能绑定临时 optional |
| `const Packet&` 或 `const Packet*` | 函数内部只关心“有包就处理” | 最轻量：调用方判空后传 `*packet`，或传 `packet ? &*packet : nullptr` 表示可空 |

```cpp
// 只读 + 判空
void handlePacket(const std::optional<simecg::core::Packet>& packet)
{
    if (!packet)
    {
        return;
    }
    // *packet 为 const Packet&；packet->type 等价于 (*packet).type
}

// 需要保存/接管，按值接收
void setPacket(std::optional<simecg::core::Packet> packet)
{
    currentPacket_ = std::move(packet);   // 再移入成员，零拷贝
}
```

调用处（`optPacket` 为 `std::optional<Packet>`，`p` 为 `Packet`）：

```cpp
handlePacket(p);                  // Packet 左值 → 隐式构造临时 optional<Packet>（拷贝 1 次）
handlePacket(std::move(p));       // Packet 右值 → 构造临时 optional<Packet>（移动）
handlePacket(optPacket);          // 直接传 optional，不拷贝
handlePacket(std::nullopt);       // 传“无值”
handlePacket({});                 // 同上
setPacket(std::move(optPacket));  // 按值形参 + move，零拷贝
setPacket(std::nullopt);          // 清空
```

本项目 `decodePacket()` 返回 optional 后，下游 `dispatchPacket()` 保持 `const Packet&` 即可，“有没有值”在调用处判断一次：

```cpp
auto packet = simecg::core::decodePacket(rawData);
if (!packet)
{
    ++pos;
    continue;
}
dispatchPacket(*packet);
```

**适用条件与限制**

- `std::optional` 需要 C++17（本项目 `CMAKE_CXX_STANDARD 17` 已满足）；`transform` / `and_then` / `or_else` 等单子操作是 C++23，C++17 不可用。
- 空 optional 上使用 `*opt` / `opt->` 是未定义行为，不会抛异常；`value()` 才会抛 `std::bad_optional_access`，所以始终先 `if (opt)` 或 `has_value()` 再取值。
- 不存在 `std::optional<T&>`（不能存引用），需要“可能不存在的引用”用 `T*` 或 `std::reference_wrapper<T>`。
- `optional<T>` 不是指针：值直接内联存储，不涉及堆分配，开销约等于一个 `T` 加 1 Byte 标志位（按对齐补齐）；在大小敏感的接口上可改用可空指针或重载。
- 形参写成 `const std::optional<Packet>&` 时，传 `Packet` 会先构造临时 optional（`Packet` 内含 `std::vector payload`，有拷贝成本）；调用方已有 optional 就直接传它或 `std::move`，否则让函数收 `const Packet&`、把判空留在上层更清晰。

## 9. 函数对象（可调用对象）有哪几种，`using Callback = std::function<void()>;` 怎么用

**关键词**　函数对象、可调用对象、函数指针、仿函数、operator()、lambda、捕获列表、std::function、std::bad_function_call、std::bind、std::move_only_function、SBO、模板回调、Callback

**问题场景**

2026-12-20，采样时钟 `Sampler` / `SampleTimer` 的回调成员写成 `using Callback = std::function<void(const Batch&)>;`（见 [Asio 相关技术知识点](kb-Asio相关技术知识点.md) 第 6 节案例）。需要弄清：C++ 里的“函数对象”有哪几类、各自怎么用、差别在哪，以及 `using Callback = std::function<void()>;` 这种别名该怎么声明成员、传参、赋值、判空和避免捕获悬空。

**原理与结论**

**1. 六种可调用形态**

| 形态 | 写法示例 | 携带状态 | 备注 |
| --- | --- | --- | --- |
| 普通函数 / 函数指针 | `void f(); void (*cb)() = &f;` | 无 | x64 下 8 字节；可为空；无捕获 lambda 可隐式转成函数指针 |
| 仿函数（functor） | `struct F { int* p; void operator()() const { ++*p; } };` | 有（成员变量） | 标准库大量使用（`std::less`、哈希、比较器）；编译器常能内联 |
| lambda 表达式 | `[&n] { ++n; }`、`[=] { ... }`、`[this] { ... }` | 有（捕获列表） | 编译器生成的匿名仿函数类；每个 lambda 表达式有唯一类型；无捕获时可转函数指针 |
| `std::bind` / `std::mem_fn` 的结果 | `std::bind(&Device::add, &dev, 5)` | 有（保存对象与实参） | 主要用来绑定成员函数或预填参数；写回调时 lambda 更直观，已较少用 |
| `std::function<R(Args...)>` | `std::function<void()> cb;` | 有（包装任意可拷贝的可调用对象） | 类型擦除的通用容器；可为空、可重新赋值；有间接调用开销；MSVC 19.38 x64 下 `sizeof == 64` 字节 `[实测]` |
| 模板参数 / 泛型 lambda | `template<class F> void call(F&& f) { f(); }` | 有 | 编译期绑定，可完全内联；不能运行时换类型，不能当普通成员变量 |

```cpp
#include <functional>

void freeFn() {}
struct Functor { int* p; void operator()() const { ++*p; } };
struct Device { int value = 0; void add(int d) { value += d; } };

std::function<void()> cb;
cb = &freeFn;                           // ① 函数指针
int n = 0;
cb = Functor{&n};                       // ② 仿函数
cb = [&n] { ++n; };                     // ③ lambda（按引用捕获）
Device dev;
cb = std::bind(&Device::add, &dev, 5);  // ④ 成员函数 + bind
cb = [&dev] { dev.add(7); };            // ⑤ 成员函数 + lambda（更常用）
```

依次调用后实测：`freeCalls=1, functor=1, lambda=1, dev.value=12` `[实测]`。可见 `std::function<void()>` 不关心里面装的是哪种形态，只要“能无参调用、返回 void、可拷贝”。

**2. lambda 的捕获方式决定状态怎么存**

| 捕获 | 含义 | 注意 |
| --- | --- | --- |
| `[]` | 不捕获任何东西 | 无状态，可隐式转成函数指针 |
| `[x]` / `[=]` | 按值拷贝进闭包对象 | 闭包内默认 `const`，加 `mutable` 才能改副本；拷贝成本随捕获物大小增长 |
| `[&x]` / `[&]` | 按引用捕获 | 被捕获对象必须比 lambda 活得久，否则调用时悬空 |
| `[this]` / `[&]`（成员函数内） | 捕获当前对象指针 | 对象销毁后再调用即悬空；异步回调里尤其容易踩（见第 4 点） |
| `[p = std::move(p)]` | 初始化捕获（C++14） | 把只能移动的对象（如 `unique_ptr`）移进闭包；闭包因此不可拷贝 |

**3. `std::function` 的语义**

`using Callback = std::function<void()>;` 只是给 `std::function<void()>` 起别名：表示“无参、无返回值的任意可拷贝可调用对象”。有参数就把签名写进尖括号：`std::function<void(const Batch&)>`、`std::function<bool(int, int)>`。要点：

- **默认为空**：`std::function<void()> cb;` 后 `static_cast<bool>(cb) == false`；直接 `cb()` 抛 `std::bad_function_call`；`cb = nullptr;` 可清空 `[实测]`。所以调用前必须判空：`if (cb_) cb_();`。
- **能装什么**：签名匹配且可拷贝的可调用对象。捕获了 `std::unique_ptr` 的 lambda 不可拷贝，放不进 `std::function`（C++17）——要么改捕 `shared_ptr` / 裸指针，要么用模板回调，要么用 C++23 的 `std::move_only_function`（MSVC 19.38 `/std:c++latest` 下可用，`__cpp_lib_move_only_function = 202110` `[实测]`；注意它为空时调用是未定义行为，实测 MSVC 直接 abort，不像 `std::function` 抛异常 `[实测]`）。
- **开销与 SBO**：类型擦除意味着一次间接调用；赋值/拷贝时，目标若超出内部小缓冲会堆分配。MSVC 19.38 x64 实测：`sizeof(std::function<void()>) == 64` 字节；按值捕获 8 / 16 / 24 / 32 / 48 字节的 lambda 赋值产生堆分配 0 次，捕获 64 字节时 1 次 `[实测]`。即小捕获（约 48 字节以内）走内部缓冲，大捕获（如按值捕获 `Batch`、`std::string`、`std::vector`）每次赋值/拷贝都可能分配一次。
- **拷贝语义是“复制目标”**：`std::function` 拷贝时把捕获的对象也拷一份（按值捕获的 `shared_ptr` 引用计数 +1，按值捕获的 `std::string` 会深拷贝）；目标太大或不可拷贝时成本与限制都来自这里。
- **`std::function` 自己不会延长任何东西的寿命**：`[&]` / `[this]` 捕进去的仍是引用 / 裸指针，被引用对象没了它不知道。

**4. `using Callback = std::function<void()>;` 的处理套路**

```cpp
class Notifier
{
public:
    using Callback = std::function<void()>;

    void setCallback(Callback cb) { cb_ = std::move(cb); }  // 按值接收，再移入成员
    void clear() { cb_ = nullptr; }                         // 清空，释放回调捕获的对象
    void notify() const
    {
        if (cb_)     // 判空：默认构造的 std::function 为空，直接调用会抛 std::bad_function_call
        {
            cb_();
        }
    }

private:
    Callback cb_;    // 默认构造成员即为空，notify() 可以直接调用
};
```

```cpp
Notifier notifier;
notifier.notify();                              // 空回调：什么都不做
int count = 0;
notifier.setCallback([&count] { ++count; });    // 赋值 lambda（按引用捕获 count）
notifier.notify();
notifier.notify();
std::cout << "count=" << count << "\n";         // count=2
notifier.clear();
notifier.notify();                              // 清空后再次调用：安全，无动作
```

实测输出 `count=2` 与 `cleared, still alive` `[实测]`。归纳成规则：

- **声明**：成员写 `Callback cb_;`（类内 `using Callback = std::function<...>;` 放 public，外部可写 `Notifier::Callback`）；构造参数/设置接口按值收 `Callback cb`，再 `cb_ = std::move(cb)`；调用处传 lambda 时由 lambda 直接构造形参，不产生多余拷贝。
- **调用**：永远 `if (cb_) cb_(...);`，不要赌非空；确实希望“为空就抛”时才直接调用。
- **捕获与生命周期**：`[&]`、`[this]` 要求被捕获者活得比回调调用久。在 Asio 里，定时器/套接字被取消或析构时，已经挂起的处理器仍可能被调用（只是带 `operation_aborted`），对象若已销毁，回调访问成员就是悬空。做法二选一：像 `Sampler` 那样让持有回调的对象活过 `io.run()`；或者对象由 `shared_ptr` 管理并在异步回调里捕获 `shared_from_this()`（见 [Asio 相关技术知识点](kb-Asio相关技术知识点.md) 第 4、6 节）。只想访问而不想延长寿命时，捕获 `std::weak_ptr` 并在回调里 `lock()` 后判空。
- **及时释放**：回调长期保存且捕获了大对象时，用完后 `cb_ = nullptr;`，或把 `Callback` 设为只在需要期间有效。
- **何时不用 `std::function`**：回调在构造/编译期就固定、不需要运行时更换时，用模板参数 `template <class F> explicit Sampler(..., F&& onBatch)` 存 `F onBatch_;`，可内联、无类型擦除、能装 move-only 的闭包；代价是每个不同回调类型生成一份模板实例，且不能作为普通成员用同一个类型统一保存。
- **线程**：`std::function` 的 `operator()` 是 const 成员，多线程同时“调用”没问题（前提是目标对象本身线程安全）；但“赋值/清空”与“调用”并发需要外部同步。

**适用条件与限制**

- `std::function` 拷贝目标的要求在 C++17 下是硬限制；C++23 起有 `std::move_only_function`（本项目 `CMAKE_CXX_STANDARD 17`，当前不可用，实测需 `/std:c++latest`）。
- `std::bad_function_call` 只针对空的 `std::function`；函数指针也可能为空，直接解引用是未定义行为，所以函数指针同样先判空。lambda 与仿函数没有“空”的概念。
- 无捕获 lambda 可转函数指针（`void (*p)() = []{};`），有捕获的 lambda 不行；不同 lambda 表达式类型互不相同，`auto cb = [...]{};` 之后不能再赋成另一个 lambda，要“可替换”就得用 `std::function`（或 `std::move_only_function`）。
- SBO 的具体字节阈值是标准库实现细节，上面的 48 / 64 字节只是 MSVC 19.38 x64 的实测结果，结论只应依赖“小捕获不分配、大捕获可能分配”。
- 本节 `sizeof`、堆分配次数、`std::bad_function_call`、`move_only_function` 均在 Windows + MSVC 19.38（VS2022 17.8）x64 下实测，未在 MinGW 复测。

**验证记录**（2026-12-20，Windows，MSVC 19.38，程序位于临时目录，不在工程内）

| 程序 | 覆盖内容 |
| --- | --- |
| `verify13_function_obj`（`/std:c++17`） | 函数指针、仿函数、lambda、`std::bind` 成员函数、lambda 包成员函数五类赋给同一个 `std::function<void()>` 并调用；默认构造为空、空调用抛 `std::bad_function_call`、赋 lambda 后调用、`cb = nullptr` 清空；`sizeof(std::function<void()>) == 64`；按值捕获 8/16/24/32/48/64 字节时的堆分配次数（0/0/0/0/0/1）；模板回调调用两次 |
| `verify14_move_only_function`（`/std:c++latest`） | `__cpp_lib_move_only_function = 202110` 可用；`move_only_function<void()>` 能保存捕获 `unique_ptr` 的 lambda 并调用；默认构造为空（`bool == false`），只可移动，移动后源对象变空；空对象调用在 MSVC 下直接 abort（未定义行为，不抛异常） |
| `case_function_callback`（`/std:c++17`） | 第 4 点 `Notifier` 示例原样编译运行：空回调调用、赋值 lambda、连续 `notify()` 两次得到 `count=2`、`clear()` 后再调用无异常 |

## 写法对照（问题 1–5）

写法对照（假设 key 不存在，且没有其他异常）：

| 写法 | 是否正确 | 原因 |
| --- | --- | --- |
| `insert({ip, socket})` | ❌ | socket 不可拷贝 |
| `insert({ip, std::move(socket)})` | ✅ | 移动构造 |
| `emplace({ip, socket})` | ❌ | 花括号列表无法推导模板参数 |
| `emplace({ip, std::move(socket)})` | ❌ | 花括号列表无法推导模板参数 |
| `emplace(ip, socket)` | ❌ | 左值触发已删除的拷贝构造 |
| `emplace(ip, std::move(socket))` | ✅ | 在容器中构造元素 |
| `try_emplace(ip, std::move(socket))` | ✅ | key 不存在时才构造元素 |

本项目 `CMAKE_CXX_STANDARD 17` 满足 `try_emplace`（C++17 加入）的要求。实际管理 TCP 客户端时，建议用 IP + 端口或 endpoint 作为 key，单个 IP 无法区分同一主机的多个连接。

## 适用条件与限制（问题 1–5）

- `emplace`/`try_emplace` 的结论基于 `asio::ip::tcp::socket` 不可拷贝、可移动这一前提；换成可拷贝的值类型时，`emplace(ip, socket)` 也能编译。
- 花括号列表不能用于模板参数推导是通用规则，与容器和元素类型无关；解决方式是显式给出类型（如 `std::make_pair`）或改成逐个参数传入。
- 上述"key 重复时可能消耗资源"的描述基于标准允许的构造时机，实际是否构造取决于实现；需要严格保证不移动时用 `try_emplace`。

前五个问题串联了五个知识点：**可变参数模板 → 转发引用 → 完美转发 → 移动语义 → 原地构造**；它们在 Asio Session 生命周期管理中的应用见 [Asio 相关技术知识点](kb-Asio相关技术知识点.md) 第 4、5 节。

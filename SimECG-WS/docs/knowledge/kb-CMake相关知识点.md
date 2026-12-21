# 知识点　CMake INTERFACE 目标与依赖传递关键字

- **关键词**　CMake、INTERFACE、ALIAS、usage requirements、target_link_libraries、target_include_directories、target_compile_definitions、PRIVATE、PUBLIC、header-only、find_package、Threads::Threads

## 问题场景

2026-12-12，SimECG-WS 的模拟设备端 `simecg-sim` 需要用 standalone Asio 发 TCP。Asio 是 header-only 库，使用它需要同时满足三件事：

1. 头文件搜索路径指向 `third_party/asio/include`。
2. 三个预处理器宏：`ASIO_STANDALONE`、`WIN32_LEAN_AND_MEAN`、`NOMINMAX`。
3. 平台底层库：Windows 下 `ws2_32` 与 `mswsock`，类 Unix 下线程库。

最初的做法是每个可执行目标自己写一遍 `target_include_directories` + `target_compile_definitions` + `if(WIN32)` 链接。这有三个问题：重复三段配置、漏写宏就编译失败或链接失败、以后别的目标要复用还得再抄一遍。改成在根 `CMakeLists.txt` 里定义一个 INTERFACE 目标后，使用方只需一行 `target_link_libraries(simecg-sim PRIVATE asio::asio)`。

示例取自 [SimECG-WS 根 CMakeLists.txt](../../CMakeLists.txt) 第 47–79 行与 [apps/device-sim/CMakeLists.txt](../../apps/device-sim/CMakeLists.txt)。撰写时助手所在环境无法调用 MSVC 编译，下文"验证"一节列出的检查项尚未实测。

## 原理与结论

### 1. INTERFACE 库是什么

`add_library(asio INTERFACE)` 创建的是接口库：它**不编译任何源文件、不产生 `.lib`/`.dll`/`.a`/`.so`，不进入构建产物**。它唯一的作用是承载一组"使用要求"（usage requirements）——头文件路径、编译宏、编译选项、要链接的库——并把这些要求传递给链接它的目标。

因此它适合三类东西：

| 场景 | 为什么合适 |
| --- | --- |
| header-only 库（Asio、Eigen、nlohmann/json） | 本来就没有可编译的源文件，只需要传路径和宏 |
| 纯配置集合（一组宏、一组系统库） | 把零散配置收成一个有名字的目标 |
| 第三方预编译库的薄封装 | 只传 `IMPORTED_LOCATION` 和 include 路径 |

约束（写成代码时会直接报错或被忽略）：

- INTERFACE 库不能带源文件列表。
- INTERFACE 库上 `target_link_libraries`、`target_include_directories`、`target_compile_definitions`、`target_compile_options` 只能用 `INTERFACE` 作用域，写 `PRIVATE` 或 `PUBLIC` 会报错。
- 它不产生构建产物，所以 `add_dependencies` 的构建顺序对它没有意义。

### 2. 三个作用域关键字 PRIVATE / PUBLIC / INTERFACE

这是 CMake 里最容易混的一组关键字。它们回答同一个问题：**这条使用要求，除了本目标自己用，要不要传给链接我的人？**

| 关键字 | 本目标自己用 | 传给使用者 | 典型用途 |
| --- | --- | --- | --- |
| `PRIVATE` | 是 | 否 | 只有实现内部需要，比如可执行文件链接的库 |
| `PUBLIC` | 是 | 是 | 出现在自己公开头文件里的依赖 |
| `INTERFACE` | 否 | 是 | 自己用不到、只给使用者，比如 header-only 库的路径 |

对应到具体命令：

- `target_include_directories(asio INTERFACE <dir>)`：使用者编译时得到 `-I<dir>`，asio 自己不编译所以无所谓。
- `target_compile_definitions(asio INTERFACE ASIO_STANDALONE ...)`：使用者编译时得到 `-DASIO_STANDALONE`。
- `target_link_libraries(asio INTERFACE ws2_32 mswsock)`：使用者的链接行上出现 `ws2_32.lib mswsock.lib`。这里 `ws2_32` 不是 CMake 目标，CMake 按普通库名传给链接器。

判定口诀：**看这条要求会不会出现在自己的公开头文件里**。会 → `PUBLIC`；只在 `.cpp` 里用 → `PRIVATE`；自己没有编译单元（INTERFACE 库）→ 只能 `INTERFACE`。

一个容易忽略的推论：`PUBLIC` 和 `INTERFACE` 的内容会**传染**。`simecg-sim` 链接 `asio::asio` 后，如果某个目标再 PUBLIC 链接 `simecg-sim`，它也会被带上 Asio 的路径、宏和 `ws2_32`。所以可执行目标之间一般用 `PRIVATE`，避免把使用要求扩散出去。

### 3. ALIAS 别名目标

`add_library(asio::asio ALIAS asio)` 给已有目标起第二个名字，本工程内两者指向同一目标，属性和依赖完全一致。

它的实际价值有两点：

1. **统一引用风格**。项目里已有 `simecg::core`，第三方叫 `asio::asio`，读代码时一眼能分清"内部库"和"第三方库"。
2. **拼错时立刻失败**。`target_link_libraries(x PRIVATE asio::asioo)` 里这个名字不是目标，CMake 会把它当普通库名丢给链接器——可能意外链到同名系统库，也可能报找不到，行为随平台而变。写成目标别名时，名字解析发生在配置阶段，问题更早暴露。

注意 `::` 只是社区约定，CMake 不对带 `::` 的名字做特殊处理；别名也可以叫 `asio-standalone`。另外别名只是本工程内的名字，不能作为 `install(TARGETS)` 的对象导出。

### 4. 片段中的其他关键字

| 关键字 / 写法 | 作用 | 用法要点 |
| --- | --- | --- |
| `add_library(<名> INTERFACE)` | 建接口库 | 也可建 `STATIC`、`SHARED`、`MODULE`（插件，不参与链接）、`OBJECT`（只编译不打包）、`IMPORTED`（外部已有二进制） |
| `add_library(<别名> ALIAS <目标>)` | 建别名 | 别名不能被 install 导出 |
| `target_include_directories` | 目标的头文件搜索路径 | 必须带 `PRIVATE`/`PUBLIC`/`INTERFACE`；`INTERFACE`/`PUBLIC` 会传给使用者 |
| `target_compile_definitions` | 目标的预处理器宏 | 等价 `-D`；同样必须带作用域关键字 |
| `target_compile_options` | 目标的编译选项 | 与 `add_compile_options` 的区别见下 |
| `target_link_libraries` | 目标的链接依赖 | 关键字写法省略时，plain 写法在传递性上等同 `PRIVATE` |
| `find_package(<包> REQUIRED [COMPONENTS ...])` | 查找并加载外部包 | `REQUIRED` 表示找不到就报错；`COMPONENTS` 指定要哪些模块（如 `Qt5` 的 `Widgets Network`） |
| `Threads::Threads` | `find_package(Threads)` 提供的 IMPORTED 目标 | 封装平台的线程库与编译选项（类 Unix 下 `-pthread`），比手写 `-lpthread` 更可移植 |
| `if(WIN32)` / `if(MSVC)` / `else()` / `endif()` | 条件分支 | `WIN32` 在 32/64 位 Windows 上都为真；`MSVC` 在 MSVC 及 clang-cl 下为真；需要更精确时用 `CMAKE_SYSTEM_NAME` |
| `${PROJECT_SOURCE_DIR}` | 最近一次 `project()` 的源目录 | 此处等于 `SimECG-WS/` 根；与 `CMAKE_SOURCE_DIR`（顶层源目录）、`CMAKE_CURRENT_SOURCE_DIR`（当前 CMakeLists 所在目录）区分 |
| `add_compile_options` | 目录级编译选项 | 对当前目录及所有子目录的目标生效；只想作用于单个目标时用 `target_compile_options` |
| `add_subdirectory(<目录>)` | 把子目录纳入构建 | 会在 IDE 项目树里多出一个节点；只为定义一个 INTERFACE 目标而新增子目录通常不划算 |
| `add_executable` | 建可执行目标 | 源文件可列在后面，也可用 `target_sources` 追加 |
| `cmake_minimum_required(VERSION 3.17)` | 最低 CMake 版本 | 同时决定策略行为版本 |
| `project(SimECG-WS)` | 定义项目名 | 之后才有 `PROJECT_NAME`、`PROJECT_SOURCE_DIR` 等变量 |
| `set(CMAKE_CXX_STANDARD 17)` 等 | 设置 C++ 标准 | `CXX_STANDARD_REQUIRED ON` 表示编译器不支持就报错，`CXX_EXTENSIONS OFF` 禁用编译器私有扩展 |
| `include(CTest)` | 启用 CTest | 为 `add_test` 和 `BUILD_TESTING` 开关提供支持 |

### 5. 适用条件与限制

- 结论基于 CMake 3.17 及以上的目标级命令（`target_*`）。老式的 `include_directories`、`add_definitions` 是目录级的，无法按目标区分作用域，不适合做可复用的依赖封装。
- `INTERFACE` 只解决"传递使用要求"。它不替代 install/export：要把 Asio 连同使用要求一起给别人用，需要 `install(TARGETS asio EXPORT ...)` 配合 `install(EXPORT)`，那是另一件事。
- header-only 库的宏若必须在**所有**翻译单元一致，用 `target_compile_definitions(... INTERFACE ...)` 正好；如果是可选特性，应由使用者自己决定加不加宏，不要塞进 INTERFACE 里。

## 可复用示例

封装方（放在根 `CMakeLists.txt`，不需要新增子目录）：

```cmake
# Asio（standalone，header-only）：INTERFACE 目标，只带出路径、宏和平台链接库
add_library(asio INTERFACE)
add_library(asio::asio ALIAS asio)

target_include_directories(asio INTERFACE
        ${PROJECT_SOURCE_DIR}/third_party/asio/include
)

target_compile_definitions(asio INTERFACE
    ASIO_STANDALONE       # 独立模式，不依赖 Boost
    WIN32_LEAN_AND_MEAN   # 精简 Windows.h，避免与 Winsock2 头文件冲突
    NOMINMAX              # 禁用 Windows.h 的 min/max 宏，防止与 std::min/std::max 冲突
)

if(WIN32)
    # Asio 底层走 Winsock2（ws2_32），ConnectEx/AcceptEx 依赖 mswsock
    target_link_libraries(asio INTERFACE ws2_32 mswsock)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(asio INTERFACE Threads::Threads)
endif()
```

使用方（任何需要 Asio 的目标，一行即可）：

```cmake
target_link_libraries(simecg-sim PRIVATE
    simecg::core   # 内部核心库
    asio::asio     # 路径、宏、平台底层库都随之带出
)
```

验证方法（尚未实测，需在 MSVC 环境执行）：

1. 重新配置：`cmake -S . -B build`（或 IDE 重新加载），确认无 "INTERFACE library" 相关报错。
2. 确认使用方确实拿到了使用要求：查看生成结果中 `simecg-sim` 的编译行是否含 `-DASIO_STANDALONE` 与 Asio 的 include 路径，链接行是否含 `ws2_32.lib mswsock.lib`。
3. 最小编译验证：在 `simecg-sim` 的入口临时 `#include <asio.hpp>` 并构造 `asio::io_context`，确认能编译链接。
4. 包含顺序检查：任何翻译单元里 `#include <asio.hpp>` 之前不能先 `#include <windows.h>`，否则 Winsock 头冲突。

注意 `ws2_32` 不能因为用了 Asio 就删掉——Asio 只是封装 Winsock2，不是替代它。链接缺失会报 `WSAStartup`、`ConnectEx` 未定义。

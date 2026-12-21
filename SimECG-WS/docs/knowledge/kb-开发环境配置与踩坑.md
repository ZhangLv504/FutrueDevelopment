# 知识点　开发环境配置与踩坑

- **关键词**　CLion、MSVC、GBK、CP936、UTF-8、/utf-8、source-charset、execution-charset、控制台乱码、stdout 缓冲、管道、全缓冲、LLDB、Emulate terminal in the output console、std::unitbuf、std::endl、Run/Debug 编码差异、CPP-28938
- **关联配置**　[SimECG-WS 根 CMakeLists.txt](../../CMakeLists.txt)

## 问题场景

在中文 Windows + CLion + MSVC 环境下搭建 SimECG-WS 时遇到三个与业务代码无关的环境问题：编译输出在 Build 窗口中文乱码；Run 模式能正常打印日志，切到 Debug（LLDB）后完全没有输出；`device-sim` 在 Run 窗口中文正常、在 Debug 窗口中文乱码。根因分别是编译器/控制台的编码不一致、stdout 在不同启动方式下的缓冲策略不同，以及 Run 与 Debug 两条输出通道的解码编码不同。

## 原理与结论

### 1. 编译输出到终端乱码

输出端编码与 CLion 控制台解码方式不匹配，前后经历了两个阶段。

**第一阶段（Build 窗口乱码）**：中文 Windows 下的 MSVC 编译器默认按 GBK（CP936）输出报错信息，而 CLion 默认按 UTF-8 解码，中文报错在 Build 窗口显示为乱码。

**第二阶段（Run 窗口乱码）**：把 CLion 控制台默认编码改为 GBK 后，Build 窗口恢复正常；但根目录 `CMakeLists.txt` 当时配置了 `/utf-8`，编译出的程序运行时输出的是 UTF-8 字符串，被 GBK 控制台错解成 `杩涘叆`、`閫€鍑?` 一类乱码。

两类最终方案：

| 方案 | CLion 控制台编码 | CMake 编译选项 | 效果 |
| --- | --- | --- | --- |
| 对齐 GBK（当前方案） | GBK | `/source-charset:utf-8` + `/execution-charset:gbk` | 源码按 UTF-8 解析，程序按 GBK 输出，Build 与 Run 窗口均正常 |
| 统一 UTF-8（跨平台推荐） | UTF-8 | `/utf-8` | 配合 VS 英文语言包 + `VSLANG=1033`，或开启 Windows 全局 UTF-8，从源头消除冲突 |

- **对齐 GBK（当前方案）**：CLion 控制台设为 GBK，CMake 中把 `/utf-8` 拆分为 `/source-charset:utf-8` 和 `/execution-charset:gbk`。当前[根 CMakeLists.txt](../../CMakeLists.txt) 第 33–37 行即为该配置。
- **统一 UTF-8（跨平台推荐）**：CLion 控制台和 CMake（`/utf-8`）都保持 UTF-8，再给 VS 安装英文语言包并设置 `VSLANG=1033`，或开启 Windows 全局 UTF-8。只改其中一处仍会乱码，三处必须一致。

### 2. Run 输出正常、Debug 无输出

**核心机制**：C/C++ 标准输出（stdout）在不同运行环境下的缓冲策略不同。

- **Run 模式**：CLion 通过伪终端运行程序，stdout 为行缓冲，代码中遇到 `\n` 就会立刻刷新打印。
- **Debug 模式（LLDB）**：stdout 通过管道（Pipe）重定向，MSVC 运行时会自动把它切换为全缓冲（默认 4 KB）。服务端随后阻塞在 `io_context.run()` 等待连接，缓冲区既未填满、程序也未退出，日志便一直滞留在内存中无法显示。

这不是程序崩溃或日志丢失：缓冲区里的内容会在填满或进程正常退出时一次性写出，只是长时间阻塞的服务端看不到。

两类解决方法：

- **IDE 层面**：在运行配置中勾选 **Emulate terminal in the output console**，让 Debug 也走伪终端，恢复行缓冲。
- **代码层面**：在 `main()` 开头添加 `std::cout << std::unitbuf;` 禁用缓冲，或把 `\n` 改为会自动刷新的 `std::endl`。

### 3. Run 中文正常、Debug 中文乱码

2026-12-15，用「对齐 GBK」方案（CLion 控制台 GBK + CMake `/execution-charset:gbk`）运行 `device-sim` 时发现：同一份 exe、同一段中文，在 **Run 窗口显示正常，Debug 窗口乱码**。

**定位过程**：

1. 系统代码页是 CP936；CLion 全局配置 `%APPDATA%\JetBrains\CLion2025.3\options\encoding.xml` 里 `default_console_encoding="GBK"`。
2. 直接运行 exe 并抓取原始输出字节：`cd cb b3 f6 20 64 6f 41 63 63 65 70 74` —— `cd cb b3 f6` 正是 GBK 编码的"退出"，说明程序**输出的就是 GBK**，不是 UTF-8，CMake 配置已生效。
3. 程序输出 GBK、Run 控制台按 GBK 解码，所以 Run 正常；Debug 乱码只能出在 Debug 通道的解码环节。

**核心机制**：CLion 的 Run 与 Debug 是两条不同的输出通道，解码编码不一致。Run 控制台跟随 `default_console_encoding`（GBK）；Debug 会话的输出由调试器经管道转交，CLion 按 UTF-8 解码这一段。于是同一串 GBK 字节在 Run 里正确、在 Debug 里被错解。这是 CLion 在 Windows 上的已知行为（JetBrains YouTrack issue CPP-28938；官方支持帖中有大量 Run/Debug 一侧正常另一侧乱码的报告）。

这意味着「对齐 GBK」方案只保证了 Build 和 Run 两处，**覆盖不到 Debug**。要三处都正常，只能让程序输出与 Debug 通道解码一致。

两类解法：

- **统一 UTF-8（根治，推荐）**：CMake 改回 `/utf-8`（源码与执行字符集都 UTF-8），CLion 控制台也设为 UTF-8。这样 Run 与 Debug 两侧都按 UTF-8 解码，同时解决；代价是 MSVC 的中文编译报错会重新乱码，需按第 1 节配合 VS 英文语言包 + `VSLANG=1033`，或开启 Windows 全局 UTF-8。
- **保留 GBK + 换 Debug 输出方式**：Debug 配置勾选 **Run in external console**，或用系统全局 UTF-8（此时需把 CMake 一并改回 `/utf-8`）。前者绕开 CLion 内置 Debug 控制台的解码，后者等于回到统一 UTF-8。
- **不推荐**：只切换 `Emulate terminal in the output console`——该选项主要影响缓冲（见第 2 节），不改变 Debug 通道的解码编码，对本问题无效。

## 可复用示例

### 1. CMake 编码配置（对齐 GBK，当前方案）

与[根 CMakeLists.txt](../../CMakeLists.txt) 第 33–37 行一致：

```cmake
if(MSVC)
    add_compile_options("/source-charset:utf-8" "/execution-charset:gbk")
else()
    add_compile_options(-finput-charset=UTF-8)
endif()
```

配套设置：CLion 控制台默认编码改为 GBK。改完需重新配置并全量重建，已生成的目标不会自动切换执行字符集。

### 2. 避免 Debug 下日志滞留

入口开头禁用缓冲（本项目服务端会长时间阻塞在 `io_context.run()`，不能等进程退出再刷新）：

```cpp
int main() {
    std::cout << std::unitbuf;   // 之后每次输出立即刷新
    // ...
}
```

或在需要立即看到的语句末尾用 `std::endl` 而不是 `"\n"`：

```cpp
std::cout << "server started" << std::endl;
```

IDE 侧则勾选运行配置里的 **Emulate terminal in the output console**，无需改代码。

### 3. 统一 UTF-8，让 Run 与 Debug 都正常

根 `CMakeLists.txt` 改回 `/utf-8`（源码与执行字符集都为 UTF-8）：

```cmake
if(MSVC)
    add_compile_options("/utf-8")
else()
    add_compile_options(-finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()
```

配套三件事，缺一仍会乱码：

1. CLion 控制台编码（`default_console_encoding`）改为 UTF-8。
2. MSVC 编译报错的中文：装 VS 英文语言包并设 `VSLANG=1033`，或开启 Windows 全局 UTF-8（Beta：使用 Unicode UTF-8 提供全球语言支持）。
3. 重新配置并**全量重建**——已生成的目标不会自动切换执行字符集。

改完后 Run 与 Debug 通道都按 UTF-8 解码、程序也输出 UTF-8，两处同时正常。若只想临时绕开 Debug 乱码而不动 CMake，可在该 Debug 配置的 **Run in external console** 打开，用系统终端显示。

### 适用条件与限制

- 乱码的两个阶段特定于中文 Windows（GBK/CP936 区域设置）+ MSVC + CLion 组合；改用跨平台 UTF-8 方案时，编译器、控制台、VS 语言环境必须一致，只改一处仍会乱码。
- `std::unitbuf` 让每次输出都刷新，高频日志下有性能开销；适合调试期，长期运行建议只刷新关键日志或依赖 IDE 的伪终端选项。
- 全缓冲是 C 运行时的正常行为，不是 Asio 或本项目代码的问题；任何启动后长期阻塞、且 stdout 被重定向到管道的程序都会遇到同样现象。
- 「对齐 GBK」方案只覆盖 Build 与 Run 两处，CLion 内置 Debug 控制台仍按 UTF-8 解码，无法靠 `Emulate terminal` 修正；三个窗口都要正常须统一到 UTF-8。
- 统一 UTF-8 会改变所有目标的字符串执行字符集，必须全量重建并同时处理 MSVC 报错编码（`VSLANG=1033` 或系统全局 UTF-8），否则 Build 窗口中文报错会再次乱码。

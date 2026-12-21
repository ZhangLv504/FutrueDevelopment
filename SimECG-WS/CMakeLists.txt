# ==============================================================================
# 1. 基础项目配置
# ==============================================================================

# 指定构建本项目所需的最低 CMake 版本
cmake_minimum_required(VERSION 3.17)

# 定义根项目名称
project(SimECG-WS)

# 强制使用 C++17 标准，并禁用编译器私有扩展（保证跨平台一致性）
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ==============================================================================
# 2. 构建输出目录配置
# ==============================================================================

# 统一可执行文件（.exe）与动态库（.dll/.so）的输出路径，
# 避免 Windows 下运行时因找不到同目录 DLL 而报错
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

# ==============================================================================
# 3. 编码与编译器选项
# ==============================================================================

# 源码包含中文注释/字符串，统一按 UTF-8 解析：
# - MSVC：源文件按 UTF-8 读取，避免 C4819/C2001 编译错误；
#   执行字符集设为 GBK，以匹配中文 Windows 控制台及 CLion GBK 编码输出
# - GCC/Clang：通过 -finput-charset=UTF-8 指定源文件输入编码
if(MSVC)
#    add_compile_options("/source-charset:utf-8" "/execution-charset:gbk")
    add_compile_options("/utf-8")
else()
    add_compile_options(-finput-charset=UTF-8)
endif()

# ==============================================================================
# 4. 自动化测试支持
# ==============================================================================

# 启用 CTest 框架，为后续自动化测试（NFR-04）预留接口
include(CTest)

# ==============================================================================
# 5. 第三方库配置：Asio（Standalone, Header-Only）
# ==============================================================================

# 定义 INTERFACE 虚拟目标，仅向上游传递头文件路径、编译宏及平台依赖库
add_library(asio INTERFACE)
# 创建带命名空间的别名目标，统一依赖引用风格并防止拼写错误导致的隐式链接
add_library(asio::asio ALIAS asio)

# 暴露 Asio 头文件目录
target_include_directories(asio INTERFACE
        ${PROJECT_SOURCE_DIR}/third_party/asio/include
)

# 传递预处理器宏：
# - ASIO_STANDALONE：独立模式，不依赖 Boost
# - WIN32_LEAN_AND_MEAN：精简 Windows.h，避免与 Winsock2 头文件冲突
# - NOMINMAX：禁用 Windows.h 的 min/max 宏，防止与 std::min/std::max 冲突
target_compile_definitions(asio INTERFACE
        ASIO_STANDALONE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _WIN32_WINNT=0x0A00
)

# 平台相关的底层系统库依赖
if(WIN32)
    # Windows 下 Asio 底层基于 Winsock2（ws2_32），
    # 异步扩展函数 ConnectEx/AcceptEx 依赖 mswsock
    target_link_libraries(asio INTERFACE ws2_32 mswsock)
else()
    # Linux/macOS 下需要 POSIX 线程库支持
    find_package(Threads REQUIRED)
    target_link_libraries(asio INTERFACE Threads::Threads)
endif()

# ==============================================================================
# 6. 项目子模块
# ==============================================================================

# 公共核心库：提供协议编解码、波形帧定义及通用工具，供各上层应用链接
add_subdirectory(libs/simecg-core)

# 模拟心电设备端：生成可复现的多通道心电波形，通过 TCP 分批发送，支持注入断连与异常报文
add_subdirectory(apps/device-sim)

# Qt 上位机工作站：负责数据接收解析、实时波形绘制、记录保存/回放及 DICOM 波形导出发送
add_subdirectory(apps/workstation)

# 本地测试接收端（DICOM Storage SCP）：接收并落盘波形对象以供独立回读核对
# 注：属于 M3 阶段功能，当前暂不纳入构建
# add_subdirectory(apps/dicom-scp)
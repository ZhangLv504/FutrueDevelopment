# 最低版本
cmake_minimum_required(VERSION 3.17)

# 项目名
project(SimECG-WS)

# C++版本/必须支持，否则报错
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 统一构建输出目录，方便 Windows 下查找 exe 与 dll
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

# MSVC 下源码含中文注释/字符串，强制按 UTF-8 解析（否则按本地代码页 936 会报 C4819/C2001）
if(MSVC)
    # 强制指定源文件和执行文件的编码为 utf-8
    add_compile_options("/utf-8")
else()
    add_compile_options(-finput-charset=UTF-8)
endif()

# 为后续自动化测试（NFR-04）预留
include(CTest)

# 1. 先添加公共核心库（上层 app 会依赖它）
add_subdirectory(libs/simecg-core)
# 2. 再添加各可执行程序
add_subdirectory(apps/device-sim)
add_subdirectory(apps/workstation)
# M3 阶段再启用，或先放空 CMakeLists.txt
# add_subdirectory(apps/dicom-scp)
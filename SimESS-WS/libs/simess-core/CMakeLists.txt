# 自动扫描 src 目录下所有 .cpp 源文件，保存到变量 SIMESS_CORE_SOURCES 中
# CONFIGURE_DEPENDS：当目录内新增或删除文件时，构建前自动触发 CMake 重新配置
file(GLOB SIMESS_CORE_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

# 自动扫描 include/simess/core 目录下所有 .h 头文件，保存到变量 SIMESS_CORE_HEADERS 中
file(GLOB SIMESS_CORE_HEADERS CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/include/simess/core/*.h"
)

# 定义一个名为 simess-core 的静态库目标（STATIC 表示编译为 .a 或 .lib 静态库）
add_library(simess-core STATIC
    ${SIMESS_CORE_SOURCES}
    ${SIMESS_CORE_HEADERS}
)

# 为 simess-core 创建带命名空间的别名目标 simess::core
add_library(simess::core ALIAS simess-core)

# 设置头文件搜索路径
# PUBLIC 表示该路径不仅用于编译 simess-core 自身，还会传递给所有链接它的目标
target_include_directories(simess-core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

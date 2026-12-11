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

# 单元测试目标（NFR-07），由根目录 include(CTest) 启用
add_executable(simess-core-tests
    tests/point_table_test.cpp
)

target_link_libraries(simess-core-tests PRIVATE
    simess::core
)

add_test(NAME simess-core-tests COMMAND simess-core-tests)

# 实时库测试单独成目标：并发读写用到 std::thread
find_package(Threads REQUIRED)

add_executable(simess-core-store-tests
    tests/realtime_store_test.cpp
)

target_link_libraries(simess-core-store-tests PRIVATE
    simess::core
    Threads::Threads
)

add_test(NAME simess-core-store-tests COMMAND simess-core-store-tests)

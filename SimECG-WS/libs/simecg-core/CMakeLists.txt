# 自动扫描 src 目录下所有 .cpp 源文件，保存到变量 SIMECG_CORE_SOURCES 中
# CONFIGURE_DEPENDS：当目录内新增或删除文件时，构建前自动触发 CMake 重新配置
file(GLOB SIMECG_CORE_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

# 自动扫描 include/simecg/core 目录下所有 .h 头文件，保存到变量 SIMECG_CORE_HEADERS 中
file(GLOB SIMECG_CORE_HEADERS CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/include/simecg/core/*.h"
)

# 定义一个名为 simecg-core 的静态库目标（STATIC 表示编译为 .a 或 .lib 静态库）
add_library(simecg-core STATIC
    ${SIMECG_CORE_SOURCES}
    ${SIMECG_CORE_HEADERS}
)

# 为 simecg-core 创建带命名空间的别名目标 simecg::core
# 方便其他模块以现代 CMake 风格（如 target_link_libraries(app PRIVATE simecg::core)）进行链接
add_library(simecg::core ALIAS simecg-core)

# 设置 simecg-core 的头文件搜索路径
# PUBLIC 表示该路径不仅用于编译 simecg-core 自身，还会传递给所有链接它的目标
target_include_directories(simecg-core PUBLIC
    # 当前 CMakeLists.txt 所在目录下的 include 文件夹
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# 单元测试目标（NFR-04），由根目录 include(CTest) 启用
add_executable(simecg-core-tests
    tests/frame_test.cpp
)

target_link_libraries(simecg-core-tests PRIVATE
    simecg::core
)

add_test(NAME simecg-core-tests COMMAND simecg-core-tests)
# 自动扫描 src 目录下所有 .cpp 源文件，保存到变量 SIMESS_PROTO_SOURCES 中
# CONFIGURE_DEPENDS：当目录内新增或删除文件时，构建前自动触发 CMake 重新配置
file(GLOB SIMESS_PROTO_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

# 自动扫描 include/simess/proto 目录下所有 .h 头文件
file(GLOB SIMESS_PROTO_HEADERS CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/include/simess/proto/*.h"
)

# 规约库不依赖 Qt，可独立编译与测试
add_library(simess-proto STATIC
    ${SIMESS_PROTO_SOURCES}
    ${SIMESS_PROTO_HEADERS}
)

# 为 simess-proto 创建带命名空间的别名目标 simess::proto
add_library(simess::proto ALIAS simess-proto)

# 设置头文件搜索路径
# PUBLIC 表示该路径不仅用于编译 simess-proto 自身，还会传递给所有链接它的目标
target_include_directories(simess-proto PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# 单元测试目标（NFR-07），由根目录 include(CTest) 启用
add_executable(simess-proto-tests
    tests/modbus_test.cpp
)

target_link_libraries(simess-proto-tests PRIVATE
    simess::proto
)

add_test(NAME simess-proto-tests COMMAND simess-proto-tests)

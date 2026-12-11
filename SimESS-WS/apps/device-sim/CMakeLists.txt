# 模拟器内部静态库：从站模型、场景解析与 TCP 服务器，供可执行文件与测试共用
add_library(simess-sim-core STATIC
        src/slave_model.cpp
        src/scenario.cpp
        src/server.cpp
)

target_include_directories(simess-sim-core PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(simess-sim-core PUBLIC
    simess::core    # 点表加载
    simess::proto   # Modbus 编解码
)

# 如果是 Windows 平台（包含 32 位和 64 位）
if(WIN32)
    # 链接 Windows Socket 网络通信库（Winsock2）
    target_link_libraries(simess-sim-core PUBLIC ws2_32)
endif()

# 定义一个名为 simess-sim 的可执行文件目标：Modbus TCP 从站模拟器
add_executable(simess-sim
        src/main.cpp
)

target_link_libraries(simess-sim PRIVATE
    simess-sim-core
)

# 单元测试目标（NFR-07）：不联网，只测从站模型与场景解析
add_executable(simess-sim-tests
        tests/sim_test.cpp
)

target_link_libraries(simess-sim-tests PRIVATE
        simess-sim-core
)

add_test(NAME simess-sim-tests COMMAND simess-sim-tests)

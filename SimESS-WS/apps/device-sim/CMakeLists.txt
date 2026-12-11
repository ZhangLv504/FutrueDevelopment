# 定义一个名为 simess-sim 的可执行文件目标：Modbus TCP 从站模拟器
add_executable(simess-sim
        src/main.cpp
        src/slave_model.cpp
        src/scenario.cpp
)

# 为 simess-sim 链接依赖库
# PRIVATE 表示该依赖仅用于 simess-sim 自身的编译和链接，不会向外传递
target_link_libraries(simess-sim PRIVATE
    simess::core    # 点表加载
    simess::proto   # Modbus 编解码
)

# 如果是 Windows 平台（包含 32 位和 64 位）
if(WIN32)
    # 链接 Windows Socket 网络通信库（Winsock2）
    target_link_libraries(simess-sim PRIVATE ws2_32)
endif()

# 单元测试目标（NFR-07）：不联网，只测从站模型与场景解析
add_executable(simess-sim-tests
        tests/sim_test.cpp
        src/slave_model.cpp
        src/scenario.cpp
)

target_include_directories(simess-sim-tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(simess-sim-tests PRIVATE
        simess::core
        simess::proto
)

add_test(NAME simess-sim-tests COMMAND simess-sim-tests)

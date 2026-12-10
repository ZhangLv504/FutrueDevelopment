# 定义一个名为 simess-sim 的可执行文件目标，源文件为 src/main.cpp
add_executable(simess-sim
        src/main.cpp
)

# 为 simess-sim 链接依赖库
# PRIVATE 表示该依赖仅用于 simess-sim 自身的编译和链接，不会向外传递
target_link_libraries(simess-sim PRIVATE
    # 链接前面定义的核心库别名目标（会自动继承其 PUBLIC 头文件路径）
    simess::core
)

# 如果是 Windows 平台（包含 32 位和 64 位）
if(WIN32)
    # 链接 Windows Socket 网络通信库（Winsock2）
    target_link_libraries(simess-sim PRIVATE ws2_32)
endif()

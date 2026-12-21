# ==============================================================================
# 可执行目标：device-sim（模拟心电设备端）
# 说明：C++ 标准、UTF-8 编码及输出目录均继承自根目录 CMakeLists.txt
# ==============================================================================

# 自动递归收集 src 目录下的源码与头文件
# CONFIGURE_DEPENDS 确保增删文件时，构建工具（Ninja/MSBuild）会自动触发 CMake 重载
file(GLOB_RECURSE SIMECG_SIM_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
)

# 定义可执行文件目标
add_executable(device-sim
        ${SIMECG_SIM_SOURCES}
)

# 链接内部与第三方依赖
# PRIVATE 表示这些依赖仅用于 device-sim 自身构建，不向外传递
target_link_libraries(device-sim PRIVATE
        simecg::core   # 公共核心库（自动继承其 PUBLIC 头文件路径与依赖）
        asio::asio     # 独立版 Asio 网络库（自动继承头文件、宏及平台底层库）
)

# Windows 平台显式链接 Winsock2 网络库
# （注：asio::asio 已通过 INTERFACE 传递 ws2_32，此处保留作显式兜底）
if(WIN32)
    target_link_libraries(device-sim PRIVATE ws2_32)
endif()
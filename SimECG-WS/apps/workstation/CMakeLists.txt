# ==============================================================================
# 可执行目标：simecg-ws（Qt 上位机工作站）
# 说明：C++ 标准、UTF-8 编码及输出目录均继承自根目录 CMakeLists.txt
# ==============================================================================

# ------------------------------------------------------------------------------
# 1. Qt5 路径回退与依赖查找
# ------------------------------------------------------------------------------

# 若外部（命令行 -D 参数或 IDE 配置）未指定 CMAKE_PREFIX_PATH 和 Qt5_DIR，
# 则回退到本机默认的 Qt 5.15.2 安装路径，并写入 CMake 缓存以便后续在 GUI 中调整
if(NOT DEFINED CMAKE_PREFIX_PATH AND NOT DEFINED Qt5_DIR)
    set(CMAKE_PREFIX_PATH "E:/Software/Qt/5.15.2/msvc2019_64" CACHE PATH "Qt5 prefix")
endif()

# 查找并加载必需的 Qt5 模块：Widgets（桌面界面）与 Network（网络通信）
find_package(Qt5 REQUIRED COMPONENTS
        Core
        Widgets
        Network)

# ------------------------------------------------------------------------------
# 2. Qt 自动化构建工具
# ------------------------------------------------------------------------------

set(CMAKE_AUTOMOC ON)  # 自动运行 moc，处理含 Q_OBJECT 宏的头文件（信号槽/元对象系统）
set(CMAKE_AUTOUIC ON)  # 自动运行 uic，将 .ui 界面设计文件生成对应的 C++ 头文件
set(CMAKE_AUTORCC ON)  # 自动运行 rcc，将 .qrc 资源文件（图标、样式表等）编译进二进制

# ------------------------------------------------------------------------------
# 3. 目标定义与库链接
# ------------------------------------------------------------------------------

# 自动递归收集 src 目录下的源码与头文件
# CONFIGURE_DEPENDS 确保增删文件时，构建工具（Ninja/MSBuild）会自动触发 CMake 重载
file(GLOB_RECURSE WORKSTATION_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.ui"
)

# 定义可执行文件目标及其入口源文件
add_executable(simecg-ws
    ${WORKSTATION_SOURCES}
)

# 链接内部核心库与 Qt5 模块
# PRIVATE 表示这些依赖仅用于 simecg-ws 自身构建，不向外传递
target_link_libraries(simecg-ws PRIVATE
    Qt5::Core       # Qt5 桌面界面组件库
    Qt5::Widgets    # Qt5 桌面界面组件库
    Qt5::Network    # Qt5 网络通信组件库

    simecg::core
)
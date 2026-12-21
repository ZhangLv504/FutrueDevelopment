# 如果外部（如命令行 -D 参数或 IDE 配置）未指定 CMAKE_PREFIX_PATH 和 Qt5_DIR
if(NOT DEFINED CMAKE_PREFIX_PATH AND NOT DEFINED Qt5_DIR)
    # 设置默认的 Qt 5.15.2 安装路径作为回退，并写入 CMake 缓存（CACHE PATH 表示路径类型，可在 CMake GUI 中修改）
    set(CMAKE_PREFIX_PATH "E:/Software/Qt/5.15.2/msvc2019_64" CACHE PATH "Qt5 prefix")
endif()

# 根据上一步检测到的主版本号，加载对应的 Qt 组件（Widgets 界面模块、Network 网络模块）
find_package(Qt5 REQUIRED COMPONENTS Widgets Network)

# 开启 Qt 自动化构建工具
set(CMAKE_AUTOMOC ON)  # 自动调用 moc，处理包含 Q_OBJECT 宏的头文件（信号与槽等元对象系统）
set(CMAKE_AUTOUIC ON)  # 自动调用 uic，将 .ui 界面设计文件编译为对应的 C++ 头文件
set(CMAKE_AUTORCC ON)  # 自动调用 rcc，将 .qrc 资源文件（图片、样式表等）编译进程序

# 定义名为 simess-ws 的可执行文件目标
add_executable(simess-ws
        src/main.cpp
        src/main_window.cpp
        src/point_table_model.cpp
        src/curve_widget.cpp
        src/control_panel.cpp
        src/collector.cpp
        src/interlock.cpp
)

# 为 simess-ws 链接依赖库（PRIVATE 表示仅用于当前目标，不向外传递）
target_link_libraries(simess-ws
        PRIVATE
        simess::core    # 点表模型与实时库
        simess::proto   # Modbus 编解码
        Qt5::Widgets    # 链接 Qt 界面组件库
        Qt5::Network    # 链接 Qt 网络组件库
)

# 如果是 Windows 平台（包含 32 位和 64 位）
if(WIN32)
    # 采集器使用原生套接字
    target_link_libraries(simess-ws PRIVATE ws2_32)
endif()

# 采集器与实时库的端到端测试：需要模拟器从站提供真实响应
find_package(Threads REQUIRED)

add_executable(simess-ws-tests
        tests/collect_test.cpp
        src/collector.cpp
        src/interlock.cpp
)

target_include_directories(simess-ws-tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(simess-ws-tests PRIVATE
        simess::core
        simess::proto
        simess-sim-core
        Threads::Threads
)

# 测试要读 config/ 下的点表，工作目录设为工程根
add_test(NAME simess-ws-tests COMMAND simess-ws-tests WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})

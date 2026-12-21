#include <iostream>

#include "asio.hpp"
#include "sim_server.h"

// 模拟设备入口：在本地回环地址起 TCP 监听，事件循环无事可做时退出。
int main()
{
    // 1) 事件循环：所有 socket 回调都在 io.run() 内顺序执行，模拟器单线程即可
    asio::io_context io;

    // 2) 构造即开始监听 127.0.0.1:9000：只绑本地回环，上位机按同一端口连接
    //    TODO: 端口与地址目前硬编码，后续应从命令行参数或配置文件读取；
    //    TODO: SimServer 构造时端口被占用会直接抛 system_error，main 未捕获，进程会带异常退出
    SimServer server(
        io,
        asio::ip::tcp::endpoint{asio::ip::make_address("127.0.0.1"), 9000}
    );

    // 3) 阻塞驱动回调，直到没有挂起的异步操作才返回
    io.run();

    return 0;
}

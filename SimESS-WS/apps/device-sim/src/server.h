#ifndef SIMESS_WS_MODBUS_TCP_SERVER_H
#define SIMESS_WS_MODBUS_TCP_SERVER_H

#include <winsock2.h>

#include <cstdint>
#include <string>
#include <vector>

#include "simess/proto/modbus.h"
#include "slave_model.h"

namespace simess::sim
{
    /// 单线程 Modbus TCP 服务器：一次 pollOnce 处理一轮收发，阻塞不超过给定时长
    class ModbusTcpServer
    {
    public:
        ModbusTcpServer(std::uint16_t port, SlaveModel& model);
        ~ModbusTcpServer();

        ModbusTcpServer(const ModbusTcpServer&) = delete;
        ModbusTcpServer& operator=(const ModbusTcpServer&) = delete;

        /// 绑定并监听；port 传 0 时由系统分配，用 port() 读取实际端口
        bool start(std::string& error);
        /// 处理一轮收发，最长阻塞 timeoutMs
        void pollOnce(int timeoutMs);
        void closeClients();
        void shutdown();

        std::uint16_t port() const { return port_; }
        std::size_t clientCount() const { return clients_.size(); }

    private:
        struct Client
        {
            SOCKET socket = INVALID_SOCKET;
            simess::proto::TcpFrameReader reader;
        };

        std::uint16_t port_;
        SlaveModel& model_;
        SOCKET listenSocket_ = INVALID_SOCKET;
        std::vector<Client> clients_;
        bool wsaStarted_ = false;
    };
}

#endif // SIMESS_WS_MODBUS_TCP_SERVER_H

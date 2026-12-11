#include "server.h"

namespace simess::sim
{
    ModbusTcpServer::ModbusTcpServer(std::uint16_t port, SlaveModel& model) : port_(port), model_(model) {}

    ModbusTcpServer::~ModbusTcpServer() { shutdown(); }

    bool ModbusTcpServer::start(std::string& error)
    {
        WSADATA wsaData;
        if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0)
        {
            error = "WSAStartup 失败";
            return false;
        }
        wsaStarted_ = true;

        listenSocket_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listenSocket_ == INVALID_SOCKET)
        {
            error = "创建监听套接字失败";
            return false;
        }

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        address.sin_port = htons(port_);
        if (bind(listenSocket_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR)
        {
            error = "绑定端口 " + std::to_string(port_) + " 失败（错误码 " + std::to_string(WSAGetLastError()) + "）";
            return false;
        }
        if (listen(listenSocket_, SOMAXCONN) == SOCKET_ERROR)
        {
            error = "监听失败（错误码 " + std::to_string(WSAGetLastError()) + "）";
            return false;
        }

        sockaddr_in bound{};
        int boundLength = sizeof(bound);
        if (getsockname(listenSocket_, reinterpret_cast<sockaddr*>(&bound), &boundLength) == 0)
        {
            port_ = ntohs(bound.sin_port);
        }
        return true;
    }

    void ModbusTcpServer::pollOnce(int timeoutMs)
    {
        if (listenSocket_ == INVALID_SOCKET) return;

        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(listenSocket_, &readSet);
        for (const Client& client : clients_) FD_SET(client.socket, &readSet);

        timeval timeout{};
        timeout.tv_sec = timeoutMs / 1000;
        timeout.tv_usec = (timeoutMs % 1000) * 1000;
        const int ready = select(0, &readSet, nullptr, nullptr, &timeout);
        if (ready == SOCKET_ERROR) return;

        if (ready > 0 && FD_ISSET(listenSocket_, &readSet))
        {
            const SOCKET accepted = accept(listenSocket_, nullptr, nullptr);
            if (accepted != INVALID_SOCKET)
            {
                Client client;
                client.socket = accepted;
                clients_.push_back(std::move(client));
            }
        }

        for (std::size_t i = 0; i < clients_.size();)
        {
            if (ready <= 0 || !FD_ISSET(clients_[i].socket, &readSet))
            {
                ++i;
                continue;
            }

            std::uint8_t buffer[4096];
            const int received = recv(clients_[i].socket, reinterpret_cast<char*>(buffer), sizeof(buffer), 0);
            if (received <= 0)
            {
                closesocket(clients_[i].socket);
                clients_.erase(clients_.begin() + static_cast<std::ptrdiff_t>(i));
                continue;
            }

            const std::vector<simess::proto::TcpFrame> frames =
                clients_[i].reader.feed(buffer, static_cast<std::size_t>(received));
            for (const simess::proto::TcpFrame& frame : frames)
            {
                const simess::proto::Bytes response = model_.handleRequest(frame.unitId, frame.pdu);
                if (response.empty()) continue; // 未知从站或注入的静默

                if (model_.faults().delayMs > 0) Sleep(static_cast<DWORD>(model_.faults().delayMs));

                simess::proto::Bytes out;
                if (!simess::proto::encodeTcpFrame(frame.transactionId, frame.unitId, response, out)) continue;
                send(clients_[i].socket, reinterpret_cast<const char*>(out.data()), static_cast<int>(out.size()), 0);
            }
            ++i;
        }
    }

    void ModbusTcpServer::closeClients()
    {
        for (Client& client : clients_) closesocket(client.socket);
        clients_.clear();
    }

    void ModbusTcpServer::shutdown()
    {
        closeClients();
        if (listenSocket_ != INVALID_SOCKET)
        {
            closesocket(listenSocket_);
            listenSocket_ = INVALID_SOCKET;
        }
        if (wsaStarted_)
        {
            WSACleanup();
            wsaStarted_ = false;
        }
    }
}

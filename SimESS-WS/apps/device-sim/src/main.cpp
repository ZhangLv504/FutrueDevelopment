#include <winsock2.h>
#include <ws2tcpip.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "scenario.h"
#include "simess/core/point_table.h"
#include "simess/core/version.h"
#include "simess/proto/modbus.h"
#include "slave_model.h"

namespace
{
    struct Options
    {
        std::uint16_t port = 502;
        std::string configDir = "config";
        std::string scenarioPath;
        std::uint32_t seed = 1;
        int tickMs = 1000;
        double durationSeconds = 0.0;
    };

    struct Client
    {
        SOCKET socket = INVALID_SOCKET;
        simess::proto::TcpFrameReader reader;
    };

    void printUsage()
    {
        std::printf("用法: simess-sim [--port N] [--config 目录] [--scenario 文件] [--seed N] [--tick-ms N] [--duration 秒]\n");
    }

    bool parseArgs(int argc, char* argv[], Options& options)
    {
        for (int i = 1; i < argc; ++i)
        {
            const std::string arg = argv[i];
            const auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : std::string(); };

            if (arg == "--port") options.port = static_cast<std::uint16_t>(std::atoi(next().c_str()));
            else if (arg == "--config") options.configDir = next();
            else if (arg == "--scenario") options.scenarioPath = next();
            else if (arg == "--seed") options.seed = static_cast<std::uint32_t>(std::strtoul(next().c_str(), nullptr, 10));
            else if (arg == "--tick-ms") options.tickMs = std::atoi(next().c_str());
            else if (arg == "--duration") options.durationSeconds = std::atof(next().c_str());
            else
            {
                std::printf("未知参数 %s\n", arg.c_str());
                printUsage();
                return false;
            }
        }
        return true;
    }

    void closeClients(std::vector<Client>& clients)
    {
        for (Client& client : clients) closesocket(client.socket);
        clients.clear();
    }

    void applyEvent(const simess::sim::ScenarioEvent& event, simess::sim::SlaveModel& model, bool& stop)
    {
        simess::sim::FaultInjection& faults = model.faults();
        switch (event.action)
        {
        case simess::sim::ScenarioAction::Set:
            if (!model.setEngineeringValue(event.pointId, event.value))
                std::printf("[场景] set 失败：点号 %s 不存在\n", event.pointId.c_str());
            break;
        case simess::sim::ScenarioAction::Delay:
            faults.delayMs = static_cast<int>(event.value);
            break;
        case simess::sim::ScenarioAction::Exception:
            faults.forceException = true;
            faults.exceptionCode = static_cast<std::uint8_t>(event.value);
            break;
        case simess::sim::ScenarioAction::Reject:
            faults.rejectWrites = event.flag;
            break;
        case simess::sim::ScenarioAction::Silent:
            faults.silent = event.flag;
            break;
        case simess::sim::ScenarioAction::Drop:
            faults.dropConnections = true;
            break;
        case simess::sim::ScenarioAction::Clear:
            faults = simess::sim::FaultInjection{};
            break;
        case simess::sim::ScenarioAction::Stop:
            stop = true;
            break;
        }
        std::printf("[场景 %6.2fs] 第 %d 行已执行\n", event.timeSeconds, event.line);
    }
}

int main(int argc, char* argv[])
{
    Options options;
    if (!parseArgs(argc, argv, options)) return 1;

    const std::filesystem::path configDir(options.configDir);
    const simess::core::LoadResult table = simess::core::loadPointTableFromFiles(
        configDir / "devices.csv", configDir / "points.csv", configDir / "points.generated.csv");
    if (!table.ok())
    {
        std::printf("点表加载失败：\n");
        for (const simess::core::LoadError& error : table.errors) std::printf("  %s\n", error.toString().c_str());
        return 1;
    }

    std::vector<std::string> scenarioErrors;
    const std::vector<simess::sim::ScenarioEvent> scenario =
        options.scenarioPath.empty() ? std::vector<simess::sim::ScenarioEvent>{}
                                     : simess::sim::loadScenarioFile(options.scenarioPath, scenarioErrors);
    if (!scenarioErrors.empty())
    {
        std::printf("场景脚本有错误：\n");
        for (const std::string& error : scenarioErrors) std::printf("  %s\n", error.c_str());
        return 1;
    }

    simess::sim::SlaveModel model(table.table, options.seed);
    std::printf("simess-sim v%s：%zu 台设备、%zu 个点、%zu 条场景事件\n", simess::core::version(),
                table.table.devices.size(), table.table.points.size(), scenario.size());

    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0)
    {
        std::printf("WSAStartup 失败\n");
        return 1;
    }

    SOCKET listenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSocket == INVALID_SOCKET)
    {
        std::printf("创建监听套接字失败\n");
        WSACleanup();
        return 1;
    }

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_ANY);
    address.sin_port = htons(options.port);
    if (bind(listenSocket, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR ||
        listen(listenSocket, SOMAXCONN) == SOCKET_ERROR)
    {
        std::printf("绑定或监听端口 %u 失败（错误码 %d）\n", options.port, WSAGetLastError());
        closesocket(listenSocket);
        WSACleanup();
        return 1;
    }

    std::printf("监听 0.0.0.0:%u，种子 %u，演化周期 %d ms\n", options.port, options.seed, options.tickMs);

    std::vector<Client> clients;
    bool stop = false;
    std::size_t nextEvent = 0;
    const auto start = std::chrono::steady_clock::now();
    auto lastTick = start;

    while (!stop)
    {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(listenSocket, &readSet);
        for (const Client& client : clients) FD_SET(client.socket, &readSet);

        timeval timeout{};
        timeout.tv_sec = 0;
        timeout.tv_usec = 50000; // 50 ms，保证演化与场景按时推进
        const int ready = select(0, &readSet, nullptr, nullptr, &timeout);
        if (ready == SOCKET_ERROR)
        {
            std::printf("select 失败（错误码 %d）\n", WSAGetLastError());
            break;
        }

        if (ready > 0 && FD_ISSET(listenSocket, &readSet))
        {
            const SOCKET accepted = accept(listenSocket, nullptr, nullptr);
            if (accepted != INVALID_SOCKET)
            {
                Client client;
                client.socket = accepted;
                clients.push_back(std::move(client));
                std::printf("连接建立，当前连接数 %zu\n", clients.size());
            }
        }

        for (std::size_t i = 0; i < clients.size();)
        {
            if (ready <= 0 || !FD_ISSET(clients[i].socket, &readSet))
            {
                ++i;
                continue;
            }

            std::uint8_t buffer[4096];
            const int received = recv(clients[i].socket, reinterpret_cast<char*>(buffer), sizeof(buffer), 0);
            if (received <= 0)
            {
                closesocket(clients[i].socket);
                clients.erase(clients.begin() + static_cast<std::ptrdiff_t>(i));
                std::printf("连接关闭，当前连接数 %zu\n", clients.size());
                continue;
            }

            const std::vector<simess::proto::TcpFrame> frames =
                clients[i].reader.feed(buffer, static_cast<std::size_t>(received));
            for (const simess::proto::TcpFrame& frame : frames)
            {
                const simess::proto::Bytes response = model.handleRequest(frame.unitId, frame.pdu);
                if (response.empty()) continue; // 未知从站或注入的静默

                if (model.faults().delayMs > 0) Sleep(static_cast<DWORD>(model.faults().delayMs));

                simess::proto::Bytes out;
                if (!simess::proto::encodeTcpFrame(frame.transactionId, frame.unitId, response, out)) continue;
                send(clients[i].socket, reinterpret_cast<const char*>(out.data()), static_cast<int>(out.size()), 0);
            }
            ++i;
        }

        const auto now = std::chrono::steady_clock::now();
        if (now - lastTick >= std::chrono::milliseconds(options.tickMs))
        {
            model.tick();
            lastTick = now;
        }

        const double elapsed = std::chrono::duration<double>(now - start).count();
        while (nextEvent < scenario.size() && scenario[nextEvent].timeSeconds <= elapsed)
        {
            applyEvent(scenario[nextEvent], model, stop);
            ++nextEvent;
        }

        if (model.faults().dropConnections)
        {
            model.faults().dropConnections = false;
            closeClients(clients);
            std::printf("已按注入断开全部连接\n");
        }

        if (options.durationSeconds > 0.0 && elapsed >= options.durationSeconds) stop = true;
    }

    closeClients(clients);
    closesocket(listenSocket);
    WSACleanup();
    std::printf("simess-sim 已退出\n");
    return 0;
}

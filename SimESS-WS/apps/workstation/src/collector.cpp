#include "collector.h"

#include <ws2tcpip.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <map>

#include "simess/core/point_codec.h"

namespace simess::ws
{
    namespace
    {
        using simess::core::Quality;
        using simess::proto::Bytes;

        std::int64_t nowUnixMs()
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::system_clock::now().time_since_epoch())
                .count();
        }

        bool parseEndpoint(const std::string& endpoint, std::string& host, std::uint16_t& port)
        {
            const std::size_t colon = endpoint.rfind(':');
            if (colon == std::string::npos || colon == 0) return false;
            host = endpoint.substr(0, colon);
            const long value = std::strtol(endpoint.c_str() + colon + 1, nullptr, 10);
            if (value <= 0 || value > 65535) return false;
            port = static_cast<std::uint16_t>(value);
            return true;
        }

        bool isBitFunction(std::uint8_t fc) { return fc == 1 || fc == 2; }

        bool isReadFunction(std::uint8_t fc) { return fc >= 1 && fc <= 4; }

        SOCKET connectSocket(const std::string& host, std::uint16_t port)
        {
            const SOCKET socketHandle = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            if (socketHandle == INVALID_SOCKET) return INVALID_SOCKET;

            sockaddr_in address{};
            address.sin_family = AF_INET;
            address.sin_port = htons(port);
            if (inet_pton(AF_INET, host.c_str(), &address.sin_addr) != 1)
            {
                closesocket(socketHandle);
                return INVALID_SOCKET;
            }

            if (connect(socketHandle, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR)
            {
                closesocket(socketHandle);
                return INVALID_SOCKET;
            }
            return socketHandle;
        }
    }

    Collector::Collector(const simess::core::PointTable& table, simess::core::RealtimeStore& store,
                         CollectorOptions options)
        : points_(table.points), store_(store), options_(options)
    {
        WSADATA wsaData;
        wsaStarted_ = WSAStartup(MAKEWORD(2, 2), &wsaData) == 0;

        for (const simess::core::DeviceConfig& config : table.devices)
        {
            // M1 只采集 Modbus TCP 设备
            if (config.protocol != simess::core::Protocol::ModbusTcp || !config.enabled) continue;
            auto state = std::make_unique<DeviceState>();
            state->config = config;
            devices_.push_back(std::move(state));
        }
        buildGroups();
    }

    Collector::~Collector()
    {
        stop();
        if (wsaStarted_) WSACleanup();
    }

    void Collector::buildGroups()
    {
        for (std::unique_ptr<DeviceState>& devicePtr : devices_)
        {
            DeviceState& device = *devicePtr;

            std::map<std::pair<std::uint8_t, int>, std::vector<std::size_t>> grouped;
            for (std::size_t i = 0; i < points_.size(); ++i)
            {
                const simess::core::PointDef& pt = points_[i];
                if (pt.deviceId != device.config.deviceId) continue;
                if (pt.pollMs <= 0 || !isReadFunction(pt.fc)) continue;
                grouped[{pt.fc, pt.pollMs}].push_back(i);
            }

            for (auto& entry : grouped)
            {
                const std::uint8_t fc = entry.first.first;
                std::vector<std::size_t>& indices = entry.second;
                std::sort(indices.begin(), indices.end(), [this](std::size_t a, std::size_t b) {
                    return points_[a].address < points_[b].address;
                });

                PollGroup group;
                group.pollMs = entry.first.second;
                const std::uint32_t limit = isBitFunction(fc) ? simess::proto::kMaxReadBits
                                                              : simess::proto::kMaxReadRegisters;

                PollBlock current;
                bool hasCurrent = false;
                std::uint32_t currentEnd = 0;

                for (std::size_t index : indices)
                {
                    const simess::core::PointDef& pt = points_[index];
                    const std::uint32_t span =
                        static_cast<std::uint32_t>(std::max(simess::core::registerCount(pt.dataType), 1));
                    const std::uint32_t start = pt.address;
                    const std::uint32_t end = start + span - 1;

                    const bool gapTooWide = start > currentEnd + 1 + static_cast<std::uint32_t>(options_.maxGap);
                    const bool blockFull = end - current.address + 1 > limit;
                    if (!hasCurrent || gapTooWide || blockFull)
                    {
                        if (hasCurrent) group.blocks.push_back(current);
                        current = PollBlock{};
                        current.fc = fc;
                        current.address = static_cast<std::uint16_t>(start);
                        currentEnd = end;
                        hasCurrent = true;
                    }
                    else
                    {
                        currentEnd = std::max(currentEnd, end);
                    }

                    current.quantity = static_cast<std::uint16_t>(currentEnd - current.address + 1);
                    current.pointIndices.push_back(index);
                }

                if (hasCurrent) group.blocks.push_back(current);
                if (!group.blocks.empty()) device.groups.push_back(std::move(group));
            }
        }
    }

    void Collector::start()
    {
        if (running_) return;
        running_ = true;
        for (std::size_t i = 0; i < devices_.size(); ++i)
        {
            devices_[i]->worker = std::thread([this, i] { runDevice(i); });
        }
    }

    void Collector::stop()
    {
        running_ = false;
        for (std::unique_ptr<DeviceState>& device : devices_)
        {
            if (device->worker.joinable()) device->worker.join();
        }
    }

    bool Collector::deviceOnline(std::size_t deviceIndex) const
    {
        return deviceIndex < devices_.size() && devices_[deviceIndex]->online;
    }

    std::size_t Collector::deviceIndexOf(const std::string& deviceId) const
    {
        for (std::size_t i = 0; i < devices_.size(); ++i)
        {
            if (devices_[i]->config.deviceId == deviceId) return i;
        }
        return devices_.size();
    }

    std::int64_t Collector::lastRefreshMs(std::size_t deviceIndex) const
    {
        return deviceIndex < devices_.size() ? devices_[deviceIndex]->lastRefreshMs.load() : 0;
    }

    CollectorStats Collector::stats() const
    {
        std::lock_guard<std::mutex> lock(statsMutex_);
        return stats_;
    }

    void Collector::countTimeout(std::uint64_t count)
    {
        std::lock_guard<std::mutex> lock(statsMutex_);
        stats_.timeouts += count;
    }

    bool Collector::sleepInterruptible(int milliseconds)
    {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
        while (running_ && std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        return running_;
    }

    void Collector::markQuality(const std::vector<const PollBlock*>& blocks, Quality quality)
    {
        std::vector<simess::core::PointUpdate> updates;
        const std::int64_t timestamp = nowUnixMs();
        for (const PollBlock* block : blocks)
        {
            for (std::size_t index : block->pointIndices)
            {
                updates.push_back(simess::core::PointUpdate{index, 0.0, quality, timestamp});
            }
        }
        if (!updates.empty()) store_.updateBatch(updates);
    }

    void Collector::handleResponse(const PollBlock& block, const Bytes& pdu, std::int64_t timestampMs)
    {
        const simess::proto::PduParseResult parsed = simess::proto::parseResponsePdu(pdu);
        std::vector<simess::core::PointUpdate> updates;

        if (parsed.status != simess::proto::ParseStatus::Ok)
        {
            {
                std::lock_guard<std::mutex> lock(statsMutex_);
                ++stats_.malformed;
            }
            for (std::size_t index : block.pointIndices)
            {
                updates.push_back(simess::core::PointUpdate{index, 0.0, Quality::Invalid, timestampMs});
            }
            store_.updateBatch(updates);
            return;
        }

        if (const auto* exception = std::get_if<simess::proto::ExceptionResponse>(&parsed.response))
        {
            {
                std::lock_guard<std::mutex> lock(statsMutex_);
                ++stats_.exceptions;
            }
            // 01/02/03 是点表或请求本身的问题，04 及以上属于设备状态
            const Quality quality = exception->exceptionCode <= 3 ? Quality::Invalid : Quality::CommLost;
            for (std::size_t index : block.pointIndices)
            {
                updates.push_back(simess::core::PointUpdate{index, 0.0, quality, timestampMs});
            }
            store_.updateBatch(updates);
            return;
        }

        const simess::proto::ReadResponse& read = std::get<simess::proto::ReadResponse>(parsed.response);
        const bool bits = isBitFunction(block.fc);

        for (std::size_t index : block.pointIndices)
        {
            const simess::core::PointDef& pt = points_[index];
            const std::size_t offset = pt.address - block.address;
            double raw = 0.0;

            if (bits)
            {
                const std::size_t byteIndex = offset / 8;
                if (byteIndex >= read.data.size()) continue;
                raw = ((read.data[byteIndex] >> (offset % 8)) & 1u) ? 1.0 : 0.0;
            }
            else
            {
                const std::size_t registerCount =
                    static_cast<std::size_t>(std::max(simess::core::registerCount(pt.dataType), 1));
                if ((offset + registerCount) * 2 > read.data.size()) continue;

                std::uint16_t registers[4] = {0, 0, 0, 0};
                for (std::size_t i = 0; i < registerCount && i < 4; ++i)
                {
                    registers[i] = static_cast<std::uint16_t>((read.data[(offset + i) * 2] << 8) |
                                                             read.data[(offset + i) * 2 + 1]);
                }
                raw = simess::core::decodeRegisterRaw(pt, registers);
            }

            updates.push_back(simess::core::PointUpdate{index, simess::core::toEngineering(pt, raw), Quality::Good,
                                                        timestampMs});
        }
        store_.updateBatch(updates);
    }

    std::vector<const Collector::PollBlock*> Collector::exchange(SOCKET socketHandle,
                                                                  simess::proto::TcpFrameReader& reader,
                                                                  std::uint16_t& transactionId,
                                                                  const DeviceState& device,
                                                                  const std::vector<const PollBlock*>& blocks,
                                                                  bool& disconnected)
    {
        std::map<std::uint16_t, const PollBlock*> pending;

        for (const PollBlock* block : blocks)
        {
            Bytes pdu;
            if (!simess::proto::encodeReadRequest(static_cast<simess::proto::FunctionCode>(block->fc), block->address,
                                                  block->quantity, pdu))
            {
                continue;
            }
            Bytes frame;
            if (!simess::proto::encodeTcpFrame(transactionId, device.config.unitId, pdu, frame)) continue;

            if (send(socketHandle, reinterpret_cast<const char*>(frame.data()), static_cast<int>(frame.size()), 0) ==
                SOCKET_ERROR)
            {
                disconnected = true;
                return blocks;
            }
            pending[transactionId] = block;
            ++transactionId;
            {
                std::lock_guard<std::mutex> lock(statsMutex_);
                ++stats_.requests;
            }
        }

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(options_.timeoutMs);
        while (!pending.empty() && running_)
        {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) break;
            const auto remainingMs = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();

            fd_set readSet;
            FD_ZERO(&readSet);
            FD_SET(socketHandle, &readSet);
            timeval timeout{};
            timeout.tv_sec = static_cast<long>(remainingMs / 1000);
            timeout.tv_usec = static_cast<long>((remainingMs % 1000) * 1000);

            const int ready = select(0, &readSet, nullptr, nullptr, &timeout);
            if (ready == SOCKET_ERROR)
            {
                disconnected = true;
                break;
            }
            if (ready == 0) continue;

            std::uint8_t buffer[4096];
            const int received = recv(socketHandle, reinterpret_cast<char*>(buffer), sizeof(buffer), 0);
            if (received <= 0)
            {
                disconnected = true;
                break;
            }

            const std::vector<simess::proto::TcpFrame> frames =
                reader.feed(buffer, static_cast<std::size_t>(received));
            for (const simess::proto::TcpFrame& frame : frames)
            {
                const auto it = pending.find(frame.transactionId);
                if (it == pending.end()) continue; // 事务标识不匹配，丢弃等待超时
                handleResponse(*it->second, frame.pdu, nowUnixMs());
                pending.erase(it);
                {
                    std::lock_guard<std::mutex> lock(statsMutex_);
                    ++stats_.responses;
                }
            }
        }

        std::vector<const PollBlock*> unfinished;
        for (const auto& entry : pending) unfinished.push_back(entry.second);
        return unfinished;
    }

    void Collector::runDevice(std::size_t deviceIndex)
    {
        DeviceState& device = *devices_[deviceIndex];

        std::string host;
        std::uint16_t port = 0;
        if (!parseEndpoint(device.config.endpoint, host, port)) return;

        int backoff = options_.connectRetryBaseMs;
        while (running_)
        {
            const SOCKET socketHandle = connectSocket(host, port);
            if (socketHandle == INVALID_SOCKET)
            {
                if (!sleepInterruptible(backoff)) break;
                backoff = std::min(backoff * 2, options_.connectRetryMaxMs);
                continue;
            }

            backoff = options_.connectRetryBaseMs;
            device.online = true;
            {
                std::lock_guard<std::mutex> lock(statsMutex_);
                ++stats_.connects;
            }

            std::vector<std::chrono::steady_clock::time_point> nextDue(device.groups.size(),
                                                                       std::chrono::steady_clock::now());
            simess::proto::TcpFrameReader reader;
            std::uint16_t transactionId = 0;

            while (running_)
            {
                drainCommands(deviceIndex, socketHandle, reader, transactionId);

                const auto now = std::chrono::steady_clock::now();
                std::vector<const PollBlock*> dueBlocks;
                for (std::size_t g = 0; g < device.groups.size(); ++g)
                {
                    if (nextDue[g] > now) continue;
                    for (const PollBlock& block : device.groups[g].blocks) dueBlocks.push_back(&block);
                    nextDue[g] = now + std::chrono::milliseconds(device.groups[g].pollMs);
                }

                if (dueBlocks.empty())
                {
                    auto earliest = nextDue.front();
                    for (const auto& due : nextDue) earliest = std::min(earliest, due);
                    const auto waitMs =
                        std::chrono::duration_cast<std::chrono::milliseconds>(earliest - now).count();
                    if (!sleepInterruptible(static_cast<int>(std::max<long long>(waitMs, 1)))) break;
                    continue;
                }

                bool disconnected = false;
                std::vector<const PollBlock*> remaining =
                    exchange(socketHandle, reader, transactionId, device, dueBlocks, disconnected);
                for (int attempt = 0; attempt < options_.retries && !remaining.empty() && running_ && !disconnected;
                     ++attempt)
                {
                    countTimeout(remaining.size());
                    remaining = exchange(socketHandle, reader, transactionId, device, remaining, disconnected);
                }

                if (disconnected) break;

                if (!remaining.empty())
                {
                    countTimeout(remaining.size());
                    markQuality(remaining, Quality::CommLost);
                }

                device.lastRefreshMs = nowUnixMs();
            }

            closesocket(socketHandle);
            device.online = false;
            {
                std::lock_guard<std::mutex> lock(statsMutex_);
                ++stats_.disconnects;
            }
        }
    }

    bool Collector::transact(SOCKET socketHandle, simess::proto::TcpFrameReader& reader, std::uint16_t transactionId,
                             std::uint8_t unitId, const Bytes& request, Bytes& response)
    {
        Bytes frame;
        if (!simess::proto::encodeTcpFrame(transactionId, unitId, request, frame)) return false;
        if (send(socketHandle, reinterpret_cast<const char*>(frame.data()), static_cast<int>(frame.size()), 0) ==
            SOCKET_ERROR)
        {
            return false;
        }

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(options_.timeoutMs);
        while (running_)
        {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) return false;
            const auto remainingMs = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();

            fd_set readSet;
            FD_ZERO(&readSet);
            FD_SET(socketHandle, &readSet);
            timeval timeout{};
            timeout.tv_sec = static_cast<long>(remainingMs / 1000);
            timeout.tv_usec = static_cast<long>((remainingMs % 1000) * 1000);

            const int ready = select(0, &readSet, nullptr, nullptr, &timeout);
            if (ready == SOCKET_ERROR) return false;
            if (ready == 0) continue;

            std::uint8_t buffer[4096];
            const int received = recv(socketHandle, reinterpret_cast<char*>(buffer), sizeof(buffer), 0);
            if (received <= 0) return false;

            const std::vector<simess::proto::TcpFrame> frames =
                reader.feed(buffer, static_cast<std::size_t>(received));
            for (const simess::proto::TcpFrame& frame : frames)
            {
                if (frame.transactionId != transactionId) continue;
                response = frame.pdu;
                return true;
            }
        }
        return false;
    }

    ControlResult Collector::executeControl(const DeviceState& device, SOCKET socketHandle,
                                            simess::proto::TcpFrameReader& reader, std::uint16_t& transactionId,
                                            std::size_t pointIndex, double value)
    {
        ControlResult result;
        const simess::core::PointDef& pt = points_[pointIndex];
        if (!pt.writable)
        {
            result.message = "该点不可写";
            return result;
        }

        const bool coil = pt.dataType == simess::core::DataType::Bool;
        const std::uint8_t readFc = coil ? 1 : 3;
        const std::uint16_t registerCount =
            static_cast<std::uint16_t>(std::max(simess::core::registerCount(pt.dataType), 1));

        // 1. 读回当前值：确认设备在线、地址可读
        Bytes readPdu;
        if (!simess::proto::encodeReadRequest(static_cast<simess::proto::FunctionCode>(readFc), pt.address,
                                              registerCount, readPdu))
        {
            result.message = "读请求编码失败";
            return result;
        }
        Bytes readResponse;
        if (!transact(socketHandle, reader, transactionId++, device.config.unitId, readPdu, readResponse))
        {
            result.message = "读回失败：设备无响应";
            return result;
        }

        // 2. 下发
        const double raw = simess::core::fromEngineering(pt, value);
        Bytes writePdu;
        if (coil)
        {
            const std::uint16_t coilValue = raw != 0.0 ? 0xFF00 : 0x0000;
            if (!simess::proto::encodeWriteSingleRequest(simess::proto::FunctionCode::WriteSingleCoil, pt.address,
                                                         coilValue, writePdu))
            {
                result.message = "写请求编码失败";
                return result;
            }
        }
        else if (registerCount == 1)
        {
            const std::uint16_t single = static_cast<std::uint16_t>(static_cast<std::int32_t>(std::lround(raw)));
            if (!simess::proto::encodeWriteSingleRequest(simess::proto::FunctionCode::WriteSingleRegister, pt.address,
                                                         single, writePdu))
            {
                result.message = "写请求编码失败";
                return result;
            }
        }
        else
        {
            std::uint16_t registers[4] = {0, 0, 0, 0};
            simess::core::encodeRegisterRaw(pt, registers, raw);
            Bytes data;
            for (std::uint16_t i = 0; i < registerCount && i < 4; ++i)
            {
                data.push_back(static_cast<std::uint8_t>(registers[i] >> 8));
                data.push_back(static_cast<std::uint8_t>(registers[i] & 0xFF));
            }
            if (!simess::proto::encodeWriteMultipleRequest(simess::proto::FunctionCode::WriteMultipleRegisters,
                                                           pt.address, registerCount, data, writePdu))
            {
                result.message = "写请求编码失败";
                return result;
            }
        }

        Bytes writeResponse;
        if (!transact(socketHandle, reader, transactionId++, device.config.unitId, writePdu, writeResponse))
        {
            result.message = "下发失败：设备无响应";
            return result;
        }

        const simess::proto::PduParseResult parsed = simess::proto::parseResponsePdu(writeResponse);
        if (parsed.status != simess::proto::ParseStatus::Ok)
        {
            result.message = "设备响应格式错误";
            return result;
        }
        if (const auto* exception = std::get_if<simess::proto::ExceptionResponse>(&parsed.response))
        {
            result.message = "设备拒绝：异常码 " + std::to_string(exception->exceptionCode);
            return result;
        }

        // 3. 写后回读并比对；不一致即判拒动，不自动重发
        Bytes verifyPdu;
        if (!simess::proto::encodeReadRequest(static_cast<simess::proto::FunctionCode>(readFc), pt.address,
                                              registerCount, verifyPdu))
        {
            result.message = "回读请求编码失败";
            return result;
        }
        Bytes verifyResponse;
        if (!transact(socketHandle, reader, transactionId++, device.config.unitId, verifyPdu, verifyResponse))
        {
            result.message = "回读失败：设备无响应";
            return result;
        }

        const simess::proto::PduParseResult verify = simess::proto::parseResponsePdu(verifyResponse);
        if (verify.status != simess::proto::ParseStatus::Ok ||
            !std::holds_alternative<simess::proto::ReadResponse>(verify.response))
        {
            result.message = "回读响应异常";
            return result;
        }
        const simess::proto::ReadResponse& read = std::get<simess::proto::ReadResponse>(verify.response);

        double readbackRaw = 0.0;
        if (coil)
        {
            if (read.data.empty())
            {
                result.message = "回读数据为空";
                return result;
            }
            readbackRaw = (read.data[0] & 1u) ? 1.0 : 0.0;
        }
        else
        {
            std::uint16_t registers[4] = {0, 0, 0, 0};
            for (std::uint16_t i = 0; i < registerCount && i < 4 && static_cast<std::size_t>(i) * 2 + 1 < read.data.size();
                 ++i)
            {
                registers[i] = static_cast<std::uint16_t>((read.data[i * 2] << 8) | read.data[i * 2 + 1]);
            }
            readbackRaw = simess::core::decodeRegisterRaw(pt, registers);
        }

        result.readback = simess::core::toEngineering(pt, readbackRaw);
        // 线圈按位比对，寄存器按原始值比对，避免量纲换算的浮点误差造成误判
        const bool matched = coil ? ((readbackRaw != 0.0) == (raw != 0.0)) : (std::fabs(readbackRaw - raw) < 0.5);
        if (!matched)
        {
            result.message = "拒动：回读值与下发值不一致";
            return result;
        }

        result.ok = true;
        return result;
    }

    void Collector::drainCommands(std::size_t deviceIndex, SOCKET socketHandle, simess::proto::TcpFrameReader& reader,
                                  std::uint16_t& transactionId)
    {
        const std::string& deviceId = devices_[deviceIndex]->config.deviceId;

        std::vector<std::unique_ptr<PendingCommand>> mine;
        {
            std::lock_guard<std::mutex> lock(commandMutex_);
            for (auto it = commands_.begin(); it != commands_.end();)
            {
                const std::size_t index = (*it)->pointIndex;
                if (index < points_.size() && points_[index].deviceId == deviceId)
                {
                    mine.push_back(std::move(*it));
                    it = commands_.erase(it);
                }
                else
                {
                    ++it;
                }
            }
        }

        for (std::unique_ptr<PendingCommand>& command : mine)
        {
            command->result.set_value(executeControl(*devices_[deviceIndex], socketHandle, reader, transactionId,
                                                      command->pointIndex, command->value));
        }
    }

    ControlResult Collector::writePoint(std::size_t pointIndex, double engineeringValue)
    {
        ControlResult result;
        if (pointIndex >= points_.size())
        {
            result.message = "点号越界";
            return result;
        }

        std::size_t deviceIndex = devices_.size();
        for (std::size_t i = 0; i < devices_.size(); ++i)
        {
            if (devices_[i]->config.deviceId == points_[pointIndex].deviceId) deviceIndex = i;
        }
        if (deviceIndex == devices_.size())
        {
            result.message = "该点所属设备不在采集范围内";
            return result;
        }

        auto command = std::make_unique<PendingCommand>();
        command->pointIndex = pointIndex;
        command->value = engineeringValue;
        std::future<ControlResult> future = command->result.get_future();
        {
            std::lock_guard<std::mutex> lock(commandMutex_);
            commands_.push_back(std::move(command));
        }

        // 读回、下发、回读三次往返，各含一次超时
        const int waitMs = options_.timeoutMs * 3 + 2000;
        if (future.wait_for(std::chrono::milliseconds(waitMs)) != std::future_status::ready)
        {
            result.message = "等待设备响应超时";
            return result;
        }
        return future.get();
    }
}

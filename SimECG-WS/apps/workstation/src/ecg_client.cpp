#include "ecg_client.h"

#include "simecg/core/byte_io.h"
#include "simecg/core/frame.h"

// 构造客户端：以 this 为父对象创建 socket，并绑定底层五类信号到对应槽。
EcgClient::EcgClient(QObject* parent)
    : QObject(parent)
{
    // socket 以 this 为父对象，随 EcgClient 析构自动回收，无需手动 delete；
    // 此刻尚未 moveToThread，socket 会随 this 一起移入网络线程
    tcpSocket_ = new QTcpSocket(this);

    // 信号名到槽名的对应：connected/readyRead/disconnected/errorOccurred/stateChanged
    connect(tcpSocket_, &QTcpSocket::connected, this, &EcgClient::handleConnected);
    connect(tcpSocket_, &QTcpSocket::readyRead, this, &EcgClient::handleReadyRead);
    connect(tcpSocket_, &QTcpSocket::disconnected, this, &EcgClient::handleDisconnected);
    connect(tcpSocket_, &QTcpSocket::errorOccurred, this, &EcgClient::handleError);
    connect(tcpSocket_, &QTcpSocket::stateChanged, this, &EcgClient::handleStateChanged);
}

// 为收到的请求回送 Ack：requestId 原样带回，结果码固定为 Ok。
void EcgClient::sendAckCommand(const simecg::core::CommandBody& command)
{
    simecg::core::CommandBody ackCommandBody;
    ackCommandBody.requestId = command.requestId;
    ackCommandBody.result = simecg::core::ResultCode::Ok;

    // 15 Byte 短包直接写入发送缓冲；write() 只入队不阻塞，失败由 socket 错误信号异步上报
    const std::vector<std::uint8_t> bytes = simecg::core::encodeCommandPacket(
        simecg::core::MessageType::Ack, ackCommandBody);
    const qint64 written = tcpSocket_->write(reinterpret_cast<const char*>(bytes.data()),
                      static_cast<qint64>(bytes.size()));
    if (written != static_cast<qint64>(bytes.size()))
    {
        const QString reason = written < 0
            ? tcpSocket_->errorString()
            : QStringLiteral("Ack 报文仅写入 %1/%2 Byte")
                  .arg(written)
                  .arg(bytes.size());
        qWarning() << "发送 Ack 失败：" << reason;
        emit socketErrorOccurred(tr("发送 Ack 失败：") + reason);
    }
}

// 向心电设备端发起异步 TCP 连接，立即返回，不等待握手结果。
void EcgClient::connectToDevice(const QString& ip, quint16 port)
{
    tcpSocket_->connectToHost(ip, port);
}

// 请求断开当前连接；断开后的缓冲清理在 handleDisconnected 内完成。
void EcgClient::disConnectFromDevice()
{
    tcpSocket_->disconnectFromHost();
}

// 连接建立后的回调，当前只打印调试日志。
void EcgClient::handleConnected()
{
    qDebug() << "EcgClient::handleConnected()";
}

// 把新到达字节并入半帧缓冲，循环解析出完整报文并逐帧派发。
void EcgClient::handleReadyRead()
{
    if (!tcpSocket_)
    {
        return;
    }

    // 1) 把本次可读数据全部并入缓冲区，上次残留的半帧与后续到达的数据在此拼接
    buffer_.append(tcpSocket_->readAll());

    const auto* bytes = reinterpret_cast<const std::uint8_t*>(buffer_.constData());
    const std::size_t totalSize = static_cast<std::size_t>(buffer_.size());
    std::size_t pos = 0;

    // 2) 逐字节滑动寻找帧头：同步字、类型或版本不符就前进 1 Byte 重新同步
    while (totalSize - pos >= simecg::core::kHeaderSize)
    {
        if (static_cast<quint8>(buffer_.at(pos)) != simecg::core::kMagic[0] ||
            static_cast<quint8>(buffer_.at(pos + 1)) != simecg::core::kMagic[1])
        {
            ++pos;
            continue;
        }

        const auto type = static_cast<simecg::core::MessageType>(buffer_.at(pos + 2));
        const quint8 version = buffer_.at(pos + 3);
        if (!simecg::core::isValidMessageType(type) ||
            version != simecg::core::kProtocolVersion)
        {
            ++pos;
            continue;
        }

        // 3) 帧头合法后按 length 算整帧长度；数据未到齐就跳出循环，保留 pos 之后的半帧
        std::size_t offset = pos + 4;
        const quint16 payloadLength = simecg::core::readLittleEndian<quint16>(bytes, offset);
        const std::size_t frameSize =
            simecg::core::kHeaderSize + payloadLength + simecg::core::kCrcSize;
        if (totalSize - pos < frameSize)
        {
            break;
        }

        // 4) 整帧交解码器校验 CRC；失败只前进 1 Byte，避免跳过后续可能存在的帧头
        std::vector<std::uint8_t> rawData(bytes + pos, bytes + pos + frameSize);
        const auto packet = simecg::core::decodePacket(rawData);
        if (!packet)
        {
            ++pos;
            continue;
        }

        // 5) 解码成功才按整帧长度前进并派发，命令帧与波形帧在 dispatchPacket 内分流
        dispatchPacket(*packet);
        pos += frameSize;
    }

    // 6) 一次性移除已消费字节，只留下未凑齐的尾段供下次 readyRead 续接
    if (pos > 0)
    {
        buffer_.remove(0, static_cast<int>(pos));
    }
}

// 连接断开后的回调：清空残留半帧，避免旧连接的残缺字节混入下一次连接。
void EcgClient::handleDisconnected()
{
    qDebug() << "EcgClient::handleDisconnected()";
    buffer_.clear();
}

// socket 出错后的回调：记录错误码并把可读原因上报界面。
void EcgClient::handleError(QAbstractSocket::SocketError socketError)
{
    qDebug() << "EcgClient::handleError()" << socketError << tcpSocket_->errorString();
    emit socketErrorOccurred(tcpSocket_->errorString());
}

// socket 状态变化后的回调：作为连接状态唯一出口，把底层状态原样转发给界面。
void EcgClient::handleStateChanged(QAbstractSocket::SocketState socketState)
{
    qDebug() << "EcgClient::handleStateChanged()" << socketState;
    emit connectionStateChanged(socketState);
}

// 按报文类型分发已解码的完整报文：只处理命令类，波形帧本阶段直接忽略。
void EcgClient::dispatchPacket(const simecg::core::Packet& packet)
{
    if (!simecg::core::isCommandType(packet.type))
    {
        return;
    }

    const auto command = simecg::core::decodeCommandBody(packet);
    if (!command)
    {
        qWarning() << "命令报文体长度非法，type =" << static_cast<int>(packet.type);
        return;
    }

    if (packet.type == simecg::core::MessageType::Hello)
    {
        qDebug() << "收到 Hello，requestId =" << command->requestId;
        QString msg = "收到 Hello，requestId =" + QString::number(command->requestId);
        emit sendMsgToWidget(msg);

        // Hello 需要应答：同 requestId 回 Ack 后，对端才进入持续推送波形帧的阶段
        sendAckCommand(*command);
    }
    else if (packet.type == simecg::core::MessageType::Ack)
    {
        // 本阶段工作站不主动发命令，收到 Ack 没有配对请求，暂不处理
    }
}
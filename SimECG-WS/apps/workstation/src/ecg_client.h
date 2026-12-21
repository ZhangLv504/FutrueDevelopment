#ifndef SIMECG_WS_ECG_CLIENT_H
#define SIMECG_WS_ECG_CLIENT_H

// 上位机网络客户端模块：封装与心电设备端（device-sim）的 TCP 连接、流式解帧与命令应答。
// 所有 socket 操作都在网络线程执行，与界面交互一律经信号回传，跨线程传递的状态类型须先注册元类型。

#include <QObject>
#include <QTcpSocket>

#include "simecg/core/frame.h"

/**
 * @brief 上位机与心电设备端之间的 TCP 客户端，负责建连、流式解帧、Hello 应答与状态上报。
 *
 * 生命周期：由 MainWindow 在 GUI 线程构造（不带父对象），随即 moveToThread 到网络线程；
 *           线程结束（QThread::finished）时由 deleteLater 在网络线程内释放。
 *           内部 QTcpSocket 以本对象为父对象，随 this 一起移入线程并自动回收。
 * 线程模型：构造在 GUI 线程完成，之后 connectToDevice、disConnectFromDevice 与全部槽函数
 *           都在网络线程执行；socket 与槽函数同线程，信号槽为直连，内部不加锁。
 *           对外信号 sendMsgToWidget、connectionStateChanged、socketErrorOccurred 由界面
 *           以队列连接接收，接收方在 GUI 线程。
 * 错误处理：socket 错误经 socketErrorOccurred 上报可读原因；连接状态只经 connectionStateChanged
 *           一个出口转发；断开时清空残留半帧缓冲，避免旧连接数据串入下一次连接。
 */
class EcgClient : public QObject
{
    Q_OBJECT
public:
    /**
     * @brief 构造客户端，创建内部 socket 并完成底层信号到槽的接线。
     * @param parent Qt 父对象；移入线程前必须为空，否则 moveToThread 会失败
     */
    explicit EcgClient(QObject* parent = nullptr);

    /**
     * @brief 为收到的命令回送 Ack，requestId 原样回填、结果码固定为 Ok。
     * @param command 已解析成功的请求命令报文体，本函数只读取 requestId
     * @pre   应在 socket 处于 ConnectedState 时调用；写失败由 socket 错误信号异步上报
     * @post  15 Byte Ack 报文进入 socket 发送缓冲，不等待对端接收完成
     */
    void sendAckCommand(const simecg::core::CommandBody& command);

public slots:
    /**
     * @brief 向指定地址发起异步 TCP 连接，在 socket 所在工作线程内执行。
     * @param ip   目标设备端地址，原样交给 QTcpSocket，本函数不校验格式
     * @param port 目标端口，范围 [0, 65535]，由界面输入框限定
     * @post  socket 进入 Connecting 状态，后续状态变化经 connectionStateChanged 异步回传
     */
    void connectToDevice(const QString& ip, quint16 port);

    /**
     * @brief 请求断开当前连接，socket 异步经历 Closing 再到 Unconnected。
     * @pre   无连接时调用为空操作；连接尚在建立中时调用会取消本次连接尝试
     * @post  半帧缓冲在 handleDisconnected 内清空，本函数不阻塞等待断开完成
     */
    void disConnectFromDevice();

private slots:
    /**
     * @brief socket 连接建立后的回调，当前仅输出调试日志。
     */
    void handleConnected();

    /**
     * @brief socket 有可读数据时的回调，把新到字节并入缓冲区并逐帧解析、派发完整报文。
     */
    void handleReadyRead();

    /**
     * @brief 连接断开后的回调，清空残留半帧缓冲。
     */
    void handleDisconnected();

    /**
     * @brief socket 出错后的回调，记录错误并把可读原因经 socketErrorOccurred 上报界面。
     * @param socketError QTcpSocket 上报的错误码
     */
    void handleError(QAbstractSocket::SocketError socketError);

    /**
     * @brief socket 状态变化时的回调，把底层状态原样经 connectionStateChanged 上报界面。
     * @param socketState QTcpSocket 的当前状态
     */
    void handleStateChanged(QAbstractSocket::SocketState socketState);

signals:
    /**
     * @brief 需要显示到界面文本区的日志文本，在 GUI 线程以队列连接接收。
     * @param msg 单行显示文本，不含换行
     */
    void sendMsgToWidget(const QString& msg);

    /**
     * @brief 连接状态变化通知，界面据此刷新按钮文字、按钮与输入框可用状态。
     * @param state socket 的当前状态，取值同 QAbstractSocket::SocketState
     */
    void connectionStateChanged(QAbstractSocket::SocketState state);

    /**
     * @brief socket 错误通知，界面据此在文本区追加错误原因。
     * @param reason 已转成可读文本的错误描述，来自 QTcpSocket::errorString()
     */
    void socketErrorOccurred(const QString& reason);

private:
    /**
     * @brief 按报文类型分发已解码的完整报文：只处理命令类，波形帧本阶段直接忽略。
     * @param packet 已通过 decodePacket 的报文，同步字、版本、长度与 CRC 均已校验
     */
    void dispatchPacket(const simecg::core::Packet& packet);

    QTcpSocket* tcpSocket_{};   ///< 连接句柄，父对象为 this，移入网络线程后仅在该线程访问
    QByteArray buffer_{};       ///< 流式解帧的半帧缓冲，只保留未凑齐整帧的尾段，仅网络线程访问
};

#endif // SIMECG_WS_ECG_CLIENT_H
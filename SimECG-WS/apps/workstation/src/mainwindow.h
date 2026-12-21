#ifndef SIMECG_WS_MAINWINDOW_H
#define SIMECG_WS_MAINWINDOW_H

// 上位机主窗口模块：承载连接控制区与波形显示区的 Qt Widgets 界面。
// 窗口只收集用户输入并转发给 EcgClient，不直接操作 socket。

#include <QWidget>

#include "ecg_client.h"

class QThread;
class QAbstractSocket;

QT_BEGIN_NAMESPACE

namespace Ui
{
    class MainWindow;
}

QT_END_NAMESPACE

/**
 * @brief 上位机主窗口，提供 IP / 端口输入与连接按钮，并持有网络客户端实例。
 *
 * 生命周期：由 main() 在栈上构造，作用域覆盖整个事件循环；ui 在析构函数手动 delete；
 *           网络线程 thread_ 以本窗口为父对象，ecg_client_ 不带父对象，随线程结束释放。
 * 线程模型：全部成员函数在 GUI 线程执行；EcgClient 位于 thread_ 的网络线程，
 *           requestConnect 为跨线程队列连接，worker 回传数据同样需经信号。
 * 错误处理：连接状态与 socket 错误由 EcgClient 经信号回传，onConnectionStateChanged
 *           统一刷新按钮与输入框，onSocketError 在文本区追加错误原因。
 */
class MainWindow : public QWidget
{
    Q_OBJECT

public:
    /**
     * @brief 构造主窗口，加载 .ui 布局、创建客户端并连接按钮点击信号。
     * @param parent Qt 父窗口，作为顶层窗口使用时为 nullptr
     */
    explicit MainWindow(QWidget* parent = nullptr);

    /**
     * @brief 析构主窗口：停止网络线程并等待退出，worker 随线程结束释放，再释放 ui。
     */
    ~MainWindow() override;

    /**
     * @brief 按当前连接状态切换动作：未连接时发出 requestConnect，已连接时发出 requestDisconnect。
     * @pre   构造函数已完成 setupUi，conn_pushButton、ip_lineEdit 与 port_spinBox 均存在
     * @post  仅发出队列请求并禁用按钮防连点，按钮文字与可用状态由 onConnectionStateChanged 恢复
     */
    void onConnButtonClicked();

private slots:
    void appendToText(const QString& text);
    void onConnectionStateChanged(QAbstractSocket::SocketState state);
    void onSocketError(const QString& reason);

signals:
    void requestConnect(const QString& ip, quint16 port);
    void requestDisconnect();

private:
    QThread* thread_{};          ///< 网络线程，父对象为窗口，析构时 quit + wait
    EcgClient* ecg_client_{};    ///< worker，无父对象，随线程 finished 经 deleteLater 释放

    /// 最近一次由 EcgClient 信号回传的 socket 状态，仅 GUI 线程读写，用于决定按钮动作
    QAbstractSocket::SocketState connState_{QAbstractSocket::UnconnectedState};

    Ui::MainWindow* ui;          ///< .ui 生成的界面对象，构造时 new、析构时手动 delete
};

#endif // SIMECG_WS_MAINWINDOW_H
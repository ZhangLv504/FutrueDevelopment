#include "mainwindow.h"
#include "ui_MainWindow.h"

#include <QThread>
#include <QScrollBar>
#include <QAbstractSocket>

// 构造主窗口：加载界面、注册跨线程元类型、创建网络客户端并完成信号槽接线。
MainWindow::MainWindow(QWidget* parent)
    : QWidget(parent)
    , ui(new Ui::MainWindow)
{
    // 1) 先执行 setupUi 生成全部控件，之后才能按对象名访问输入框与按钮
    ui->setupUi(this);

    // 2) 状态枚举要经跨线程队列连接传递，未注册会丢弃信号；须在任何信号发射前完成
    qRegisterMetaType<QAbstractSocket::SocketState>("QAbstractSocket::SocketState");

    // 3) worker 不能带父对象（否则 moveToThread 失败），移入网络线程后随线程结束 deleteLater
    thread_ = new QThread(this);
    ecg_client_ = new EcgClient();
    ecg_client_->moveToThread(thread_);

    // 4) 界面 → worker：接收者在线程里，自动走队列连接
    connect(this, &MainWindow::requestConnect, ecg_client_, &EcgClient::connectToDevice);
    connect(this, &MainWindow::requestDisconnect, ecg_client_, &EcgClient::disConnectFromDevice);
    // 线程结束 → 在它自己的线程里删 worker，父子关系顺带释放 socket
    connect(thread_, &QThread::finished, ecg_client_, &QObject::deleteLater);
    thread_->start();

    // 5) worker → 界面：状态与错误都由网络线程回传，GUI 线程统一刷新按钮与文本区
    connect(ecg_client_, &EcgClient::sendMsgToWidget, this, &MainWindow::appendToText);
    connect(ecg_client_, &EcgClient::connectionStateChanged,
            this, &MainWindow::onConnectionStateChanged);
    connect(ecg_client_, &EcgClient::socketErrorOccurred, this, &MainWindow::onSocketError);

    // 6) 按钮点击 → 读取界面输入 → requestConnect 经队列连接进入网络线程
    connect(ui->conn_pushButton, &QPushButton::clicked, this, &MainWindow::onConnButtonClicked);
}

// 析构主窗口：先停止网络线程并等待其退出（worker 随 finished 释放），再释放 ui。
MainWindow::~MainWindow()
{
    thread_->quit();
    thread_->wait();
    delete ui;
}

// 从界面读取 IP 与端口发出连接请求；已连接时改为发出断开请求。
// 点击后立即禁用按钮防连点，按钮文字与可用状态统一由 onConnectionStateChanged 恢复。
void MainWindow::onConnButtonClicked()
{
    if (connState_ == QAbstractSocket::UnconnectedState)
    {
        ui->conn_pushButton->setEnabled(false);
        emit requestConnect(ui->ip_lineEdit->text(),
                    static_cast<quint16>(ui->port_spinBox->value()));
    }
    else if (connState_ == QAbstractSocket::ConnectedState)
    {
        ui->conn_pushButton->setEnabled(false);
        emit requestDisconnect();
    }
}

// 把单行文本追加到文本区，仅当原本位于底部附近时才自动滚动，避免打断用户上翻查看。
void MainWindow::appendToText(const QString& text)
{
    QScrollBar* bar = ui->plainTextEdit->verticalScrollBar();
    bool atBottom = bar->value() >= bar->maximum() - 2;

    ui->plainTextEdit->appendPlainText(text);

    if (atBottom) {  // 只在原本就在底部时才自动滚动
        bar->setValue(bar->maximum());
    }
}

// 按 socket 状态统一刷新按钮文字、按钮与输入框可用状态，并在建连/断开时追加提示文本。
void MainWindow::onConnectionStateChanged(QAbstractSocket::SocketState state)
{
    const QAbstractSocket::SocketState prev = connState_;
    connState_ = state;

    switch (state)
    {
    case QAbstractSocket::HostLookupState:
    case QAbstractSocket::ConnectingState:
        {
            ui->conn_pushButton->setEnabled(false);
            ui->conn_pushButton->setText(tr("连接中..."));
            ui->ip_lineEdit->setEnabled(false);
            ui->port_spinBox->setEnabled(false);
            break;
        }
    case QAbstractSocket::ConnectedState:
        {
            ui->conn_pushButton->setEnabled(true);
            ui->conn_pushButton->setText(tr("断开连接"));
            ui->ip_lineEdit->setEnabled(false);
            ui->port_spinBox->setEnabled(false);
            appendToText(tr("连接成功"));
            break;
        }
    case QAbstractSocket::ClosingState:
        {
            ui->conn_pushButton->setEnabled(false);
            ui->conn_pushButton->setText(tr("断开中..."));
            break;
        }
    case QAbstractSocket::UnconnectedState:
        {
            ui->conn_pushButton->setEnabled(true);
            ui->conn_pushButton->setText(tr("连接设备"));
            ui->ip_lineEdit->setEnabled(true);
            ui->port_spinBox->setEnabled(true);
            if (prev == QAbstractSocket::ConnectedState || prev == QAbstractSocket::ClosingState)
            {
                appendToText(tr("已断开连接"));
            }
            break;
        }
    default:
        break;
    }
}

// 在文本区追加 socket 错误原因，连接失败时按钮与输入框由随后到达的状态回调恢复。
void MainWindow::onSocketError(const QString& reason)
{
    appendToText(tr("连接错误：") + reason);
}

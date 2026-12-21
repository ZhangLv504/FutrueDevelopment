#include "main_window.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QSplitter>
#include <QStatusBar>
#include <QVBoxLayout>

namespace simess::ws
{
    MainWindow::MainWindow(const simess::core::PointTable& table, simess::core::RealtimeStore& store,
                           Collector& collector, QWidget* parent)
        : QMainWindow(parent), table_(table), store_(store), collector_(collector)
    {
        setWindowTitle(QStringLiteral("SimESS-WS"));

        deviceFilter_ = new QComboBox(this);
        deviceFilter_->addItem(QStringLiteral("全部设备"), QString());
        for (const simess::core::DeviceConfig& device : table_.devices)
        {
            if (device.protocol != simess::core::Protocol::ModbusTcp) continue;
            deviceFilter_->addItem(QString::fromStdString(device.deviceId + " " + device.name),
                                   QString::fromStdString(device.deviceId));
        }

        model_ = new PointTableModel(table_.points, store_, this);
        tableView_ = new QTableView(this);
        tableView_->setModel(model_);
        tableView_->setSelectionBehavior(QAbstractItemView::SelectRows);
        tableView_->setSelectionMode(QAbstractItemView::SingleSelection);
        tableView_->horizontalHeader()->setStretchLastSection(true);
        tableView_->verticalHeader()->setDefaultSectionSize(20);

        curve_ = new CurveWidget(this);
        control_ = new ControlPanel(store_, collector_, this);

        auto* rightPanel = new QWidget(this);
        auto* rightLayout = new QVBoxLayout(rightPanel);
        rightLayout->addWidget(curve_, 3);
        rightLayout->addWidget(control_, 2);

        auto* splitter = new QSplitter(Qt::Horizontal, this);
        splitter->addWidget(tableView_);
        splitter->addWidget(rightPanel);
        splitter->setStretchFactor(0, 3);
        splitter->setStretchFactor(1, 2);

        auto* topRow = new QHBoxLayout;
        topRow->addWidget(new QLabel(QStringLiteral("设备"), this));
        topRow->addWidget(deviceFilter_);
        topRow->addStretch();

        auto* central = new QWidget(this);
        auto* layout = new QVBoxLayout(central);
        layout->addLayout(topRow);
        layout->addWidget(splitter);
        setCentralWidget(central);

        statusLabel_ = new QLabel(this);
        statusBar()->addWidget(statusLabel_);

        connect(deviceFilter_, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                &MainWindow::onDeviceFilterChanged);
        connect(tableView_->selectionModel(), &QItemSelectionModel::currentChanged, this,
                &MainWindow::onCurrentChanged);

        timer_ = new QTimer(this);
        connect(timer_, &QTimer::timeout, this, &MainWindow::onRefresh);
        timer_->start(200);

        resize(1280, 720);
    }

    void MainWindow::onRefresh()
    {
        model_->refresh();
        curve_->update();
        control_->refresh();

        std::size_t online = 0;
        for (std::size_t i = 0; i < collector_.deviceCount(); ++i)
        {
            if (collector_.deviceOnline(i)) ++online;
        }

        const CollectorStats stats = collector_.stats();
        statusLabel_->setText(QStringLiteral("在线设备 %1/%2　请求 %3　响应 %4　超时 %5　异常 %6")
                                  .arg(online)
                                  .arg(collector_.deviceCount())
                                  .arg(stats.requests)
                                  .arg(stats.responses)
                                  .arg(stats.timeouts)
                                  .arg(stats.exceptions));
    }

    void MainWindow::onCurrentChanged(const QModelIndex& current, const QModelIndex&)
    {
        const std::size_t index = model_->pointIndex(current.row());
        if (index >= table_.points.size())
        {
            curve_->clearPoint();
            control_->clearPoint();
            return;
        }

        const simess::core::PointDef& point = table_.points[index];
        const std::size_t deviceIndex = collector_.deviceIndexOf(point.deviceId);
        const bool online = deviceIndex < collector_.deviceCount() && collector_.deviceOnline(deviceIndex);

        curve_->setPoint(index, QString::fromStdString(point.pointId + "  " + point.name), &store_);
        control_->setPoint(index, &point, online);
    }

    void MainWindow::onDeviceFilterChanged(int index)
    {
        model_->setDeviceFilter(deviceFilter_->itemData(index).toString());
        curve_->clearPoint();
        control_->clearPoint();
    }
}

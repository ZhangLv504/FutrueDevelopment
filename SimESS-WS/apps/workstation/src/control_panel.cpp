#include "control_panel.h"

#include <QHBoxLayout>
#include <QMetaObject>
#include <QVBoxLayout>

#include "interlock.h"

namespace simess::ws
{
    ControlPanel::ControlPanel(simess::core::RealtimeStore& store, Collector& collector, QWidget* parent)
        : QWidget(parent), store_(store), collector_(collector)
    {
        infoLabel_ = new QLabel(QStringLiteral("在左侧选择一个点"), this);
        infoLabel_->setWordWrap(true);

        valueInput_ = new QDoubleSpinBox(this);
        valueInput_->setDecimals(3);
        valueInput_->setRange(-1000000.0, 1000000.0);
        valueInput_->setEnabled(false);

        sendButton_ = new QPushButton(QStringLiteral("下发"), this);
        sendButton_->setEnabled(false);

        resultLabel_ = new QLabel(this);
        resultLabel_->setWordWrap(true);

        auto* inputRow = new QHBoxLayout;
        inputRow->addWidget(new QLabel(QStringLiteral("设定值"), this));
        inputRow->addWidget(valueInput_);
        inputRow->addWidget(sendButton_);

        auto* layout = new QVBoxLayout(this);
        layout->addWidget(infoLabel_);
        layout->addLayout(inputRow);
        layout->addWidget(resultLabel_);
        layout->addStretch();

        connect(sendButton_, &QPushButton::clicked, this, &ControlPanel::onSend);
    }

    ControlPanel::~ControlPanel()
    {
        if (worker_.joinable()) worker_.join();
    }

    void ControlPanel::setPoint(std::size_t pointIndex, const simess::core::PointDef* point, bool deviceOnline)
    {
        pointIndex_ = pointIndex;
        point_ = point;
        deviceOnline_ = deviceOnline;

        const bool writable = point != nullptr && point->writable;
        valueInput_->setEnabled(writable);
        sendButton_->setEnabled(writable);
        resultLabel_->clear();

        if (point != nullptr)
        {
            // 设定范围取该点自身限值，未配置时保持输入框默认范围
            if (point->limitLo && point->limitHi) valueInput_->setRange(*point->limitLo, *point->limitHi);
            else valueInput_->setRange(-1000000.0, 1000000.0);
        }
        refreshInfo();
    }

    void ControlPanel::clearPoint()
    {
        point_ = nullptr;
        valueInput_->setEnabled(false);
        sendButton_->setEnabled(false);
        infoLabel_->setText(QStringLiteral("在左侧选择一个点"));
        resultLabel_->clear();
    }

    void ControlPanel::refresh() { refreshInfo(); }

    void ControlPanel::refreshInfo()
    {
        if (point_ == nullptr) return;
        const simess::core::PointValue value = store_.read(pointIndex_);
        infoLabel_->setText(QStringLiteral("%1\n%2\n当前值 %3 %4，地址 %5，功能码 %6")
                                .arg(QString::fromStdString(point_->pointId))
                                .arg(QString::fromStdString(point_->name))
                                .arg(value.quality == simess::core::Quality::NotRefreshed
                                         ? QStringLiteral("--")
                                         : QString::number(value.value, 'f', 3))
                                .arg(QString::fromStdString(point_->unit))
                                .arg(point_->address)
                                .arg(point_->fc));
    }

    void ControlPanel::onSend()
    {
        if (point_ == nullptr) return;

        InterlockContext context;
        context.deviceOnline = deviceOnline_;
        context.quality = store_.read(pointIndex_).quality;

        const double value = valueInput_->value();
        const InterlockResult check = checkInterlock(*point_, value, context);
        if (!check.allowed)
        {
            resultLabel_->setStyleSheet(QStringLiteral("color: #c0392b;"));
            resultLabel_->setText(QStringLiteral("闭锁：%1").arg(QString::fromStdString(check.reason)));
            return;
        }

        sendButton_->setEnabled(false);
        resultLabel_->setStyleSheet(QString());
        resultLabel_->setText(QStringLiteral("下发中…"));

        const std::size_t index = pointIndex_;
        if (worker_.joinable()) worker_.join();
        // 下发会等待设备往返，放到后台线程，避免卡住界面
        worker_ = std::thread([this, index, value] {
            const ControlResult result = collector_.writePoint(index, value);
            const QString message = result.ok
                                        ? QStringLiteral("下发成功，回读 %1").arg(result.readback, 0, 'f', 3)
                                        : QStringLiteral("失败：%1").arg(QString::fromStdString(result.message));
            QMetaObject::invokeMethod(
                this, [this, message, ok = result.ok] { finishSend(message, ok); }, Qt::QueuedConnection);
        });
    }

    void ControlPanel::finishSend(const QString& message, bool ok)
    {
        resultLabel_->setStyleSheet(ok ? QStringLiteral("color: #27ae60;") : QStringLiteral("color: #c0392b;"));
        resultLabel_->setText(message);
        sendButton_->setEnabled(point_ != nullptr && point_->writable);
        refreshInfo();
    }
}

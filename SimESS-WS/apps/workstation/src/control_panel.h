#ifndef SIMESS_WS_CONTROL_PANEL_H
#define SIMESS_WS_CONTROL_PANEL_H

#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QWidget>
#include <thread>

#include "collector.h"
#include "simess/core/point_table.h"
#include "simess/core/realtime_store.h"

namespace simess::ws
{
    /// 控制面板：显示选中点、判定闭锁、异步下发控制命令
    class ControlPanel : public QWidget
    {
        Q_OBJECT

    public:
        ControlPanel(simess::core::RealtimeStore& store, Collector& collector, QWidget* parent = nullptr);
        ~ControlPanel() override;

        void setPoint(std::size_t pointIndex, const simess::core::PointDef* point, bool deviceOnline);
        void clearPoint();
        /// 刷新当前值显示，由主窗口定时调用
        void refresh();

    private slots:
        void onSend();

    private:
        void finishSend(const QString& message, bool ok);
        void refreshInfo();

        simess::core::RealtimeStore& store_;
        Collector& collector_;
        const simess::core::PointDef* point_ = nullptr;
        std::size_t pointIndex_ = 0;
        bool deviceOnline_ = false;
        std::thread worker_;

        QLabel* infoLabel_;
        QDoubleSpinBox* valueInput_;
        QPushButton* sendButton_;
        QLabel* resultLabel_;
    };
}

#endif // SIMESS_WS_CONTROL_PANEL_H

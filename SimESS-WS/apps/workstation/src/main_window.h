#ifndef SIMESS_WS_MAIN_WINDOW_H
#define SIMESS_WS_MAIN_WINDOW_H

#include <QComboBox>
#include <QLabel>
#include <QMainWindow>
#include <QTableView>
#include <QTimer>

#include "collector.h"
#include "control_panel.h"
#include "curve_widget.h"
#include "point_table_model.h"
#include "simess/core/point_table.h"
#include "simess/core/realtime_store.h"

namespace simess::ws
{
    class MainWindow : public QMainWindow
    {
        Q_OBJECT

    public:
        MainWindow(const simess::core::PointTable& table, simess::core::RealtimeStore& store, Collector& collector,
                   QWidget* parent = nullptr);

    private slots:
        void onRefresh();
        void onCurrentChanged(const QModelIndex& current, const QModelIndex& previous);
        void onDeviceFilterChanged(int index);

    private:
        const simess::core::PointTable& table_;
        simess::core::RealtimeStore& store_;
        Collector& collector_;

        QComboBox* deviceFilter_;
        PointTableModel* model_;
        QTableView* tableView_;
        CurveWidget* curve_;
        ControlPanel* control_;
        QLabel* statusLabel_;
        QTimer* timer_;
    };
}

#endif // SIMESS_WS_MAIN_WINDOW_H

#ifndef SIMESS_WS_POINT_TABLE_MODEL_H
#define SIMESS_WS_POINT_TABLE_MODEL_H

#include <QAbstractTableModel>
#include <QString>
#include <vector>

#include "simess/core/point_table.h"
#include "simess/core/realtime_store.h"

namespace simess::ws
{
    /// 点表实时列表：一次性拉取快照后无锁读取，避免逐格加锁
    class PointTableModel : public QAbstractTableModel
    {
        Q_OBJECT

    public:
        enum Column
        {
            PointIdColumn,
            NameColumn,
            ValueColumn,
            UnitColumn,
            QualityColumn,
            TimestampColumn,
            ColumnCount
        };

        PointTableModel(const std::vector<simess::core::PointDef>& points, simess::core::RealtimeStore& store,
                        QObject* parent = nullptr);

        int rowCount(const QModelIndex& parent = QModelIndex()) const override;
        int columnCount(const QModelIndex& parent = QModelIndex()) const override;
        QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
        QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

        /// 拉取最新快照并通知视图刷新
        void refresh();

        /// 按设备号过滤；传空字符串显示全部
        void setDeviceFilter(const QString& deviceId);

        /// 行对应的点表下标，行无效时返回 points.size()
        std::size_t pointIndex(int row) const;

    private:
        const std::vector<simess::core::PointDef>& points_;
        simess::core::RealtimeStore& store_;
        std::vector<simess::core::PointValue> snapshot_;
        std::vector<std::size_t> visible_;
    };
}

#endif // SIMESS_WS_POINT_TABLE_MODEL_H

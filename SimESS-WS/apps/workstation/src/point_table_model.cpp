#include "point_table_model.h"

#include <QDateTime>

namespace simess::ws
{
    namespace
    {
        QString qualityText(simess::core::Quality quality)
        {
            switch (quality)
            {
            case simess::core::Quality::NotRefreshed: return QStringLiteral("未刷新");
            case simess::core::Quality::Good: return QStringLiteral("有效");
            case simess::core::Quality::Invalid: return QStringLiteral("无效");
            case simess::core::Quality::CommLost: return QStringLiteral("通信中断");
            case simess::core::Quality::Manual: return QStringLiteral("人工置数");
            case simess::core::Quality::OutOfRange: return QStringLiteral("越限");
            }
            return QString();
        }
    }

    PointTableModel::PointTableModel(const std::vector<simess::core::PointDef>& points,
                                     simess::core::RealtimeStore& store, QObject* parent)
        : QAbstractTableModel(parent), points_(points), store_(store)
    {
        snapshot_ = store_.readRange(0, store_.pointCount());
        visible_.resize(points_.size());
        for (std::size_t i = 0; i < points_.size(); ++i) visible_[i] = i;
    }

    int PointTableModel::rowCount(const QModelIndex& parent) const
    {
        return parent.isValid() ? 0 : static_cast<int>(visible_.size());
    }

    int PointTableModel::columnCount(const QModelIndex& parent) const
    {
        return parent.isValid() ? 0 : ColumnCount;
    }

    QVariant PointTableModel::data(const QModelIndex& index, int role) const
    {
        if (!index.isValid() || role != Qt::DisplayRole) return QVariant();
        if (index.row() < 0 || static_cast<std::size_t>(index.row()) >= visible_.size()) return QVariant();

        const std::size_t point = visible_[static_cast<std::size_t>(index.row())];
        const simess::core::PointDef& def = points_[point];
        const simess::core::PointValue& value = point < snapshot_.size() ? snapshot_[point] : simess::core::PointValue{};

        switch (index.column())
        {
        case PointIdColumn: return QString::fromStdString(def.pointId);
        case NameColumn: return QString::fromStdString(def.name);
        case ValueColumn:
            return value.quality == simess::core::Quality::NotRefreshed ? QStringLiteral("--")
                                                                        : QString::number(value.value, 'f', 3);
        case UnitColumn: return QString::fromStdString(def.unit);
        case QualityColumn: return qualityText(value.quality);
        case TimestampColumn:
            return value.timestampMs > 0
                       ? QDateTime::fromMSecsSinceEpoch(value.timestampMs).toString(QStringLiteral("HH:mm:ss.zzz"))
                       : QStringLiteral("--");
        default: return QVariant();
        }
    }

    QVariant PointTableModel::headerData(int section, Qt::Orientation orientation, int role) const
    {
        if (role != Qt::DisplayRole || orientation != Qt::Horizontal) return QVariant();
        switch (section)
        {
        case PointIdColumn: return QStringLiteral("点号");
        case NameColumn: return QStringLiteral("名称");
        case ValueColumn: return QStringLiteral("数值");
        case UnitColumn: return QStringLiteral("单位");
        case QualityColumn: return QStringLiteral("质量");
        case TimestampColumn: return QStringLiteral("时标");
        default: return QVariant();
        }
    }

    void PointTableModel::refresh()
    {
        snapshot_ = store_.readRange(0, store_.pointCount());
        if (visible_.empty()) return;
        emit dataChanged(index(0, 0), index(static_cast<int>(visible_.size()) - 1, ColumnCount - 1));
    }

    void PointTableModel::setDeviceFilter(const QString& deviceId)
    {
        beginResetModel();
        visible_.clear();
        for (std::size_t i = 0; i < points_.size(); ++i)
        {
            if (deviceId.isEmpty() || QString::fromStdString(points_[i].deviceId) == deviceId) visible_.push_back(i);
        }
        endResetModel();
    }

    std::size_t PointTableModel::pointIndex(int row) const
    {
        if (row < 0 || static_cast<std::size_t>(row) >= visible_.size()) return points_.size();
        return visible_[static_cast<std::size_t>(row)];
    }
}

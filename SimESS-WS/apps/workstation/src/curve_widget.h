#ifndef SIMESS_WS_CURVE_WIDGET_H
#define SIMESS_WS_CURVE_WIDGET_H

#include <QString>
#include <QWidget>

#include "simess/core/realtime_store.h"

namespace simess::ws
{
    /// 选中点的历史曲线，用 QPainter 直接绘制，不引入第三方绘图库
    class CurveWidget : public QWidget
    {
        Q_OBJECT

    public:
        explicit CurveWidget(QWidget* parent = nullptr);

        void setPoint(std::size_t pointIndex, const QString& title, simess::core::RealtimeStore* store);
        void clearPoint();

    protected:
        void paintEvent(QPaintEvent* event) override;

    private:
        simess::core::RealtimeStore* store_ = nullptr;
        std::size_t pointIndex_ = 0;
        bool hasPoint_ = false;
        QString title_;
    };
}

#endif // SIMESS_WS_CURVE_WIDGET_H

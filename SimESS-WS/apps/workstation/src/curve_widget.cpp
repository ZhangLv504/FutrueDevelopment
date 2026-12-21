#include "curve_widget.h"

#include <QPainter>
#include <QPaintEvent>
#include <algorithm>
#include <vector>

namespace simess::ws
{
    CurveWidget::CurveWidget(QWidget* parent) : QWidget(parent)
    {
        setMinimumSize(360, 200);
    }

    void CurveWidget::setPoint(std::size_t pointIndex, const QString& title, simess::core::RealtimeStore* store)
    {
        pointIndex_ = pointIndex;
        title_ = title;
        store_ = store;
        hasPoint_ = store != nullptr;
        update();
    }

    void CurveWidget::clearPoint()
    {
        hasPoint_ = false;
        store_ = nullptr;
        update();
    }

    void CurveWidget::paintEvent(QPaintEvent* event)
    {
        QPainter painter(this);
        painter.fillRect(rect(), palette().window());

        if (!hasPoint_ || store_ == nullptr)
        {
            painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("在左侧选择一个点"));
            return;
        }

        const std::vector<simess::core::HistorySample> samples = store_->history(pointIndex_);
        if (samples.size() < 2)
        {
            painter.drawText(rect(), Qt::AlignCenter, QStringLiteral("等待数据…"));
            return;
        }

        double minimum = samples.front().value;
        double maximum = samples.front().value;
        for (const simess::core::HistorySample& sample : samples)
        {
            minimum = std::min(minimum, sample.value);
            maximum = std::max(maximum, sample.value);
        }
        // 上下留 5% 余量，曲线贴边时不好看也读不出极值
        const double margin = std::max((maximum - minimum) * 0.05, 1e-6);
        minimum -= margin;
        maximum += margin;

        const int left = 56;
        const int top = 28;
        const int right = width() - 12;
        const int bottom = height() - 20;
        const int plotWidth = std::max(right - left, 1);
        const int plotHeight = std::max(bottom - top, 1);

        painter.setPen(palette().mid().color());
        painter.drawRect(left, top, plotWidth, plotHeight);

        painter.setPen(palette().text().color());
        painter.drawText(8, top + 10, QString::number(maximum, 'f', 3));
        painter.drawText(8, bottom, QString::number(minimum, 'f', 3));
        painter.drawText(left, 18, title_);
        painter.drawText(left, bottom + 16, QStringLiteral("%1 个样本，最新 %2")
                                                 .arg(samples.size())
                                                 .arg(samples.back().value, 0, 'f', 3));

        QPolygonF line;
        line.reserve(static_cast<int>(samples.size()));
        for (std::size_t i = 0; i < samples.size(); ++i)
        {
            const double x = left + plotWidth * static_cast<double>(i) / static_cast<double>(samples.size() - 1);
            const double ratio = (samples[i].value - minimum) / (maximum - minimum);
            const double y = bottom - plotHeight * ratio;
            line.append(QPointF(x, y));
        }
        painter.setPen(QPen(palette().highlight().color(), 1.5));
        painter.drawPolyline(line);
    }
}

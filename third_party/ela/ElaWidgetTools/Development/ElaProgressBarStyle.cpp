#include "ElaProgressBarStyle.h"

#include <QPainter>
#include <QPainterPath>
#include <QStyleOption>
#include <QWidget>

#include "ElaTheme.h"

namespace
{
qreal surfaceRadius(const QStyleOption* option, const QWidget* widget)
{
    return widget && option && (option->state & QStyle::State_Horizontal)
        ? widget->property("ElaProgressSurfaceRadius").toReal()
        : 0;
}
}

ElaProgressBarStyle::ElaProgressBarStyle(QStyle* style)
{
    setProperty("busyStartValue", 0);
    setProperty("busyEndValue", 0);
    _themeMode = eTheme->getThemeMode();
    connect(eTheme, &ElaTheme::themeModeChanged, this, [=](ElaThemeType::ThemeMode themeMode) {
        _themeMode = themeMode;
    });
}

ElaProgressBarStyle::~ElaProgressBarStyle()
{
}

void ElaProgressBarStyle::drawSurface(const QStyleOptionProgressBar& option, QPainter* painter, const QWidget& widget, qreal radius) const
{
    const QRectF frame = subElementRect(SE_ProgressBarGroove, &option, &widget);
    if (frame.isEmpty())
    {
        return;
    }

    const bool busy = option.minimum == 0 && option.maximum == 0;
    qreal start = 0;
    qreal end = 0;
    if (busy)
    {
        start = qBound<qreal>(0, property("busyStartValue").toReal(), frame.width());
        end = qBound<qreal>(start, property("busyEndValue").toReal(), frame.width());
    }
    else
    {
        bool animated = false;
        const auto displayed = widget.property("ElaProgressSurfaceValue").toReal(&animated);
        const qreal value = animated ? displayed : option.progress;
        const qreal range = qreal(option.maximum) - option.minimum;
        const qreal fraction = range > 0 ? qBound<qreal>(0, (value - option.minimum) / range, 1)
                                        : qreal(value >= option.maximum);
        end = frame.width() * fraction;
    }

    const bool reverse = (option.direction == Qt::RightToLeft) != option.invertedAppearance;
    const QRectF span(frame.x() + (reverse ? frame.width() - end : start), frame.y(), end - start, frame.height());
    QPainterPath outline;
    outline.addRoundedRect(frame, radius, radius);
    QPainterPath accent;
    if (!span.isEmpty())
    {
        if (busy)
            accent.addRoundedRect(span, radius, radius);
        else
            accent.addRect(span);
        accent = accent.intersected(outline);
    }

    painter->save();
    painter->setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    painter->fillPath(outline, ElaThemeColor(_themeMode, BasicBase));
    painter->fillPath(accent, ElaThemeColor(_themeMode, PrimaryNormal));
    painter->setPen(QPen(ElaThemeColor(_themeMode, BasicBorder), 1));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(outline);

    if (option.textVisible)
    {
        const auto text = busy && option.text.isEmpty() ? widget.accessibleName() : option.text;
        const auto label = option.fontMetrics.elidedText(text, Qt::ElideRight, qMax(0, int(frame.width()) - 8));
        const auto paintLabel = [&](const QPainterPath& clip, const QColor& color) {
            if (clip.isEmpty())
                return;
            painter->save();
            painter->setClipPath(clip, Qt::IntersectClip);
            painter->setPen(color);
            painter->drawText(frame, Qt::AlignCenter, label);
            painter->restore();
        };
        paintLabel(outline.subtracted(accent), ElaThemeColor(_themeMode, BasicText));
        paintLabel(accent, ElaThemeColor(_themeMode, BasicTextInvert));
    }
    painter->restore();
}

void ElaProgressBarStyle::drawControl(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const
{
    switch (element)
    {
    case QStyle::CE_ProgressBar:
    {
        const auto radius = surfaceRadius(option, widget);
        if (const auto* progress = qstyleoption_cast<const QStyleOptionProgressBar*>(option); progress && radius > 0)
        {
            drawSurface(*progress, painter, *widget, radius);
            return;
        }
        break;
    }
    case QStyle::CE_ProgressBarLabel:
    {
        if (const QStyleOptionProgressBar* popt = qstyleoption_cast<const QStyleOptionProgressBar*>(option))
        {
            painter->save();
            painter->setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
            painter->setPen(ElaThemeColor(_themeMode, BasicText));
            painter->drawText(popt->rect, Qt::AlignCenter, popt->text);
            painter->restore();
        }
        return;
    }
    case QStyle::CE_ProgressBarGroove:
    {
        //背景轨道
        painter->save();
        painter->setRenderHints(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(ElaThemeColor(_themeMode, BasicChute));
        painter->drawRoundedRect(option->rect, 3, 3);
        painter->restore();
        return;
    }
    case QStyle::CE_ProgressBarContents:
    {
        //滑块
        const QStyleOptionProgressBar* popt = qstyleoption_cast<const QStyleOptionProgressBar*>(option);
        if (!popt)
        {
            break;
        }
        QRect contentRect = popt->rect;
        painter->save();
        painter->setRenderHints(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(ElaThemeColor(_themeMode, PrimaryNormal));
        const bool inverted = popt->invertedAppearance;
        bool reverse = popt->direction == Qt::RightToLeft;
        if (inverted)
        {
            reverse = !reverse;
        }
        if (popt->minimum == 0 && popt->maximum == 0)
        {
            //忙碌动画
            int startValue = this->property("busyStartValue").toInt();
            if (startValue < 0)
            {
                startValue = 0;
            }
            int endValue = this->property("busyEndValue").toInt();
            if (popt->state & QStyle::State_Horizontal)
            {
                if (endValue > contentRect.width())
                {
                    endValue = contentRect.width();
                }
                int busyWidth = endValue - startValue;
                if (reverse)
                {
                    painter->translate((contentRect.x() + contentRect.width()) / 2, contentRect.y());
                    painter->rotate(180);
                    painter->translate(-(contentRect.x() + contentRect.width()) / 2, -contentRect.y() - contentRect.height() * 0.90);
                }
                painter->drawRoundedRect(QRectF(startValue, contentRect.y(), busyWidth, contentRect.height()), 3, 3);
            }
            else
            {
                if (endValue > contentRect.height())
                {
                    endValue = contentRect.height();
                }
                int busyHeight = endValue - startValue;
                painter->drawRoundedRect(QRectF(contentRect.x(), contentRect.height() - endValue, contentRect.width(), busyHeight), 3, 3);
            }
        }
        else
        {
            qreal ratio = popt->progress / (qreal)(popt->maximum - popt->minimum);
            if (popt->state & QStyle::State_Horizontal)
            {
                if (reverse)
                {
                    painter->translate((contentRect.x() + contentRect.width()) / 2, contentRect.y());
                    painter->rotate(180);
                    painter->translate(-(contentRect.x() + contentRect.width()) / 2, -contentRect.y() - contentRect.height() * 0.90);
                }
                painter->drawRoundedRect(QRectF(contentRect.x(), contentRect.y(), contentRect.width() * ratio, contentRect.height()), 3, 3);
            }
            else
            {
                painter->drawRoundedRect(QRectF(contentRect.x(), contentRect.y() + contentRect.height() * (1 - ratio), contentRect.width(), contentRect.height() * ratio), 3, 3);
            }
        }
        painter->restore();
        return;
    }
    default:
    {
        break;
    }
    }
    QProxyStyle::drawControl(element, option, painter, widget);
}

QRect ElaProgressBarStyle::subElementRect(SubElement element, const QStyleOption* option, const QWidget* widget) const
{
    if ((element == SE_ProgressBarGroove || element == SE_ProgressBarContents || element == SE_ProgressBarLabel) &&
        surfaceRadius(option, widget) > 0)
    {
        return option->rect.adjusted(1, 1, -1, -1);
    }
    switch (element)
    {
    case QStyle::SE_ProgressBarGroove:
    case QStyle::SE_ProgressBarContents:
    {
        QRect textRect = subElementRect(SE_ProgressBarLabel, option, widget);
        const QStyleOptionProgressBar* popt = qstyleoption_cast<const QStyleOptionProgressBar*>(option);
        if (!popt)
        {
            break;
        }
        QRect contentRect = popt->rect;
        int width = contentRect.width();
        int height = contentRect.height();
        if (popt->state & QStyle::State_Horizontal)
        {
            contentRect.setTop(contentRect.top() + height * 0.45);
            contentRect.setBottom(contentRect.bottom() - height * 0.30);
            if (!(popt->minimum == 0 && popt->maximum == 0))
            {
                contentRect.setWidth(contentRect.width() - textRect.width());
            }
        }
        else
        {
            contentRect.setLeft(contentRect.left() + width * 0.375);
            contentRect.setRight(contentRect.right() - width * 0.375);
        }
        return contentRect;
    }
    default:
    {
        break;
    }
    }
    return QProxyStyle::subElementRect(element, option, widget);
}

#pragma once

#include "ElaTheme.h"
#include <QPainter>
#include <QVariant>
#include <QWidget>

inline bool elaShowsKeyboardFocus(const QWidget* widget)
{
    if (!widget || !widget->hasFocus() || !widget->isEnabled())
        return false;
    const auto input = widget->window()->property("ElaKeyboardFocus");
    return input.isValid() ? input.toBool() : widget->window()->testAttribute(Qt::WA_KeyboardFocusChange);
}

inline void elaDrawFocusOutline(QPainter& painter, const QRectF& area, qreal radius = 4)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::PrimaryNormal), 1.5));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(area.adjusted(.75, .75, -.75, -.75), radius, radius);
    painter.restore();
}

#include "ElaToggleSwitch.h"

#include <QEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>

#include "ElaTheme.h"
#include "private/ElaToggleSwitchPrivate.h"
ElaToggleSwitch::ElaToggleSwitch(QWidget* parent)
    : QWidget{parent}, d_ptr(new ElaToggleSwitchPrivate())
{
    Q_D(ElaToggleSwitch);
    d->q_ptr = this;
    setObjectName("ElaToggleSwitch");
    setMouseTracking(true);
    setFixedSize(44, 22);
    d->_circleCenterX = -1;
    d->_isToggled = false;
    d->_themeMode = eTheme->getThemeMode();
    setProperty("circleCenterX", 0.01);
    setProperty("circleRadius", 0.01);
    connect(eTheme, &ElaTheme::themeModeChanged, this, [=](ElaThemeType::ThemeMode themeMode) {
        d->_themeMode = themeMode;
        update();
    });
}

ElaToggleSwitch::~ElaToggleSwitch()
{
}

void ElaToggleSwitch::setIsToggled(bool isToggled)
{
    Q_D(ElaToggleSwitch);
    if (d->_isToggled == isToggled)
    {
        return;
    }
    d->_startPosAnimation(isToggled);
}

bool ElaToggleSwitch::getIsToggled() const
{
    return d_ptr->_isToggled;
}

void ElaToggleSwitch::setToggledImmediately(bool isToggled)
{
    Q_D(ElaToggleSwitch);
    if (d->_positionAnimation)
        d->_positionAnimation->stop();
    const bool changed = d->_isToggled != isToggled;
    d->_isToggled = isToggled;
    d->_circleCenterX = d->_targetCenterX(isToggled);
    setProperty("circleCenterX", d->_circleCenterX);
    update();
    if (changed)
        Q_EMIT toggled(isToggled);
}

bool ElaToggleSwitch::event(QEvent* event)
{
    Q_D(ElaToggleSwitch);
    switch (event->type())
    {
    case QEvent::Enter:
    {
        if (isEnabled())
        {
            d->_startRadiusAnimation(height() * 0.35);
        }
        break;
    }
    case QEvent::Leave:
    {
        if (isEnabled())
        {
            d->_startRadiusAnimation(height() * 0.3);
        }
        break;
    }
    case QEvent::MouseMove:
    {
        update();
        break;
    }
    default:
    {
        break;
    }
    }
    return QWidget::event(event);
}

void ElaToggleSwitch::mousePressEvent(QMouseEvent* event)
{
    Q_D(ElaToggleSwitch);
    d->_adjustCircleCenterX();
    d->_isLeftButtonPress = true;
    d->_lastMouseX = event->pos().x();
    d->_startRadiusAnimation(height() * 0.25);
    QWidget::mousePressEvent(event);
}

void ElaToggleSwitch::mouseReleaseEvent(QMouseEvent* event)
{
    Q_D(ElaToggleSwitch);
    d->_isLeftButtonPress = false;
    QWidget::mouseReleaseEvent(event);
    const bool toggled = d->_isMousePressMove ? d->_circleCenterX > width() / 2 : !d->_isToggled;
    d->_isMousePressMove = false;
    d->_startRadiusAnimation(height() * 0.35);
    d->_startPosAnimation(toggled);
}

void ElaToggleSwitch::mouseMoveEvent(QMouseEvent* event)
{
    Q_D(ElaToggleSwitch);
    if (d->_isLeftButtonPress)
    {
        d->_isMousePressMove = true;
        int moveX = event->pos().x() - d->_lastMouseX;
        d->_lastMouseX = event->pos().x();
        d->_circleCenterX += moveX;
        d->_adjustCircleCenterX();
    }
    QWidget::mouseMoveEvent(event);
}

void ElaToggleSwitch::paintEvent(QPaintEvent* event)
{
    Q_D(ElaToggleSwitch);
    QPainter painter(this);
    painter.save();
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    // 背景绘制
    const bool enabled = isEnabled();
    const bool hovered = enabled && underMouse();
    auto track = ElaThemeColor(d->_themeMode, BasicDisable);
    if (enabled)
        track = eTheme->getThemeColor(d->_themeMode, hovered ? ElaThemeType::BasicHover : ElaThemeType::BasicBase);
    if (d->_isToggled)
    {
        const auto accent = ElaThemeColor(d->_themeMode, PrimaryNormal);
        track = enabled ? accent : QColor((track.red() * 2 + accent.red()) / 3,
                                         (track.green() * 2 + accent.green()) / 3,
                                         (track.blue() * 2 + accent.blue()) / 3);
    }
    const auto border = enabled && d->_isToggled ? track
        : eTheme->getThemeColor(d->_themeMode, enabled ? ElaThemeType::BasicBorderDeep : ElaThemeType::BasicBorder);
    painter.setPen(QPen(border, 1.5));
    painter.setBrush(track);
    QPainterPath path;
    path.moveTo(width() - height() - d->_margin, height() - d->_margin);
    path.arcTo(QRectF(QPointF(width() - height() - d->_margin, d->_margin), QSize(height() - d->_margin * 2, height() - d->_margin * 2)), -90, 180);
    path.lineTo(height() / 2 + d->_margin, d->_margin);
    path.arcTo(QRectF(QPointF(d->_margin, d->_margin), QSize(height() - d->_margin * 2, height() - d->_margin * 2)), 90, 180);
    path.lineTo(width() - height() - d->_margin, height() - d->_margin);
    path.closeSubpath();
    painter.drawPath(path);

    // 圆心绘制
    painter.setPen(Qt::NoPen);
    auto thumb = enabled ? ElaThemeType::ToggleSwitchNoToggledCenter : ElaThemeType::BasicTextDisable;
    if (d->_isToggled)
    {
        if (d->_themeMode == ElaThemeType::Dark)
        {
            thumb = enabled ? ElaThemeType::BasicText : ElaThemeType::BasicTextDisable;
            painter.setPen(QPen(ElaThemeColor(d->_themeMode, BasicBorder), 1.0));
        }
        else
        {
            thumb = enabled ? ElaThemeType::BasicTextInvert : ElaThemeType::DialogBase;
            if (!enabled)
                painter.setPen(QPen(ElaThemeColor(d->_themeMode, BasicBorderDeep), 1.0));
        }
    }
    painter.setBrush(eTheme->getThemeColor(d->_themeMode, thumb));
    if (d->_circleRadius == 0)
    {
        d->_circleRadius = hovered ? height() * 0.35 : height() * 0.3;
    }
    if (d->_isLeftButtonPress)
    {
        painter.drawEllipse(QPointF(d->_circleCenterX, height() / 2), d->_circleRadius, d->_circleRadius);
    }
    else
    {
        if (d->_circleCenterX == -1)
        {
            d->_circleCenterX = d->_targetCenterX(d->_isToggled);
        }
        painter.drawEllipse(QPointF(d->_circleCenterX, height() / 2), d->_circleRadius, d->_circleRadius);
    }
    painter.restore();
}

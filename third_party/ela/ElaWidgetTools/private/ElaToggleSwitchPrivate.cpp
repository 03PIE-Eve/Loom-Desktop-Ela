#include "ElaToggleSwitchPrivate.h"

#include <QPropertyAnimation>

#include "ElaToggleSwitch.h"
ElaToggleSwitchPrivate::ElaToggleSwitchPrivate(QObject* parent)
    : QObject{parent}
{
}

ElaToggleSwitchPrivate::~ElaToggleSwitchPrivate()
{
}

qreal ElaToggleSwitchPrivate::_targetCenterX(bool isToggle) const
{
    Q_Q(const ElaToggleSwitch);
    const qreal left = q->height() / 2;
    return isToggle ? q->width() - left - _margin * 2 : left;
}

void ElaToggleSwitchPrivate::_startPosAnimation(bool isToggle)
{
    Q_Q(ElaToggleSwitch);
    if (_positionAnimation)
        _positionAnimation->stop();
    if (_circleCenterX == -1)
    {
        _circleCenterX = _targetCenterX(_isToggled);
    }
    QPropertyAnimation* circleAnimation = new QPropertyAnimation(q, "circleCenterX", q);
    _positionAnimation = circleAnimation;
    circleAnimation->setStartValue(_circleCenterX);
    circleAnimation->setEndValue(_targetCenterX(isToggle));
    circleAnimation->setEasingCurve(QEasingCurve::InOutSine);
    connect(circleAnimation, &QPropertyAnimation::valueChanged, q, [this, q](const QVariant& value) {
        _circleCenterX = value.toReal();
        q->update();
    });
    circleAnimation->start(QAbstractAnimation::DeleteWhenStopped);
    _isToggled = isToggle;
    q->update();
    Q_EMIT q->toggled(isToggle);
}

void ElaToggleSwitchPrivate::_startRadiusAnimation(qreal endRadius)
{
    Q_Q(ElaToggleSwitch);
    if (_circleRadius == 0)
    {
        _circleRadius = q->height() * 0.3;
    }
    QPropertyAnimation* circleRadiusAnimation = new QPropertyAnimation(q, "circleRadius", q);
    circleRadiusAnimation->setEasingCurve(QEasingCurve::InOutSine);
    circleRadiusAnimation->setStartValue(_circleRadius);
    circleRadiusAnimation->setEndValue(endRadius);
    connect(circleRadiusAnimation, &QPropertyAnimation::valueChanged, q, [this, q](const QVariant& value) {
        _circleRadius = value.toReal();
        q->update();
    });
    circleRadiusAnimation->start(QAbstractAnimation::DeleteWhenStopped);
}

void ElaToggleSwitchPrivate::_adjustCircleCenterX()
{
    Q_Q(ElaToggleSwitch);
    if (_circleCenterX > q->width() - q->height() / 2 - _margin * 2)
    {
        _circleCenterX = q->width() - q->height() / 2 - _margin * 2;
    }
    if (_circleCenterX < q->height() / 2)
    {
        _circleCenterX = q->height() / 2;
    }
}

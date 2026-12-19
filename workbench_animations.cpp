/** @file workbench_animations.cpp
 * @brief 管理标签栏、进度环、进度条的可复用动画，沿用原控件及其交互与绘制代码。
 */
#include <ElaProgressBarPrivate.h>
#include <ElaProgressRingPrivate.h>
#include <ElaTabBar.h>
#include <ElaTabBarPrivate.h>
#include <ElaTabBarStyle.h>
#include <QPropertyAnimation>

ElaProgressBarPrivate::ElaProgressBarPrivate(QObject* parent) : QObject(parent) {}

/** @brief 外层进度条先释放样式。样式是动画的目标，动画本身由此处释放。 */
ElaProgressBarPrivate::~ElaProgressBarPrivate()
{
    delete _busyAnimation;
}

ElaProgressRingPrivate::ElaProgressRingPrivate(QObject* parent) : QObject(parent) {}

/** @brief 角度与弧长分别驱动，二者均可在运行中随进度环释放。 */
ElaProgressRingPrivate::~ElaProgressRingPrivate()
{
    delete _busyStartDegAnimation;
    delete _busyContentDegAnimation;
}

/** @brief 让标签栏私有对象拥有平滑滚动动画。 */
ElaTabBarPrivate::ElaTabBarPrivate(QObject* parent)
    : QObject(parent), _scrollAnimation(new QPropertyAnimation(this, "pScrollOffset", this))
{
    _pScrollOffset = 0;
    _pTargetScrollOffset = 0;
    _scrollAnimation->setEasingCurve(QEasingCurve::OutCubic);
    _scrollAnimation->setDuration(200);
}

ElaTabBarPrivate::~ElaTabBarPrivate() = default;

/** @brief 连续滚动时从当前可见位置过渡至最新目标。 */
void ElaTabBarPrivate::startScrollAnimation()
{
    _scrollAnimation->stop();
    if (qFuzzyCompare(getScrollOffset(), getTargetScrollOffset())) return;
    _scrollAnimation->setStartValue(getScrollOffset());
    _scrollAnimation->setEndValue(getTargetScrollOffset());
    _scrollAnimation->start();
}

/** @brief 插入或移除标签后用新宽度约束偏移，不能让旧动画写回过期位置。 */
void ElaTabBarPrivate::restoreScrollOffset(qreal offset)
{
    _scrollAnimation->stop();
    const int overhang = q_ptr->count() * _style->getTabSize().width() - q_ptr->width();
    const auto target = qBound(qreal(0), offset, qreal(qMax(0, overhang)));
    setTargetScrollOffset(target);
    setScrollOffset(target);
}

/** @file workbench_scrollbar.cpp
 * @brief 沿用现有滚动条接口和几何、滚轮及配色策略，明确样式与动画的所有权。
 */
#include <ElaScrollBar.h>
#include <ElaMenu.h>
#include <ElaScrollBarPrivate.h>
#include <ElaScrollBarStyle.h>
#include <QContextMenuEvent>
#include <QPointer>
#include <QPropertyAnimation>
#include <QTimer>

ELA_PROPERTY_Q_CPP(ElaScrollBar, bool, IsAnimation)
ELA_PROPERTY_Q_CPP(ElaScrollBar, qreal, SpeedLimit)

/** @brief 计时器、样式和重复使用的滚动动画都随滚动条释放。 */
ElaScrollBar::ElaScrollBar(QWidget* parent)
    : QScrollBar(parent), d_ptr(QSharedPointer<ElaScrollBarPrivate>::create())
{
    Q_D(ElaScrollBar);
    d->q_ptr = this;
    setObjectName(QStringLiteral("ElaScrollBar"));
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    setSingleStep(1);
    d->_pTargetMaximum = 0;
    d->_pSpeedLimit = 20;
    d->_pIsAnimation = false;
    auto* appearance = new ElaScrollBarStyle;
    appearance->setParent(this);
    appearance->setScrollBar(this);
    setStyle(appearance);

    auto* slide = new QPropertyAnimation(this, "value", this);
    d->_slideSmoothAnimation = slide;
    slide->setDuration(300);
    slide->setEasingCurve(QEasingCurve::OutSine);
    connect(slide, &QPropertyAnimation::finished, d, [this, d] { d->_scrollValue = value(); });
    connect(this, &QScrollBar::rangeChanged, d, &ElaScrollBarPrivate::onRangeChanged);

    d->_expandTimer = new QTimer(this);
    d->_expandTimer->setSingleShot(true);
    d->_expandTimer->setInterval(350);
    connect(d->_expandTimer, &QTimer::timeout, d, [this, d, appearance] {
        d->_isExpand = underMouse();
        appearance->startExpandAnimation(d->_isExpand);
    });
}

ElaScrollBar::ElaScrollBar(Qt::Orientation axis, QWidget* parent) : ElaScrollBar(parent)
{
    setOrientation(axis);
}

/** @brief 悬浮滚动条只借用滚动区中的原滚动条，双向同步数值。 */
ElaScrollBar::ElaScrollBar(QScrollBar* source, QAbstractScrollArea* area) : ElaScrollBar(area)
{
    if (!source || !area) {
        qCritical("A floating scroll bar requires an area and a scroll bar.");
        return;
    }
    Q_D(ElaScrollBar);
    d->_originScrollBar = source;
    connect(source, &QObject::destroyed, d, [this, d] {
        d->_originScrollBar = nullptr;
        if (auto* area = parentWidget()) area->removeEventFilter(this);
        hide();
    });
    d->_originScrollArea = area;
    setOrientation(source->orientation());
    if (orientation() == Qt::Vertical) area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    else area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    d->_initAllConfig();
    area->installEventFilter(this);
    connect(source, &QScrollBar::valueChanged, this, &QScrollBar::setValue);
    connect(this, &QScrollBar::valueChanged, source, &QScrollBar::setValue);
    connect(source, &QScrollBar::rangeChanged, d, [d](int low, int high) {
        d->_handleScrollBarRangeChanged(low, high);
    });
}

/** @brief 先断开样式借用，避免删除样式表代理或把可复用动画留到目标销毁后。 */
ElaScrollBar::~ElaScrollBar()
{
    Q_D(ElaScrollBar);
    d->_slideSmoothAnimation->stop();
    d->_expandTimer->stop();
    setStyle(nullptr);
}

bool ElaScrollBar::event(QEvent* event)
{
    Q_D(ElaScrollBar);
    const auto type = event->type();
    if (type == QEvent::Enter || type == QEvent::Leave) {
        d->_expandTimer->stop();
        if ((type == QEvent::Enter) != d->_isExpand) d->_expandTimer->start();
    }
    return QScrollBar::event(event);
}

bool ElaScrollBar::eventFilter(QObject* source, QEvent* event)
{
    Q_D(ElaScrollBar);
    const auto type = event->type();
    if (d->_originScrollBar && source == d->_originScrollArea &&
        (type == QEvent::Show || type == QEvent::LayoutRequest || type == QEvent::Resize))
        d->_handleScrollBarGeometry();
    return QScrollBar::eventFilter(source, event);
}

void ElaScrollBar::mousePressEvent(QMouseEvent* event)
{
    d_ptr->_slideSmoothAnimation->stop();
    QScrollBar::mousePressEvent(event);
    d_ptr->_scrollValue = value();
}

void ElaScrollBar::mouseMoveEvent(QMouseEvent* event)
{
    d_ptr->_slideSmoothAnimation->stop();
    QScrollBar::mouseMoveEvent(event);
    d_ptr->_scrollValue = value();
}

void ElaScrollBar::mouseReleaseEvent(QMouseEvent* event)
{
    d_ptr->_slideSmoothAnimation->stop();
    QScrollBar::mouseReleaseEvent(event);
    d_ptr->_scrollValue = value();
}

void ElaScrollBar::wheelEvent(QWheelEvent* event)
{
    Q_D(ElaScrollBar);
    if (d->_slideSmoothAnimation->state() == QAbstractAnimation::Stopped) d->_scrollValue = value();
    const auto delta = event->angleDelta();
    const int steps = delta.y() ? delta.y() : delta.x();
    if ((steps > 0 && value() == minimum()) || (steps < 0 && value() == maximum()))
        return QScrollBar::wheelEvent(event);
    d->_scroll(event->modifiers(), steps);
    event->accept();
}

void ElaScrollBar::contextMenuEvent(QContextMenuEvent* event)
{
    using Symbol = ElaIconType::IconName;
    const bool xAxis = orientation() == Qt::Horizontal;
    const int coordinate = xAxis ? event->pos().x() : event->pos().y();
    QPointer<ElaMenu> popup = new ElaMenu(this);
    popup->setMenuItemHeight(27);
    const auto target = popup->addElaIconAction(ElaIconType::UpDownLeftRight, tr("滚动到此处"));
    connect(target, &QAction::triggered, this, [this, coordinate] {
        setValue(d_ptr->_pixelPosToRangeValue(coordinate));
    });
    const auto add = [this, popup](Symbol icon, const QString& title, SliderAction action) {
        connect(popup->addElaIconAction(icon, title), &QAction::triggered, this, [this, action] { triggerAction(action); });
    };
    popup->addSeparator();
    add(xAxis ? ElaIconType::ArrowLeftToLine : ElaIconType::ArrowUpToLine, xAxis ? tr("左边缘") : tr("顶端"), SliderToMinimum);
    add(xAxis ? ElaIconType::ArrowRightToLine : ElaIconType::ArrowDownToLine, xAxis ? tr("右边缘") : tr("底部"), SliderToMaximum);
    popup->addSeparator();
    add(xAxis ? ElaIconType::AnglesLeft : ElaIconType::AnglesUp, xAxis ? tr("向左翻页") : tr("向上翻页"), SliderPageStepSub);
    add(xAxis ? ElaIconType::AnglesRight : ElaIconType::AnglesDown, xAxis ? tr("向右翻页") : tr("向下翻页"), SliderPageStepAdd);
    popup->addSeparator();
    add(xAxis ? ElaIconType::AngleLeft : ElaIconType::AngleUp, xAxis ? tr("向左滚动") : tr("向上滚动"), SliderSingleStepSub);
    add(xAxis ? ElaIconType::AngleRight : ElaIconType::AngleDown, xAxis ? tr("向右滚动") : tr("向下滚动"), SliderSingleStepAdd);
    popup->exec(event->globalPos());
    delete popup.data();
}

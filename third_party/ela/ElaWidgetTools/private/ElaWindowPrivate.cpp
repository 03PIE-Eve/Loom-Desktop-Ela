#include "ElaWindowPrivate.h"

#include "ElaAppBarPrivate.h"
#include "ElaApplication.h"
#include "ElaCentralStackedWidget.h"
#include "ElaNavigationBar.h"
#include "ElaTheme.h"
#include "ElaThemeAnimationWidget.h"
#include "ElaWindow.h"
#include <QApplication>
#include <QPointer>
#include <QPropertyAnimation>
#include <QTimer>
#include <QVBoxLayout>
#include <QtMath>
ElaWindowPrivate::ElaWindowPrivate(QObject* parent)
    : QObject{parent}
{
}

ElaWindowPrivate::~ElaWindowPrivate()
{
}

void ElaWindowPrivate::onNavigationButtonClicked()
{
    if (_isNavigationBarFloat)
    {
        return;
    }
    auto currentDisplayMode = _navigationBar->getDisplayMode();
    if (currentDisplayMode == ElaNavigationType::Minimal)
    {
        _isNavigationDisplayModeChanged = false;
        _resetWindowLayout(true);
        _navigationBar->setIsTransparent(false);
        _navigationBar->setDisplayMode(ElaNavigationType::Maximal, false);
        _navigationBar->move(-_navigationBar->width(), _navigationBar->pos().y());
        _navigationBar->resize(_navigationBar->width(), _navigationCenterStackedWidget->height() + 1);
        QPropertyAnimation* navigationMoveAnimation = new QPropertyAnimation(_navigationBar, "pos");
        connect(navigationMoveAnimation, &QPropertyAnimation::finished, this, [=]() {
            _isNavigationBarExpanded = true;
        });
        navigationMoveAnimation->setEasingCurve(QEasingCurve::OutCubic);
        navigationMoveAnimation->setDuration(225);
        navigationMoveAnimation->setStartValue(_navigationBar->pos());
        navigationMoveAnimation->setEndValue(QPoint(0, 0));
        navigationMoveAnimation->start(QAbstractAnimation::DeleteWhenStopped);
        _isNavigationBarFloat = true;
    }
    else
    {
        if (currentDisplayMode == ElaNavigationType::Compact)
        {
            _navigationBar->setDisplayMode(ElaNavigationType::Maximal);
        }
        else
        {
            _navigationBar->setDisplayMode(ElaNavigationType::Compact);
        }
    }
}

void ElaWindowPrivate::onWMWindowClickedEvent(const QVariantMap& data)
{
    ElaAppBarType::WMMouseActionType actionType = data.value("WMClickType").value<ElaAppBarType::WMMouseActionType>();
    if (actionType == ElaAppBarType::WMLBUTTONDBLCLK || actionType == ElaAppBarType::WMLBUTTONUP)
    {
        if (ElaApplication::containsCursorToItem(_navigationBar))
        {
            return;
        }
        if (_isNavigationBarExpanded)
        {
            QPropertyAnimation* navigationMoveAnimation = new QPropertyAnimation(_navigationBar, "pos");
            connect(navigationMoveAnimation, &QPropertyAnimation::valueChanged, this, [=]() {
                if (_isNavigationDisplayModeChanged)
                {
                    _isNavigationBarFloat = false;
                    _resetWindowLayout(false);
                    navigationMoveAnimation->deleteLater();
                }
            });
            connect(navigationMoveAnimation, &QPropertyAnimation::finished, this, [=]() {
                if (!_isNavigationDisplayModeChanged)
                {
                    _navigationBar->setDisplayMode(ElaNavigationType::Minimal, false);
                    _resetWindowLayout(false);
                }
                _isNavigationBarFloat = false;
            });
            navigationMoveAnimation->setEasingCurve(QEasingCurve::OutCubic);
            navigationMoveAnimation->setDuration(225);
            navigationMoveAnimation->setStartValue(_navigationBar->pos());
            navigationMoveAnimation->setEndValue(QPoint(-_navigationBar->width(), 0));
            navigationMoveAnimation->start(QAbstractAnimation::DeleteWhenStopped);
            _isNavigationBarExpanded = false;
        }
    }
}

void ElaWindowPrivate::onThemeReadyChange()
{
    Q_Q(ElaWindow);
    // 主题变更绘制窗口
    switch (eApp->getWindowDisplayMode(q))
    {
    case ElaApplicationType::Normal:
    case ElaApplicationType::ElaMica:
    {
        _appBar->setIsOnlyAllowMinAndClose(true);
        if (!_animationWidget)
        {
            QPoint centerPos = q->mapFromGlobal(QCursor::pos());
            _animationWidget = new ElaThemeAnimationWidget(q);
            connect(_animationWidget, &ElaThemeAnimationWidget::animationFinished, this, [=]() {
                _appBar->setIsOnlyAllowMinAndClose(false);
                _animationWidget = nullptr;
            });
            _animationWidget->move(0, 0);
            _animationWidget->setOldWindowBackground(q->grab(q->rect()).toImage());
            if (eTheme->getThemeMode() == ElaThemeType::Light)
            {
                eTheme->setThemeMode(ElaThemeType::Dark);
            }
            else
            {
                eTheme->setThemeMode(ElaThemeType::Light);
            }

            _animationWidget->setCenter(centerPos);
            qreal topLeftDis = _distance(centerPos, QPoint(0, 0));
            qreal topRightDis = _distance(centerPos, QPoint(q->width(), 0));
            qreal bottomLeftDis = _distance(centerPos, QPoint(0, q->height()));
            qreal bottomRightDis = _distance(centerPos, QPoint(q->width(), q->height()));
            QList<qreal> disList{topLeftDis, topRightDis, bottomLeftDis, bottomRightDis};
            std::sort(disList.begin(), disList.end());
            _animationWidget->setEndRadius(disList[3]);
            _animationWidget->resize(q->width(), q->height());
            _animationWidget->startAnimation(_pThemeChangeTime);
        }
        break;
    }
    default:
    {
        if (eTheme->getThemeMode() == ElaThemeType::Light)
        {
            eTheme->setThemeMode(ElaThemeType::Dark);
        }
        else
        {
            eTheme->setThemeMode(ElaThemeType::Light);
        }
        break;
    }
    }
}

void ElaWindowPrivate::onThemeModeChanged(ElaThemeType::ThemeMode themeMode)
{
    Q_Q(ElaWindow);
    _themeMode = themeMode;
    if (_pWindowPaintMode == ElaWindowType::PaintMode::Movie)
    {
        if (_windowPaintMovie->state() == QMovie::Running)
        {
            _windowPaintMovie->stop();
        }
        _windowPaintMovie->setFileName(_themeMode == ElaThemeType::Light ? _lightWindowMoviePath : _darkWindowMoviePath);
        _windowPaintMovie->start();
    }
    q->update();
}

void ElaWindowPrivate::onWindowDisplayModeChanged()
{
    Q_Q(ElaWindow);
    if (_windowPaintMovie->state() == QMovie::Running)
    {
        _windowPaintMovie->stop();
    }
    if (eApp->getWindowDisplayMode(q) == ElaApplicationType::Normal && _pWindowPaintMode == ElaWindowType::Movie)
    {
        _windowPaintMovie->setFileName(_themeMode == ElaThemeType::Light ? _lightWindowMoviePath : _darkWindowMoviePath);
        _windowPaintMovie->start();
    }
    q->update();
}

void ElaWindowPrivate::onNavigationNodeClicked(ElaNavigationType::NavigationNodeType nodeType, QString nodeKey, bool isRouteBack)
{
    if (!_navigationBar->isNodePresentable(nodeKey))
        return;
    QWidget* page = _routeMap.value(nodeKey);
    if (!page)
    {
        // 页脚没有绑定页面
        return;
    }
    int nodeIndex = _navigationCenterStackedWidget->getContainerStackedWidget()->indexOf(page);
    if (_navigationTargetIndex == nodeIndex || _navigationCenterStackedWidget->getContainerStackedWidget()->count() <= nodeIndex)
    {
        return;
    }
    const auto current = _navigationCenterStackedWidget->getContainerStackedWidget()->currentWidget();
    const auto currentKey = current ? current->property("ElaPageKey").toString() : QString{};
    const bool controlled =
        _navigationBar->nodeUsesPresentation(nodeKey) || _navigationBar->nodeUsesPresentation(currentKey);
    _navigationTargetIndex = nodeIndex;
    _navigationCenterStackedWidget->doWindowStackSwitch(controlled ? ElaWindowType::None : _pStackSwitchMode, nodeIndex,
                                                        isRouteBack);
}

void ElaWindowPrivate::onNavigationNodeAdded(ElaNavigationType::NavigationNodeType nodeType, QString nodeKey, QWidget* page)
{
    if (nodeType == ElaNavigationType::CategoryNode)
    {
        return;
    }
    _routeMap.insert(nodeKey, page);
    if (page)
    {
        const auto previous = _navigationCenterStackedWidget->getContainerStackedWidget()->currentWidget();
        const bool emptyCurrent = previous && previous->objectName() == "ElaEmptyWorkbench";
        bool firstPresented = _navigationBar->isNodePresentable(nodeKey);
        for (auto it = _routeMap.cbegin(); firstPresented && it != _routeMap.cend(); ++it)
            if (it.key() != nodeKey && it.value() && _navigationBar->isNodePresentable(it.key()))
                firstPresented = false;
        if (!_navigationBar->isNodePresentable(nodeKey) &&
            !_navigationCenterStackedWidget->getContainerStackedWidget()->currentWidget())
            q_ptr->showEmptyWorkbench();
        _navigationCenterStackedWidget->getContainerStackedWidget()->addWidget(page);
        if (firstPresented && emptyCurrent) {
            _navigationBar->clearNavigationSelection();
            _navigationBar->navigation(nodeKey, false);
        }
    }
}

void ElaWindowPrivate::onNavigationNodeRemoved(ElaNavigationType::NavigationNodeType nodeType, QString nodeKey)
{
    Q_Q(ElaWindow);
    const QPointer<ElaWindowPrivate> alive(this);
    if (!_routeMap.contains(nodeKey))
    {
        return;
    }
    const QPointer<QWidget> page(_routeMap.value(nodeKey));
    _navigationCenterStackedWidget->cancelWindowStackSwitch();
    if (!alive)
        return;
    const QPointer<QWidget> current(_navigationCenterStackedWidget->getContainerStackedWidget()->currentWidget());
    if (current == page || (current && !_navigationBar->isNodePresentable(current->property("ElaPageKey").toString())))
        q->showEmptyWorkbench();
    else if (current && _navigationCenterStackedWidget->getContainerStackedWidget()->indexOf(current) >= 0 &&
             _navigationBar->isNodePresentable(current->property("ElaPageKey").toString()))
        // 取消动画已移除 finished 的恢复回调；只恢复仍合法的当前页，不能展示 Held。
        current->show();
    if (!alive)
        return;
    _routeMap.remove(nodeKey);
    _pageMetaMap.remove(nodeKey);
    if (page)
        _navigationCenterStackedWidget->getContainerStackedWidget()->removeWidget(page);
    if (!alive)
        return;
    QWidget* currentWidget = _navigationCenterStackedWidget->getContainerStackedWidget()->currentWidget();
    if (currentWidget)
    {
        q->navigation(currentWidget->property("ElaPageKey").toString());
    }
}

void ElaWindowPrivate::onNavigationRouterStateChanged(const QString& domainName, ElaActionCommanderType::CommanderState state)
{
    if (domainName != "ElaWidgetToolsAction")
    {
        return;
    }
    switch (state)
    {
    case ElaActionCommanderType::UndoValid:
    {
        _appBar->setRouteBackButtonEnable(true);
        break;
    }
    case ElaActionCommanderType::UndoInvalid:
    {
        _appBar->setRouteBackButtonEnable(false);
        break;
    }
    case ElaActionCommanderType::RedoValid:
    {
        _appBar->setRouteForwardButtonEnable(true);
        break;
    }
    case ElaActionCommanderType::RedoInvalid:
    {
        _appBar->setRouteForwardButtonEnable(false);
        break;
    }
    }
}

qreal ElaWindowPrivate::_distance(QPoint point1, QPoint point2)
{
    return std::sqrt((point1.x() - point2.x()) * (point1.x() - point2.x()) + (point1.y() - point2.y()) * (point1.y() - point2.y()));
}

void ElaWindowPrivate::_resetWindowLayout(bool isAnimation)
{
    if (isAnimation)
    {
        if (_workbenchNavigationDivider)
            _workbenchNavigationDivider->hide();
        while (auto* item = _centerLayout->takeAt(0))
            delete item;
    }
    else
    {
        if (_centerLayout->count() == 0)
        {
            _navigationBar->setIsTransparent(true);
            _navigationBar->setDisplayMode(ElaNavigationType::Minimal, false);
            _centerLayout->addWidget(_navigationBar);
            if (_workbenchNavigationDivider)
            {
                _centerLayout->addWidget(_workbenchNavigationDivider);
                _workbenchNavigationDivider->setVisible(_isNavigationEnable);
            }
            auto workbench = q_func()->findChild<QWidget*>("ElaWorkbenchContainer");
            _centerLayout->addWidget(workbench ? workbench : _navigationCenterStackedWidget);
        }
    }
}

void ElaWindowPrivate::_doNavigationDisplayModeChange()
{
    Q_Q(ElaWindow);
    if (!_isNavigationEnable || !_isInitFinished)
    {
        return;
    }
    if (_pNavigationBarDisplayMode == ElaNavigationType::Minimal)
    {
        _resetWindowLayout(false);
    }
    if (_pNavigationBarDisplayMode == ElaNavigationType::Auto)
    {
        _isNavigationDisplayModeChanged = true;
        _isNavigationBarFloat = false;
        _resetWindowLayout(false);
        int width = q->centralWidget()->width();
        if (width >= 850 && _currentNavigationBarDisplayMode != ElaNavigationType::Maximal)
        {
            _navigationBar->setDisplayMode(ElaNavigationType::Maximal);
            _currentNavigationBarDisplayMode = ElaNavigationType::Maximal;
        }
        else if (width >= 550 && width < 850 && _currentNavigationBarDisplayMode != ElaNavigationType::Compact)
        {
            _navigationBar->setDisplayMode(ElaNavigationType::Compact);
            _currentNavigationBarDisplayMode = ElaNavigationType::Compact;
        }
        else if (width < 550 && _currentNavigationBarDisplayMode != ElaNavigationType::Minimal)
        {
            _navigationBar->setDisplayMode(ElaNavigationType::Minimal);
            _currentNavigationBarDisplayMode = ElaNavigationType::Minimal;
            _appBar->setWindowButtonFlag(ElaAppBarType::NavigationButtonHint);
        }
        _isNavigationBarExpanded = false;
    }
}

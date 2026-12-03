#include "ElaDialog.h"

#include "ElaApplication.h"
#include "ElaTheme.h"
#include "private/ElaDialogPrivate.h"
#include <QApplication>
#include <QHBoxLayout>
#include <QPainter>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>
Q_TAKEOVER_NATIVEEVENT_CPP(ElaDialog, d_func()->_appBar);
ElaDialog::ElaDialog(QWidget* parent)
    : QDialog{parent}, d_ptr(new ElaDialogPrivate())
{
    Q_D(ElaDialog);
    d->q_ptr = this;
    resize(500, 500); // 默认宽高
    setWindowTitle("ElaDialog");
    setObjectName("ElaDialog");
#ifndef Q_OS_WIN
    setAttribute(Qt::WA_Hover);
#endif
#if (QT_VERSION < QT_VERSION_CHECK(6, 5, 3) || QT_VERSION > QT_VERSION_CHECK(6, 6, 1))
    setStyleSheet("ElaDialog{background-color:transparent;}");
#endif
    // 自定义AppBar
    eApp->syncWindowDisplayMode(this);
    d->_appBar = new ElaAppBar(this);
    d->_appBar->setWindowButtonFlags(ElaAppBarType::StayTopButtonHint | ElaAppBarType::MinimizeButtonHint | ElaAppBarType::MaximizeButtonHint | ElaAppBarType::CloseButtonHint);
    connect(d->_appBar, &ElaAppBar::routeBackButtonClicked, this, &ElaDialog::routeBackButtonClicked);
    connect(d->_appBar, &ElaAppBar::navigationButtonClicked, this, &ElaDialog::navigationButtonClicked);
    connect(d->_appBar, &ElaAppBar::themeChangeButtonClicked, this, &ElaDialog::themeChangeButtonClicked);
    connect(d->_appBar, &ElaAppBar::closeButtonClicked, this, &ElaDialog::closeButtonClicked);

    // 主题
    d->_themeMode = eTheme->getThemeMode();
    connect(eTheme, &ElaTheme::themeModeChanged, this, [=](ElaThemeType::ThemeMode themeMode) {
        d->_themeMode = themeMode;
        update();
    });

}

ElaDialog::~ElaDialog()
{
    eApp->syncWindowDisplayMode(this, false);
}

void ElaDialog::setIsStayTop(bool isStayTop)
{
    Q_D(ElaDialog);
    d->_appBar->setIsStayTop(isStayTop);
}

bool ElaDialog::getIsStayTop() const
{
    return d_ptr->_appBar->getIsStayTop();
}

void ElaDialog::setIsFixedSize(bool isFixedSize)
{
    Q_D(ElaDialog);
    d->_appBar->setIsFixedSize(isFixedSize);
}

bool ElaDialog::getIsFixedSize() const
{
    return d_ptr->_appBar->getIsFixedSize();
}

void ElaDialog::setIsDefaultClosed(bool isDefaultClosed)
{
    Q_D(ElaDialog);
    d->_appBar->setIsDefaultClosed(isDefaultClosed);
    Q_EMIT pIsDefaultClosedChanged();
}

bool ElaDialog::getIsDefaultClosed() const
{
    Q_D(const ElaDialog);
    return d->_appBar->getIsDefaultClosed();
}

void ElaDialog::setAppBarHeight(int appBarHeight)
{
    Q_D(ElaDialog);
    d->_appBar->setAppBarHeight(appBarHeight);
    Q_EMIT pAppBarHeightChanged();
}

int ElaDialog::getAppBarHeight() const
{
    Q_D(const ElaDialog);
    return d->_appBar->getAppBarHeight();
}

void ElaDialog::moveToCenter()
{
    if (isMaximized() || isFullScreen())
    {
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
    auto geometry = screen()->availableGeometry();
#else
    auto geometry = qApp->screenAt(this->geometry().center())->geometry();
#endif
    setGeometry((geometry.left() + geometry.right() - width()) / 2, (geometry.top() + geometry.bottom() - height()) / 2, width(), height());
}

void ElaDialog::setWindowButtonFlag(ElaAppBarType::ButtonType buttonFlag, bool isEnable)
{
    Q_D(ElaDialog);
    d->_appBar->setWindowButtonFlag(buttonFlag, isEnable);
}

void ElaDialog::setWindowButtonFlags(ElaAppBarType::ButtonFlags buttonFlags)
{
    Q_D(ElaDialog);
    d->_appBar->setWindowButtonFlags(buttonFlags);
}

ElaAppBarType::ButtonFlags ElaDialog::getWindowButtonFlags() const
{
    return d_ptr->_appBar->getWindowButtonFlags();
}

void ElaDialog::paintEvent(QPaintEvent* event)
{
    Q_D(ElaDialog);
    const auto mode = eApp->getWindowDisplayMode(this);
    if (mode == ElaApplicationType::ElaMica)
    {
        QPainter painter(this);
        eApp->paintWindowMica(painter, *this);
    }
    else if (mode == ElaApplicationType::Normal)
    {
        QPainter painter(this);
        painter.fillRect(rect(), ElaThemeColor(d->_themeMode, WindowBase));
    }
    QDialog::paintEvent(event);
}

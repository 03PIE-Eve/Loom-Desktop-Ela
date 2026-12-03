#include "ElaApplication.h"

#include "ElaTheme.h"
#include "ElaWinShadowHelper.h"
#include "private/ElaApplicationPrivate.h"
#include <QApplication>
#include <QCursor>
#include <QFontDatabase>
#include <QWidget>
#include <utility>
ELA_SINGLETON_CPP(ElaApplication)
ElaApplication::ElaApplication(QObject* parent)
    : QObject{parent}, d_ptr(new ElaApplicationPrivate())
{
    Q_D(ElaApplication);
    d->q_ptr = this;
    d->_pFontPixelSize = 13;
    d->_pElaMicaImagePath = ":/include/Image/MicaBase.png";
    d->_pWindowDisplayMode = ElaApplicationType::Normal;
    d->_themeMode = eTheme->getThemeMode();
    connect(eTheme, &ElaTheme::themeModeChanged, d, &ElaApplicationPrivate::onThemeModeChanged);
}

ElaApplication::~ElaApplication()
{
}

void ElaApplication::setWindowDisplayMode(ElaApplicationType::WindowDisplayMode windowDisplayType)
{
    Q_D(ElaApplication);
    d->_requestWindowDisplayMode(windowDisplayType);
}


ElaApplicationType::WindowDisplayMode ElaApplication::getWindowDisplayMode() const
{
    Q_D(const ElaApplication);
    return d->_pWindowDisplayMode;
}

ElaApplicationType::WindowDisplayMode ElaApplication::getWindowDisplayMode(const QWidget* window) const
{
    Q_D(const ElaApplication);
    return d->_windowMode(window);
}

void ElaApplication::paintWindowMica(QPainter& painter, const QWidget& window) const
{
    Q_D(const ElaApplication);
    d->_paintWindowMica(painter, window);
}

void ElaApplication::setElaMicaImagePath(const QString& micaImagePath)
{
    Q_D(ElaApplication);
    d->_pElaMicaImagePath = micaImagePath;
    ++d->_micaRevision;
    if (d->_requestedDisplayMode == ElaApplicationType::ElaMica)
        d->_prepareMica();
    Q_EMIT pElaMicaImagePathChanged();
}

const QString& ElaApplication::getElaMicaImagePath() const
{
    Q_D(const ElaApplication);
    return d->_pElaMicaImagePath;
}

void ElaApplication::setFontPixelSize(int fontPixelSize)
{
    Q_D(ElaApplication);
    d->_pFontPixelSize = fontPixelSize;
    QFont font = qApp->font();
    font.setPixelSize(fontPixelSize);
    qApp->setFont(font);
    Q_EMIT pFontPixelSizeChanged();
}

int ElaApplication::getFontPixelSize() const
{
    Q_D(const ElaApplication);
    return d->_pFontPixelSize;
}

void ElaApplication::init()
{
    Q_D(ElaApplication);
    static const bool resources = [] {
        Q_INIT_RESOURCE(ElaWidgetTools);
        return true;
    }();
    (void)resources;
    QApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    QFontDatabase::addApplicationFont(":/include/Font/WorkbenchSymbols.ttf");
    //默认字体
    QFont font = qApp->font();
    font.setPixelSize(d->_pFontPixelSize);
    font.setFamily("Microsoft YaHei");
    font.setHintingPreference(QFont::PreferNoHinting);
    qApp->setFont(font);
#ifdef Q_OS_WIN
    eWinHelper->initWinAPI();
#endif
}

void ElaApplication::syncWindowDisplayMode(QWidget* widget, bool isSync)
{
    Q_D(ElaApplication);
    if (widget)
        d->_syncWindowDisplayMode(widget, isSync);
}


bool ElaApplication::containsCursorToItem(QWidget* item)
{
    if (!item || !item->isVisible())
    {
        return false;
    }
    auto itemRect = QRect(item->mapToGlobal(QPoint(0, 0)), item->size());
    if (itemRect.contains(QCursor::pos()))
    {
        return true;
    }
    return false;
}

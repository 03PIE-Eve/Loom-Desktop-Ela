#include "ElaApplicationPrivate.h"

#include <QApplication>
#include <QEvent>
#include <QImage>
#include <QPainter>
#include <QScreen>
#include <QThread>
#include <QWidget>
#include <utility>

#include "ElaApplication.h"
#include "ElaMicaBaseInitObject.h"
#include "ElaTheme.h"
#include "ElaWinShadowHelper.h"
ElaApplicationPrivate::ElaApplicationPrivate(QObject* parent)
    : QObject{parent}
{
}

ElaApplicationPrivate::~ElaApplicationPrivate()
{
    if (_micaThread)
    {
        _micaThread->quit();
        _micaThread->wait();
    }
}

void ElaApplicationPrivate::_requestWindowDisplayMode(DisplayMode mode)
{
    _requestedDisplayMode = mode;
    if (mode == ElaApplicationType::ElaMica && _preparedMicaRevision != _micaRevision)
    {
        if (_prepareMica())
            return;
        _requestedDisplayMode = ElaApplicationType::Normal;
        mode = _requestedDisplayMode;
    }
    _applyWindowDisplayMode(mode);
}

void ElaApplicationPrivate::_applyWindowDisplayMode(DisplayMode mode)
{
    Q_Q(ElaApplication);
    const auto previous = _pWindowDisplayMode;
    _pWindowDisplayMode = mode;
    const auto windows = _windows.values();
    for (const auto& surface : windows)
        if (surface.window && _pWindowDisplayMode == mode)
            _syncWindowSurface(surface.window);
    if (previous != mode && _pWindowDisplayMode == mode)
        Q_EMIT q->pWindowDisplayModeChanged();
}

void ElaApplicationPrivate::_syncWindowDisplayMode(QWidget* widget, bool enable)
{
    if (enable)
    {
        if (_windows.contains(widget))
            return;
        _windows.insert(widget, {widget, ElaApplicationType::Normal});
        widget->installEventFilter(this);
        _syncWindowSurface(widget);
    }
    else if (_windows.remove(widget))
    {
        widget->removeEventFilter(this);
#ifdef Q_OS_WIN
        eWinHelper->setWindowAppearance(widget, ElaApplicationType::Normal, _themeMode == ElaThemeType::Light);
        eWinHelper->forgetWindowAppearance(widget);
#endif
    }
}

ElaApplicationPrivate::DisplayMode ElaApplicationPrivate::_windowMode(const QWidget* widget) const
{
    const auto found = _windows.constFind(widget);
    return found == _windows.cend() ? ElaApplicationType::Normal : found->mode;
}

void ElaApplicationPrivate::_syncWindowSurface(QWidget* widget)
{
    if (!_windows.contains(widget))
        return;
    Q_Q(ElaApplication);
    const QPointer<QWidget> alive(widget);
    const auto previous = _windowMode(widget);
    auto mode = widget->isWindow() ? _pWindowDisplayMode : ElaApplicationType::Normal;
#ifdef Q_OS_WIN
    const bool light = _themeMode == ElaThemeType::Light;
    if (mode > ElaApplicationType::ElaMica && !eWinHelper->setWindowAppearance(widget, mode, light))
        mode = ElaApplicationType::Normal;
#else
    if (mode > ElaApplicationType::ElaMica)
        mode = ElaApplicationType::Normal;
#endif
    auto surface = _windows.find(widget);
    if (!alive || surface == _windows.end())
        return;
    surface->mode = mode;
    widget->update();
#ifdef Q_OS_WIN
    if (mode <= ElaApplicationType::ElaMica)
    {
        // Paint the replacement while the Windows backdrop is still installed.
        if (previous > ElaApplicationType::ElaMica && widget->isVisible())
            widget->repaint();
        if (alive && _windowMode(widget) == mode)
            eWinHelper->setWindowAppearance(widget, ElaApplicationType::Normal, light);
    }
#endif
    if (alive && previous != mode && _windowMode(widget) == mode)
        Q_EMIT q->windowSurfaceChanged(widget);
}

void ElaApplicationPrivate::onThemeModeChanged(ElaThemeType::ThemeMode themeMode)
{
    _themeMode = themeMode;
    _applyWindowDisplayMode(_pWindowDisplayMode);
}

bool ElaApplicationPrivate::eventFilter(QObject* watched, QEvent* event)
{
    if (auto* widget = qobject_cast<QWidget*>(watched))
    {
        switch (event->type())
        {
        case QEvent::WinIdChange:
        case QEvent::ParentChange:
            _syncWindowSurface(widget);
            break;
        case QEvent::Move:
        case QEvent::Resize:
            if (_windowMode(widget) == ElaApplicationType::ElaMica)
                widget->update();
            break;
        case QEvent::Destroy:
            _windows.remove(widget);
#ifdef Q_OS_WIN
            eWinHelper->forgetWindowAppearance(widget);
#endif
            break;
        default:
            break;
        }
    }
    return QObject::eventFilter(watched, event);
}

bool ElaApplicationPrivate::_prepareMica()
{
    if (_micaThread)
        return true;
    const QImage source(_pElaMicaImagePath);
    if (source.isNull())
        return false;

    const auto revision = _micaRevision;
    auto* thread = new QThread(this);
    _micaThread = thread;
    auto* worker = new ElaMicaBaseInitObject;
    worker->moveToThread(thread);
    connect(thread, &QThread::started, worker, [worker, source] { worker->prepare(source); });
    connect(worker, &ElaMicaBaseInitObject::initFinished, this, [this, revision](QImage light, QImage dark) {
        if (revision != _micaRevision)
            return;
        if (light.isNull() || dark.isNull())
        {
            if (_requestedDisplayMode == ElaApplicationType::ElaMica)
                _requestWindowDisplayMode(ElaApplicationType::Normal);
            return;
        }
        _lightBaseImage = std::move(light);
        _darkBaseImage = std::move(dark);
        _preparedMicaRevision = revision;
        if (_requestedDisplayMode == ElaApplicationType::ElaMica)
            _applyWindowDisplayMode(ElaApplicationType::ElaMica);
    }, Qt::QueuedConnection);
    connect(worker, &ElaMicaBaseInitObject::initFinished, thread, &QThread::quit, Qt::DirectConnection);
    connect(thread, &QThread::finished, worker, &QObject::deleteLater);
    connect(thread, &QThread::finished, this, [this, thread, revision] {
        _micaThread = nullptr;
        thread->deleteLater();
        if (_requestedDisplayMode == ElaApplicationType::ElaMica && revision != _micaRevision && !_prepareMica())
            _requestWindowDisplayMode(ElaApplicationType::Normal);
    });
    connect(qApp, &QCoreApplication::aboutToQuit, thread, [thread] {
        thread->quit();
        thread->wait();
    });
    thread->start();
    return true;
}


void ElaApplicationPrivate::_paintWindowMica(QPainter& painter, const QWidget& window) const
{
    const auto& source = _themeMode == ElaThemeType::Light ? _lightBaseImage : _darkBaseImage;
    auto base = eTheme->getThemeColor(_themeMode, ElaThemeType::WindowBase);
    base.setAlpha(255);
    painter.fillRect(window.rect(), base);
    if (source.isNull())
        return;
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const auto origin = window.mapToGlobal(QPoint{});
    for (const auto* screen : QGuiApplication::screens())
    {
        const auto target = screen->geometry().translated(-origin);
        if (target.intersects(window.rect()))
            painter.drawImage(target, source);
    }
}

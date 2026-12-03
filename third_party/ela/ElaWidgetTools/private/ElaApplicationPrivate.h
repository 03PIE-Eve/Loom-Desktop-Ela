#ifndef ELAWORKSPACE_ELAWIDGETTOOLS_PRIVATE_ELAAPPLICATIONPRIVATE_H_
#define ELAWORKSPACE_ELAWIDGETTOOLS_PRIVATE_ELAAPPLICATIONPRIVATE_H_

#include "ElaPropertyMacro.h"
#include <QColor>
#include <QHash>
#include <QIcon>
#include <QObject>
#include <QPointer>

#include "ElaWidgetToolsDef.h"
class ElaApplication;
class QPainter;
class QThread;
class ElaApplicationPrivate : public QObject
{
    Q_OBJECT
    ELA_PIMPL_D(ElaApplication)
    ELA_PROPERTY_D(ElaApplicationType::WindowDisplayMode, WindowDisplayMode)
    ELA_PROPERTY_D(QString, ElaMicaImagePath)
    ELA_PROPERTY_D(int, FontPixelSize)

public:
    explicit ElaApplicationPrivate(QObject* parent = nullptr);
    ~ElaApplicationPrivate() override;
    Q_SLOT void onThemeModeChanged(ElaThemeType::ThemeMode themeMode);

protected:
    virtual bool eventFilter(QObject* watched, QEvent* event) override;

private:
    using DisplayMode = ElaApplicationType::WindowDisplayMode;
    struct WindowSurface
    {
        QPointer<QWidget> window;
        DisplayMode mode = ElaApplicationType::Normal;
    };
    ElaThemeType::ThemeMode _themeMode;
    QHash<const QWidget*, WindowSurface> _windows;
    DisplayMode _requestedDisplayMode = ElaApplicationType::Normal;
    QImage _lightBaseImage;
    QImage _darkBaseImage;
    quint64 _micaRevision = 1;
    quint64 _preparedMicaRevision = 0;
    QThread* _micaThread = nullptr;
    bool _prepareMica();
    void _requestWindowDisplayMode(DisplayMode mode);
    void _applyWindowDisplayMode(DisplayMode mode);
    void _syncWindowDisplayMode(QWidget* widget, bool enable);
    void _syncWindowSurface(QWidget* widget);
    DisplayMode _windowMode(const QWidget* widget) const;
    void _paintWindowMica(QPainter& painter, const QWidget& window) const;
};

#endif // ELAWORKSPACE_ELAWIDGETTOOLS_PRIVATE_ELAAPPLICATIONPRIVATE_H_

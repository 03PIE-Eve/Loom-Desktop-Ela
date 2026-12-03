/** Verify that assigning a workbench automation id preserves native Ela rendering. */
#include "appearance_p.hpp"
#include <ElaComboBox.h>
#include <ElaIconButton.h>
#include <ElaLineEdit.h>
#include <ElaListView.h>
#include <ElaMessageBar.h>
#include <ElaPlainTextEdit.h>
#include <ElaScrollArea.h>
#include <ElaSpinBox.h>
#include <ElaTableView.h>
#include <ElaTheme.h>
#include <ElaToggleSwitch.h>
#include <ElaWindow.h>
#include <QAbstractItemView>
#include <QDir>
#include <QEvent>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QScreen>
#include <QStyleOptionFrame>
#include <QTest>
#include <QVBoxLayout>
#include <QWindow>
#include <algorithm>
#include <array>
#include <stdexcept>

namespace {
void require(bool condition, const char* text)
{
    if (!condition) throw std::runtime_error(text);
}
QImage paint(QWidget& surface)
{
    return surface.grab().toImage().convertToFormat(QImage::Format_ARGB32);
}
void save(const QImage& image, const QString& name)
{
    const auto destination = qEnvironmentVariable("PLUGIN_RUNTIME_THEME_EVIDENCE");
    if (destination.isEmpty()) return;
    QDir directory(destination);
    require(directory.mkpath(".") && image.save(directory.filePath(name + ".png")), "capture Ela surface");
}
void saveNative(QWidget& widget, const QString& name)
{
    if (qEnvironmentVariableIsEmpty("PLUGIN_RUNTIME_THEME_EVIDENCE") || QGuiApplication::platformName() != "windows") return;
    auto window = widget.windowHandle();
    require(window && window->screen(), "native surface window");
    const auto image = window->screen()->grabWindow(widget.winId()).toImage();
    require(!image.isNull(), "native surface capture");
    save(image, name + "-window");
}
void controls(QWidget* parent, bool renamed)
{
    auto layout = new QVBoxLayout(parent);
    layout->setSpacing(4);
    auto list = new ElaListView(parent);
    list->setFixedHeight(64);
    auto scroll = new ElaScrollArea(parent);
    scroll->setFixedHeight(30);
    auto plain = new ElaPlainTextEdit(parent);
    plain->setFixedHeight(52);
    plain->setPlainText(QStringLiteral("日志"));
    auto line = new ElaLineEdit(parent);
    line->setText(QStringLiteral("设置搜索"));
    auto combo = new ElaComboBox(parent);
    combo->addItem(QStringLiteral("标准材质"));
    auto spin = new ElaSpinBox(parent);
    spin->setValue(42);
    auto table = new ElaTableView(parent);
    table->setFixedHeight(40);
    const std::array<QWidget*, 7> widgets{list, scroll, plain, line, combo, spin, table};
    for (auto widget : widgets) {
        if (renamed) widget->setObjectName("PluginRuntimeTest" + widget->objectName());
        widget->setFocusPolicy(Qt::NoFocus);
        layout->addWidget(widget);
    }
}

void auditToggle(ElaToggleSwitch& toggle, ElaThemeType::ThemeMode theme)
{
    const QPoint track(toggle.width() / 2, toggle.height() / 2);
    const QPoint thumb(toggle.width() - toggle.height() / 2 - 2, track.y());
    const auto sample = [](const QImage& image, QPoint point) {
        return image.pixelColor(point * image.devicePixelRatio());
    };
    toggle.setIsToggled(true);
    toggle.setEnabled(true);
    const auto accent = ElaThemeColor(theme, PrimaryNormal);
    const auto thumbColor = eTheme->getThemeColor(theme, theme == ElaThemeType::Dark ? ElaThemeType::BasicText : ElaThemeType::BasicTextInvert);
    require(QTest::qWaitFor([&] {
        const auto surface = paint(toggle);
        return sample(surface, track) == accent && sample(surface, thumb) == thumbColor;
    }, 1000), "enabled switch uses the active track and thumb");
    const auto enabledSurface = paint(toggle);
    const auto topOutline = sample(enabledSurface, QPoint(track.x(), 1));
    const auto rightOutline = sample(enabledSurface, QPoint(toggle.width() - 4, track.y()));
    // The curved cap may blend with a small amount of background at the sample point.
    const auto nearAccent = [accent](const QColor& color) {
        return std::max({qAbs(color.red() - accent.red()), qAbs(color.green() - accent.green()),
                         qAbs(color.blue() - accent.blue())}) <= 8;
    };
    require(nearAccent(topOutline) && nearAccent(rightOutline),
            qPrintable(QStringLiteral("enabled switch outline follows the active track color (%1, %2, %3 @%4)")
                .arg(topOutline.name(QColor::HexArgb), rightOutline.name(QColor::HexArgb), accent.name(QColor::HexArgb))
                .arg(enabledSurface.devicePixelRatio())));

    toggle.setEnabled(false);
    const auto disabledTrack = ElaThemeColor(theme, BasicDisable);
    const auto disabledThumb = eTheme->getThemeColor(theme, theme == ElaThemeType::Dark ? ElaThemeType::BasicTextDisable : ElaThemeType::DialogBase);
    require(QTest::qWaitFor([&] {
        const auto surface = paint(toggle);
        const auto muted = sample(surface, track);
        return muted != accent && muted != disabledTrack && muted.blue() > muted.red() &&
               muted.saturation() < accent.saturation() && sample(surface, thumb) == disabledThumb;
    }, 1000), "disabled on state uses a muted accent and readable thumb");
    QTest::keyClick(&toggle, Qt::Key_Space);
    QTest::mouseClick(&toggle, Qt::LeftButton, Qt::NoModifier, track);
    require(toggle.getIsToggled(), "disabled switch accepted input");
    toggle.setIsToggled(false);
    const QPoint leftThumb(toggle.height() / 2, track.y());
    const auto offThumb = ElaThemeColor(theme, BasicTextDisable);
    const bool disabledOff = QTest::qWaitFor([&] {
        const auto surface = paint(toggle);
        return sample(surface, track) == disabledTrack &&
               sample(surface, leftThumb) == offThumb;
    }, 1000);
    if (!disabledOff) {
        const auto surface = paint(toggle);
        throw std::runtime_error(QStringLiteral("disabled off switch in theme %1: track %2 (wanted %3), thumb %4 (wanted %5) at %6")
            .arg(static_cast<int>(theme))
            .arg(sample(surface, track).name(), disabledTrack.name(), sample(surface, leftThumb).name(), offThumb.name())
            .arg(toggle.property("circleCenterX").toReal()).toStdString());
    }
}

void auditMessageBars()
{
    const auto originalTheme = eTheme->getThemeMode();
    const std::array creators{&ElaMessageBar::success, &ElaMessageBar::warning,
                              &ElaMessageBar::information, &ElaMessageBar::error};
    for (auto create : creators) {
        QWidget surface;
        surface.setAttribute(Qt::WA_DontShowOnScreen);
        surface.resize(620, 300);
        surface.show();
        eTheme->setThemeMode(ElaThemeType::Light);
        create(ElaMessageBarType::Top, QStringLiteral("Message"), QStringLiteral("Theme preview"), 4000, &surface);
        auto* bar = surface.findChild<ElaMessageBar*>();
        require(bar, "message bar created on the workbench surface");
        require(QTest::qWaitFor([bar] { return bar->y() >= 0; }, 1000), "message bar appears within the workbench");
        auto* close = bar->findChild<ElaIconButton*>();
        require(close && close->getDarkIconColor() == ElaThemeColor(ElaThemeType::Dark, BasicText),
                "dark message bar close button uses the theme foreground");
        for (auto mode : {ElaThemeType::Light, ElaThemeType::Dark, ElaThemeType::Light}) {
            eTheme->setThemeMode(mode);
            const auto frame = paint(*bar);
            const auto point = QPoint(bar->width() / 2, 9) * frame.devicePixelRatio();
            require(frame.pixelColor(point) == ElaThemeColor(mode, PopupBase),
                    "an existing message bar switches to the current theme surface");
        }
    }
    eTheme->setThemeMode(originalTheme);
}

void auditSearchFocus(ElaLineEdit& search, ElaThemeType::ThemeMode mode)
{
    // Render the focused frame over a transparent image so native DWM composition
    // cannot obscure the leaf control's actual material opacity.
    QImage frame(search.size(), QImage::Format_ARGB32_Premultiplied);
    frame.fill(Qt::transparent);
    QPainter painter(&frame);
    QStyleOptionFrame option;
    option.initFrom(&search);
    option.state |= QStyle::State_HasFocus;
    option.state &= ~QStyle::State_MouseOver;
    search.style()->drawPrimitive(QStyle::PE_PanelLineEdit, &option, &painter, &search);
    painter.end();
    const auto fill = frame.pixelColor(frame.rect().center());
    require(fill.alpha() == ElaThemeColor(mode, BasicBaseAlpha).alpha(),
            "focusing the workbench search preserves its translucent fill");
}

void settingsSurfaces(ElaWindow& window)
{
    auto theme = window.findChild<QComboBox*>("PluginRuntimeSettingsTheme");
    auto material = window.findChild<QComboBox*>("PluginRuntimeSettingsMaterial");
    auto nav = window.findChild<ElaListView*>("PluginRuntimeSettingsNavigation");
    auto userCard = window.findChild<ElaToggleSwitch*>("PluginRuntimeSettingsUserCard");
    auto search = window.findChild<ElaLineEdit*>("PluginRuntimeSettingsSearch");
    require(theme && material && nav && userCard && search, "settings appearance controls");
    QWidget toggleSurface;
    toggleSurface.setAttribute(Qt::WA_DontShowOnScreen);
    // Appearance changes refresh the bound preference controls asynchronously.
    // Exercise the same switch class without competing with that synchronization.
    plugin_runtime::ui::detail::KeyboardToggleSwitch visualToggle(&toggleSurface);
    visualToggle.setFocusPolicy(Qt::NoFocus);
    toggleSurface.resize(visualToggle.size());
    visualToggle.show();
    toggleSurface.show();
    for (const bool dark : {false, true}) {
        theme->setCurrentIndex(dark);
        const auto themeMode = dark ? ElaThemeType::Dark : ElaThemeType::Light;
        auditToggle(visualToggle, themeMode);
        auditSearchFocus(*search, themeMode);
        for (int mode = 0; mode < material->count(); ++mode) {
            material->setCurrentIndex(mode);
            const auto tag = QString("%1-%2").arg(dark ? "dark" : "light").arg(mode);
            QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
            const auto page = paint(window);
            const auto viewport = nav->viewport();
            const auto point = viewport->mapTo(&window, QPoint(viewport->width() / 2, viewport->height() - 6));
            const QColor pixel = page.pixelColor(point * page.devicePixelRatio());
            // The backing store may delegate this area to DWM; opaque navigation must use the page's theme.
            if (pixel.alpha() > 230 && (dark ? pixel.lightness() > 142 : pixel.lightness() < 135))
                throw std::runtime_error(("settings navigation " + tag + " " + pixel.name()).toStdString());
            save(page, "settings-" + tag);
            if (mode != 0 && mode != 4) continue;
            saveNative(window, "settings-" + tag);
            material->showPopup();
            auto* view = material->view();
            auto* popup = view->window();
            // Ela reinserts the view in the popup layout when expansion completes and hiding is enabled.
            require(QTest::qWaitFor([&window, popup, view] {
                const auto* layout = popup->layout();
                return popup != &window && popup->isVisible() && layout && layout->indexOf(view) >= 0;
            }, 1500), "opened material list");
            const auto frame = paint(*popup);
            save(frame, "settings-material-menu-" + tag);
            const QColor surface = frame.pixelColor(frame.width() * 4 / 5, frame.height() / 2);
            if (surface.alpha() < 230 || (dark ? surface.lightness() > 135 : surface.lightness() < 155))
                throw std::runtime_error(("settings material menu " + tag + " " + surface.name(QColor::HexArgb)).toStdString());
            const QColor shadow = frame.pixelColor(qRound(2 * frame.devicePixelRatio()), frame.height() / 2);
            if (shadow.alpha() > 190)
                throw std::runtime_error(("settings material menu shadow " + tag + " " + shadow.name(QColor::HexArgb)).toStdString());
            material->hidePopup();
            require(QTest::qWaitFor([popup] { return !popup->isVisible(); }, 1000), "closed material list");
        }
    }
}
}
void auditElaThemeSurfaces(ElaWindow& workbench)
{
    QWidget fixture;
    fixture.setAttribute(Qt::WA_DontShowOnScreen);
    fixture.resize(620, 320);
    auto layout = new QHBoxLayout(&fixture);
    auto left = new QWidget(&fixture);
    auto right = new QWidget(&fixture);
    left->setFixedWidth(290);
    right->setFixedWidth(290);
    layout->addWidget(left);
    layout->addWidget(right);
    controls(left, false);
    controls(right, true);
    fixture.show();
    QStringList mismatches;
    for (auto theme : {ElaThemeType::Dark, ElaThemeType::Light, ElaThemeType::Dark}) {
        eTheme->setThemeMode(theme);
        auto palette = fixture.palette();
        palette.setColor(QPalette::Window, ElaThemeColor(theme, WindowBase));
        fixture.setPalette(palette);
        fixture.setAutoFillBackground(true);
        QTest::qWait(70);
        const auto tag = theme == ElaThemeType::Dark ? "dark" : "light";
        const auto frame = paint(fixture);
        save(frame, QString("controls-%1").arg(tag));
        const auto ratio = frame.devicePixelRatio();
        for (auto base : left->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
            const auto peer = right->findChild<QWidget*>("PluginRuntimeTest" + base->objectName(), Qt::FindDirectChildrenOnly);
            require(peer && peer->size() == base->size(), "mismatched Ela control geometry");
            const auto portion = [&](QWidget* control) {
                const QPoint origin = control->mapTo(&fixture, {});
                return frame.copy(QRect(origin * ratio, control->size() * ratio));
            };
            const auto expected = portion(base);
            const auto sample = expected.pixelColor(expected.width() * 2 / 3, expected.height() / 2);
            require(theme == ElaThemeType::Dark ? sample.lightness() < 145 : sample.lightness() > 140,
                    "baseline control surface did not follow the theme");
            if (expected != portion(peer)) {
                const auto label = QString("%1-%2").arg(tag, base->objectName());
                if (!mismatches.contains(label)) mismatches.append(label);
            }
        }
    }
    if (!mismatches.isEmpty()) throw std::runtime_error(mismatches.join(", ").toStdString());
    settingsSurfaces(workbench);
    auditMessageBars();
}

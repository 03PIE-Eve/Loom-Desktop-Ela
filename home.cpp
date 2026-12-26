/** @file home.cpp
 * @brief 首页分开展示已安装应用和安装目录，打开详情仍留在当前页面。
 */
#include "appearance_p.hpp"
#include "workbench_styled_controls_p.hpp"
#include "desktop_text.hpp"
#include "brand_p.hpp"
#include "extension_actions_p.hpp"
#include "home_p.hpp"
#include "extension_apps_p.hpp"
#include "extension_catalog_p.hpp"
#include "start_backdrop_p.hpp"
#include "theme_palette_p.hpp"
#include <QMenu>
#include <QActionGroup>
#include "workbench_symbol_p.hpp"
#include <ElaPushButton.h>
#include <ElaScrollArea.h>
#include <ElaText.h>
#include <ElaToolButton.h>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLayout>
#include <QApplication>
#include <QKeyEvent>
#include <QToolButton>
#include <QMouseEvent>
#include <QMetaObject>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QScrollArea>
#include <QScrollBar>
#include <QResizeEvent>
#include <QSet>
#include <QString>
#include <QVBoxLayout>
#include <QVariant>
#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

namespace plugin_runtime::ui::detail {
namespace {
/** @brief 为标题保留当前窗口可用的行宽。 */
void setCardText(ElaText* label, const QString& value, int width, Qt::TextElideMode mode = Qt::ElideRight)
{
    const auto visible = label->fontMetrics().elidedText(value.simplified(), mode, width);
    if (label->text() != visible)
        label->setText(visible);
}

/** @brief 概览工具复用管理器筛选状态与图标，主题切换时就地更新。 */
QToolButton* overviewAction(QWidget* parent, const char* name, const QString& title, ElaIconType::IconName glyph)
{
    auto* button = new QToolButton(parent);
    button->setObjectName(name);
    button->setToolTip(title);
    button->setAccessibleName(title);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setCursor(Qt::PointingHandCursor);
    button->setIconSize({13, 13});
    button->setFixedSize(26, 26);
    button->setStyleSheet(QStringLiteral(
        "QToolButton {border-radius:5px; border:1px solid rgba(128,128,128,40); background:rgba(128,128,128,30);}"
        "QToolButton:hover, QToolButton:checked {background:rgba(128,128,128,57);} QToolButton:focus {border-color:palette(highlight);}"));
    const auto updateIcon = [button, glyph](ElaThemeType::ThemeMode mode) {
        button->setIcon(workbenchSymbol(glyph, 26, eTheme->getThemeColor(mode, ElaThemeType::BasicText)));
    };
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, button, updateIcon);
    updateIcon(eTheme->getThemeMode());
    return button;
}

/** @brief 同一个可聚焦的双态开关，已安装和未安装共用一个选中值。 */
class InstallationSwitch final : public QToolButton {
public:
    /** @brief 文字随语言包度量，两侧共享轮廓和滑块。 */
    explicit InstallationSwitch(QWidget* parent) : QToolButton(parent)
    {
        setObjectName("PluginRuntimeHomeExtensionCategory");
        setCheckable(true);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        auto label = font();
        label.setPixelSize(12);
        setFont(label);
        setFixedHeight(26);
        setMinimumWidth(76);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        motion_.setEasingCurve(QEasingCurve::OutCubic);
        motion_.setDuration(160);
        connect(&motion_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
            position_ = value.toReal();
            update();
        });
        connect(this, &QToolButton::toggled, this, [this] {
            describe();
            motion_.stop();
            const qreal target = isChecked() ? 1. : 0.;
            if (!isVisible() || window()->property("PluginRuntimeReducedMotion").toBool()) {
                position_ = target;
                update();
                return;
            }
            motion_.setStartValue(position_);
            motion_.setEndValue(target);
            motion_.start();
        });
        connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { update(); });
        describe();
    }

    /** @brief 宽度充足时保留两侧文字与内边距，窄窗先让出空白给搜索和设置。 */
    QSize sizeHint() const override
    {
        const auto metrics = fontMetrics();
        return {metrics.horizontalAdvance(installed_) + metrics.horizontalAdvance(available_) + 40, 26};
    }

protected:
    /** @brief 方向键直接选择范围，空格保持按钮的切换语义。 */
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) {
            setChecked(event->key() == Qt::Key_Right);
            event->accept();
            return;
        }
        QToolButton::keyPressEvent(event);
    }

    /** @brief 共享底色，只绘制一个沿两段文字移动的高亮块。 */
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto mode = eTheme->getThemeMode();
        const auto text = eTheme->getThemeColor(mode, ElaThemeType::BasicText);
        const auto accent = eTheme->getThemeColor(mode, ElaThemeType::PrimaryNormal);
        const QRectF frame = QRectF(rect()).adjusted(.5, .5, -.5, -.5);
        auto shade = text;
        shade.setAlpha(underMouse() ? 38 : 23);
        painter.setPen(hasFocus() ? accent : shade);
        shade.setAlpha(underMouse() ? 19 : 11);
        painter.setBrush(shade);
        painter.drawRoundedRect(frame, 6, 6);
        const auto metrics = fontMetrics();
        const int split = std::clamp((width() + metrics.horizontalAdvance(installed_) -
                                       metrics.horizontalAdvance(available_)) / 2, width() / 3, width() * 2 / 3);
        auto highlight = accent;
        highlight.setAlpha(85);
        painter.setPen(highlight);
        highlight.setAlpha(44);
        painter.setBrush(highlight);
        const auto span = split + (width() - 2 * split) * position_;
        painter.drawRoundedRect(QRectF(1.5 + split * position_, 1.5, span - 3, height() - 3), 5, 5);
        painter.setPen(text);
        painter.drawText(QRect(0, 0, split, height()), Qt::AlignCenter,
                         metrics.elidedText(installed_, Qt::ElideRight, split - 8));
        painter.drawText(QRect(split, 0, width() - split, height()), Qt::AlignCenter,
                         metrics.elidedText(available_, Qt::ElideRight, width() - split - 8));
    }

private:
    /** @brief 将当前范围及切换目标同时提供给键盘和辅助技术。 */
    void describe()
    {
        setAccessibleName(isChecked() ? available_ : installed_);
        setToolTip(isChecked() ? installed_ : available_);
        setAccessibleDescription(plugin_runtime::desktopText("home.extensionCategory") + QStringLiteral(" · ") + toolTip());
    }

    const QString installed_ = plugin_runtime::desktopText("home.installedPlugins");
    const QString available_ = plugin_runtime::desktopText("home.notInstalledPlugins");
    QVariantAnimation motion_;
    qreal position_ = 0.;
};

class DrawerToggle final : public QToolButton {
public:
    explicit DrawerToggle(QWidget* parent) : QToolButton(parent)
    {
        setObjectName("PluginRuntimeStartPageDrawer");
        setAutoRaise(true);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        hide();
    }
    /** @brief 无障碍状态即时切换，绘制角度随抽屉同步。 */
    void setBrowsing(bool browsing, double progress)
    {
        rotation_ = progress * 180;
        update();
        const auto type = browsing ? Qt::DownArrow : Qt::UpArrow;
        if (arrowType() == type) return;
        setArrowType(type);
        setAccessibleName(desktopText(browsing ? "home.collapseExtensions" : "home.expandExtensions"));
        setToolTip(accessibleName());
    }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        auto color = palette().color(QPalette::WindowText);
        if (hasFocus() && testAttribute(Qt::WA_KeyboardFocusChange)) {
            painter.setPen(color);
            painter.drawRoundedRect(rect().adjusted(4, 4, -4, -4), 6, 6);
        }
        if (!underMouse()) color.setAlpha(175);
        painter.setPen(QPen(color, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.translate(width() * .5, height() * .5 + (isDown() ? 1 : 0));
        painter.rotate(rotation_);
        const QPointF arrow[] = {{-4.5, 2.25}, {0, -2.25}, {4.5, 2.25}};
        painter.drawPolyline(arrow, 3);
    }
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton) origin_ = event->globalY();
        QToolButton::mousePressEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton && isDown() && std::abs(event->globalY() - origin_) >= 18) {
            const bool collapse = event->globalY() > origin_;
            setDown(false);
            if (collapse == (arrowType() == Qt::DownArrow)) click();
            event->accept();
            return;
        }
        QToolButton::mouseReleaseEvent(event);
    }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (event->buttons() & Qt::LeftButton) event->accept();
        else QToolButton::mouseMoveEvent(event);
    }
private:
    int origin_ = 0;
    double rotation_ = 180;
};
} // namespace

bool HomeEntry::uninstalled() const
{
    return catalog || (item.missing && !item.builtin && !item.pending &&
                       item.packageHash.isEmpty() && item.version.isEmpty());
}

bool HomeEntry::matches(const QString& query, const QString& folder) const
{
    if (query.isEmpty()) return true;
    if (query.startsWith(QStringLiteral("category:"), Qt::CaseInsensitive))
        return item.categories.contains(query.mid(9).trimmed(), Qt::CaseInsensitive);
    auto values = QStringList{item.name, item.publisher, item.id, item.pluginId, item.repository, folder} + item.categories;
    for (const auto& instance : instances) values << instance.title << instance.id << instance.identity;
    const auto text = values.join(QLatin1Char('\n'));
    for (const auto& term : query.split(QLatin1Char(' '), Qt::SkipEmptyParts))
        if (!text.contains(term, Qt::CaseInsensitive)) return false;
    return true;
}

HomePage::HomePage()
{
    setObjectName("PluginRuntimeWelcomePage");
    setAccessibleName(desktopText("workbench.start"));
    setWindowTitle(QApplication::applicationDisplayName() + QStringLiteral(" · ") + accessibleName());
    bindWorkbenchPalette(this);
    backdrop_ = new StartBackdrop(this);
    bindWorkbenchPalette(backdrop_);
    drawer_ = new DrawerToggle(this);
    bindWorkbenchPalette(drawer_);
    QEasingCurve ease(QEasingCurve::BezierSpline);
    ease.addCubicBezierSegment({.22, .72}, {.24, 1.}, {1., 1.});
    drawerMotion_.setEasingCurve(ease);
    connect(&drawerMotion_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        if (window()->property("PluginRuntimeReducedMotion").toBool()) {
            moveDrawer(false);
            return;
        }
        drawerProgress_ = value.toDouble();
        positionSurfaces();
    });
    connect(drawer_, &QToolButton::clicked, this, [this] {
        if (browsing_) reveal(view_);
        else showPlugins(true);
    });
    count_ = new ElaText(this);
    count_->setTextPixelSize(13);
    count_->setWordWrap(false);
    count_->setTextFormat(Qt::PlainText);
    count_->setObjectName("PluginRuntimeInstanceSummary");
    controls_ = new QWidget(this);
    plugins_ = new ElaScrollArea(this);
    plugins_->setObjectName("PluginRuntimeStartPagePlugins");
    plugins_->setAccessibleName(desktopText("home.plugins"));
    plugins_->setWidgetResizable(true);
    plugins_->setFrameShape(QFrame::NoFrame);
    plugins_->setAutoFillBackground(false);
    plugins_->viewport()->setAutoFillBackground(false);
    auto content = new QWidget;
    content->setWindowTitle(windowTitle());
    auto layout = new QVBoxLayout(content);
    layout->setContentsMargins(12, 6, 12, 20);
    layout->setSpacing(10);
    layout->setSizeConstraint(QLayout::SetMinimumSize);
    add_ = new ActionButton(plugin_runtime::desktopText("home.addPluginInstance"), this);
    add_->setObjectName("PluginRuntimeWelcomePlugins");
    primaryButton(add_);
    auto* actions = new QHBoxLayout(controls_);
    actions->setContentsMargins(0, 0, 0, 0);
    actions->setSpacing(5);
    filter_ = overviewAction(controls_, "PluginRuntimeOverviewSearch", desktopText("home.searchPlugins"),
                             ElaIconType::MagnifyingGlass);
    filter_->setCheckable(true);
    actions->addWidget(filter_);
    // 同行时只在放大镜与加号之间给输入框留空，右侧按钮保持原位。
    actions->addStretch();
    searchBar_ = new QWidget(this);
    searchBar_->setObjectName("PluginRuntimeHomeSearchBar");
    auto* searchRow = new QHBoxLayout(searchBar_);
    searchRow->setContentsMargins(0, 0, 0, 0);
    searchRow->setSizeConstraint(QLayout::SetNoConstraint);
    search_ = createWorkbenchLineEdit(searchBar_);
    search_->setProperty("ElaTranslucentFill", true);
    search_->setObjectName("PluginRuntimeHomeExtensionSearch");
    search_->setAccessibleName(filter_->accessibleName());
    search_->setPlaceholderText(plugin_runtime::desktopText("home.searchByNamePublisherOrID"));
    search_->setMinimumWidth(0);
    search_->setClearButtonEnabled(true);
    searchRow->addWidget(search_, 1);
    searchBar_->hide();
    actions->addWidget(overviewAction(controls_, "PluginRuntimeHomeInstallExtension", desktopText("home.installExtension"),
                                      ElaIconType::Plus));
    auto* checkUpdates = new ElaToolButton(controls_);
    checkUpdates->setObjectName("PluginRuntimeHomeCheckUpdates");
    checkUpdates->setElaIcon(ElaIconType::ArrowsRotate);
    checkUpdates->setIconSize(QSize(15, 15));
    checkUpdates->setBorderRadius(6);
    checkUpdates->setIsTransparent(true);
    checkUpdates->setFocusPolicy(Qt::StrongFocus);
    checkUpdates->setFixedSize(26, 26);
    checkUpdates->hide();
    actions->addWidget(checkUpdates);
    category_ = new InstallationSwitch(controls_);
    actions->addWidget(category_);
    auto* settings = overviewAction(controls_, "PluginRuntimeOverviewManage", desktopText("settings.title"), ElaIconType::Sliders);
    actions->addWidget(settings);
    auto* menu = extensionMenu(settings, "PluginRuntimeExtensionSortMenu");
    sort_ = new QActionGroup(menu);
    sort_->setObjectName("PluginRuntimeExtensionSort");
    const auto option = [this, menu](const char* name, const QString& label, const QString& order) {
        auto* action = menu->addAction(label);
        action->setObjectName(name);
        action->setData(order);
        action->setCheckable(true);
        sort_->addAction(action);
        connect(action, &QAction::toggled, this, [this](bool active) {
            if (!active || !apps_) return;
            applyExtensionFilter();
            plugins_->verticalScrollBar()->setValue(0);
        });
        return action;
    };
    const auto time = desktopText("extensions.installedOn");
    auto* manual = option("PluginRuntimeSortDefault", desktopText("extensions.manualOrder"), {});
    manual->setChecked(true);
    option("PluginRuntimeSortNewest", time + QStringLiteral("  ↓"), QStringLiteral("newest"));
    option("PluginRuntimeSortOldest", time + QStringLiteral("  ↑"), QStringLiteral("oldest"));
    menu->addSeparator();
    appLayout_ = new QAction(this);
    appLayout_->setObjectName("PluginRuntimeAppLayout");
    appOrder_ = new QAction(this);
    appOrder_->setObjectName("PluginRuntimeAppOrder");
    auto* reset = menu->addAction(desktopText("extensions.restoreOrder"), this, [this, manual] {
        appOrder_->setData(QStringList{});
        if (!manual->isChecked()) manual->trigger();
    });
    reset->setObjectName("PluginRuntimeResetAppOrder");
    connect(menu, &QMenu::aboutToShow, this, [this, reset, manual] {
        reset->setEnabled(!manual->isChecked() || !appOrder_->data().toStringList().isEmpty());
    });
    auto* sources = extensionMenu(settings, "PluginRuntimeImportMenu");
    connect(settings, &QToolButton::clicked, menu, [this, settings, menu, sources] {
        auto* popup = category_->isChecked() ? sources : menu;
        popup->popup(settings->mapToGlobal({settings->width() - popup->sizeHint().width(), settings->height() + 4}));
    });
    controls_->hide();
    searchMotion_.setEasingCurve(QEasingCurve::OutCubic);
    connect(&searchMotion_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        searchProgress_ = value.toDouble();
        positionSurfaces();
    });
    connect(filter_, &QToolButton::toggled, this, &HomePage::moveSearch);
    connect(category_, &QToolButton::toggled, this, [this] {
        applyExtensionFilter();
        plugins_->verticalScrollBar()->setValue(0);
    });
    error_ = new ElaText(content);
    error_->setObjectName("PluginRuntimeHomeError");
    error_->setTextFormat(Qt::PlainText);
    error_->setWordWrap(true);
    error_->hide();
    layout->addWidget(error_);
    apps_ = new ExtensionApps(appLayout_, appOrder_, manual, plugins_, content);
    apps_->inspect = [this](const QString& id, const QString& instance, bool configure) {
        openCard(id, instance, configure);
    };
    apps_->backgroundMenu = [menu](const QPoint& point) { menu->popup(point); };
    layout->addWidget(apps_);
    catalog_ = new ExtensionCards(content);
    const auto addSource = [this, sources](const char* name, ElaIconType::IconName symbol) {
        auto* source = catalog_->findChild<QToolButton*>(name);
        auto* entry = sources->addAction(source->accessibleName(), source, &QToolButton::click);
        connect(sources, &QMenu::aboutToShow, entry, [entry, source, symbol] {
            entry->setIcon(actionSymbol(symbol));
            entry->setEnabled(source->isEnabled());
        });
    };
    addSource("PluginRuntimeHomeInstallFromFile", ElaIconType::FileImport);
    addSource("PluginRuntimeHomeInstallFromGitHub", ElaIconType::Link);
    catalog_->inspect = [this](const QString& id) { openCard(id, {}); };
    layout->addWidget(catalog_);
    content->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(content, &QWidget::customContextMenuRequested, this, [this, menu, sources, content](const QPoint& point) {
        if (showDetails_) (category_->isChecked() ? sources : menu)->popup(content->mapToGlobal(point));
    });
    empty_ = new QWidget(content);
    empty_->setObjectName("PluginRuntimeEmptyInstances");
    emptyRow_ = new QBoxLayout(QBoxLayout::LeftToRight, empty_);
    emptyRow_->setContentsMargins(0, 0, 0, 0);
    auto emptyText = new ElaText(plugin_runtime::desktopText("home.noPluginInstancesYet"), 14, empty_);
    emptyText->setObjectName("PluginRuntimeHomeEmpty");
    secondaryText(emptyText);
    emptyRow_->addWidget(emptyText);
    emptyRow_->addStretch();
    layout->addWidget(empty_);
    noMatches_ = new ElaText(plugin_runtime::desktopText("home.noMatchingPluginsFound"), 14, content);
    noMatches_->setObjectName("PluginRuntimeHomeNoMatchingExtensions");
    secondaryText(noMatches_);
    noMatches_->hide();
    layout->addWidget(noMatches_);
    layout->addStretch();
    connect(appLayout_, &QAction::changed, this, &HomePage::applyExtensionFilter);
    connect(appOrder_, &QAction::changed, this, &HomePage::applyExtensionFilter);
    connect(search_, &QLineEdit::textChanged, this, [this] { applyExtensionFilter(); });
    plugins_->setWidget(content);
    content->setAutoFillBackground(false);
    positionSurfaces();
}

void HomePage::attach(QWidget* view, std::function<bool()> available)
{
    if (view_ == view) return;
    available_ = std::move(available);
    view_ = view;
    // 可见宿主的样式表会在改父对象期间继承。先初始化原视图，避免子控件套用旧主题。
    view_->ensurePolished();
    if (!view_) return;
    view_->setParent(this);
    bindWorkbenchPalette(view_);
    backdrop_->watch(view_);
    showPlugins(false);
}

void HomePage::detach(QWidget* view)
{
    if (view_ != view) return;
    available_ = {};
    backdrop_->watch(nullptr);
    drawer_->setDown(false);
    if (QWidget::mouseGrabber() == drawer_) drawer_->releaseMouse();
    if (view_) view_->hide();
    view_.clear();
    showPlugins(false);
}

bool HomePage::reveal(QWidget* view)
{
    if (!view || view_ != view || !available_ || !available_()) return false;
    browsing_ = false;
    controls_->hide();
    searchBar_->hide();
    if (add_->parentWidget() == this) add_->hide();
    plugins_->hide();
    count_->hide();
    moveDrawer(true);
    if (!view_ || browsing_) return false;
    view_->show();
    if (!view_ || browsing_) return false;
    view_->setFocus(Qt::ShortcutFocusReason);
    return view_ && !browsing_;
}

void HomePage::showPlugins(bool focus)
{
    browsing_ = true;
    if (view_) view_->hide();
    controls_->setVisible(browsing_ && bool(showDetails_));
    add_->setVisible(browsing_ && !showDetails_);
    count_->show();
    plugins_->show();
    moveDrawer(focus);
    if (focus && drawer_->isVisible()) drawer_->setFocus(Qt::ShortcutFocusReason);
}

void HomePage::moveSearch(bool open)
{
    searchMotion_.stop();
    if (!open) {
        search_->clear();
        if (filter_->isVisible()) filter_->setFocus(Qt::ShortcutFocusReason);
    }
    const double target = open ? 1. : 0.;
    if (!isVisible() || window()->property("PluginRuntimeReducedMotion").toBool()) {
        searchProgress_ = target;
    } else if (target != searchProgress_) {
        const QSignalBlocker block(searchMotion_);
        searchMotion_.setDuration(std::max(1, qRound(180 * std::abs(target - searchProgress_))));
        searchMotion_.setStartValue(searchProgress_);
        searchMotion_.setEndValue(target);
        searchMotion_.setCurrentTime(0);
        searchMotion_.start();
    }
    positionSurfaces();
    if (open) {
        search_->setFocus(Qt::ShortcutFocusReason);
        search_->selectAll();
    }
}

void HomePage::moveDrawer(bool animate)
{
    const double target = browsing_ ? 1. : 0.;
    drawerMotion_.stop();
    if (!animate || !isVisible() || window()->property("PluginRuntimeReducedMotion").toBool()) {
        drawerProgress_ = target;
    } else if (target != drawerProgress_) {
        // 反向操作时先封住旧时间点的 valueChanged，避免旧曲线把画面推到端点。
        const QSignalBlocker block(drawerMotion_);
        drawerMotion_.setDuration(std::max(1, qRound(300 * std::abs(drawerProgress_ - target))));
        drawerMotion_.setStartValue(drawerProgress_);
        drawerMotion_.setEndValue(target);
        drawerMotion_.setCurrentTime(0);
        drawerMotion_.start();
    }
    positionSurfaces();
}

void HomePage::positionSurfaces()
{
    constexpr int handleHeight = 24;
    const int expanded = std::min(width() <= 580 ? 111 : 148, height() / 3);
    const int closed = std::max(0, height() - handleHeight);
    const int top = qRound(closed + (expanded - closed) * drawerProgress_);
    backdrop_->setGeometry(rect());
    backdrop_->place(top, browsing_);
    const bool ready = view_ && bool(available_);
    if (ready) {
        const bool footer = view_->property("PluginRuntimeStartPageFooter").toInt() == handleHeight;
        view_->setGeometry(0, 0, width(), footer ? height() : closed);
        static_cast<DrawerToggle*>(drawer_)->setBrowsing(browsing_, drawerProgress_);
        const int handleWidth = !browsing_ && width() <= 760 ? 38 : 48;
        drawer_->setGeometry((width() - handleWidth) / 2, top + qRound(9 * drawerProgress_),
                             handleWidth, handleHeight);
        drawer_->raise();
    }
    drawer_->setVisible(ready);
    if (!browsing_) return;
    const int side = std::max(0, width() / 2 - 44);
    const int usable = std::max(0, width() - 24);
    const int toolsWidth = showDetails_ ? std::min(usable, controls_->sizeHint().width()) : add_->sizeHint().width();
    const auto summary = count_->accessibleName();
    const int free = ready ? side : usable - count_->fontMetrics().horizontalAdvance(summary) - 12;
    const bool wrapTools = free < toolsWidth;
    const int toolsTop = top + (wrapTools ? 40 : 0);
    const int toolsLeft = width() - toolsWidth - 12;
    const int summaryWidth = ready ? side : (wrapTools ? usable : usable - toolsWidth - 12);
    count_->setGeometry(12, top, std::max(0, summaryWidth), 42);
    setCardText(count_, summary, count_->width());
    if (!showDetails_ && add_->parentWidget() == this)
        add_->setGeometry(toolsLeft, toolsTop + 6, toolsWidth, 30);
    const bool expandedSearch = showDetails_ && (filter_->isChecked() || searchProgress_ > 0.);
    const int gap = controls_->layout()->spacing();
    const int room = (wrapTools ? usable : free) - toolsWidth - gap;
    const bool below = room < 180;
    const int barWidth = std::min(216, below ? usable : room);
    const int openWidth = qRound(barWidth * searchProgress_);
    const int extra = below ? 0 : openWidth + qRound(gap * searchProgress_);
    controls_->setGeometry(toolsLeft - extra, toolsTop + 8, toolsWidth + extra, 26);
    const int barRight = below ? width() - 12 : toolsLeft + filter_->width();
    // 搜索换行时同步裁切高度，展开和反向收起的中间帧也不能盖住首行操作。
    const int openHeight = below ? qRound(34 * searchProgress_) : 34;
    searchBar_->setGeometry(barRight - openWidth, toolsTop + (below ? 41 : 4), openWidth, openHeight);
    searchBar_->setVisible(expandedSearch);
    const int listTop = toolsTop + 42 + (below && expandedSearch ? qRound(38 * searchProgress_) : 0);
    plugins_->setGeometry(0, listTop, width(), std::max(0, height() - listTop));
}

void HomePage::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape && browsing_) {
        if (!event->isAutoRepeat()) {
            if (apps_->isVisible() && apps_->escape()) { event->accept(); return; }
            if (filter_->isChecked()) filter_->setChecked(false);
            else if (!reveal(view_)) return QWidget::keyPressEvent(event);
        }
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void HomePage::setExtensions(std::vector<ExtensionItem> inventory, bool canRestart, QMap<QString, QString> unreadChangelogs,
                             std::function<void(const QString&, const QString&)> showDetails,
                             std::function<Result<void>(const QString&, ExtensionAction)> requestAction,
                             FolderActions folders)
{
    extensions_ = std::move(inventory);
    canRestart_ = canRestart;
    unreadChangelogs_ = std::move(unreadChangelogs);
    showDetails_ = std::move(showDetails);
    requestExtensionAction_ = std::move(requestAction);
    apps_->manage = {};
    if (folders.manage) {
        apps_->manage = [this, review = std::move(folders.manage)](const QStringList& ids, QAction* layout) {
            dispatchRequest([review, ids, layout] { return review(ids, layout); });
        };
    }
    apps_->review = {};
    if (folders.updates) {
        apps_->review = [this, review = std::move(folders.updates)](const QStringList& ids) {
            dispatchRequest([review, ids] { return review(ids); });
        };
    }
    controls_->setVisible(browsing_ && bool(showDetails_));
    add_->setVisible(browsing_ && !showDetails_);
    if (!showDetails_) filter_->setChecked(false);
    positionSurfaces();
}

void HomePage::organizeInstalled(const QMap<QString, QString>& packages)
{
    // 不能让失败的安装、已有文件夹或审阅后发生的换版改变用户的排列。
    const auto current = [this, packages] {
        if (!showDetails_ || packages.size() < 2) return false;
        for (auto it = packages.cbegin(); it != packages.cend(); ++it) {
            if (it.value().isEmpty() || !apps_->folderFor(it.key()).isEmpty()) return false;
            const auto found = std::find_if(extensions_.cbegin(), extensions_.cend(),
                [&](const auto& item) { return item.id == it.key(); });
            if (found == extensions_.cend() || found->builtin || found->missing || found->packageHash != it.value())
                return false;
        }
        return true;
    };
    if (!current()) return;
    apps_->nameFolder(packages.keys(), {}, current, [this] {
        category_->setChecked(false);
        filter_->setChecked(false);
        showPlugins(false);
    });
}

void HomePage::focusExtensions(const QString& category)
{
    showPlugins(false);
    if (!showDetails_) return;
    if (!category.isEmpty()) {
        category_->setChecked(false);
        search_->setText(QStringLiteral("category:") + category);
    }
    filter_->setChecked(true);
    search_->setFocus(Qt::ShortcutFocusReason);
    search_->selectAll();
}

void HomePage::focusInstance(const QString& key)
{
    showPlugins(false);
    for (const auto& entry : entries_) {
        const auto found = std::any_of(entry.instances.cbegin(), entry.instances.cend(),
            [&](const auto& instance) { return instance.id == key; });
        if (!found) continue;
        category_->setChecked(entry.uninstalled());
        search_->clear();
        auto* target = entry.uninstalled() ? catalog_->find(entry.item.id) : apps_->reveal(entry.item.id);
        if (target) {
            plugins_->ensureWidgetVisible(target);
            target->setFocus(Qt::OtherFocusReason);
        }
        return;
    }
}

void HomePage::openCard(const QString& extension, const QString& instance, bool configure)
{
    const auto access = access_;
    if (!access) return;
    if (!extension.isEmpty() && !configure && showDetails_) {
        const auto details = showDetails_;
        access([details, extension, instance] { details(extension, instance); });
        return;
    }
    const auto manage = manage_;
    if (!manage) return;
    const QPointer<ElaText> message(error_);
    access([message, manage, instance, configure] {
        const auto result = manage(instance, configure);
        if (message && !result.hasValue())
            message->setText(QString::fromStdString(result.error().message));
        if (message) message->setVisible(!result.hasValue());
    });
}

void HomePage::requestCardAction(const QString& id, ExtensionAction action)
{
    if (requestExtensionAction_)
        dispatchRequest([request = requestExtensionAction_, id, action] { return request(id, action); });
}

void HomePage::dispatchRequest(std::function<Result<void>()> request)
{
    const auto access = access_;
    if (!access) return;
    const QPointer<ElaText> message(error_);
    access([message = QPointer<ElaText>(error_), request = std::move(request)] {
        const auto result = request();
        if (message && !result.hasValue()) message->setText(QString::fromStdString(result.error().message));
        if (message) message->setVisible(!result.hasValue());
    });
}

void HomePage::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    count_->setTextPixelSize(width() <= 580 ? 12 : 13);
    positionSurfaces();
    const auto direction = width() < 560 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
    emptyRow_->setDirection(direction);
}

void HomePage::applyExtensionFilter()
{
    const bool uninstalled = showDetails_ && category_->isChecked();
    const auto query = showDetails_ ? search_->text().trimmed() : QString{};
    std::vector<const HomeEntry*> installed, available;
    for (const auto& entry : entries_)
        (entry.uninstalled() ? available : installed).push_back(&entry);
    const auto direction = sort_->checkedAction()->data().toString();
    if (!direction.isEmpty()) {
        const bool newest = direction == QLatin1String("newest");
        std::stable_sort(installed.begin(), installed.end(), [newest](const auto* a, const auto* b) {
            const auto& left = a->item.installedAt;
            const auto& right = b->item.installedAt;
            if (left.isValid() != right.isValid()) return left.isValid();
            return newest ? left > right : left < right;
        });
    } else {
        QHash<QString, int> rank;
        for (const auto& key : appOrder_->data().toStringList()) rank.insert(key, rank.size());
        if (!rank.isEmpty()) std::stable_sort(installed.begin(), installed.end(), [&rank](const auto* a, const auto* b) {
            return rank.value(a->item.id, rank.size()) < rank.value(b->item.id, rank.size());
        });
    }
    const bool icons = apps_->sync(installed, query, !uninstalled, canRestart_);
    const bool cards = catalog_->sync(available, query, uninstalled);
    empty_->setVisible(!uninstalled && !icons && query.isEmpty());
    noMatches_->setVisible(!icons && !cards && !query.isEmpty());
}

void HomePage::setPlugins(const std::vector<HomePlugin>& plugins,
                          std::function<Result<void>(const QString&, bool, std::uint64_t)> power,
                          std::function<void(const std::function<void()>&)> access,
                          std::function<Result<void>(const QString&, bool)> manage)
{
    access_ = std::move(access);
    manage_ = std::move(manage);
    apps_->power = {};
    if (power) {
        apps_->power = [this, invoke = std::move(power)](const QString& id, bool enabled, std::uint64_t revision) {
            const auto access = access_;
            const auto execute = [invoke, id, enabled, revision, message = QPointer<ElaText>(error_)] {
                const auto result = invoke(id, enabled, revision);
                if (message && !result.hasValue()) message->setText(QString::fromStdString(result.error().message));
                if (message) message->setVisible(!result.hasValue());
            };
            if (access) access(execute);
            else execute();
        };
    }
    apps_->request = {};
    if (access_ && requestExtensionAction_)
        apps_->request = [this](const QString& id, ExtensionAction action) { requestCardAction(id, action); };
    catalog_->request = apps_->request;

    // 只读快照按模块归并。已安装模块优先接管同插件 ID 的实例，目录项从不接管实例。
    entries_.clear();
    QHash<QString, const ExtensionItem*> byPlugin;
    for (const auto& extension : extensions_) {
        if (extension.kind == ExtensionKind::Language ||
            (extension.kind == ExtensionKind::Desktop && !extension.current) || extension.pluginId.isEmpty()) continue;
        auto& entry = byPlugin[extension.pluginId];
        if (!entry || (entry->missing && !extension.missing)) entry = &extension;
    }
    QHash<QString, std::vector<HomePlugin>> grouped;
    for (const auto& instance : plugins) {
        if (const auto* extension = byPlugin.value(instance.pluginId)) {
            if (instance.canInspect) grouped[extension->id].push_back(instance);
        } else if (!instance.catalogOnly) {
            ExtensionItem item;
            item.id = QStringLiteral("instance:") + instance.id;
            item.name = instance.title;
            item.pluginId = instance.pluginId;
            item.state = instance.busy ? desktopText("home.working").arg(instance.subtitle) : instance.subtitle;
            entries_.push_back({std::move(item), {instance}, {}, true});
        }
    }
    for (const auto& extension : extensions_)
        entries_.push_back({extension, grouped.take(extension.id), unreadChangelogs_.value(extension.id)});
    if (showDetails_ && requestExtensionAction_)
        for (const auto* entry : discoverExtensions(extensions_))
            entries_.push_back({*entry, {}, {}, false, true});
    const auto instanceCount = std::count_if(plugins.begin(), plugins.end(),
        [](const auto& plugin) { return !plugin.catalogOnly && plugin.canInspect; });
    const auto running = std::count_if(plugins.begin(), plugins.end(),
        [](const auto& plugin) { return !plugin.catalogOnly && plugin.running; });
    const auto attention = std::count_if(plugins.begin(), plugins.end(),
        [](const auto& plugin) { return !plugin.catalogOnly && plugin.needsAttention; }) +
        std::count_if(extensions_.begin(), extensions_.end(), [](const auto& item) { return item.missing || item.pending; });
    auto summary = plugin_runtime::desktopText("home.instancesRunning").arg(instanceCount).arg(running);
    if (showDetails_)
        summary.prepend(plugin_runtime::desktopText("home.extensions").arg(extensions_.size()));
    if (attention)
        summary += plugin_runtime::desktopText("home.needAttention").arg(attention);
    count_->setAccessibleName(summary);
    count_->setToolTip(summary);
    if (!showDetails_ && entries_.empty() && emptyRow_->indexOf(add_) < 0) {
        emptyRow_->insertWidget(1, add_, 0, Qt::AlignLeft);
    } else if (!entries_.empty() && add_->parentWidget() != this) {
        emptyRow_->removeWidget(add_);
        add_->setParent(this);
    }
    add_->setVisible(!showDetails_ && browsing_);
    positionSurfaces();
    applyExtensionFilter();
}
} // namespace plugin_runtime::ui::detail

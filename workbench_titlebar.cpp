#include "workbench_titlebar_p.hpp"
#include "desktop_text.hpp"
#include "brand_p.hpp"
#include "knot_motion_p.hpp"
#include "theme_palette_p.hpp"
#include <QApplication>
#include <QStyle>
#include <QVariant>

#include <ElaAppBar.h>
#include <ElaMenu.h>
#include <ElaMenuBar.h>
#include <ElaTheme.h>
#include <ElaToolButton.h>
#include <ElaWindow.h>
#include <QEvent>
#include <QHBoxLayout>
#include <QPainter>
#include <QScopedValueRollback>
#include <QStyleOption>
#include <QStylePainter>
#include <algorithm>
#include <initializer_list>
#include <stdexcept>

namespace plugin_runtime::ui::detail {
namespace {
constexpr int controlHeight = 30;
constexpr int controlGap = 4;
constexpr int brandWidth = 40;
// The 40 px navigation icon column begins 5 px inside the workbench.
constexpr int brandInset = 5;
constexpr int dragReserve = 48;
constexpr int compactQuickOpenWidth = 36;
constexpr int preferredQuickOpenWidth = 340;

/** @brief 下载和安装期间只绘制进度绳结，保留窗口图标、点击区域及原品牌图。 */
class UpdateButton final : public ElaToolButton {
public:
    explicit UpdateButton(QWidget* parent) : ElaToolButton(parent), progress_(new KnotProgress(this))
    {
        progress_->setObjectName("PluginRuntimePlatformUpdateProgress");
        bindWorkbenchPalette(progress_);
        progress_->hide();
    }

    void setBrandSize(const QSize& size)
    {
        setIconSize(size);
        // 与 Ela 图标使用同一个居中矩形，点击区域保持不变。
        progress_->setGeometry((width() - size.width()) / 2, (height() - size.height()) / 2,
                               size.width(), size.height());
    }
private:
    void paintEvent(QPaintEvent* event) override
    {
        if (progress_->isHidden()) ElaToolButton::paintEvent(event);
    }
    KnotProgress* progress_;
};

class CompactMenuButton final : public ElaToolButton {
public:
    using ElaToolButton::ElaToolButton;

protected:
    void paintEvent(QPaintEvent*) override
    {
        QStyleOptionToolButton appearance;
        initStyleOption(&appearance);
        // The ellipsis is the menu indicator. Keep the actual menu attached for input.
        appearance.features.setFlag(QStyleOptionToolButton::HasMenu, false);
        QStylePainter(this).drawComplexControl(QStyle::CC_ToolButton, appearance);
    }
};

class PlatformUpdateDot final : public QWidget {
public:
    explicit PlatformUpdateDot(QWidget* parent) : QWidget(parent)
    {
        connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { update(); });
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::StatusDanger));
        painter.drawEllipse(rect());
    }
};

// Ela's own two stretches provide the draggable surface between the interactive slots.
QWidget* slot(ElaWindow* window, const char* name, std::initializer_list<QWidget*> controls)
{
    auto area = new QWidget(window);
    area->setObjectName(name);
    area->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    auto layout = new QHBoxLayout(area);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(controlGap);
    for (auto control : controls) layout->addWidget(control, 0, Qt::AlignVCenter);
    return area;
}

int widthHint(QWidget* widget)
{
    return std::clamp(widget->sizeHint().width(), widget->minimumWidth(), widget->maximumWidth());
}

auto hideNativeCaption(ElaAppBar* bar, QWidget* caption)
{
    QLayout* captionLayout = nullptr;
    for (auto layout : bar->layout()->findChildren<QLayout*>())
        if (layout->indexOf(caption) >= 0) {
            captionLayout = layout;
            break;
        }
    return [caption, captionLayout] {
        caption->hide();
        // Ela reserves a horizontal margin even after its label is hidden.
        if (captionLayout) captionLayout->setContentsMargins(0, 0, 0, 0);
    };
}

/** @brief 按应用样式复用缺省原图，避免每次重挂都用新图像键缓存同一张图。 */
QIcon reloadIcon(const QWidget* button)
{
    auto* owner = QApplication::style();
    constexpr auto property = "Loom/Workbench/Reload";
    const auto revision = QStringLiteral("%1/%2/%3/%4/%5")
                              .arg(QApplication::palette().cacheKey()).arg(int(eTheme->getThemeMode()))
                              .arg(button->devicePixelRatioF()).arg(int(button->layoutDirection())).arg(QIcon::themeName());
    auto art = owner->property(property).toMap().value(revision).value<QIcon>();
    if (art.isNull()) {
        art = button->style()->standardIcon(QStyle::SP_BrowserReload);
        owner->setProperty(property, QVariantMap{{revision, art}});
    }
    return art;
}

class WorkbenchTitlebar final : public QObject {
public:
    WorkbenchTitlebar(ElaWindow* window, ElaMenuBar* menus, ElaToolButton* back, ElaToolButton* forward,
                      ElaToolButton* quickOpen, ElaToolButton* navigation, ElaToolButton* panel)
        : QObject(window), appBar_(window->findChild<ElaAppBar*>("ElaAppBar", Qt::FindDirectChildrenOnly)),
          menus_(menus), back_(back), forward_(forward), quickOpen_(quickOpen), navigation_(navigation), panel_(panel)
    {
        if (!appBar_) throw std::logic_error("Pinned Ela application bar unavailable");

        // Keep the OS title and native app icon. Only hide the redundant label in the custom chrome.
        if (auto title = appBar_->findChild<QWidget*>("ElaAppBarTitle", Qt::FindDirectChildrenOnly)) {
            const auto hide = hideNativeCaption(appBar_, title);
            hide();
            connect(window, &QWidget::windowTitleChanged, title, hide);
        }
        // Use the same logo slot for the idle and update states. Keep Ela's native icon on the window itself.
        if (auto passive = appBar_->findChild<QWidget*>("ElaAppBarIcon", Qt::FindDirectChildrenOnly)) {
            const auto hide = hideNativeCaption(appBar_, passive);
            hide();
            connect(window, &QWidget::windowIconChanged, passive, hide);
        }
        update_ = new UpdateButton(window);
        update_->setObjectName("PluginRuntimePlatformUpdate");
        update_->setFixedSize(brandWidth, controlHeight);
        update_->setToolButtonStyle(Qt::ToolButtonIconOnly);
        update_->setIsTransparent(true);
        update_->setFocusPolicy(Qt::TabFocus);
        update_->setAccessibleName(QApplication::applicationDisplayName());
        update_->setEnabled(false);
        connect(eTheme, &ElaTheme::themeModeChanged, this, &WorkbenchTitlebar::syncBrand);
        syncBrand();
        constexpr int dotSize = 6;
        constexpr int dotInset = 3;
        auto dot = new PlatformUpdateDot(update_);
        dot->setObjectName("PluginRuntimePlatformUpdateDot");
        dot->setAttribute(Qt::WA_TransparentForMouseEvents);
        dot->setFixedSize(dotSize, dotSize);
        dot->move(update_->width() - dotInset - dotSize, dotInset);
        dot->hide();
        window->setWindowButtonFlags(window->getWindowButtonFlags() &
            ~(ElaAppBarType::NavigationButtonHint | ElaAppBarType::StayTopButtonHint |
              ElaAppBarType::ThemeChangeButtonHint));

        overflow_ = new CompactMenuButton(window);
        overflow_->setObjectName("PluginRuntimeMenuOverflow");
        overflow_->setElaIcon(ElaIconType::Ellipsis);
        overflow_->setToolButtonStyle(Qt::ToolButtonIconOnly);
        overflow_->setAccessibleName(plugin_runtime::desktopText("workbench.applicationMenu"));
        overflow_->setToolTip(plugin_runtime::desktopText("workbench.applicationMenu"));
        overflow_->setFixedSize(42, controlHeight);
        auto overflowMenu = new ElaMenu(overflow_);
        overflowMenu->setObjectName("PluginRuntimeMenuOverflowPopup");
        for (auto action : menus_->actions()) overflowMenu->addAction(action);
        overflow_->setMenu(overflowMenu);

        for (auto button : {back_, forward_, navigation_, panel_}) button->setFixedSize(32, controlHeight);
        for (auto button : {back_, forward_, quickOpen_, navigation_, panel_, overflow_}) button->setFocusPolicy(Qt::TabFocus);
        quickOpen_->setFixedHeight(controlHeight);
        menus_->setFixedHeight(controlHeight);
        menus_->setMinimumWidth(0);
        menus_->setMaximumWidth(QWIDGETSIZE_MAX);
        left_ = slot(window, "PluginRuntimeTitleMenuControls", {update_, menus_, overflow_});
        left_->layout()->setContentsMargins(brandInset, 0, 0, 0);
        center_ = slot(window, "PluginRuntimeCommandCenter", {back_, forward_, quickOpen_});
        right_ = slot(window, "PluginRuntimeTitleLayoutControls", {navigation_, panel_});
        left_->setMinimumWidth(overflow_->width());
        center_->setMinimumWidth(compactQuickOpenWidth);
        window->setCustomWidget(ElaAppBarType::LeftArea, left_);
        window->setCustomWidget(ElaAppBarType::MiddleArea, center_);
        window->setCustomWidget(ElaAppBarType::RightArea, right_);
        left_->show();
        center_->show();
        right_->show();
        const auto alignContent = [bar = appBar_] {
            const int height = bar->getAppBarHeight();
            // An external desktop supplies its own chrome. Clipped controls would still accept focus.
            bar->setVisible(height > 0);
            // Ela lays out its native controls from the top of the content row.
            const int padding = std::max(0, height - controlHeight);
            bar->layout()->setContentsMargins(0, padding / 2, 0, padding - padding / 2);
        };
        connect(appBar_, &ElaAppBar::pAppBarHeightChanged, this, alignContent);
        alignContent();
        appBar_->installEventFilter(this);
        left_->installEventFilter(this);
        menus_->installEventFilter(this);
        updateWidths();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == menus_ && event->type() == QEvent::FontChange) syncBrand();
        if ((watched == appBar_ || watched == left_) &&
            (event->type() == QEvent::Resize || event->type() == QEvent::Show || event->type() == QEvent::LayoutRequest))
            updateWidths();
        return QObject::eventFilter(watched, event);
    }

private:
    void syncBrand()
    {
        auto art = themedProductIcon();
        if (art.isNull()) art = reloadIcon(update_);
        // Match the visible menu capitals, with a small optical allowance for the mark.
        const int height = std::min(controlHeight - 6, menus_->fontMetrics().capHeight() + 2);
        // Ela paints QIcon into iconSize verbatim, so preserve the artwork's aspect ratio.
        update_->setBrandSize(art.actualSize(QSize(brandWidth - 4, height)));
        auto artworkSizes = art.availableSizes();
        if (artworkSizes.isEmpty()) artworkSizes.append(update_->iconSize() * update_->devicePixelRatioF());
        for (const auto& size : artworkSizes) art.addPixmap(art.pixmap(size), QIcon::Disabled);
        update_->setIcon(art);
    }

    int nativeWidth() const
    {
        // Discard the host slots; the remaining size hints are Ela's icon, window buttons and zero-width stretches.
        const auto layout = appBar_->layout();
        int width = layout->contentsMargins().left() + layout->contentsMargins().right();
        for (int i = 0; i < layout->count(); ++i) {
            const auto item = layout->itemAt(i);
            const auto widget = item->widget();
            if (widget && (widget == left_ || widget == center_ || widget == right_)) continue;
            width += item->sizeHint().width();
        }
        return width;
    }

    void updateWidths()
    {
        if (updating_) return;
        QScopedValueRollback<bool> updating(updating_, true);
        const int updateWidth = brandInset + update_->width() + controlGap;
        left_->setMinimumWidth(overflow_->width() + updateWidth);
        const int available = appBar_->width() - nativeWidth() - dragReserve - updateWidth;
        const int fullMenu = widthHint(menus_);
        const int navigation = widthHint(navigation_);
        const int panel = widthHint(panel_);
        const int fullRight = navigation + controlGap + panel;
        const int readableSearch = std::max(168, quickOpen_->fontMetrics().horizontalAdvance(quickOpen_->text()) +
                                                    quickOpen_->iconSize().width() + 28);
        const int preferredSearch = std::max(preferredQuickOpenWidth, readableSearch);
        const int history = widthHint(back_) + widthHint(forward_) + 2 * controlGap;
        // Re-expand the menu and history together only when they no longer shrink Quick Open.
        const bool full = available >= fullMenu + fullRight + history + preferredSearch;
        const int afterMenu = available - (full ? fullMenu : overflow_->width());
        const bool showPanel = afterMenu >= panel + compactQuickOpenWidth;
        const bool showNavigation = showPanel && afterMenu >= fullRight + compactQuickOpenWidth;
        const int right = showNavigation ? fullRight : showPanel ? panel : 0;
        const int search = afterMenu - right - (full ? history : 0);
        const bool showCaption = search >= readableSearch;

        menus_->setVisible(full);
        overflow_->setVisible(!full);
        navigation_->setVisible(showNavigation);
        panel_->setVisible(showPanel);
        back_->setVisible(full);
        forward_->setVisible(full);
        quickOpen_->setToolButtonStyle(showCaption ? Qt::ToolButtonTextBesideIcon : Qt::ToolButtonIconOnly);
        quickOpen_->setFixedWidth(showCaption ? std::min(search, preferredSearch) : compactQuickOpenWidth);
    }

    ElaAppBar* appBar_;
    ElaMenuBar* menus_;
    ElaToolButton *back_, *forward_, *quickOpen_, *navigation_, *panel_, *overflow_;
    UpdateButton* update_;
    QWidget *left_, *center_, *right_;
    bool updating_ = false;
};
}

void installWorkbenchTitlebar(ElaWindow* window, ElaMenuBar* menus, ElaToolButton* back,
                              ElaToolButton* forward, ElaToolButton* quickOpen, ElaToolButton* navigation,
                              ElaToolButton* panel)
{
    new WorkbenchTitlebar(window, menus, back, forward, quickOpen, navigation, panel);
}
}

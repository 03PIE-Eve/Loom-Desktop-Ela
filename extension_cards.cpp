/** @file extension_cards.cpp
 * @brief 将导入、缺失引用和目录候选铺排在同一张未安装网格上。
 */
#include "extension_apps_p.hpp"
#include "extension_actions_p.hpp"
#include "extension_catalog_p.hpp"
#include "theme_palette_p.hpp"
#include "app_menu_p.hpp"
#include "github_mark_p.hpp"
#include <ElaToolButton.h>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>
#include <QToolTip>
#include <QUrl>
#include <utility>

namespace plugin_runtime::ui::detail {
namespace {
constexpr int cardWidth = 146;
constexpr int cardHeight = 78;
constexpr int cardRadius = 7;
constexpr int gap = 12;

/** @brief 与目录卡片同尺寸的双入口。 */
class InstallCard final : public QWidget {
public:
    /** @brief 始终提供文件导入和 GitHub 导入两个独立焦点。 */
    explicit InstallCard(QWidget* parent) : QWidget(parent)
    {
        setObjectName("PluginRuntimeHomeInstallCard");
        setFixedSize(cardWidth, cardHeight);
        auto layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(16);
        const auto addControl = [this, layout](const char* name, ElaIconType::IconName icon, const QString& label) {
            auto button = new ElaToolButton(this);
            button->setObjectName(name);
            button->setAccessibleName(label);
            button->setToolTip(label);
            button->setElaIcon(icon);
            button->setIconSize(QSize(23, 23));
            button->setFixedSize(40, 40);
            button->setBorderRadius(cardRadius);
            button->setIsTransparent(true);
            button->setCursor(Qt::PointingHandCursor);
            button->setFocusPolicy(Qt::StrongFocus);
            button->setEnabled(false);
            layout->addWidget(button, 0, Qt::AlignVCenter);
        };
        layout->addStretch();
        addControl("PluginRuntimeHomeInstallFromFile", ElaIconType::Plus, plugin_runtime::desktopText("workbench.installExtensionFromFile"));
        addControl("PluginRuntimeHomeInstallFromGitHub", ElaIconType::Link, plugin_runtime::desktopText("workbench.installExtensionFromGitHub"));
        layout->addStretch();
        connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { update(); });
    }

protected:
    /** @brief 整格进入时刷新虚线。 */
    void enterEvent(QEvent* event) override
    {
        QWidget::enterEvent(event);
        update();
    }

    /** @brief 移出时撤销整格高亮。 */
    void leaveEvent(QEvent* event) override
    {
        QWidget::leaveEvent(event);
        update();
    }

    /** @brief 虚线框只由容器绘制，内部按钮保留独立反馈。 */
    void paintEvent(QPaintEvent*) override
    {
        const auto mode = eTheme->getThemeMode();
        const bool highlighted = underMouse();
        const auto color = [mode](ElaThemeType::ThemeColor role) { return eTheme->getThemeColor(mode, role); };
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(color(highlighted ? ElaThemeType::PrimaryNormal : ElaThemeType::BasicBorderDeep),
                            1.5, Qt::DashLine, Qt::RoundCap));
        if (highlighted) painter.setBrush(color(ElaThemeType::BasicHoverAlpha));
        painter.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), cardRadius, cardRadius);
    }
};

} // namespace

/** @brief 标题和图标不接收指针事件，悬停底色和焦点框只画在整张卡片上。 */
class InstallTile final : public QAbstractButton {
public:
    /** @brief 标题进入详情或安装审阅，底部各按钮独立操作。 */
    InstallTile(ExtensionCards* owner, bool catalog)
        : QAbstractButton(owner), owner_(owner), catalog_(catalog), title_(new QLabel(this)),
          install_(new ActionButton({}, this)), repository_(new ElaToolButton(this)), remove_(new ActionButton({}, this))
    {
        setObjectName(catalog ? "PluginRuntimeCatalogApp" : "PluginRuntimePluginCard");
        setFixedSize(cardWidth, cardHeight);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_Hover);
        auto label = font();
        label.setPixelSize(12);
        label.setBold(true);
        title_->setFont(label);
        title_->setObjectName("PluginRuntimePluginTitle");
        title_->setTextFormat(Qt::PlainText);
        title_->setGeometry(37, 7, 100, 24);
        title_->setAttribute(Qt::WA_TransparentForMouseEvents);
        title_->setAutoFillBackground(false);
        repository_->setObjectName("PluginRuntimeCatalogRepository");
        repository_->setIsTransparent(true);
        repository_->setIconSize({18, 18});
        repository_->setBorderRadius(6);
        repository_->setCursor(Qt::PointingHandCursor);
        repository_->setGeometry(8, 40, 30, 30);
        repository_->setFocusPolicy(Qt::StrongFocus);
        install_->setObjectName("PluginRuntimePluginPackage");
        remove_->setObjectName("PluginRuntimePluginRemove");
        remove_->setGeometry(8, 40, 62, 30);
        remove_->setText(desktopText("configuration.remove"));
        for (auto* button : {install_, remove_}) {
            button->setAttribute(Qt::WA_NoMousePropagation);
            button->setAutoDefault(false);
            button->setBorderRadius(6);
            label.setBold(false);
            button->setFont(label);
            secondaryButton(button);
        }
        connect(this, &QAbstractButton::clicked, this, [this] {
            if (catalog_) install_->click();
            else if (owner_->inspect) owner_->inspect(item_.id);
        });
        connect(install_, &QPushButton::clicked, this, [this] { invoke(ExtensionAction::Install); });
        connect(remove_, &QPushButton::clicked, this, [this] { invoke(ExtensionAction::Uninstall); });
        connect(repository_, &QToolButton::clicked, this, [this] {
            if (!repository_->isVisible() || !repository_->isEnabled()) return;
            const auto* source = catalogEntry(item_.id);
            if (source && !QDesktopServices::openUrl(QUrl(source->item.repository)))
                QToolTip::showText(repository_->mapToGlobal(repository_->rect().bottomLeft()),
                                   desktopText("extensions.openRepositoryFailed").arg(source->item.repository), repository_);
        });
        hold_.setSingleShot(true);
        connect(&hold_, &QTimer::timeout, this, [this] {
            if (!isDown()) return;
            setDown(false);
            popup(mapToGlobal(rect().center()));
        });
        const auto theme = [this](ElaThemeType::ThemeMode mode) {
            const auto ink = eTheme->getThemeColor(mode, ElaThemeType::BasicText);
            repository_->setIcon(githubMark(mode));
            title_->setStyleSheet(QStringLiteral("background:transparent; border:none; color:%1;").arg(ink.name()));
            update();
        };
        connect(eTheme, &ElaTheme::themeModeChanged, this, theme);
        theme(eTheme->getThemeMode());
    }
    /** @brief 目录来源和缺失引用的权限由当前宿主快照决定。 */
    void present(const ExtensionItem& item)
    {
        if (item_.icon != item.icon) artwork_ = {};
        item_ = item;
        setProperty("PluginRuntimeExtensionId", item.id);
        setProperty("PluginRuntimeUninstalled", true);
        setAccessibleName(item.name);
        const bool identifier = item.name == item.id || item.name == item.pluginId;
        title_->setText(title_->fontMetrics().elidedText(item.name.simplified(),
            identifier ? Qt::ElideLeft : Qt::ElideRight, title_->width()));
        title_->setAccessibleName(item.name);
        const auto* source = catalog_ ? catalogEntry(item.id) : nullptr;
        const bool local = source && !source->online;
        const auto action = desktopText(local ? "extensions.installLocalCatalog" : "extensions.install");
        const bool removable = !catalog_ && extensionRemovesWorkspaceReference(&item);
        remove_->setVisible(removable);
        remove_->setEnabled(removable && bool(owner_->request));
        remove_->setAccessibleName(item.name + " · " + desktopText("extensions.removeWorkspaceReference"));
        remove_->setToolTip(remove_->accessibleName());
        repository_->setVisible(source != nullptr);
        if (source) {
            repository_->setAccessibleName(item.name + " · " + desktopText("githubAccount.openGitHub"));
            repository_->setToolTip(repository_->accessibleName() + QLatin1Char('\n') + source->item.repository);
        }
        const int left = removable ? 76 : source ? 43 : 8;
        install_->setGeometry(left, 40, width() - left - 8, 30);
        install_->setText(local ? desktopText("extensions.importShort") : action);
        install_->setAccessibleName(item.name + " · " + action);
        install_->setToolTip(install_->accessibleName());
        install_->setEnabled(owner_->request && extensionOffers(&item, ExtensionAction::Install));
        const auto origin = desktopText(source ? "extensions.builtInCatalog" : "extensions.workspaceReference");
        QStringList fields{item.name, origin + QStringLiteral(" · ") + desktopText("home.notInstalledPlugins"),
                           item.id, item.publisher, item.repository, item.state, action};
        fields.removeAll(QString{});
        setAccessibleDescription(fields.join(QLatin1Char('\n')));
        setToolTip(accessibleDescription().toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")));
        update();
    }

protected:
    /** @brief 只在卡片范围内绘制一次半透明底纹，图标按当前设备像素比取样。 */
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const auto mode = eTheme->getThemeMode();
        const auto text = eTheme->getThemeColor(mode, ElaThemeType::BasicText);
        const auto tint = [text](int alpha) { auto color = text; color.setAlpha(alpha); return color; };
        const bool hot = underMouse() || isDown();
        const bool focused = elaShowsKeyboardFocus(this);
        painter.setPen(focused ? QPen(eTheme->getThemeColor(mode, ElaThemeType::PrimaryNormal), 2) :
                                 QPen(tint(hot ? 75 : 42)));
        painter.setBrush(tint(isDown() ? 30 : hot ? 18 : 4));
        const qreal inset = focused ? 1. : .5;
        painter.drawRoundedRect(QRectF(rect()).adjusted(inset, inset, -inset, -inset), cardRadius, cardRadius);
        if (artwork_.isNull() || artwork_.devicePixelRatioF() != devicePixelRatioF())
            artwork_ = extensionArtwork("extension:" + item_.id, item_.icon, 24, devicePixelRatioF());
        QRect artwork({}, artwork_.size().scaled(24, 24, Qt::KeepAspectRatio));
        artwork.moveCenter(QRect(8, 7, 24, 24).center());
        painter.drawPixmap(artwork, artwork_);
    }
    /** @brief 键盘与鼠标共用同一入口。 */
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            if (!event->isAutoRepeat()) {
                if (repository_->hasFocus()) repository_->click();
                else click();
            }
        } else if (event->key() == Qt::Key_Menu || (event->key() == Qt::Key_F10 && event->modifiers() == Qt::ShiftModifier))
            popup(mapToGlobal(rect().center()));
        else return QAbstractButton::keyPressEvent(event);
        event->accept();
    }
    /** @brief 右键不会直接安装。 */
    void contextMenuEvent(QContextMenuEvent* event) override
    {
        event->accept();
        popup(event->reason() == QContextMenuEvent::Keyboard ? mapToGlobal(rect().center()) : event->globalPos());
    }
    /** @brief 长按卡片正文进入菜单。 */
    void mousePressEvent(QMouseEvent* event) override
    {
        QAbstractButton::mousePressEvent(event);
        if (event->button() == Qt::LeftButton) hold_.start(550);
    }
    /** @brief 释放后不能再次触发延迟菜单。 */
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        hold_.stop();
        QAbstractButton::mouseReleaseEvent(event);
    }
    /** @brief 移出时取消长按与整格悬停。 */
    void leaveEvent(QEvent* event) override
    {
        hold_.stop();
        QAbstractButton::leaveEvent(event);
        update();
    }
    /** @brief 不依赖主题控件内部的鼠标跟踪。 */
    void enterEvent(QEvent* event) override
    {
        QAbstractButton::enterEvent(event);
        update();
    }
private:
    /** @brief 发送前再次核对当前操作，始终走现有的详情审阅。 */
    void invoke(ExtensionAction action)
    {
        const auto request = owner_->request;
        if (isVisible() && isEnabled() && request && extensionOffers(&item_, action) &&
            (action != ExtensionAction::Uninstall || extensionRemovesWorkspaceReference(&item_)))
            request(item_.id, action);
    }
    /** @brief 标明目录来源，复制标识不触发安装或联网。 */
    void popup(const QPoint& position)
    {
        hold_.stop();
        setDown(false);
        auto* menu = new AppMenu(this, "PluginRuntimeCatalogActions", item_.name, item_.repository);
        connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
        if (!catalog_) menu->command(ElaIconType::CircleInfo, desktopText("extensions.details"), this, &QAbstractButton::click);
        if (install_->isEnabled()) {
            const auto* source = catalog_ ? catalogEntry(item_.id) : nullptr;
            const bool local = source && !source->online;
            menu->command(local ? ElaIconType::FileImport : ElaIconType::Download,
                desktopText(local ? "extensions.installLocalCatalog" : "extensions.install"), install_, &QPushButton::click);
        }
        if (remove_->isVisible() && remove_->isEnabled())
            menu->command(ElaIconType::TrashCan, desktopText("extensions.removeWorkspaceReference"), remove_, &QPushButton::click);
        menu->addSeparator();
        if (!item_.repository.isEmpty()) {
            menu->command(ElaIconType::Link, desktopText("extensions.copyRepository"), this, [this] {
                QApplication::clipboard()->setText(item_.repository);
            });
        }
        menu->command(ElaIconType::Copy, desktopText("extensions.copyModuleID"), this, [this] {
            QApplication::clipboard()->setText(item_.moduleId.isEmpty() ? item_.id : item_.moduleId);
        });
        menu->popup(position);
    }
    ExtensionCards* owner_;
    bool catalog_;
    QLabel* title_;
    ActionButton* install_;
    ElaToolButton* repository_;
    ActionButton* remove_;
    QPixmap artwork_;
    ExtensionItem item_;
    QTimer hold_;
};

ExtensionCards::ExtensionCards(QWidget* parent)
    : QWidget(parent), grid_(new QGridLayout(this)), import_(new InstallCard(this))
{
    setObjectName("PluginRuntimeExtensionCatalog");
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    grid_->setSizeConstraint(QLayout::SetNoConstraint);
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setSpacing(gap);
    grid_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    hide();
}

bool ExtensionCards::sync(const std::vector<const HomeEntry*>& entries, const QString& query, bool active)
{
    auto previous = std::exchange(tiles_, {});
    QList<QWidget*> shown{import_};
    for (const auto* entry : entries) {
        const auto& item = entry->item;
        auto* card = previous.take(item.id);
        if (card && card->property("PluginRuntimeCatalogEntry").toBool() != entry->catalog) {
            previous.insert(item.id, card);
            card = nullptr;
        }
        if (!card) {
            card = new InstallTile(this, entry->catalog);
            card->setProperty("PluginRuntimeCatalogEntry", entry->catalog);
        }
        tiles_.insert(item.id, card);
        card->present(item);
        const bool match = entry->matches(query, {});
        if (match) shown.append(card);
        card->setVisible(match);
    }
    for (auto* card : std::as_const(previous)) {
        card->setEnabled(false);
        card->hide();
        card->deleteLater();
    }
    if (shown != shown_) {
        shown_ = shown;
        arrange();
    }
    setVisible(active);
    return active && shown.size() > 1;
}

QWidget* ExtensionCards::find(const QString& id) const
{
    return tiles_.value(id);
}

void ExtensionCards::arrange()
{
    columns_ = std::max(1, (width() + gap) / (cardWidth + gap));
    while (auto* entry = grid_->takeAt(0)) delete entry;
    for (int index = 0; index < shown_.size(); ++index)
        grid_->addWidget(shown_[index], index / columns_, index % columns_);
    updateGeometry();
}

void ExtensionCards::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (columns_ != std::max(1, (width() + gap) / (cardWidth + gap))) arrange();
}
} // namespace plugin_runtime::ui::detail

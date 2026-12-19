/** @file home.cpp
 * @brief 首页卡片展示扩展与工作区实例，打开详情仍留在当前页面。
 */
#include "appearance_p.hpp"
#include "workbench_styled_controls_p.hpp"
#include "desktop_text.hpp"
#include "brand_p.hpp"
#include "extension_actions_p.hpp"
#include "home_p.hpp"
#include "start_backdrop_p.hpp"
#include "theme_palette_p.hpp"
#include <ElaComboBox.h>
#include <ElaFlowLayout.h>
#include "workbench_symbol_p.hpp"
#include <ElaPushButton.h>
#include <ElaScrollArea.h>
#include <ElaScrollPageArea.h>
#include <ElaText.h>
#include <ElaToggleSwitch.h>
#include <ElaToolButton.h>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QImage>
#include <QLayout>
#include <QApplication>
#include <QKeyEvent>
#include <QToolButton>
#include <QMouseEvent>
#include <QMetaObject>
#include <QPainter>
#include <QPixmapCache>
#include <QPen>
#include <QPixmap>
#include <QScrollArea>
#include <QScrollBar>
#include <QResizeEvent>
#include <QSet>
#include <QSignalBlocker>
#include <QString>
#include <QVBoxLayout>
#include <QVariant>
#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

namespace plugin_runtime::ui::detail {
namespace {
constexpr int cardWidth = 280;
constexpr int cardHeight = 176;
constexpr int cardRadius = 8;
constexpr int cardPadding = 14;
constexpr int cardIconSize = 48;
constexpr int cardHeaderSpacing = 12;
constexpr int cardInlineSpacing = 6;
constexpr int cardStateIconSize = 16;
constexpr int cardContentWidth = cardWidth - 2 * cardPadding;
constexpr int cardHeaderTextWidth = cardContentWidth - cardIconSize - cardHeaderSpacing;
constexpr int cardActionWidth = (cardContentWidth - cardInlineSpacing) / 2;
constexpr int lampSize = 16;
constexpr int lampDotDiameter = 10;
constexpr int lampViewportWidth = 80;
constexpr int lampRowHeight = 24;
enum ExtensionView { InstalledExtensions, NotInstalledExtensions };

/** @brief ElaFlowLayout 即使关闭动画也会缓存已移除项的地址。批量撤卡后只迁移仍在的布局项，保留控件和顺序。 */
ElaFlowLayout* installCardLayout(QWidget* cards, ElaFlowLayout* previous = nullptr)
{
    auto* flow = new ElaFlowLayout(0, 12, 12);
    flow->setIsAnimation(false);
    if (previous) {
        while (auto* item = previous->takeAt(0))
            flow->addItem(item);
        delete previous;
    }
    cards->setLayout(flow);
    return flow;
}

struct CardActions {
    bool enabled = false;
    bool canToggle = false;
    MissingRemoval removal = MissingRemoval::None;
    ExtensionAction package = ExtensionAction::Uninstall;
    bool canManagePackage = false;
    std::optional<ExtensionUpdate> update;
};

CardActions cardActions(const ExtensionItem& item, bool canRestart)
{
    const bool enabled = extensionEnabled(&item);
    const auto package = extensionPackageAction(&item);
    const bool busy = item.update && item.update->downloading;
    return {enabled, !busy && extensionOffers(&item, extensionActivationAction(!enabled)),
            busy ? MissingRemoval::None : missingRemoval(&item), package,
            extensionOffers(&item, package) && (package != ExtensionAction::Restart || canRestart), item.update};
}

void setCardText(ElaText* label, const QString& value, int width, Qt::TextElideMode mode = Qt::ElideRight)
{
    const auto visible = label->fontMetrics().elidedText(value.simplified(), mode, width);
    if (label->text() != visible)
        label->setText(visible);
}

class PluginCard final : public ElaScrollPageArea {
public:
    explicit PluginCard(QWidget* parent) : ElaScrollPageArea(parent), details_(new QWidget(this))
    {
        setBorderRadius(cardRadius);
        auto* shell = new QVBoxLayout(this);
        shell->setContentsMargins(0, 0, 0, 0);
        shell->setSizeConstraint(QLayout::SetNoConstraint);
        shell->addWidget(details_);
    }
    QWidget* details() const { return details_; }
    void setOpen(std::function<void()> open) { open_ = std::move(open); }
    void setOpenable(bool openable) { openable_ = openable; }
    /** @brief 复用卡片的详情入口和快照，紧凑模式不重建管理操作及其连接。 */
    bool setOverview(bool overview)
    {
        const bool compact = overview && !property("PluginRuntimeExtensionId").toString().isEmpty();
        if (compact_ == compact) return false;
        compact_ = compact;
        pressed_ = false;
        details_->setVisible(!compact);
        setFixedSize(compact ? QSize(146, 46) : QSize(cardWidth, cardHeight));
        update();
        return true;
    }
    void setIndicator(const QPixmap& icon, bool enabled, bool attention, bool unread)
    {
        art_ = icon;
        enabled_ = enabled;
        attention_ = attention;
        unread_ = unread;
        if (compact_) update();
    }

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        pressed_ = openable_ && event->button() == Qt::LeftButton && onCard(event->pos());
        if (pressed_) { event->accept(); setFocus(Qt::MouseFocusReason); }
        else ElaScrollPageArea::mousePressEvent(event);
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (!std::exchange(pressed_, false)) { ElaScrollPageArea::mouseReleaseEvent(event); return; }
        event->accept();
        if (event->button() == Qt::LeftButton && rect().contains(event->pos()) && onCard(event->pos()))
            openDetails();
    }
    void keyPressEvent(QKeyEvent* event) override
    {
        if (hasFocus() && openable_ && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_Space)) {
            event->accept();
            if (!event->isAutoRepeat()) openDetails();
            return;
        }
        ElaScrollPageArea::keyPressEvent(event);
    }
    void paintEvent(QPaintEvent* event) override
    {
        if (compact_) paintOverview();
        else ElaScrollPageArea::paintEvent(event);
        if (!hasFocus()) return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::PrimaryNormal), 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(rect().adjusted(2, 2, -3, -3), getBorderRadius(), getBorderRadius());
    }

private:
    bool onCard(const QPoint& point) const
    {
        const auto* child = childAt(point);
        return !child || child == details_;
    }
    void paintOverview()
    {
        QPainter painter(this);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const auto text = eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::BasicText);
        const bool dark = text.lightness() > 128;
        const auto tint = [text](int alpha) { return QColor(text.red(), text.green(), text.blue(), alpha); };
        painter.setPen(tint(underMouse() ? 73 : 42));
        painter.setBrush(tint(underMouse() ? 18 : 4));
        painter.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 7, 7);
        const QSize scaled = art_.size().scaled(24, 24, Qt::KeepAspectRatio);
        painter.drawPixmap(QRect(QPoint(20 - scaled.width() / 2, 23 - scaled.height() / 2), scaled), art_);
        auto label = font();
        label.setPixelSize(12);
        label.setWeight(QFont::DemiBold);
        painter.setFont(label);
        painter.setPen(text);
        const QRect title(37, 0, width() - 57, height());
        painter.drawText(title, Qt::AlignVCenter | Qt::TextSingleLine,
                         painter.fontMetrics().elidedText(accessibleName(), Qt::ElideRight, title.width()));
        painter.setPen(Qt::NoPen);
        painter.setBrush(attention_ ? QColor(dark ? "#f6ba73" : "#aa5900")
                         : enabled_ ? QColor(dark ? "#8bc4b1" : "#247859") : tint(96));
        painter.drawEllipse(QPoint(width() - 11, 23), 3, 3);
        if (unread_) {
            painter.setBrush(eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::StatusDanger));
            painter.drawEllipse(QPoint(31, 11), 3, 3);
        }
    }
    void openDetails()
    {
        if (!openable_ || !isEnabled()) return;
        const auto open = open_;
        if (open) open();
    }
    std::function<void()> open_;
    QWidget* const details_;
    QPixmap art_;
    bool compact_ = false, enabled_ = false, attention_ = false, unread_ = false;
    bool openable_ = false, pressed_ = false;
};

class ChangelogDot final : public QWidget {
public:
    explicit ChangelogDot(QWidget* parent) : QWidget(parent)
    {
        setObjectName("PluginRuntimePluginChangelogDot");
        setFixedSize(12, 12);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { update(); });
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::StatusDanger));
        painter.drawEllipse(QPointF(width() / 2.0, height() / 2.0), 4, 4);
    }
};

class InstallCard final : public QWidget {
public:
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
            button->setIconSize(QSize(36, 36));
            button->setFixedSize(48, 48);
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
    void enterEvent(QEvent* event) override
    {
        QWidget::enterEvent(event);
        update();
    }

    void leaveEvent(QEvent* event) override
    {
        QWidget::leaveEvent(event);
        update();
    }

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

class InstanceLamp final : public ElaToolButton {
public:
    InstanceLamp(const QString& key, QWidget* parent) : ElaToolButton(parent)
    {
        setObjectName("PluginRuntimePluginInstanceLamp");
        setProperty("PluginRuntimeInstanceKey", key);
        setFixedSize(lampSize, lampSize);
        setIconSize(QSize(lampDotDiameter, lampDotDiameter));
        setIsTransparent(true);
        setAttribute(Qt::WA_NoMousePropagation);
        connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { updateIcon(); });
    }

    /** @brief 管理器可在窗口存活时反复重建卡片，只解除当前实例灯的主题连接。 */
    ~InstanceLamp() override
    {
        QObject::disconnect(eTheme, &ElaTheme::themeModeChanged, this, nullptr);
    }

    void updateInstance(const HomePlugin& instance, bool openable)
    {
        const auto key = instance.configuration ? instance.id.mid(QStringLiteral("configuration:").size())
                                                : plugin_runtime::desktopText("home.instance").arg(instance.id);
        const auto name = instance.title == key ? key : instance.title + QStringLiteral(" · ") + key;
        const auto status = instance.busy ? plugin_runtime::desktopText("home.working").arg(instance.subtitle) : instance.subtitle;
        setAccessibleName(name);
        setAccessibleDescription(status);
        setToolTip(QStringLiteral("%1<br>%2").arg(name.toHtmlEscaped(), status.toHtmlEscaped()));
        setCursor(openable ? Qt::PointingHandCursor : Qt::ArrowCursor);
        setFocusPolicy(openable ? Qt::StrongFocus : Qt::NoFocus);

        const auto state = lampState(instance);
        if (state != state_ || iconScale_ != devicePixelRatioF()) {
            state_ = state;
            updateIcon();
        }
    }

private:
    enum class State { Stopped, Running, Transitioning, Warning, Error };

    static State lampState(const HomePlugin& instance)
    {
        switch (instance.status.icon) {
        case ElaIconType::CircleXmark: return State::Error;
        case ElaIconType::TriangleExclamation:
        case ElaIconType::CircleQuestion:
        case ElaIconType::Hourglass: return State::Warning;
        default: break;
        }
        if (instance.needsAttention) return State::Error;
        if (instance.busy || instance.status.icon == ElaIconType::ArrowsRotate) return State::Transitioning;
        return instance.running ? State::Running : State::Stopped;
    }

    void updateIcon()
    {
        const auto mode = eTheme->getThemeMode();
        const bool dark = mode == ElaThemeType::Dark;
        QColor tint;
        switch (state_) {
        case State::Stopped: tint = eTheme->getThemeColor(mode, ElaThemeType::BasicDetailsText); break;
        case State::Running: tint = QColor(dark ? "#7ab897" : "#52866e"); break;
        case State::Transitioning: tint = QColor(dark ? "#7faaca" : "#577c98"); break;
        case State::Warning: tint = QColor(dark ? "#c39c6e" : "#987245"); break;
        case State::Error: tint = QColor(dark ? "#cc8588" : "#a66369"); break;
        }

        iconScale_ = devicePixelRatioF();
        const auto pixels = qRound(lampDotDiameter * iconScale_);
        const auto key = QStringLiteral("Loom/Lamp/%1/%2/%3")
                             .arg(tint.rgba()).arg(pixels).arg(iconScale_, 0, 'g', 17);
        QPixmap dot;
        if (!QPixmapCache::find(key, &dot)) {
            dot = QPixmap(pixels, pixels);
            dot.fill(Qt::transparent);
            QPainter painter(&dot);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(tint);
            painter.drawEllipse(dot.rect());
            painter.end();
            dot.setDevicePixelRatio(iconScale_);
            QPixmapCache::insert(key, dot);
        }
        setIcon(QIcon(dot));
    }

    State state_ = State::Stopped;
    qreal iconScale_ = 0;
};

class InstanceLamps final : public ElaScrollArea {
public:
    InstanceLamps(QWidget* parent, std::function<void(const QString&)> open)
        : ElaScrollArea(parent), open_(std::move(open))
    {
        setObjectName("PluginRuntimePluginInstanceLamps");
        setFrameShape(QFrame::NoFrame);
        setFocusPolicy(Qt::NoFocus);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        horizontalScrollBar()->setFixedHeight(lampRowHeight - lampSize);
        horizontalScrollBar()->setSingleStep(lampSize);
        setFixedHeight(lampRowHeight);
        setWidget(new QWidget(this));
        widget()->setAutoFillBackground(false);
        layout_ = new QHBoxLayout(widget());
        layout_->setContentsMargins(0, 0, 0, 0);
        layout_->setSpacing(0);
        bindWorkbenchContentPalette(this);
    }

    QSize minimumSizeHint() const override { return {lampSize, lampRowHeight}; }

    void sync(const std::vector<HomePlugin>& instances, bool openable)
    {
        QSet<QString> retained;
        int index = 0;
        for (const auto& instance : instances) {
            const auto key = instance.id;
            retained.insert(key);
            auto& button = buttons_[key];
            if (!button) {
                button = new InstanceLamp(key, widget());
                connect(button.data(), &QToolButton::clicked, this, [this, key] {
                    const auto open = open_;
                    if (open) open(key);
                });
            }
            if (layout_->indexOf(button) != index) {
                layout_->removeWidget(button);
                layout_->insertWidget(index, button);
            }
            button->updateInstance(instance, openable);
            ++index;
        }
        for (auto it = buttons_.begin(); it != buttons_.end();) {
            if (retained.contains(it.key())) { ++it; continue; }
            layout_->removeWidget(it.value());
            it.value()->hide();
            it.value()->deleteLater();
            it = buttons_.erase(it);
        }
        const int contentWidth = index * lampSize;
        widget()->setFixedSize(contentWidth, lampSize);
        setFixedWidth(std::min(contentWidth, lampViewportWidth));
        setVisible(index > 0);
    }

    InstanceLamp* lamp(const QString& key) const { return buttons_.value(key); }

private:
    QHBoxLayout* layout_;
    QMap<QString, QPointer<InstanceLamp>> buttons_;
    std::function<void(const QString&)> open_;
};

struct HomeCard {
    HomePlugin plugin;
    QString extensionId{};
    QByteArray icon{};
    CardActions actions{};
    QString publisher{};
    QStringList categories{};
    std::vector<HomePlugin> instances{};

    QString searchText() const
    {
        auto values = QStringList{plugin.title, publisher, extensionId, plugin.pluginId, plugin.id} + categories;
        for (const auto& instance : instances)
            values << instance.title << instance.id << instance.identity;
        return values.join(QLatin1Char('\n'));
    }
};

std::vector<HomeCard> homeCards(const std::vector<HomePlugin>& instances, const std::vector<ExtensionItem>& extensions,
                                bool canRestart)
{
    QHash<QString, const ExtensionItem*> byPlugin;
    for (const auto& extension : extensions) {
        if (extension.kind == ExtensionKind::Language ||
            (extension.kind == ExtensionKind::Desktop && !extension.current) || extension.pluginId.isEmpty()) continue;
        auto& entry = byPlugin[extension.pluginId];
        if (!entry || (entry->missing && !extension.missing)) entry = &extension;
    }
    std::vector<HomeCard> cards;
    QHash<QString, std::vector<HomePlugin>> grouped;
    for (const auto& instance : instances) {
        if (const auto* extension = byPlugin.value(instance.pluginId)) {
            if (instance.canInspect) grouped[extension->id].push_back(instance);
        } else if (!instance.catalogOnly) {
            HomeCard card{instance};
            if (instance.canInspect) card.instances.push_back(instance);
            cards.push_back(std::move(card));
        }
    }
    for (const auto& extension : extensions) {
        HomePlugin plugin{QStringLiteral("extension:") + extension.id, extension.name, extension.state};
        plugin.pluginId = extension.pluginId;
        QStringList identity;
        if (!extension.publisher.isEmpty()) identity << extension.publisher;
        if (!extension.version.isEmpty()) identity << extension.version;
        if (extension.kind == ExtensionKind::Desktop) identity << plugin_runtime::desktopText("home.desktopExtension");
        else if (extension.kind == ExtensionKind::Language) identity << plugin_runtime::desktopText("home.languageExtension");
        else if (extension.kind == ExtensionKind::Service)
            identity << plugin_runtime::desktopText(extension.builtin ? "extensions.platformService" : "extensions.serviceExtension");
        if (extension.builtin) identity << productText("extensions.originInstallation");
        else if (!extension.packageHash.isEmpty()) identity << plugin_runtime::desktopText("extensions.originUser");
        plugin.identity = identity.isEmpty() ? extension.id : identity.join(QStringLiteral(" · "));
        plugin.needsAttention = extension.missing || extension.pending;
        plugin.status.icon = plugin.needsAttention ? ElaIconType::TriangleExclamation :
                             extension.current ? ElaIconType::CircleCheck :
                             extension.kind == ExtensionKind::Language ? ElaIconType::Language : ElaIconType::PuzzlePiece;
        cards.push_back({std::move(plugin), extension.id, extension.icon, cardActions(extension, canRestart), extension.publisher,
                         extension.categories, grouped.take(extension.id)});
    }
    return cards;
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
        "QToolButton:hover {background:rgba(128,128,128,57);} QToolButton:focus {border-color:palette(highlight);}"));
    const auto updateIcon = [button, glyph](ElaThemeType::ThemeMode mode) {
        button->setIcon(workbenchSymbol(glyph, 26, eTheme->getThemeColor(mode, ElaThemeType::BasicText)));
    };
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, button, updateIcon);
    updateIcon(eTheme->getThemeMode());
    return button;
}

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
/** @brief 实例标识决定卡片配色，使用 Ela 图标，不借用插件提供的图像对象。 */
QPixmap pluginIcon(const QString& id, int pixels)
{
    const QColor colors[]{QColor("#3476cb"), QColor("#7c5cc4"), QColor("#168c96"), QColor("#c17b38")};
    const auto size = std::max(96, pixels);
    const auto scale = size / 96.0;
    QPixmap pixmap(size, size);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(colors[qHash(id) % 4]);
    painter.drawRoundedRect(pixmap.rect(), 20 * scale, 20 * scale);
    const auto inset = qRound(24 * scale);
    const auto glyphSize = qRound(48 * scale);
    const auto glyph = workbenchSymbol(ElaIconType::PuzzlePiece, qRound(42 * scale), Qt::white);
    painter.drawPixmap(inset, inset, glyph.pixmap(glyphSize, glyphSize));
    return pixmap;
}

class PluginCardIcon final : public ElaText {
public:
    explicit PluginCardIcon(QWidget* parent) : ElaText(parent)
    {
        setObjectName("PluginRuntimePluginIcon");
        setFixedSize(cardIconSize, cardIconSize);
        setAlignment(Qt::AlignCenter);
    }

    void setArtwork(const QString& id, const QByteArray& source)
    {
        if (renderedScale_ > 0 && id_ == id && source_ == source) return;
        id_ = id;
        source_ = source;
        renderAtScale(devicePixelRatioF());
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        const auto scale = devicePixelRatioF();
        // A window can move to another screen without a change in the card data.
        if (renderedScale_ > 0 && renderedScale_ != scale) renderAtScale(scale);
        ElaText::paintEvent(event);
    }

private:
    void renderAtScale(qreal scale)
    {
        const auto pixels = size() * scale;
        QPixmap art;
        if (!source_.isEmpty()) art.loadFromData(source_, "PNG");
        if (art.isNull()) art = pluginIcon(id_, pixels.width());
        auto image = art.scaled(pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        image.setDevicePixelRatio(scale);
        renderedScale_ = scale;
        setPixmap(image);
    }

    QString id_;
    QByteArray source_;
    qreal renderedScale_ = 0;
};
} // namespace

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
    count_->setObjectName("PluginRuntimeInstanceSummary");
    controls_ = new QWidget(this);
    bannerRow_ = new QHBoxLayout(controls_);
    bannerRow_->setContentsMargins(0, 0, 0, 0);
    bannerRow_->setSpacing(6);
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
    add_ = new ActionButton(plugin_runtime::desktopText("home.addPluginInstance"), controls_);
    add_->setObjectName("PluginRuntimeWelcomePlugins");
    primaryButton(add_);
    bannerRow_->addWidget(add_, 0, Qt::AlignLeft | Qt::AlignVCenter);
    install_ = new ActionButton(plugin_runtime::desktopText("home.installExtension"), controls_);
    install_->setObjectName("PluginRuntimeHomeInstallExtension");
    primaryButton(install_);
    bannerRow_->addWidget(install_, 0, Qt::AlignLeft | Qt::AlignVCenter);
    install_->hide();
    category_ = new ElaComboBox(controls_);
    category_->setObjectName("PluginRuntimeHomeExtensionCategory");
    category_->setProperty("ElaTranslucentFill", true);
    category_->setBorderRadius(6);
    category_->setAccessibleName(plugin_runtime::desktopText("home.extensionCategory"));
    category_->setToolTip(category_->accessibleName());
    category_->addItems({plugin_runtime::desktopText("home.installedPlugins"), plugin_runtime::desktopText("home.notInstalledPlugins")});
    category_->setMinimumWidth(110);
    category_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    category_->hide();
    bannerRow_->addWidget(category_);
    auto checkUpdates = new ElaToolButton(controls_);
    checkUpdates->setObjectName("PluginRuntimeHomeCheckUpdates");
    checkUpdates->setElaIcon(ElaIconType::ArrowsRotate);
    checkUpdates->setIconSize(QSize(16, 16));
    checkUpdates->setBorderRadius(6);
    checkUpdates->setIsTransparent(true);
    checkUpdates->setFocusPolicy(Qt::StrongFocus);
    checkUpdates->hide();
    bannerRow_->addWidget(checkUpdates);
    search_ = createWorkbenchLineEdit(controls_);
    search_->setProperty("ElaTranslucentFill", true);
    search_->setObjectName("PluginRuntimeHomeExtensionSearch");
    search_->setAccessibleName(plugin_runtime::desktopText("home.searchPlugins"));
    search_->setPlaceholderText(plugin_runtime::desktopText("home.searchByNamePublisherOrID"));
    search_->setMaximumWidth(420);
    search_->setClearButtonEnabled(true);
    search_->hide();
    category_->setFixedHeight(search_->height());
    checkUpdates->setFixedSize(search_->height(), search_->height());
    bannerRow_->addWidget(search_, 1);
    overviewSwitch_ = overviewAction(controls_, "PluginRuntimeHomeOverview", desktopText("workbench.overview"), ElaIconType::Grid2);
    overviewSwitch_->hide();
    bannerRow_->addWidget(overviewSwitch_);
    overviewTools_ = new QWidget(this);
    auto* actions = new QHBoxLayout(overviewTools_);
    actions->setContentsMargins(0, 0, 0, 0);
    actions->setSpacing(5);
    auto* filter = overviewAction(overviewTools_, "PluginRuntimeOverviewSearch", search_->accessibleName(),
                                  ElaIconType::MagnifyingGlass);
    actions->addWidget(filter);
    auto* segments = new QWidget(overviewTools_);
    auto* tabs = new QHBoxLayout(segments);
    tabs->setContentsMargins(0, 0, 0, 0);
    tabs->setSpacing(0);
    for (int i : {InstalledExtensions, NotInstalledExtensions}) {
        auto* tab = new QToolButton(segments);
        tab->setObjectName(i == 0 ? "PluginRuntimeOverviewInstalled" : "PluginRuntimeOverviewAvailable");
        tab->setText(category_->itemText(i));
        tab->setAutoExclusive(true);
        tab->setCheckable(true);
        tab->setFocusPolicy(Qt::StrongFocus);
        tab->setCursor(Qt::PointingHandCursor);
        tab->setChecked(i == category_->currentIndex());
        tab->setFixedHeight(26);
        const auto theme = [tab](ElaThemeType::ThemeMode mode) {
            tab->setStyleSheet(QStringLiteral(
                "QToolButton {font-size:12px; padding:0 5px; color:%1; border-radius:5px;"
                "border:1px solid transparent; background:rgba(128,128,128,24);}"
                "QToolButton:hover {background:rgba(128,128,128,48);}"
                "QToolButton:checked {background:rgba(80,160,195,56);border-color:rgba(90,165,194,86);}"
                "QToolButton:focus {border-color:%2;}")
                .arg(eTheme->getThemeColor(mode, ElaThemeType::BasicText).name(),
                     eTheme->getThemeColor(mode, ElaThemeType::PrimaryNormal).name()));
        };
        theme(eTheme->getThemeMode());
        connect(eTheme, &ElaTheme::themeModeChanged, tab, theme);
        tabs->addWidget(tab);
        connect(tab, &QToolButton::clicked, category_, [this, i] { category_->setCurrentIndex(i); });
        connect(category_, QOverload<int>::of(&QComboBox::currentIndexChanged), tab,
                [tab, i](int index) { if (i == index) tab->setChecked(true); });
    }
    actions->addWidget(segments);
    auto* manage = overviewAction(overviewTools_, "PluginRuntimeOverviewManage", desktopText("workbench.managePlugins"),
                                  ElaIconType::Sliders);
    actions->addWidget(manage);
    overviewTools_->hide();
    connect(filter, &QToolButton::clicked, this, [this] {
        category_->setCurrentIndex(InstalledExtensions);
        focusExtensions();
    });
    connect(manage, &QToolButton::clicked, this, [this] {
        selectExtensionView(true);
        category_->setFocus(Qt::ShortcutFocusReason);
    });
    connect(overviewSwitch_, &QToolButton::clicked, this, [this, manage] {
        search_->clear();
        selectExtensionView(false);
        manage->setFocus(Qt::ShortcutFocusReason);
    });
    error_ = new ElaText(content);
    error_->setObjectName("PluginRuntimeHomeError");
    error_->setTextFormat(Qt::PlainText);
    error_->setWordWrap(true);
    error_->hide();
    layout->addWidget(error_);
    cards_ = new QWidget(content);
    cards_->setObjectName("PluginRuntimePluginCards");
    flow_ = installCardLayout(cards_);
    installCard_ = new InstallCard(cards_);
    flow_->addWidget(installCard_);
    installCard_->hide();
    layout->addWidget(cards_);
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
    connect(search_, &QLineEdit::textChanged, this, [this] { applyExtensionFilter(false); });
    connect(category_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] { applyExtensionFilter(false); });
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
    detailed_ = false;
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
    overviewTools_->hide();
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
    selectExtensionView(detailed_);
    count_->show();
    plugins_->show();
    moveDrawer(focus);
    if (focus && drawer_->isVisible()) drawer_->setFocus(Qt::ShortcutFocusReason);
}

bool HomePage::offersOverview() const
{
    return view_ && showDetails_ && view_->property("PluginRuntimeStartPageOverview").toBool();
}

void HomePage::selectExtensionView(bool detailed)
{
    detailed_ = detailed;
    const bool available = offersOverview();
    const bool overview = available && !detailed_;
    overviewTools_->setVisible(browsing_ && overview);
    overviewSwitch_->setVisible(available && detailed_);
    controls_->setVisible(browsing_ && !overview);
    bool changed = false;
    for (auto item : items_) {
        if (item) changed |= static_cast<PluginCard*>(item.data())->setOverview(overview);
    }
    if (changed) {
        flow_->invalidate();
        cards_->updateGeometry();
    }
    positionSurfaces();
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
    const int overviewWidth = overviewTools_->sizeHint().width();
    const bool compact = side < (overviewTools_->isHidden() ? (overviewSwitch_->isHidden() ? 405 : 455) : overviewWidth);
    const int toolsWidth = compact ? std::max(0, width() - 24) : std::min(520, side);
    const int summaryWidth = ready ? side : (compact ? width() - 24 : width() - toolsWidth - 32);
    count_->setGeometry(12, top, std::max(0, summaryWidth), 42);
    controls_->setGeometry(width() - toolsWidth - 12, top + (compact ? 41 : 4), toolsWidth, 34);
    overviewTools_->setGeometry(width() - overviewWidth - 12, top + (compact ? 45 : 8), overviewWidth, 26);
    const int listTop = top + (compact ? 80 : 42);
    plugins_->setGeometry(0, listTop, width(), std::max(0, height() - listTop));
}

void HomePage::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape && browsing_ && !event->isAutoRepeat() && reveal(view_)) {
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void HomePage::setExtensions(std::vector<ExtensionItem> inventory, bool canRestart, QMap<QString, QString> unreadChangelogs,
                             std::function<void(const QString&, const QString&)> showDetails,
                             std::function<Result<void>(const QString&, ExtensionAction)> requestAction)
{
    extensions_ = std::move(inventory);
    canRestart_ = canRestart;
    unreadChangelogs_ = std::move(unreadChangelogs);
    showDetails_ = std::move(showDetails);
    requestExtensionAction_ = std::move(requestAction);
    add_->setVisible(!showDetails_);
    category_->setVisible(bool(showDetails_));
    search_->setVisible(bool(showDetails_));
    selectExtensionView(detailed_);
}

void HomePage::focusExtensions(const QString& category)
{
    detailed_ = true;
    showPlugins(false);
    if (!category.isEmpty()) {
        category_->setCurrentIndex(InstalledExtensions);
        search_->setText(QStringLiteral("category:") + category);
    }
    if (search_->isVisible()) {
        QWidget* target = search_->isEnabled() ? static_cast<QWidget*>(search_) : category_;
        target->setFocus(Qt::ShortcutFocusReason);
        if (target == search_) search_->selectAll();
        return;
    }
    if (install_->isVisible()) install_->setFocus(Qt::ShortcutFocusReason);
}

void HomePage::focusInstance(const QString& key)
{
    detailed_ = true;
    showPlugins(false);
    category_->setCurrentIndex(InstalledExtensions);
    QPointer<QWidget> target = items_.value(key).data();
    if (!target) {
        for (auto card : items_) {
            if (!card) continue;
            auto lamps = static_cast<InstanceLamps*>(card->findChild<ElaScrollArea*>("PluginRuntimePluginInstanceLamps"));
            if (!lamps) continue;
            if (auto lamp = lamps->lamp(key)) {
                if (card->isHidden()) search_->clear();
                lamps->ensureWidgetVisible(lamp, 0, 0);
                target = lamp;
                break;
            }
        }
    }
    if (!target) return;
    if (target->isHidden()) search_->clear();
    plugins_->ensureWidgetVisible(target);
    target->setFocus(Qt::OtherFocusReason);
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
    const auto access = access_;
    const auto request = requestExtensionAction_;
    if (!access || !request) return;
    const QPointer<ElaText> message(error_);
    access([message, request, id, action] {
        const auto result = request(id, action);
        if (message && !result.hasValue()) message->setText(QString::fromStdString(result.error().message));
        if (message) message->setVisible(!result.hasValue());
    });
}

void HomePage::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    positionSurfaces();
    const auto direction = width() < 560 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
    emptyRow_->setDirection(direction);
}

void HomePage::applyExtensionFilter(bool layoutChanged)
{
    const bool browsing = showDetails_ && category_->currentIndex() == NotInstalledExtensions;
    const auto query = showDetails_ && !browsing ? search_->text().trimmed() : QString{};
    search_->setEnabled(!browsing);
    install_->setVisible(showDetails_ && !browsing);
    const auto terms = query.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const bool filterCategory = query.startsWith(QStringLiteral("category:"), Qt::CaseInsensitive);
    const auto category = query.mid(9).trimmed();
    bool hasMatch = false;
    for (auto card : items_) {
        if (!card) continue;
        const auto text = card->property("PluginRuntimeExtensionSearchText").toString();
        const bool matches = !browsing && (filterCategory
            ? card->property("PluginRuntimeExtensionCategories").toStringList().contains(category, Qt::CaseInsensitive)
            : std::all_of(terms.begin(), terms.end(), [&](const QString& term) {
            return text.contains(term, Qt::CaseInsensitive);
            }));
        hasMatch |= matches;
        layoutChanged |= card->isHidden() == matches;
        // Set visibility explicitly for newly added cards before the layout's deferred show.
        card->setVisible(matches);
    }
    layoutChanged |= installCard_->isHidden() == browsing;
    installCard_->setVisible(browsing);
    cards_->setVisible(hasMatch || browsing);
    empty_->setVisible(!browsing && items_.isEmpty() && terms.isEmpty());
    noMatches_->setVisible(!hasMatch && !terms.isEmpty());
    if (layoutChanged) {
        flow_->invalidate();
        cards_->updateGeometry();
    }
}

void HomePage::setPlugins(const std::vector<HomePlugin>& plugins,
                          std::function<Result<void>(const QString&, bool, std::uint64_t)> power,
                          std::function<void(const std::function<void()>&)> access,
                          std::function<Result<void>(const QString&, bool)> manage)
{
    power_ = std::move(power);
    access_ = std::move(access);
    manage_ = std::move(manage);
    bool layoutChanged = false;
    QSet<QString> retained;
    const auto cards = homeCards(plugins, extensions_, canRestart_);
    for (const auto& card : cards) {
        const auto& plugin = card.plugin;
        retained.insert(plugin.id);
        auto item = items_.value(plugin.id);
        if (!item) {
            layoutChanged = true;
            auto area = new PluginCard(cards_);
            item = area;
            item->setObjectName("PluginRuntimePluginCard");
            item->setProperty("PluginRuntimePluginId", plugin.id);
            item->setFixedSize(cardWidth, cardHeight);
            area->setOpen([this, item, id = plugin.id] {
                if (!item) return;
                const auto extension = item->property("PluginRuntimeExtensionId").toString();
                openCard(extension, extension.isEmpty() ? id : QString{});
            });
            auto body = new QVBoxLayout(area->details());
            body->setContentsMargins(cardPadding, cardPadding, cardPadding, cardPadding);
            body->setSpacing(5);
            body->setSizeConstraint(QLayout::SetNoConstraint);
            auto header = new QHBoxLayout;
            header->setSpacing(cardHeaderSpacing);
            auto icon = new PluginCardIcon(item);
            header->addWidget(icon);
            auto changelog = new ChangelogDot(icon);
            changelog->move(cardIconSize - changelog->width(), 0);
            auto text = new QVBoxLayout;
            text->setSpacing(4);
            auto title = new ElaText(item);
            title->setObjectName("PluginRuntimePluginTitle");
            title->setTextFormat(Qt::PlainText);
            title->setWordWrap(false);
            title->setTextPixelSize(16);
            title->setIsBold(true);
            title->setMinimumWidth(0);
            title->setFixedHeight(lampRowHeight);
            auto status = new ElaText(item);
            status->setObjectName("PluginRuntimePluginStatus");
            status->setTextFormat(Qt::PlainText);
            status->setWordWrap(false);
            status->setTextPixelSize(13);
            auto titleRow = new QHBoxLayout;
            titleRow->setSpacing(cardInlineSpacing);
            titleRow->addWidget(title, 1);
            auto lamps = new InstanceLamps(item, [this, item](const QString& key) {
                if (item && item->focusPolicy() != Qt::NoFocus)
                    openCard(item->property("PluginRuntimeExtensionId").toString(), key);
            });
            titleRow->addWidget(lamps, 0, Qt::AlignTop);
            text->addLayout(titleRow);
            auto statusRow = new QHBoxLayout;
            statusRow->setSpacing(cardInlineSpacing);
            auto stateIcon = new ElaText(item);
            stateIcon->setObjectName("PluginRuntimePluginStateIcon");
            stateIcon->setFixedSize(cardStateIconSize, cardStateIconSize);
            statusRow->addWidget(stateIcon);
            statusRow->addWidget(status, 1);
            text->addLayout(statusRow);
            header->addLayout(text, 1);
            body->addLayout(header);
            auto footer = new QHBoxLayout;
            footer->setSpacing(cardInlineSpacing);
            auto identity = new ElaText(plugin_runtime::desktopText("home.instance").arg(plugin.id), 12, item);
            identity->setObjectName("PluginRuntimePluginIdentity");
            identity->setTextFormat(Qt::PlainText);
            identity->setWordWrap(false);
            secondaryText(identity);
            footer->addWidget(identity, 1);
            auto button = new KeyboardToggleSwitch(item);
            button->setObjectName("PluginRuntimePluginPower");
            button->setAttribute(Qt::WA_NoMousePropagation);
            // Align the identity row with adjacent instances even when a package has no power switch.
            identity->setMinimumHeight(button->minimumHeight());
            footer->addWidget(button, 0, Qt::AlignVCenter);
            body->addLayout(footer);
            body->addStretch(1);
            auto configure = new ActionButton(plugin_runtime::desktopText("home.configure"), item);
            configure->setObjectName("PluginRuntimePluginConfigure");
            configure->setAttribute(Qt::WA_NoMousePropagation);
            configure->setBorderRadius(6);
            configure->setEnabled(plugin.configuration);
            configure->setToolTip(plugin.configuration
                                      ? plugin_runtime::desktopText("home.editAndSaveTheConfigurationForThis")
                                      : plugin_runtime::desktopText("home.theHostCreatedThisInstanceOutsideThe"));
            body->addWidget(configure);
            connect(configure, &QPushButton::clicked, this, [this, id = plugin.id] { openCard({}, id, true); });
            auto extensionTools = new QHBoxLayout;
            extensionTools->setSpacing(cardInlineSpacing);
            auto activation = createExtensionSwitch(item, "PluginRuntimePluginActivation");
            extensionTools->addWidget(activation, 1, Qt::AlignCenter);
            auto remove = new ActionButton({}, item);
            remove->setObjectName("PluginRuntimePluginRemove");
            remove->setAttribute(Qt::WA_NoMousePropagation);
            remove->setAutoDefault(false);
            remove->setBorderRadius(6);
            remove->setFixedWidth(cardActionWidth);
            extensionTools->addWidget(remove);
            auto packageControl = new ExtensionPackageControl(item, "PluginRuntimePluginPackage");
            packageControl->setObjectName("PluginRuntimePluginPackageControl");
            packageControl->setFixedWidth(cardActionWidth);
            auto package = packageControl->button();
            package->setBorderRadius(6);
            extensionTools->addWidget(packageControl);
            connect(activation, &ElaToggleSwitch::toggled, this, [this, item, activation](bool enabled) {
                const bool current = activation->property("PluginRuntimeExtensionEnabled").toBool();
                activation->syncChecked(current);
                if (!item || !activation->isEnabled() || enabled == current) return;
                const auto id = item->property("PluginRuntimeExtensionId").toString();
                QMetaObject::invokeMethod(this, [this, id, control = QPointer<ElaToggleSwitch>(activation), enabled] {
                    if (control && control->isEnabled() && control->getIsToggled() != enabled)
                        requestCardAction(id, extensionActivationAction(enabled));
                }, Qt::QueuedConnection);
            });
            // 详情页会重新读取目录，按最新的引用或安装摘要请求确认。
            connect(remove, &QPushButton::clicked, this, [this, item, remove] {
                if (item && remove->isEnabled())
                    requestCardAction(item->property("PluginRuntimeExtensionId").toString(), ExtensionAction::Uninstall);
            });
            connect(package, &QPushButton::clicked, this, [this, item, package] {
                if (item && package->isEnabled())
                    requestCardAction(item->property("PluginRuntimeExtensionId").toString(),
                        static_cast<ExtensionAction>(package->property("PluginRuntimeExtensionAction").toInt()));
            });
            body->addLayout(extensionTools);
            for (auto label : item->findChildren<ElaText*>()) label->setAttribute(Qt::WA_TransparentForMouseEvents);
            flow_->addWidget(item);
            items_.insert(plugin.id, item);
            // 发出时捕获修订，排队执行；刷新后的新修订不能覆盖旧点击的 CAS。
            connect(button, &ElaToggleSwitch::toggled, this,
                    [this, button = QPointer<ElaToggleSwitch>(button), id = plugin.id](bool enabled) {
                        if (!button || !button->isEnabled() || !power_)
                            return;
                        auto invoke = power_;
                        auto access = access_;
                        const auto revision = button->property("PluginRuntimeConfigurationRevision").toULongLong();
                        auto execute = [this, button, id, revision, enabled, invoke] {
                            if (!button || !button->isEnabled())
                                return;
                            QPointer<HomePage> alive(this);
                            button->setEnabled(false);
                            if (!alive)
                                return;
                            auto result = invoke(id, enabled, revision);
                            if (!alive)
                                return;
                            QPointer<ElaText> message(error_);
                            if (!result.hasValue())
                                message->setText(QString::fromStdString(result.error().message));
                            if (message)
                                message->setVisible(!result.hasValue());
                        };
                        QMetaObject::invokeMethod(
                            this,
                            [execute, access] {
                                if (access)
                                    access(execute);
                                else
                                    execute();
                            },
                            Qt::QueuedConnection);
                    });
        }
        auto title = item->findChild<ElaText*>("PluginRuntimePluginTitle");
        auto status = item->findChild<ElaText*>("PluginRuntimePluginStatus");
        auto button = item->findChild<ElaToggleSwitch*>("PluginRuntimePluginPower");
        auto configure = item->findChild<QPushButton*>("PluginRuntimePluginConfigure");
        auto changelog = item->findChild<QWidget*>("PluginRuntimePluginChangelogDot");
        auto lamps = static_cast<InstanceLamps*>(item->findChild<ElaScrollArea*>("PluginRuntimePluginInstanceLamps"));
        const bool standalone = card.extensionId.isEmpty();
        const bool canOpen = !standalone ? bool(showDetails_) : plugin.canInspect && bool(manage_);
        item->setProperty("PluginRuntimeExtensionId", card.extensionId);
        layoutChanged |= static_cast<PluginCard*>(item.data())->setOverview(!detailed_ && offersOverview());
        item->setProperty("PluginRuntimeExtensionSearchText", card.searchText());
        item->setProperty("PluginRuntimeExtensionCategories", card.categories);
        const auto changelogVersion = unreadChangelogs_.value(card.extensionId);
        const bool hasChangelog = !changelogVersion.isEmpty();
        changelog->setVisible(hasChangelog);
        const auto changelogCaption = hasChangelog
            ? plugin_runtime::desktopText("home.openExtensionChangelog").arg(plugin.title, changelogVersion) : QString{};
        changelog->setAccessibleName(changelogCaption);
        item->setFocusPolicy(canOpen ? Qt::StrongFocus : Qt::NoFocus);
        item->setCursor(canOpen ? Qt::PointingHandCursor : Qt::ArrowCursor);
        static_cast<PluginCard*>(item.data())->setOpenable(canOpen);
        item->setAccessibleName(plugin.title);
        lamps->sync(card.instances, canOpen);
        configure->setVisible(standalone);
        configure->setAccessibleName(plugin.title + QStringLiteral(" · ") + configure->text());
        auto activation = static_cast<KeyboardToggleSwitch*>(item->findChild<ElaToggleSwitch*>("PluginRuntimePluginActivation"));
        auto packageControl = static_cast<ExtensionPackageControl*>(item->findChild<QWidget*>("PluginRuntimePluginPackageControl"));
        auto package = packageControl->button();
        const bool canManage = !standalone && access_ && requestExtensionAction_;
        const auto unavailable = plugin_runtime::desktopText("extensions.thisActionIsUnavailableForTheSelected");
        const auto activationCaption = plugin_runtime::desktopText("configuration.enable");
        const auto describe = [&](QWidget* control, const QString& caption, const QString& description, bool available) {
            control->setEnabled(available);
            control->setAccessibleName(plugin.title + QStringLiteral(" · ") + caption);
            control->setToolTip(available ? description : unavailable);
            control->setAccessibleDescription(control->toolTip());
        };
        auto remove = item->findChild<QPushButton*>("PluginRuntimePluginRemove");
        const bool showRemoval = card.actions.removal != MissingRemoval::None;
        const bool reference = card.actions.removal == MissingRemoval::Reference;
        remove->setVisible(showRemoval);
        remove->setText(reference ? plugin_runtime::desktopText("configuration.remove")
                                  : extensionPackageCaption(ExtensionAction::Uninstall));
        const auto removal = reference ? plugin_runtime::desktopText("extensions.removeWorkspaceReference") : remove->text();
        describe(remove, removal, removal, canManage && showRemoval);
        activation->setVisible(!showRemoval);
        activation->setProperty("PluginRuntimeExtensionEnabled", card.actions.enabled);
        activation->syncChecked(card.actions.enabled);
        describe(activation, activationCaption, card.actions.enabled ? plugin_runtime::desktopText("configuration.disable") : activationCaption,
                 canManage && card.actions.canToggle);
        package->setProperty("PluginRuntimeExtensionAction", static_cast<int>(card.actions.package));
        packageControl->sync(card.actions.package, card.actions.update, canManage && card.actions.canManagePackage);
        describe(package, package->text(), extensionPackageDescription(card.actions.package, card.actions.update),
                 package->isEnabled());
        button->setVisible(standalone);
        auto icon = item->findChild<PluginCardIcon*>("PluginRuntimePluginIcon");
        icon->setArtwork(plugin.id, card.icon);
        static_cast<PluginCard*>(item.data())->setIndicator(icon->pixmap(Qt::ReturnByValue),
            card.actions.enabled, plugin.needsAttention || plugin.busy, hasChangelog);
        button->setProperty("PluginRuntimeConfigurationRevision", QVariant::fromValue<qulonglong>(plugin.revision));
        auto identity = item->findChild<ElaText*>("PluginRuntimePluginIdentity");
        const auto identityText =
            plugin.identity.isEmpty() ? plugin_runtime::desktopText("home.instance").arg(plugin.id) : plugin.identity;
        const auto identityWidth = cardContentWidth - (standalone ? button->width() + cardInlineSpacing : 0);
        setCardText(identity, identityText, identityWidth, standalone ? Qt::ElideMiddle : Qt::ElideRight);
        identity->setAccessibleName(identityText);
        identity->setToolTip(QStringLiteral("<span>%1</span>").arg(identityText.toHtmlEscaped()));
        const int titleWidth = cardHeaderTextWidth - (card.instances.empty() ? 0 : lamps->width() + cardInlineSpacing);
        setCardText(title, plugin.title, titleWidth);
        title->setAccessibleName(plugin.title);
        const auto state = plugin.busy ? plugin_runtime::desktopText("home.working").arg(plugin.subtitle) : plugin.subtitle;
        setCardText(status, state, cardHeaderTextWidth - cardStateIconSize - cardInlineSpacing);
        status->setAccessibleName(state);
        item->setAccessibleDescription(hasChangelog ? state + '\n' + changelogCaption : state);
        auto stateIcon = item->findChild<ElaText*>("PluginRuntimePluginStateIcon");
        auto presentation = plugin.status;
        if (plugin.busy)
            presentation.icon = ElaIconType::ArrowsRotate;
        stateIcon->setPixmap(statusIcon(presentation).pixmap(cardStateIconSize, cardStateIconSize));
        stateIcon->setAccessibleName(state);
        button->setEnabled(static_cast<bool>(power_) && !plugin.busy &&
                           (plugin.canStop || plugin.canLoad || plugin.canRetry));
        if (button->getIsToggled() != plugin.enabled) {
            const QSignalBlocker blocked(button);
            button->setIsToggled(plugin.enabled);
        }
        const auto action = plugin.configuration ? (plugin.enabled ? plugin_runtime::desktopText("home.disableConfigurationEntry")
                                                                   : plugin_runtime::desktopText("home.enableConfigurationEntry"))
                            : plugin.canStop     ? plugin_runtime::desktopText("home.stopPlugin")
                            : plugin.canRetry    ? plugin_runtime::desktopText("home.retryLoading")
                                                 : plugin_runtime::desktopText("home.loadPlugin");
        const auto hint = !power_       ? plugin_runtime::desktopText("home.manageThisInstanceFromItsPlugin")
                          : plugin.busy ? plugin_runtime::desktopText("home.anOperationIsAlreadyInProgress")
                          : !(plugin.canStop || plugin.canLoad || plugin.canRetry)
                              ? plugin_runtime::desktopText("home.changesAreUnavailableCheckThePluginManager")
                              : action;
        button->setToolTip(hint);
        button->setAccessibleDescription(hint);
        button->setAccessibleName(action);
        auto tooltip = QStringLiteral("%1<br>%2<br>%3")
            .arg(plugin.title.toHtmlEscaped(), state.toHtmlEscaped(), identityText.toHtmlEscaped());
        if (hasChangelog) tooltip += QStringLiteral("<br>") + changelogCaption.toHtmlEscaped();
        item->setToolTip(tooltip);
    }
    const auto beforeRemoval = items_.size();
    for (auto it = items_.begin(); it != items_.end();) {
        if (retained.contains(it.key())) {
            ++it;
            continue;
        }
        auto item = it.value();
        it = items_.erase(it);
        layoutChanged = true;
        if (item) {
            item->setEnabled(false);
            item->hide();
            flow_->removeWidget(item);
            item->deleteLater();
        }
    }
    if (items_.size() != beforeRemoval)
        flow_ = installCardLayout(cards_, flow_);
    const auto instanceCount = std::count_if(plugins.begin(), plugins.end(),
        [](const auto& plugin) { return !plugin.catalogOnly && plugin.canInspect; });
    const auto running = std::count_if(plugins.begin(), plugins.end(),
        [](const auto& plugin) { return !plugin.catalogOnly && plugin.running; });
    const auto attention = std::count_if(plugins.begin(), plugins.end(),
        [](const auto& plugin) { return !plugin.catalogOnly && plugin.needsAttention; }) +
        std::count_if(cards.begin(), cards.end(), [](const auto& card) { return !card.extensionId.isEmpty() && card.plugin.needsAttention; });
    auto summary = plugin_runtime::desktopText("home.instancesRunning").arg(instanceCount).arg(running);
    if (showDetails_)
        summary.prepend(plugin_runtime::desktopText("home.extensions").arg(extensions_.size()));
    if (attention)
        summary += plugin_runtime::desktopText("home.needAttention").arg(attention);
    count_->setText(summary);
    if (!showDetails_ && cards.empty() && emptyRow_->indexOf(add_) < 0)
        emptyRow_->insertWidget(1, add_, 0, Qt::AlignLeft);
    else if (!cards.empty() && bannerRow_->indexOf(add_) < 0)
        bannerRow_->addWidget(add_, 0, Qt::AlignLeft | Qt::AlignVCenter);
    applyExtensionFilter(layoutChanged);
}
} // namespace plugin_runtime::ui::detail

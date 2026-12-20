/** @file home.cpp
 * @brief 首页卡片展示扩展与工作区实例，打开详情仍留在当前页面。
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
constexpr int cardWidth = 146;
constexpr int cardHeight = 78;
constexpr int cardRadius = 7;
constexpr int cardPadding = 8;
constexpr int cardHeaderRight = 4;
constexpr int cardIconSize = 24;
constexpr int cardHeaderSpacing = 5;
constexpr int cardInlineSpacing = 4;
constexpr int cardContentWidth = cardWidth - 2 * cardPadding;
constexpr int cardHeaderTextWidth = cardWidth - cardPadding - cardHeaderRight - cardIconSize - cardHeaderSpacing;
constexpr int cardActionWidth = (cardContentWidth - cardInlineSpacing) / 2;
constexpr int lampSize = 16;
constexpr int lampDotDiameter = 6;
constexpr int lampIconSize = lampDotDiameter + 4;
constexpr int lampViewportWidth = 2 * lampSize;
constexpr int lampRowHeight = 24;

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

/** @brief 卡片正文打开单个扩展，实例灯和底部操作独立接收事件。 */
class PluginCard final : public ElaScrollPageArea {
public:
    /** @brief 固定紧凑卡片尺寸，长标题由显示层省略。 */
    explicit PluginCard(QWidget* parent) : ElaScrollPageArea(parent)
    {
        setBorderRadius(cardRadius);
        setFixedSize(cardWidth, cardHeight);
        connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { update(); });
    }
    /** @brief 捕获稳定的卡片标识，打开时再取当前操作。 */
    void setOpen(std::function<void()> open) { open_ = std::move(open); }
    /** @brief 权限和状态点均来自当前快照。存在可定位的实例时由实例灯呈现。 */
    void present(bool openable, bool showIndicator, bool enabled, bool attention)
    {
        openable_ = openable;
        setFocusPolicy(openable ? Qt::StrongFocus : Qt::NoFocus);
        setCursor(openable ? Qt::PointingHandCursor : Qt::ArrowCursor);
        if (showIndicator_ == showIndicator && enabled_ == enabled && attention_ == attention) return;
        showIndicator_ = showIndicator;
        enabled_ = enabled;
        attention_ = attention;
        update();
    }

protected:
    /** @brief 只在卡片正文起始按压时准备打开详情。 */
    void mousePressEvent(QMouseEvent* event) override
    {
        pressed_ = openable_ && event->button() == Qt::LeftButton && !childAt(event->pos());
        if (pressed_) { event->accept(); setFocus(Qt::MouseFocusReason); }
        else ElaScrollPageArea::mousePressEvent(event);
    }
    /** @brief 按下或释放在独立按钮上都不会打开详情。 */
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (!std::exchange(pressed_, false)) { ElaScrollPageArea::mouseReleaseEvent(event); return; }
        event->accept();
        if (event->button() == Qt::LeftButton && rect().contains(event->pos()) && !childAt(event->pos()))
            openDetails();
    }
    /** @brief 卡片本身拥有焦点时响应回车和空格。 */
    void keyPressEvent(QKeyEvent* event) override
    {
        if (hasFocus() && openable_ && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter || event->key() == Qt::Key_Space)) {
            event->accept();
            if (!event->isAutoRepeat()) openDetails();
            return;
        }
        ElaScrollPageArea::keyPressEvent(event);
    }
    /** @brief 延续概览的透明描边，按主题显示焦点及无实例扩展的状态点。 */
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const auto mode = eTheme->getThemeMode();
        const auto text = eTheme->getThemeColor(mode, ElaThemeType::BasicText);
        const bool dark = text.lightness() > 128;
        const auto tint = [text](int alpha) { return QColor(text.red(), text.green(), text.blue(), alpha); };
        painter.setPen(tint(underMouse() ? 73 : 42));
        painter.setBrush(tint(underMouse() ? 18 : 4));
        painter.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), cardRadius, cardRadius);
        if (showIndicator_) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(attention_ ? QColor(dark ? "#f6ba73" : "#aa5900")
                             : enabled_ ? QColor(dark ? "#7ab897" : "#52866e") : tint(96));
            painter.drawEllipse(QPoint(width() - cardHeaderRight - lampSize / 2, cardPadding + cardIconSize / 2),
                                lampDotDiameter / 2, lampDotDiameter / 2);
        }
        if (hasFocus()) {
            painter.setPen(QPen(eTheme->getThemeColor(mode, ElaThemeType::PrimaryNormal), 2));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(rect().adjusted(2, 2, -3, -3), cardRadius, cardRadius);
        }
    }

private:
    /** @brief 详情回调可能同步刷新卡片，调用期间保留函数副本。 */
    void openDetails()
    {
        if (!openable_ || !isEnabled()) return;
        const auto open = open_;
        if (open) open();
    }
    std::function<void()> open_;
    bool showIndicator_ = false, enabled_ = false, attention_ = false;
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
        setIconSize(QSize(lampIconSize, lampIconSize));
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
        const auto pixels = qRound(lampIconSize * iconScale_);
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
            const auto inset = (pixels - lampDotDiameter * iconScale_) / 2.;
            painter.drawEllipse(QRectF(dot.rect()).adjusted(inset, inset, -inset, -inset));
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
        setAlignment(Qt::AlignVCenter);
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
    bool uninstalled = false;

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
                         extension.categories, grouped.take(extension.id),
                         extension.missing && !extension.builtin && !extension.pending && extension.packageHash.isEmpty() &&
                             extension.version.isEmpty()});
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
        // 跨屏时数据不变，仍须按目标屏幕的像素比重采样。
        if (renderedScale_ > 0 && renderedScale_ != scale) renderAtScale(scale);
        ElaText::paintEvent(event);
    }

private:
    void renderAtScale(qreal scale)
    {
        const auto image = extensionArtwork(id_, source_, width(), scale);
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
    auto* menu = new QMenu(settings);
    menu->setAttribute(Qt::WA_TranslucentBackground);
    const auto menuTheme = [menu](ElaThemeType::ThemeMode mode) {
        menu->setStyleSheet(QStringLiteral(
            "QMenu {padding:4px; background:%1; color:%2; border:1px solid %3; border-radius:7px;}"
            "QMenu::item {padding:6px 16px 6px 24px; border-radius:4px;}"
            "QMenu::item:selected {background:rgba(128,128,128,45);}"
            "QMenu::indicator {width:6px; height:6px; left:8px; border-radius:3px; background:transparent;}"
            "QMenu::indicator:checked {background:%4;}")
            .arg(eTheme->getThemeColor(mode, ElaThemeType::PopupBase).name(),
                 eTheme->getThemeColor(mode, ElaThemeType::BasicText).name(),
                 eTheme->getThemeColor(mode, ElaThemeType::PopupBorder).name(),
                 eTheme->getThemeColor(mode, ElaThemeType::PrimaryNormal).name()));
    };
    connect(eTheme, &ElaTheme::themeModeChanged, menu, menuTheme);
    menuTheme(eTheme->getThemeMode());
    menu->setObjectName("PluginRuntimeExtensionSortMenu");
    sort_ = new QActionGroup(menu);
    sort_->setObjectName("PluginRuntimeExtensionSort");
    const auto option = [this, menu](const char* name, const QString& label, const QString& order) {
        auto* action = menu->addAction(label);
        action->setObjectName(name);
        action->setData(order);
        action->setCheckable(true);
        sort_->addAction(action);
        connect(action, &QAction::toggled, this, [this](bool active) {
            if (!active || !flow_) return;
            orderCards();
            if (appLayout_ && appLayout_->isChecked()) applyExtensionFilter(false);
            plugins_->verticalScrollBar()->setValue(0);
        });
        return action;
    };
    const auto time = desktopText("extensions.installedOn");
    option("PluginRuntimeSortDefault", desktopText("extensions.defaultSelection"), {})->setChecked(true);
    option("PluginRuntimeSortNewest", time + QStringLiteral("  ↓"), QStringLiteral("newest"));
    option("PluginRuntimeSortOldest", time + QStringLiteral("  ↑"), QStringLiteral("oldest"));
    menu->addSeparator();
    appLayout_ = menu->addAction(desktopText("extensions.appLayout"));
    appLayout_->setObjectName("PluginRuntimeAppLayout");
    appLayout_->setCheckable(true);
    connect(settings, &QToolButton::clicked, menu, [settings, menu] {
        menu->popup(settings->mapToGlobal({settings->width() - menu->sizeHint().width(), settings->height() + 4}));
    });
    controls_->hide();
    searchMotion_.setEasingCurve(QEasingCurve::OutCubic);
    connect(&searchMotion_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        searchProgress_ = value.toDouble();
        positionSurfaces();
    });
    connect(filter_, &QToolButton::toggled, this, &HomePage::moveSearch);
    connect(category_, &QToolButton::toggled, this, [this] {
        applyExtensionFilter(false);
        plugins_->verticalScrollBar()->setValue(0);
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
    apps_ = new ExtensionApps(appLayout_, content);
    apps_->inspect = [this](const QString& id) { openCard(id, {}); };
    apps_->request = [this](const QString& id, ExtensionAction action) { requestCardAction(id, action); };
    layout->addWidget(apps_);
    layout->addWidget(cards_);
    catalog_ = new ExtensionApps(nullptr, content);
    catalog_->request = apps_->request;
    layout->addWidget(catalog_);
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
    connect(appLayout_, &QAction::changed, this, [this] { applyExtensionFilter(true); });
    connect(search_, &QLineEdit::textChanged, this, [this] { applyExtensionFilter(false); });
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
    orderDirty_ = true;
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
        appLayout_->setChecked(true);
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
    auto* owner = items_.value(key).data();
    QPointer<QWidget> target = owner;
    if (!owner) {
        for (auto card : items_) {
            if (!card) continue;
            auto* lamps = static_cast<InstanceLamps*>(card->findChild<ElaScrollArea*>("PluginRuntimePluginInstanceLamps"));
            if (auto* lamp = lamps->lamp(key)) {
                owner = card;
                target = lamp;
                lamps->ensureWidgetVisible(lamp, 0, 0);
                break;
            }
        }
    }
    if (!owner) return;
    category_->setChecked(owner->property("PluginRuntimeUninstalled").toBool());
    if (owner->isHidden()) search_->clear();
    if (!apps_->isHidden()) {
        if (auto* tile = apps_->reveal(owner->property("PluginRuntimeExtensionId").toString())) target = tile;
    }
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

void HomePage::applyExtensionFilter(bool layoutChanged)
{
    const bool uninstalled = showDetails_ && category_->isChecked();
    const auto query = showDetails_ ? search_->text().trimmed() : QString{};
    const auto terms = query.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const bool filterCategory = query.startsWith(QStringLiteral("category:"), Qt::CaseInsensitive);
    const auto category = query.mid(9).trimmed();
    const auto matchesTerms = [&](const QString& text) {
        return std::all_of(terms.begin(), terms.end(), [&](const QString& term) {
            return text.contains(term, Qt::CaseInsensitive);
        });
    };
    const bool applications = showDetails_ && !uninstalled && appLayout_->isChecked();
    QHash<QString, const ExtensionItem*> candidates;
    if (applications)
        for (const auto& item : extensions_) candidates.insert(item.id, &item);
    std::vector<const ExtensionItem*> visibleApps;
    bool hasCards = false;
    // 以既有排序后的布局为准。没有管理器身份的实例继续使用原卡片。
    for (int index = 0; index < flow_->count(); ++index) {
        auto* card = flow_->itemAt(index)->widget();
        if (card == installCard_) continue;
        if (!card) continue;
        const auto id = card->property("PluginRuntimeExtensionId").toString();
        auto text = card->property("PluginRuntimeExtensionSearchText").toString();
        if (applications && !terms.isEmpty()) text += QLatin1Char('\n') + apps_->folderFor(id);
        const bool matches = card->property("PluginRuntimeUninstalled").toBool() == uninstalled && (filterCategory
            ? card->property("PluginRuntimeExtensionCategories").toStringList().contains(category, Qt::CaseInsensitive)
            : matchesTerms(text));
        const auto* app = candidates.value(id);
        if (app && matches) visibleApps.push_back(app);
        const bool visible = matches && !app;
        hasCards |= visible;
        layoutChanged |= card->isHidden() == visible;
        card->setVisible(visible);
    }
    if (applications || !apps_->isHidden()) apps_->sync(visibleApps, !terms.isEmpty(), canRestart_);
    std::vector<const ExtensionItem*> discoverable;
    if (uninstalled && !filterCategory && requestExtensionAction_) {
        for (const auto* entry : discoverExtensions(extensions_)) {
            const QStringList fields{entry->name, entry->publisher, entry->id, entry->pluginId, entry->repository};
            if (matchesTerms(fields.join(QLatin1Char('\n')))) discoverable.push_back(entry);
        }
    }
    if (!discoverable.empty() || !catalog_->isHidden()) catalog_->sync(discoverable, true, false);
    const bool hasMatch = hasCards || !visibleApps.empty() || !discoverable.empty();
    layoutChanged |= installCard_->isHidden() == uninstalled;
    installCard_->setVisible(uninstalled);
    cards_->setVisible(hasCards || uninstalled);
    empty_->setVisible(!uninstalled && !hasMatch && terms.isEmpty());
    noMatches_->setVisible(!hasMatch && !terms.isEmpty());
    if (layoutChanged) {
        flow_->invalidate();
        cards_->updateGeometry();
    }
}

void HomePage::orderCards()
{
    // 目录顺序也是相同时间的次序。未记录时间的安装项在两个方向都放在最后。
    const auto direction = sort_->checkedAction()->data().toString();
    std::vector<const ExtensionItem*> order;
    for (const auto& extension : extensions_) order.push_back(&extension);
    if (!direction.isEmpty()) {
        const bool newest = direction == QLatin1String("newest");
        std::stable_sort(order.begin(), order.end(), [newest](const auto* a, const auto* b) {
            if (a->installedAt.isValid() != b->installedAt.isValid()) return a->installedAt.isValid();
            return newest ? a->installedAt > b->installedAt : a->installedAt < b->installedAt;
        });
    }
    QHash<QString, int> rank;
    for (const auto* extension : order) rank.insert(extension->id, rank.size());
    std::vector<QLayoutItem*> positions;
    for (int i = 0; i < flow_->count(); ++i) positions.push_back(flow_->itemAt(i));
    const auto priority = [&rank](QLayoutItem* entry) {
        return rank.value(entry->widget()->property("PluginRuntimeExtensionId").toString(), -1);
    };
    const auto before = [&](QLayoutItem* a, QLayoutItem* b) { return priority(a) < priority(b); };
    if (std::is_sorted(positions.begin(), positions.end(), before)) return;
    std::stable_sort(positions.begin(), positions.end(), before);
    // 仅重排布局项。复用已有卡片的焦点、进度以及操作连接。
    while (flow_->count()) flow_->takeAt(flow_->count() - 1);
    for (auto* entry : positions) flow_->addItem(entry);
    flow_->invalidate();
    cards_->updateGeometry();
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
            area->setOpen([this, item, id = plugin.id] {
                if (!item) return;
                const auto extension = item->property("PluginRuntimeExtensionId").toString();
                openCard(extension, extension.isEmpty() ? id : QString{});
            });
            auto* body = new QVBoxLayout(area);
            body->setContentsMargins(cardPadding, cardPadding, cardHeaderRight, cardPadding);
            body->setSpacing(8);
            auto* header = new QHBoxLayout;
            header->setSpacing(cardHeaderSpacing);
            auto* icon = new PluginCardIcon(item);
            header->addWidget(icon);
            auto* changelog = new ChangelogDot(icon);
            changelog->move(cardIconSize - changelog->width(), 0);
            auto* title = new ElaText(item);
            title->setObjectName("PluginRuntimePluginTitle");
            title->setTextFormat(Qt::PlainText);
            title->setWordWrap(false);
            title->setTextPixelSize(12);
            title->setIsBold(true);
            title->setMinimumWidth(0);
            title->setFixedHeight(lampRowHeight);
            header->addWidget(title, 1);
            auto* lamps = new InstanceLamps(item, [this, item](const QString& key) {
                if (item && item->focusPolicy() != Qt::NoFocus)
                    openCard(item->property("PluginRuntimeExtensionId").toString(), key);
            });
            header->addWidget(lamps);
            body->addLayout(header);
            auto* tools = new QHBoxLayout;
            tools->setSpacing(cardInlineSpacing);
            tools->setContentsMargins(0, 0, cardPadding - cardHeaderRight, 0);
            auto* button = new KeyboardToggleSwitch(item);
            button->setObjectName("PluginRuntimePluginPower");
            button->setAttribute(Qt::WA_NoMousePropagation);
            tools->addWidget(button, 1, Qt::AlignCenter);
            auto* configure = new ActionButton(plugin_runtime::desktopText("home.configure"), item);
            configure->setObjectName("PluginRuntimePluginConfigure");
            configure->setEnabled(plugin.configuration);
            configure->setToolTip(plugin.configuration
                                      ? plugin_runtime::desktopText("home.editAndSaveTheConfigurationForThis")
                                      : plugin_runtime::desktopText("home.theHostCreatedThisInstanceOutsideThe"));
            tools->addWidget(configure);
            connect(configure, &QPushButton::clicked, this, [this, id = plugin.id] { openCard({}, id, true); });
            auto* activation = createExtensionSwitch(item, "PluginRuntimePluginActivation");
            tools->addWidget(activation, 1, Qt::AlignCenter);
            auto* remove = new ActionButton({}, item);
            remove->setObjectName("PluginRuntimePluginRemove");
            remove->setFixedWidth(cardActionWidth);
            tools->addWidget(remove);
            auto* packageControl = new ExtensionPackageControl(item, "PluginRuntimePluginPackage");
            packageControl->setObjectName("PluginRuntimePluginPackageControl");
            auto* package = packageControl->button();
            tools->addWidget(packageControl);
            for (auto* control : {configure, remove, package}) {
                control->setAttribute(Qt::WA_NoMousePropagation);
                control->setAutoDefault(false);
                control->setBorderRadius(6);
                auto font = control->font();
                font.setPixelSize(12);
                control->setFont(font);
            }
            packageControl->setFixedHeight(package->height());
            body->addLayout(tools);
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
        auto button = item->findChild<ElaToggleSwitch*>("PluginRuntimePluginPower");
        auto configure = item->findChild<QPushButton*>("PluginRuntimePluginConfigure");
        auto changelog = item->findChild<QWidget*>("PluginRuntimePluginChangelogDot");
        auto lamps = static_cast<InstanceLamps*>(item->findChild<ElaScrollArea*>("PluginRuntimePluginInstanceLamps"));
        const bool standalone = card.extensionId.isEmpty();
        const bool canOpen = !standalone ? bool(showDetails_) : plugin.canInspect && bool(manage_);
        item->setProperty("PluginRuntimeExtensionId", card.extensionId);
        item->setProperty("PluginRuntimeUninstalled", card.uninstalled);
        item->setProperty("PluginRuntimeExtensionSearchText", card.searchText());
        item->setProperty("PluginRuntimeExtensionCategories", card.categories);
        const auto changelogVersion = unreadChangelogs_.value(card.extensionId);
        const bool hasChangelog = !changelogVersion.isEmpty();
        changelog->setVisible(hasChangelog);
        const auto changelogCaption = hasChangelog
            ? plugin_runtime::desktopText("home.openExtensionChangelog").arg(plugin.title, changelogVersion) : QString{};
        changelog->setAccessibleName(changelogCaption);
        static_cast<PluginCard*>(item.data())->present(canOpen, card.instances.empty(),
            standalone ? plugin.enabled : card.actions.enabled, plugin.needsAttention || plugin.busy);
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
        activation->setVisible(!standalone && !showRemoval);
        packageControl->setVisible(!standalone);
        packageControl->setFixedWidth(showRemoval ? cardActionWidth : 74);
        activation->setProperty("PluginRuntimeExtensionEnabled", card.actions.enabled);
        activation->syncChecked(card.actions.enabled);
        describe(activation, activationCaption, card.actions.enabled ? plugin_runtime::desktopText("configuration.disable") : activationCaption,
                 canManage && card.actions.canToggle);
        package->setProperty("PluginRuntimeExtensionAction", static_cast<int>(card.actions.package));
        packageControl->sync(card.actions.package, card.actions.update, canManage && card.actions.canManagePackage);
        describe(package, package->text(), extensionPackageDescription(card.actions.package, card.actions.update),
                 package->isEnabled());
        button->setVisible(standalone);
        auto* icon = item->findChild<PluginCardIcon*>("PluginRuntimePluginIcon");
        icon->setArtwork(plugin.id, card.icon);
        button->setProperty("PluginRuntimeConfigurationRevision", QVariant::fromValue<qulonglong>(plugin.revision));
        const auto identityText =
            plugin.identity.isEmpty() ? plugin_runtime::desktopText("home.instance").arg(plugin.id) : plugin.identity;
        const int titleWidth = cardHeaderTextWidth - (card.instances.empty() ? lampSize : lamps->width() + cardHeaderSpacing);
        // 引用缺失时目录用模块或插件 ID 作标题。同一命名空间下要保留可辨认的末段。
        const bool identifier = !standalone && (plugin.title == card.extensionId || plugin.title == plugin.pluginId);
        setCardText(title, plugin.title, titleWidth, identifier ? Qt::ElideLeft : Qt::ElideRight);
        title->setAccessibleName(plugin.title);
        const auto state = plugin.busy ? plugin_runtime::desktopText("home.working").arg(plugin.subtitle) : plugin.subtitle;
        auto description = state + '\n' + identityText;
        if (hasChangelog) description += '\n' + changelogCaption;
        item->setAccessibleDescription(description);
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
    count_->setAccessibleName(summary);
    count_->setToolTip(summary);
    if (!showDetails_ && cards.empty() && emptyRow_->indexOf(add_) < 0) {
        emptyRow_->insertWidget(1, add_, 0, Qt::AlignLeft);
    } else if (!cards.empty() && add_->parentWidget() != this) {
        emptyRow_->removeWidget(add_);
        add_->setParent(this);
    }
    add_->setVisible(!showDetails_ && browsing_);
    if (orderDirty_ || layoutChanged) orderCards();
    orderDirty_ = false;
    positionSurfaces();
    applyExtensionFilter(layoutChanged);
}
} // namespace plugin_runtime::ui::detail

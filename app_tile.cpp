/** @file app_tile.cpp
 * @brief 应用和文件夹的状态、绘制及互斥手势。
 */
#include "app_tile_p.hpp"
#include "brand_p.hpp"
#include "extension_actions_p.hpp"
#include "theme_palette_p.hpp"
#include "workbench_symbol_p.hpp"
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QTextLayout>
#include <utility>

namespace plugin_runtime::ui::detail {
namespace {
constexpr int artworkSide = 54;

/** @brief 无自带图标时按照稳定标识分配配色。 */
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
    painter.setBrush(colors[qHash(id, 0) % 4]);
    painter.drawRoundedRect(pixmap.rect(), 20 * scale, 20 * scale);
    const auto inset = qRound(24 * scale);
    const auto glyphSize = qRound(48 * scale);
    const auto glyph = workbenchSymbol(ElaIconType::PuzzlePiece, qRound(42 * scale), Qt::white);
    painter.drawPixmap(inset, inset, glyph.pixmap(glyphSize, glyphSize));
    return pixmap;
}

/** @brief 在应用图标上显示当前版本的未读提醒。 */
class ChangelogDot final : public QWidget {
public:
    /** @brief 状态点不遮挡应用的鼠标命中。 */
    explicit ChangelogDot(QWidget* parent) : QWidget(parent)
    {
        setObjectName("PluginRuntimePluginChangelogDot");
        setFixedSize(12, 12);
        setAttribute(Qt::WA_TransparentForMouseEvents);
        connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { update(); });
    }

protected:
    /** @brief 使用当前主题的提示色。 */
    void paintEvent(QPaintEvent*) override
    {
        if (static_cast<AppTile*>(parentWidget())->inMotion()) return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::StatusDanger));
        painter.drawEllipse(QPointF(width() / 2.0, height() / 2.0), 4, 4);
    }
};

/** @brief 实例运行状态与主题共同决定状态点颜色。 */
QColor lampColor(const HomePlugin& instance)
{
    const auto mode = eTheme->getThemeMode();
    const bool dark = mode == ElaThemeType::Dark;
    if (instance.status.icon == ElaIconType::CircleXmark || instance.needsAttention)
        return QColor(dark ? "#cc8588" : "#a66369");
    if (instance.status.icon == ElaIconType::TriangleExclamation || instance.status.icon == ElaIconType::CircleQuestion ||
        instance.status.icon == ElaIconType::Hourglass) return QColor(dark ? "#c39c6e" : "#987245");
    if (instance.busy || instance.status.icon == ElaIconType::ArrowsRotate) return QColor(dark ? "#7faaca" : "#577c98");
    return instance.running ? QColor(dark ? "#7ab897" : "#52866e") :
        eTheme->getThemeColor(mode, ElaThemeType::BasicDetailsText);
}
} // namespace

QPixmap extensionArtwork(const QString& id, const QByteArray& png, int side, qreal scale)
{
    const int pixels = qRound(side * scale);
    QPixmap image;
    if (!png.isEmpty()) image.loadFromData(png, "PNG");
    if (image.isNull()) image = pluginIcon(id, pixels);
    image = image.scaled(pixels, pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    image.setDevicePixelRatio(scale);
    return image;
}

AppTile::AppTile(ExtensionApps* owner, const QString& key, bool group)
    : QAbstractButton(owner), id(key), folder(group), owner_(owner), unread_(new ChangelogDot(this))
{
    setObjectName(group ? "PluginRuntimeAppFolder" : "PluginRuntimeAppIcon");
    setProperty(group ? "PluginRuntimeFolderName" : "PluginRuntimeExtensionId", id);
    setFixedSize(120, 76 + 2 * fontMetrics().height());
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_Hover);
    setCursor(Qt::PointingHandCursor);
    unread_->move((width() - artworkSide) / 2 - 4, 5);
    unread_->hide();
    connect(eTheme, &ElaTheme::themeModeChanged, this, [this] {
        if (power && independent) power->setIcon(indicator(instances.front()));
        update();
    });
    hold_.setSingleShot(true);
    connect(&hold_, &QTimer::timeout, this, [this] {
        if (!tracking_ || !isDown()) return;
        tracking_ = false;
        setDown(false);
        owner_->showActions(this, mapToGlobal(press_));
    });
    connect(this, &QAbstractButton::clicked, this, [this] {
        if (folder) owner_->expand(owner_->expanded_ == id ? QString{} : id);
        else if (owner_->inspect && (!independent || instances.front().canInspect)) {
            if (!owner_->inside_.isEmpty() && owner_->top_.contains(this)) owner_->expand({});
            owner_->inspect(independent ? QString{} : id, independent ? instances.front().id : QString{}, false);
        }
    });
}

QIcon AppTile::indicator(const HomePlugin& instance) const
{
    const auto scale = devicePixelRatioF();
    QPixmap dot(qRound(12 * scale), qRound(12 * scale));
    dot.fill(Qt::transparent);
    dot.setDevicePixelRatio(scale);
    QPainter painter(&dot);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(lampColor(instance));
    painter.setPen(Qt::NoPen);
    painter.drawEllipse(QPointF(6, 6), 4, 4);
    painter.end();
    return QIcon(dot);
}

void AppTile::bindInstance()
{
    const auto& plugin = instances.front();
    setProperty("PluginRuntimePluginId", plugin.id);
    if (!power) {
        power = new QAction(this);
        power->setObjectName("PluginRuntimePluginPower");
        power->setCheckable(true);
        configure = new QAction(desktopText("home.configure"), this);
        configure->setObjectName("PluginRuntimePluginConfigure");
        connect(configure, &QAction::triggered, this, [this] {
            if (independent && instances.front().configuration && owner_->inspect)
                owner_->inspect({}, instances.front().id, true);
        });
        connect(power, &QAction::triggered, this, [this](bool enabled) {
            if (!independent || instances.empty()) return;
            const auto& current = instances.front();
            power->setChecked(current.enabled);
            if (!power->isEnabled() || !owner_->power || current.enabled == enabled) return;
            power->setEnabled(false);
            const auto revision = current.revision;
            QMetaObject::invokeMethod(this, [this, revision, enabled] {
                if (!isEnabled() || !independent || instances.empty() || !owner_->power) return;
                const auto& latest = instances.front();
                if (latest.revision == revision && !latest.busy && latest.enabled != enabled &&
                    (latest.canStop || latest.canLoad || latest.canRetry))
                    owner_->power(latest.id, enabled, revision);
            }, Qt::QueuedConnection);
        });
    }
    const auto action = plugin.configuration ? (plugin.enabled ? desktopText("home.disableConfigurationEntry")
                                                              : desktopText("home.enableConfigurationEntry"))
                        : plugin.canStop ? desktopText("home.stopPlugin")
                        : plugin.canRetry ? desktopText("home.retryLoading") : desktopText("home.loadPlugin");
    power->setProperty("PluginRuntimeConfigurationRevision", QVariant::fromValue<qulonglong>(plugin.revision));
    power->setText(action);
    power->setChecked(plugin.enabled);
    power->setIcon(indicator(plugin));
    power->setEnabled(owner_->power && !plugin.busy && (plugin.canStop || plugin.canLoad || plugin.canRetry));
    power->setToolTip(plugin.busy ? desktopText("home.anOperationIsAlreadyInProgress") :
        !owner_->power ? desktopText("home.manageThisInstanceFromItsPlugin") :
        !power->isEnabled() ? desktopText("home.changesAreUnavailableCheckThePluginManager") : action);
    configure->setEnabled(plugin.configuration && bool(owner_->inspect));
    configure->setToolTip(desktopText(plugin.configuration ? "home.editAndSaveTheConfigurationForThis"
                                                           : "home.theHostCreatedThisInstanceOutsideThe"));
}

void AppTile::present(const HomeEntry& entry)
{
    if (item.icon != entry.item.icon) pixmap_ = {};
    item = entry.item;
    instances = entry.instances;
    independent = entry.independent;
    if (independent) bindInstance();
    setAccessibleName(item.name);
    QStringList lines{item.state};
    if (independent) {
        const auto& instance = instances.front();
        lines << (instance.identity.isEmpty() ? desktopText("home.instance").arg(instance.id) : instance.identity);
    } else {
        QStringList identity{item.publisher, item.version};
        if (item.kind == ExtensionKind::Desktop) identity << desktopText("home.desktopExtension");
        else if (item.kind == ExtensionKind::Language) identity << desktopText("home.languageExtension");
        else if (item.kind == ExtensionKind::Service)
            identity << desktopText(item.builtin ? "extensions.platformService" : "extensions.serviceExtension");
        if (item.builtin) identity << productText("extensions.originInstallation");
        else if (!item.packageHash.isEmpty()) identity << desktopText("extensions.originUser");
        identity.removeAll(QString{});
        lines << identity.join(QStringLiteral(" · ")) << item.id;
        if (item.update) lines << extensionPackageDescription(ExtensionAction::Update, item.update);
    }
    unread_->setVisible(!entry.unread.isEmpty());
    const auto changelog = entry.unread.isEmpty() ? QString{} : desktopText("home.openExtensionChangelog").arg(item.name, entry.unread);
    unread_->setAccessibleName(changelog);
    lines << changelog;
    summarize();
    if (!badge_.isEmpty()) lines << badge_;
    lines.removeAll(QString{});
    setAccessibleDescription(lines.join(QLatin1Char('\n')));
    lines.prepend(item.name);
    setToolTip(lines.join(QLatin1Char('\n')).toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")));
    update();
}

void AppTile::summarize()
{
    int updates = 0;
    bool pending = false, broken = false, unread = false;
    active_ = false;
    QString progress;
    for (const auto* member : (folder ? members : QList<AppTile*>{this})) {
        const auto& row = member->item;
        pending |= row.pending;
        broken |= row.missing;
        unread |= !member->unread_->isHidden();
        active_ |= member->independent ? member->instances.front().running : extensionEnabled(&row);
        if (!row.update) continue;
        ++updates;
        if (row.update->downloading && !folder) {
            const auto& update = *row.update;
            progress = update.total <= 0 ? QStringLiteral("…") :
                QString::number(downloadPercent(update.received, update.total)) + QLatin1Char('%');
        }
    }
    if (folder) unread_->setVisible(unread);
    attention_ = broken || pending;
    badge_ = broken ? QStringLiteral("!") : pending ? QStringLiteral("↻") :
        !progress.isEmpty() ? progress : updates ? QString::number(updates) : QString{};
    update();
}

QStringList AppTile::ids() const
{
    QStringList result;
    if (!folder) result << id;
    else for (auto* tile : members) result << tile->id;
    return result;
}

void AppTile::mark(Drop value)
{
    if (drop == value) return;
    drop = value;
    update();
}

void AppTile::cancelGesture()
{
    hold_.stop();
    tracking_ = false;
    setDown(false);
}

void AppTile::paintEvent(QPaintEvent*)
{
    if (inMotion_) return;
    QPainter painter(this);
    drawTile(painter);
}

QRect AppTile::artworkRect() const
{
    return QRect((width() - artworkSide) / 2, 11, artworkSide, artworkSide);
}

QRect AppTile::folderCell(const QRect& image, int index)
{
    const QPoint origin(5 + index % 2 * 23, 5 + index / 2 * 23);
    return QRect(image.topLeft() + origin, QSize(20, 20));
}

void AppTile::drawArtwork(QPainter& painter, const QRect& image, qreal merge)
{
    if (folder || merge > 0) {
        auto tint = eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::BasicText);
        tint.setAlpha(folder ? 27 : qRound(35 * merge));
        painter.setBrush(tint);
        painter.setPen(Qt::NoPen);
        painter.drawRoundedRect(image, 13, 13);
    }
    if (!folder) {
        // 左上格保留被合并的图标，右上格由拖动层绘制新成员。
        const auto cell = folderCell(image, 0);
        drawIcon(painter, QRect(image.topLeft() + (cell.topLeft() - image.topLeft()) * merge,
                                image.size() + (cell.size() - image.size()) * merge));
        return;
    }
    for (int index = 0; index < std::min(4, members.size()); ++index)
        members[index]->drawIcon(painter, folderCell(image, index));
}

void AppTile::drawTile(QPainter& painter, qreal merge, qreal detailOpacity)
{
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const auto mode = eTheme->getThemeMode();
    const auto ink = eTheme->getThemeColor(mode, ElaThemeType::BasicText);
    const auto accent = eTheme->getThemeColor(mode, ElaThemeType::PrimaryNormal);
    const bool joining = merge > 0;
    const bool hover = underMouse() && !owner_->dragged_ && !inMotion_;
    auto fill = isChecked() || joining ? accent : ink;
    fill.setAlpha(joining ? qRound(38 * merge) : isDown() || isChecked() ? 26 : hover ? 16 : 0);
    painter.setPen(elaShowsKeyboardFocus(this) && !inMotion_ ? QPen(accent, 2) : QPen(Qt::NoPen));
    painter.setBrush(fill);
    painter.drawRoundedRect(rect().adjusted(2, 2, -2, -2), 11, 11);
    const QRect image = artworkRect();
    drawArtwork(painter, image, merge);
    painter.setOpacity(painter.opacity() * detailOpacity);
    painter.setPen(Qt::NoPen);
    if (inMotion_ && !unread_->isHidden()) {
        painter.setBrush(eTheme->getThemeColor(mode, ElaThemeType::StatusDanger));
        painter.drawEllipse(QRectF(unread_->geometry()).center(), 4, 4);
    }
    if (!badge_.isEmpty()) {
        auto font = painter.font();
        font.setPixelSize(11);
        font.setBold(true);
        painter.setFont(font);
        const int w = std::max(18, painter.fontMetrics().horizontalAdvance(badge_) + 9);
        const QRect r(image.right() + 9 - w, 6, w, 18);
        painter.setBrush(attention_ ? QColor("#a95712") : QColor("#0067c0"));
        painter.drawRoundedRect(r, 9, 9);
        painter.setPen(Qt::white);
        painter.drawText(r, Qt::AlignCenter, badge_);
        painter.setFont(this->font());
    } else {
        painter.setBrush(independent ? lampColor(instances.front()) :
            active_ ? QColor(ink.lightness() > 128 ? "#7ab897" : "#52866e") : QColor("#929598"));
        painter.drawEllipse(image.topRight(), 4, 4);
    }
    painter.setPen(ink);
    const int line = painter.fontMetrics().height();
    const int space = width() - 10;
    const auto title = accessibleName().simplified();
    QTextLayout label(title, font());
    QTextOption wrap;
    wrap.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    label.setTextOption(wrap);
    label.beginLayout();
    auto first = label.createLine();
    if (first.isValid()) first.setLineWidth(space);
    label.endLayout();
    const int split = first.isValid() ? first.textLength() : 0;
    const auto center = Qt::AlignCenter | Qt::TextSingleLine;
    painter.drawText(QRect(5, 70, space, line), center, title.left(split).trimmed());
    if (split < title.size())
        painter.drawText(QRect(5, 70 + line, space, line), center,
                         painter.fontMetrics().elidedText(title.mid(split).trimmed(), Qt::ElideRight, space));
}

void AppTile::drawIcon(QPainter& painter, const QRect& target)
{
    if (pixmap_.isNull() || pixmap_.devicePixelRatioF() != devicePixelRatioF())
        pixmap_ = extensionArtwork(QStringLiteral("extension:") + id, item.icon, artworkSide, devicePixelRatioF());
    auto size = pixmap_.size();
    size.scale(target.size(), Qt::KeepAspectRatio);
    QRect destination({}, size);
    destination.moveCenter(target.center());
    painter.drawPixmap(destination, pixmap_);
}

bool AppTile::event(QEvent* event)
{
    const auto type = event->type();
    // 键盘可以越过浮层进入下方的桌面行，收起遮挡但保留新焦点。
    if (type == QEvent::FocusIn && !owner_->inside_.isEmpty() && owner_->top_.contains(this)) {
        const auto reason = static_cast<QFocusEvent*>(event)->reason();
        if ((reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason || reason == Qt::ShortcutFocusReason) &&
            owner_->folderBounds(owner_->inside_.size()).intersects(geometry()))
            owner_->expand({});
    }
    if (type == QEvent::Hide || type == QEvent::UngrabMouse || type == QEvent::WindowDeactivate) {
        cancelGesture();
        if (owner_->dragged_ == this) owner_->finish(false);
    }
    if (type == QEvent::Enter || type == QEvent::Leave || type == QEvent::HoverEnter || type == QEvent::HoverLeave)
        update();
    if (type == QEvent::FontChange) setFixedHeight(76 + 2 * fontMetrics().height());
    return QAbstractButton::event(event);
}

void AppTile::keyPressEvent(QKeyEvent* event)
{
    const auto key = event->key();
    const auto modifiers = event->modifiers();
    if (key == Qt::Key_Escape && (tracking_ || owner_->dragged_)) {
        cancelGesture();
        owner_->finish(false);
    } else if (key == Qt::Key_Escape && owner_->escape()) {
        cancelGesture();
    } else if (key == Qt::Key_Menu || (key == Qt::Key_F10 && modifiers == Qt::ShiftModifier)) {
        owner_->showActions(this, mapToGlobal(rect().center()));
    } else if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        if (!event->isAutoRepeat()) click();
    } else if ((modifiers == Qt::NoModifier || modifiers == Qt::ControlModifier) &&
               (key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up || key == Qt::Key_Down)) {
        const int offset = key == Qt::Key_Left ? -1 : key == Qt::Key_Right ? 1 :
            key == Qt::Key_Up ? -owner_->columns_ : owner_->columns_;
        owner_->navigate(this, offset, modifiers == Qt::ControlModifier);
    } else return QAbstractButton::keyPressEvent(event);
    event->accept();
}

void AppTile::contextMenuEvent(QContextMenuEvent* event)
{
    event->accept();
    cancelGesture();
    owner_->finish(false);
    owner_->showActions(this, event->reason() == QContextMenuEvent::Keyboard ? mapToGlobal(rect().center()) : event->globalPos());
}

void AppTile::mousePressEvent(QMouseEvent* event)
{
    QAbstractButton::mousePressEvent(event);
    if (event->button() != Qt::LeftButton) return;
    tracking_ = true;
    press_ = event->pos();
    hold_.start(550);
}

void AppTile::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) return QAbstractButton::mouseReleaseEvent(event);
    hold_.stop();
    const bool down = std::exchange(tracking_, false);
    if (owner_->dragged_ == this) {
        owner_->drag(this, mapToParent(event->pos()));
        owner_->finish(true);
        event->accept();
    } else if (down) QAbstractButton::mouseReleaseEvent(event);
    else event->accept();
}

void AppTile::mouseMoveEvent(QMouseEvent* event)
{
    if (!tracking_ || !(event->buttons() & Qt::LeftButton)) return;
    if (!owner_->dragged_ && (event->pos() - press_).manhattanLength() < QApplication::startDragDistance()) return;
    hold_.stop();
    setDown(false);
    event->accept();
    if (!owner_->searching_) owner_->drag(this, mapToParent(event->pos()));
    else tracking_ = false;
}
} // namespace plugin_runtime::ui::detail

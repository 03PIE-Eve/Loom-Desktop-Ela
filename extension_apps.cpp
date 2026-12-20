/** @file extension_apps.cpp
 * @brief 首页的应用式排列、文件夹和单项快捷操作。
 */
#include "extension_apps_p.hpp"
#include "extension_actions_p.hpp"
#include "extension_catalog_p.hpp"
#include "workbench_symbol_p.hpp"
#include "theme_palette_p.hpp"
#include <ElaTheme.h>
#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDrag>
#include <QDragEnterEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QKeyEvent>
#include <QTextLayout>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <utility>

namespace plugin_runtime::ui::detail {
namespace {
constexpr int tileWidth = 124;
constexpr int artworkSide = 54;
constexpr auto format = "application/x-loom-extension-tile";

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

/** @brief 过滤用户输入中的不可见控制字符，菜单按纯文本展示名称。 */
bool validName(const QString& text)
{
    return !text.isEmpty() && text == text.trimmed() && text.size() <= 32 &&
        std::all_of(text.begin(), text.end(), [](QChar c) { return c.isPrint() || c.isSurrogate(); });
}

/** @brief 让菜单把扩展名里的与号按字面显示。 */
QString menuText(QString text)
{
    return text.replace(QLatin1Char('&'), QStringLiteral("&&"));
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

bool validExtensionFolders(const QJsonValue& folders)
{
    if (folders.isUndefined()) return true;
    if (!folders.isObject()) return false;
    const auto value = folders.toObject();
    QSet<QString> members;
    for (auto it = value.begin(); it != value.end(); ++it) {
        const auto group = it.value().toArray();
        if (!validName(it.key()) || group.isEmpty()) return false;
        for (const auto& entry : group) {
            const auto id = entry.toString();
            if (id.isEmpty() || members.contains(id)) return false;
            members.insert(id);
        }
    }
    return true;
}

/** @brief 原生按钮保留键盘焦点，长按、右键和拖动互斥，不在绘制时访问宿主。 */
class AppTile final : public QAbstractButton {
public:
    /** @brief 图标和文件夹均属于同一个首页布局。 */
    AppTile(ExtensionApps* owner, const QString& key, bool group, bool catalog)
        : QAbstractButton(owner), id(key), folder(group), catalog_(catalog)
    {
        setObjectName(catalog ? "PluginRuntimeCatalogApp" : group ? "PluginRuntimeAppFolder" : "PluginRuntimeAppIcon");
        setProperty(group ? "PluginRuntimeFolderName" : "PluginRuntimeExtensionId", id);
        setFixedSize(tileWidth - 4, 76 + (catalog ? 3 : 2) * fontMetrics().height());
        setFocusPolicy(Qt::StrongFocus);
        setAcceptDrops(!catalog);
        setCursor(Qt::PointingHandCursor);
        connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { update(); });
        hold_.setSingleShot(true);
        connect(&hold_, &QTimer::timeout, this, [this] {
            if (!isDown()) return;
            setDown(false);
            popup(mapToGlobal(press_));
        });
    }
    /** @brief 快照变化时只替换必要的位图，不重复解码同一图标。 */
    void present(const ExtensionItem& value)
    {
        if (item.icon != value.icon) pixmap_ = {};
        item = value;
        setAccessibleName(item.name);
        QStringList lines{item.name, item.id, item.version, item.state};
        if (catalog_) {
            const auto* source = catalogEntry(item.id);
            catalogAction_ = desktopText(source && source->online ? "extensions.install" : "extensions.installLocalCatalog");
            lines << item.publisher << item.repository << catalogAction_;
        }
        if (item.update) lines << extensionPackageDescription(ExtensionAction::Update, item.update);
        lines.removeAll(QString{});
        setToolTip(lines.join(QLatin1Char('\n')));
        setAccessibleDescription(toolTip());
        update();
    }
    /** @brief 目录菜单与图标共享同一份安装方式文案。 */
    const QString& catalogAction() const { return catalogAction_; }
    const QString id;
    const bool folder;
    ExtensionItem item;
    QList<AppTile*> members;
    std::function<void(QPoint)> popup;
    std::function<void(QString)> dropped;

protected:
    /** @brief 高分屏跨屏时按新像素比更新图标。 */
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const auto mode = eTheme->getThemeMode();
        const auto ink = eTheme->getThemeColor(mode, ElaThemeType::BasicText);
        const auto accent = eTheme->getThemeColor(mode, ElaThemeType::PrimaryNormal);
        auto fill = isChecked() ? accent : ink;
        fill.setAlpha(isDown() || isChecked() ? 26 : underMouse() ? 16 : 0);
        painter.setPen(hasFocus() ? QPen(accent, 2) : QPen(Qt::NoPen));
        painter.setBrush(fill);
        painter.drawRoundedRect(rect().adjusted(2, 2, -2, -2), 10, 10);
        const QRect image((width() - artworkSide) / 2, 11, artworkSide, artworkSide);
        if (folder) {
            auto tint = ink;
            tint.setAlpha(27);
            painter.setBrush(tint);
            painter.setPen(Qt::NoPen);
            painter.drawRoundedRect(image, 13, 13);
            for (int index = 0; index < std::min(4, members.size()); ++index) {
                const QPoint origin(5 + (index % 2) * 23, 5 + (index / 2) * 23);
                members[index]->drawIcon(painter, QRect(image.topLeft() + origin, QSize(20, 20)));
            }
        } else {
            drawIcon(painter, image);
        }
        const auto entries = folder ? members : QList<AppTile*>{this};
        int updates = 0;
        bool pending = false, broken = false, enabled = false;
        QString progress;
        for (const auto* member : entries) {
            const auto& row = member->item;
            pending |= row.pending;
            broken |= row.missing;
            enabled |= extensionEnabled(&row);
            if (!row.update) continue;
            ++updates;
            if (row.update->downloading && !folder) {
                const auto& update = *row.update;
                progress = update.total <= 0 ? QStringLiteral("…") :
                    QString::number(downloadPercent(update.received, update.total)) + QLatin1Char('%');
            }
        }
        const auto badge = catalog_ ? QStringLiteral("+") : broken ? QStringLiteral("!") : pending ? QStringLiteral("↻") :
            !progress.isEmpty() ? progress : updates ? QString::number(updates) : QString{};
        painter.setPen(Qt::NoPen);
        if (!badge.isEmpty()) {
            auto font = painter.font();
            font.setPixelSize(11);
            font.setBold(true);
            painter.setFont(font);
            const int w = std::max(18, painter.fontMetrics().horizontalAdvance(badge) + 9);
            const QRect r(image.right() + 9 - w, 6, w, 18);
            painter.setBrush(broken || pending ? QColor("#a95712") : QColor("#0067c0"));
            painter.drawRoundedRect(r, 9, 9);
            painter.setPen(Qt::white);
            painter.drawText(r, Qt::AlignCenter, badge);
            painter.setFont(this->font());
        } else {
            painter.setBrush(enabled ? QColor(ink.lightness() > 128 ? "#7ab897" : "#52866e") : QColor("#929598"));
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
        if (catalog_) {
            painter.setPen(accent);
            painter.drawText(QRect(5, 71 + 2 * line, space, line), center,
                             painter.fontMetrics().elidedText(catalogAction_, Qt::ElideRight, space));
        }
    }
    /** @brief 键盘回车和空格都能进入详情或展开文件夹。 */
    void keyPressEvent(QKeyEvent* event) override
    {
        if (event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter)
            return QAbstractButton::keyPressEvent(event);
        event->accept();
        if (!event->isAutoRepeat()) click();
    }
    /** @brief 右键或系统菜单键在同一位置打开操作。 */
    void contextMenuEvent(QContextMenuEvent* event) override
    {
        event->accept();
        popup(event->reason() == QContextMenuEvent::Keyboard ? mapToGlobal(rect().center()) : event->globalPos());
    }
    /** @brief 保存按下位置，用于判断长按与拖动。 */
    void mousePressEvent(QMouseEvent* event) override
    {
        QAbstractButton::mousePressEvent(event);
        if (event->button() != Qt::LeftButton) return;
        press_ = event->pos();
        hold_.start(550);
    }
    /** @brief 正常单击仍交由按钮派发。 */
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        hold_.stop();
        QAbstractButton::mouseReleaseEvent(event);
    }
    /** @brief 仅拖动独立模块，外部窗口拿不到模块、文件名或配置。 */
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (!isDown() || (event->pos() - press_).manhattanLength() < QApplication::startDragDistance()) return;
        hold_.stop();
        setDown(false);
        if (folder || catalog_) return;
        auto* drag = new QDrag(this);
        auto* mime = new QMimeData;
        mime->setData(format, {});
        drag->setMimeData(mime);
        drag->setPixmap(pixmap_);
        drag->exec(Qt::MoveAction);
    }
    /** @brief 拒绝外部数据和拖放到自身。 */
    void dragEnterEvent(QDragEnterEvent* event) override
    {
        if (source(*event)) event->acceptProposedAction();
    }
    /** @brief 从同一视图中仍可见的来源读取稳定标识。 */
    void dropEvent(QDropEvent* event) override
    {
        auto* from = source(*event);
        if (!from) return;
        event->acceptProposedAction();
        dropped(from->id);
    }

private:
    /** @brief 拖放只使用本机控件身份，不解析外部提供的载荷。 */
    AppTile* source(const QDropEvent& event) const
    {
        auto* tile = dynamic_cast<AppTile*>(event.source());
        return tile && tile != this && tile->parentWidget() == parentWidget() && !tile->folder &&
            tile->isVisible() && event.mimeData()->hasFormat(format) ? tile : nullptr;
    }
    /** @brief 文件夹缩略图复用单项的高分辨率图标。 */
    void drawIcon(QPainter& painter, const QRect& target)
    {
        if (pixmap_.isNull() || pixmap_.devicePixelRatioF() != devicePixelRatioF())
            pixmap_ = extensionArtwork(QStringLiteral("extension:") + id, item.icon, artworkSide, devicePixelRatioF());
        auto size = pixmap_.size();
        size.scale(target.size(), Qt::KeepAspectRatio);
        QRect destination({}, size);
        destination.moveCenter(target.center());
        painter.drawPixmap(destination, pixmap_);
    }
    bool catalog_;
    QString catalogAction_;
    QPoint press_;
    QTimer hold_;
    QPixmap pixmap_;
};

ExtensionApps::ExtensionApps(QAction* preference, QWidget* parent)
    : QWidget(parent), preference_(preference), grid_(new QGridLayout(this)),
      heading_(new QWidget(this)), caption_(new QLabel(heading_)), menu_(new QToolButton(heading_))
{
    setObjectName(preference ? "PluginRuntimeExtensionApps" : "PluginRuntimeExtensionCatalog");
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setSpacing(4);
    grid_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    auto* row = new QHBoxLayout(heading_);
    row->setContentsMargins(14, 8, 10, 0);
    caption_->setObjectName("PluginRuntimeFolderCaption");
    auto font = caption_->font();
    font.setWeight(QFont::DemiBold);
    caption_->setFont(font);
    caption_->setTextFormat(Qt::PlainText);
    caption_->setMinimumWidth(0);
    caption_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    row->addWidget(caption_, 1);
    menu_->setText(desktopText("workbench.manage"));
    menu_->setAutoRaise(true);
    menu_->setCursor(Qt::PointingHandCursor);
    menu_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    const auto refresh = [this](ElaThemeType::ThemeMode mode) {
        const auto ink = eTheme->getThemeColor(mode, ElaThemeType::BasicText);
        heading_->setStyleSheet(QStringLiteral(
            "QLabel, QToolButton {color:%1; background:transparent;}"
            "QToolButton {padding:3px 6px; border-radius:6px; border:1px solid rgba(128,128,128,55);}"
            "QToolButton:hover {background:rgba(128,128,128,45);} QToolButton:focus {border-color:%2;}")
            .arg(ink.name(), eTheme->getThemeColor(mode, ElaThemeType::PrimaryNormal).name()));
        menu_->setIcon(workbenchSymbol(ElaIconType::Ellipsis, 14, ink));
        update();
    };
    refresh(eTheme->getThemeMode());
    connect(eTheme, &ElaTheme::themeModeChanged, this, refresh);
    menu_->setObjectName("PluginRuntimeManageFolder");
    row->addWidget(menu_);
    connect(menu_, &QToolButton::clicked, this, [this] {
        if (auto* folder = folders_.value(expanded_)) showActions(folder, menu_->mapToGlobal(menu_->rect().bottomLeft()));
    });
    hide();
}

QString ExtensionApps::folderFor(const QString& id) const
{
    if (!preference_) return {};
    const auto saved = preference_->data().toJsonObject();
    for (auto it = saved.begin(); it != saved.end(); ++it)
        if (it.value().toArray().contains(id)) return it.key();
    return {};
}

void ExtensionApps::sync(const std::vector<const ExtensionItem*>& ordered, bool search, bool canRestart)
{
    searching_ = search;
    canRestart_ = canRestart;
    const auto previousTop = std::exchange(top_, {});
    auto oldApps = std::exchange(apps_, {});
    auto oldFolders = std::exchange(folders_, {});
    const auto acquire = [this](const QString& key, bool group) {
        auto* tile = new AppTile(this, key, group, !preference_);
        connect(tile, &QAbstractButton::clicked, this, [this, tile] {
            if (!preference_ && request) request(tile->id, ExtensionAction::Install);
            else if (tile->folder) expand(expanded_ == tile->id ? QString{} : tile->id);
            else if (inspect) inspect(tile->id);
        });
        tile->popup = [this, tile](const QPoint& point) { showActions(tile, point); };
        tile->dropped = [this, tile](const QString& from) {
            if (tile->folder) move({from}, tile->id);
            else nameFolder({tile->id, from});
        };
        return tile;
    };
    for (const auto* item : ordered) {
        auto* tile = oldApps.take(item->id);
        if (!tile) tile = acquire(item->id, false);
        apps_.insert(item->id, tile);
        tile->present(*item);
        const auto name = search ? QString{} : folderFor(item->id);
        if (name.isEmpty()) {
            top_.append(tile);
            continue;
        }
        auto*& folder = folders_[name];
        if (!folder) {
            folder = oldFolders.take(name);
            if (!folder) folder = acquire(name, true);
            folder->members.clear();
            folder->setAccessibleName(name);
            folder->setCheckable(true);
            top_.append(folder);
        }
        folder->members.append(tile);
    }
    const auto discard = [this](AppTile* tile) {
        grid_->removeWidget(tile);
        tile->hide();
        tile->deleteLater();
    };
    for (auto* tile : std::as_const(oldFolders)) discard(tile);
    for (auto* tile : std::as_const(oldApps)) discard(tile);
    for (auto* folder : std::as_const(folders_)) {
        QStringList names{folder->id};
        for (auto* child : std::as_const(folder->members)) names << child->accessibleName();
        folder->setToolTip(names.join(QLatin1Char('\n')));
        folder->setAccessibleDescription(folder->toolTip());
        folder->update();
    }
    expand(expanded_, previousTop != top_);
    setVisible(!ordered.empty());
}

void ExtensionApps::expand(const QString& name, bool changed)
{
    expanded_ = name;
    const auto previous = std::exchange(inside_, {});
    for (auto* folder : std::as_const(folders_)) {
        const bool current = folder->id == name;
        folder->setChecked(current);
        if (current) inside_ = folder->members;
        for (auto* tile : std::as_const(folder->members)) tile->setVisible(current);
    }
    heading_->setVisible(!inside_.isEmpty());
    caption_->setText(name);
    caption_->setToolTip(name);
    if (changed || previous != inside_) arrange();
}

void ExtensionApps::arrange()
{
    columns_ = std::max(1, width() / tileWidth);
    while (auto* entry = grid_->takeAt(0)) delete entry;
    int index = 0;
    const auto place = [this, &index](AppTile* tile) {
        grid_->addWidget(tile, index / columns_, index % columns_);
        tile->show();
        ++index;
    };
    for (auto* tile : std::as_const(top_)) place(tile);
    if (!inside_.isEmpty()) {
        const int row = (index + columns_ - 1) / columns_;
        grid_->addWidget(heading_, row, 0, 1, columns_);
        index = (row + 1) * columns_;
        for (auto* tile : std::as_const(inside_)) place(tile);
    }
    updateGeometry();
    update();
}

void ExtensionApps::paintEvent(QPaintEvent*)
{
    if (inside_.isEmpty()) return;
    auto surface = heading_->geometry();
    for (const auto* member : inside_) surface = surface.united(member->geometry());
    auto tint = eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::BasicText);
    tint.setAlpha(12);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(tint);
    painter.drawRoundedRect(surface, 14, 14);
}

void ExtensionApps::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (columns_ != std::max(1, width() / tileWidth)) arrange();
}

QWidget* ExtensionApps::reveal(const QString& id)
{
    auto* tile = apps_.value(id);
    if (tile && !searching_ && tile->isHidden()) expand(folderFor(id));
    return tile;
}

bool ExtensionApps::move(const QStringList& ids, const QString& destination)
{
    if (ids.isEmpty()) return false;
    auto settings = preference_->data().toJsonObject();
    for (const auto& name : settings.keys()) {
        QJsonArray keep;
        const auto previous = settings.value(name).toArray();
        for (const auto& member : previous)
            if (!ids.contains(member.toString())) keep.append(member);
        if (keep.isEmpty()) settings.remove(name);
        else settings.insert(name, keep);
    }
    if (!destination.isEmpty()) {
        auto members = settings.value(destination).toArray();
        for (const auto& id : ids) members.append(id);
        settings.insert(destination, members);
    }
    if (!validExtensionFolders(settings)) return false;
    expanded_ = destination;
    preference_->setData(settings);
    return true;
}

void ExtensionApps::nameFolder(QStringList ids, QString previous, std::function<bool()> current,
                               std::function<void()> created)
{
    const auto before = preference_->data().toJsonObject();
    auto* dialog = new QInputDialog(this);
    bindWorkbenchPalette(dialog, ElaThemeType::PopupBase);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName("PluginRuntimeNameFolder");
    dialog->setWindowTitle(desktopText(previous.isEmpty() ? "extensions.newFolder" : "extensions.renameFolder"));
    dialog->setLabelText(desktopText("extensions.folderName"));
    dialog->setOkButtonText(desktopText("configuration.save"));
    dialog->setCancelButtonText(desktopText("extensions.cancel"));
    dialog->setTextValue(previous);
    connect(dialog, &QInputDialog::textValueSelected, this,
            [this, before, ids, previous, current, created](const QString& value) {
        const auto name = value.trimmed();
        if (name == previous || preference_->data().toJsonObject() != before) return;
        if (!validName(name) || before.contains(name)) {
            QToolTip::showText(mapToGlobal(rect().center()), desktopText("extensions.invalidFolderName"), this);
            return;
        }
        if (current && !current()) return;
        if (move(ids, name) && created) created();
    });
    dialog->open();
}

void ExtensionApps::showActions(AppTile* tile, const QPoint& position)
{
    auto* menu = new QMenu(this);
    bindWorkbenchPalette(menu, ElaThemeType::PopupBase);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setObjectName("PluginRuntimeAppActions");
    const auto id = tile->id;
    if (!preference_) {
        menu->addAction(menuText(tile->item.repository))->setEnabled(false);
        menu->addAction(tile->catalogAction(), this, [this, id] {
            if (request) request(id, ExtensionAction::Install);
        });
        menu->popup(position);
        return;
    }
    const auto group = preference_->data().toJsonObject();
    if (tile->folder) {
        const auto ids = group.value(id).toVariant().toStringList();
        const bool available = std::any_of(tile->members.cbegin(), tile->members.cend(), [](const auto* member) {
            return !member->item.pending && extensionOffers(&member->item, ExtensionAction::Update);
        });
        if (available && review) {
            menu->addAction(desktopText("extensions.reviewFolderUpdates"), this, [this, group, ids] {
                if (review && preference_->data().toJsonObject() == group) review(ids);
            })->setObjectName("PluginRuntimeReviewFolderUpdates");
        }
        if (manage) {
            menu->addAction(desktopText("extensions.manageSuite"), this, [this, group, ids] {
                if (manage && preference_->data().toJsonObject() == group) manage(ids, preference_);
            })->setObjectName("PluginRuntimeManageSuite");
        }
        menu->addAction(desktopText("extensions.renameFolder"), this, [this, ids, id] { nameFolder(ids, id); });
        menu->addAction(desktopText("extensions.dissolveFolder"), this, [this, ids, group] {
            if (preference_->data().toJsonObject() == group) move(ids, {});
        })->setObjectName("PluginRuntimeDissolveFolder");
        menu->addSeparator();
        for (auto* member : std::as_const(tile->members)) {
            const auto& entry = member->item;
            const bool update = !entry.pending && extensionOffers(&entry, ExtensionAction::Update);
            const auto text = entry.name + QStringLiteral(" · ") +
                (update ? extensionPackageDescription(ExtensionAction::Update, entry.update) : entry.state);
            auto* action = menu->addAction(menuText(text), this, [this, key = entry.id, update] {
                if (update && request) request(key, ExtensionAction::Update);
                else if (inspect) inspect(key);
            });
            action->setProperty("PluginRuntimeExtensionId", entry.id);
        }
    } else {
        const auto& item = tile->item;
        menu->addAction(desktopText("extensions.details"), this, [this, id] { if (inspect) inspect(id); });
        const auto offer = [this, menu, id, &item](ExtensionAction action, const QString& title) {
            if (!extensionOffers(&item, action) || (action == ExtensionAction::Restart && !canRestart_)) return;
            auto* entry = menu->addAction(title, this, [this, id, action] { if (request) request(id, action); });
            entry->setProperty("PluginRuntimeExtensionAction", static_cast<int>(action));
        };
        if (!item.update || !item.update->downloading) {
            offer(ExtensionAction::Enable, desktopText("configuration.enable"));
            offer(ExtensionAction::Disable, desktopText("configuration.disable"));
            const auto package = extensionPackageAction(&item);
            offer(package, extensionPackageDescription(package, item.update));
            if (package != ExtensionAction::Uninstall)
                offer(ExtensionAction::Uninstall, extensionRemovesWorkspaceReference(&item)
                          ? desktopText("extensions.removeWorkspaceReference") : extensionPackageCaption(ExtensionAction::Uninstall));
        }
        menu->addSeparator();
        if (!folderFor(id).isEmpty())
            menu->addAction(desktopText("extensions.moveOut"), this, [this, id] { move({id}, {}); })
                ->setObjectName("PluginRuntimeMoveOut");
        auto* target = menu->addMenu(desktopText("extensions.moveToFolder"));
        target->addAction(desktopText("extensions.newFolder"), this, [this, id] { nameFolder({id}); })
            ->setObjectName("PluginRuntimeNewFolder");
        for (const auto& name : group.keys()) {
            if (name == folderFor(id)) continue;
            target->addAction(menuText(name), this, [this, id, name, group] {
                if (preference_->data().toJsonObject() == group) move({id}, name);
            });
        }
    }
    menu->popup(position);
}
} // namespace plugin_runtime::ui::detail

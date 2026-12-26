/** @file extension_apps.cpp
 * @brief 管理应用网格、文件夹归属和本窗口内的排序，不执行安装事务。
 */
#include "app_tile_p.hpp"
#include "extension_actions_p.hpp"
#include "workbench_symbol_p.hpp"
#include "theme_palette_p.hpp"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>
#include <utility>

namespace plugin_runtime::ui::detail {
namespace {
constexpr int tileWidth = 124;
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

QIcon actionSymbol(ElaIconType::IconName icon, bool danger)
{
    const auto role = danger ? ElaThemeType::StatusDanger : ElaThemeType::BasicText;
    return workbenchSymbol(icon, 16, eTheme->getThemeColor(eTheme->getThemeMode(), role));
}

QMenu* extensionMenu(QWidget* parent, const char* name, const QString& title)
{
    auto* menu = new QMenu(parent);
    menu->setObjectName(name);
    menu->setAttribute(Qt::WA_TranslucentBackground);
    bindWorkbenchPalette(menu, ElaThemeType::PopupBase);
    const auto theme = [menu](ElaThemeType::ThemeMode mode) {
        const auto color = [mode](ElaThemeType::ThemeColor role) { return eTheme->getThemeColor(mode, role).name(); };
        menu->setStyleSheet(QStringLiteral(
            "QMenu {padding:5px; background:%1; color:%2; border:1px solid %3; border-radius:11px;}"
            "QMenu::item {padding:7px 24px 7px 30px; border-radius:6px;}"
            "QMenu::item:disabled {color:%5;}"
            "QMenu::item:selected:enabled {background:rgba(128,128,128,45);}"
            "QMenu::separator {height:1px; margin:4px 8px; background:rgba(128,128,128,52);}"
            "QMenu::indicator {width:6px; height:6px; left:10px; border-radius:3px; background:transparent;}"
            "QMenu::indicator:checked {background:%4;}")
            .arg(color(ElaThemeType::PopupBase), color(ElaThemeType::BasicText), color(ElaThemeType::PopupBorder),
                 color(ElaThemeType::PrimaryNormal), color(ElaThemeType::BasicDetailsText)));
    };
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, menu, theme);
    theme(eTheme->getThemeMode());
    if (!title.isEmpty()) {
        auto* heading = menu->addAction(menuText(menu->fontMetrics().elidedText(title.simplified(), Qt::ElideRight, 300)));
        auto font = heading->font();
        font.setWeight(QFont::DemiBold);
        heading->setFont(font);
        heading->setEnabled(false);
        menu->addSeparator();
    }
    return menu;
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

bool validAppOrder(const QJsonValue& order)
{
    if (order.isUndefined()) return true;
    if (!order.isArray()) return false;
    QSet<QString> ids;
    for (const auto& entry : order.toArray()) {
        const auto id = entry.toString();
        if (id.isEmpty() || ids.contains(id)) return false;
        ids.insert(id);
    }
    return true;
}

ExtensionApps::ExtensionApps(QAction* preference, QAction* order, QAction* manual, QScrollArea* viewport, QWidget* parent)
    : QWidget(parent), preference_(preference), order_(order), manual_(manual), viewport_(viewport),
      grid_(new QGridLayout(this)),
      heading_(new QWidget(this)), caption_(new QLabel(heading_)), menu_(new QToolButton(heading_)),
      ghost_(new QLabel(this)), scroll_(new QTimer(this))
{
    setObjectName("PluginRuntimeExtensionApps");
    // 列数随视口收缩，上一帧的列宽之和不能成为滚动区的最小宽度。
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    grid_->setSizeConstraint(QLayout::SetNoConstraint);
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
    auto* close = new QToolButton(heading_);
    close->setObjectName("PluginRuntimeCollapseFolder");
    close->setText(QStringLiteral("×"));
    close->setAccessibleName(desktopText("extensions.closeFolder"));
    close->setToolTip(close->accessibleName());
    close->setCursor(Qt::PointingHandCursor);
    row->addWidget(close);
    connect(close, &QToolButton::clicked, this, [this] { escape(); });
    heading_->hide();
    ghost_->setObjectName("PluginRuntimeAppDragPreview");
    ghost_->setAttribute(Qt::WA_TransparentForMouseEvents);
    ghost_->hide();
    scroll_->setInterval(32);
    connect(scroll_, &QTimer::timeout, this, [this] {
        if (!dragged_) return;
        auto* viewport = viewport_->viewport();
        const auto position = viewport->mapFromGlobal(pointer_);
        if (!viewport->rect().contains(position)) return;
        const int delta = position.y() < 26 ? -12 : position.y() >= viewport->height() - 26 ? 12 : 0;
        if (!delta) return;
        auto* bar = viewport_->verticalScrollBar();
        bar->setValue(bar->value() + delta);
        drag(dragged_, mapFromGlobal(pointer_));
    });
    hide();
}

QString ExtensionApps::folderFor(const QString& id) const
{
    const auto saved = preference_->data().toJsonObject();
    for (auto it = saved.begin(); it != saved.end(); ++it)
        if (it.value().toArray().contains(id)) return it.key();
    return {};
}

bool ExtensionApps::sync(const std::vector<const HomeEntry*>& entries, const QString& query, bool active, bool canRestart)
{
    const bool search = !query.isEmpty();
    if (!active || search != searching_) finish(false);
    searching_ = search;
    canRestart_ = canRestart;
    const auto previousTop = std::exchange(top_, {});
    auto oldApps = std::exchange(apps_, {});
    auto oldFolders = std::exchange(folders_, {});
    const auto settings = preference_->data().toJsonObject();
    QHash<QString, QString> membership;
    for (auto it = settings.begin(); it != settings.end(); ++it)
        for (const auto& member : it.value().toArray()) membership.insert(member.toString(), it.key());
    for (const auto* entry : entries) {
        const auto& id = entry->item.id;
        auto* tile = oldApps.take(id);
        if (!tile) tile = new AppTile(this, id, false);
        apps_.insert(id, tile);
        tile->present(*entry);
        const auto name = membership.value(id);
        if (!entry->matches(query, name)) {
            tile->hide();
            continue;
        }
        if (name.isEmpty() || search) {
            top_.append(tile);
            continue;
        }
        auto*& folder = folders_[name];
        if (!folder) {
            folder = oldFolders.take(name);
            if (!folder) folder = new AppTile(this, name, true);
            folder->members.clear();
            folder->setAccessibleName(name);
            folder->setCheckable(true);
            top_.append(folder);
        }
        folder->members.append(tile);
    }
    const auto discard = [this](AppTile* tile) {
        if (tile == dragged_ || tile == target_) finish(false);
        grid_->removeWidget(tile);
        tile->setEnabled(false);
        tile->hide();
        tile->deleteLater();
    };
    for (auto* tile : std::as_const(oldFolders)) discard(tile);
    for (auto* tile : std::as_const(oldApps)) discard(tile);
    for (auto* folder : std::as_const(folders_)) {
        QStringList names{folder->id};
        for (auto* child : std::as_const(folder->members)) names << child->accessibleName();
        folder->setAccessibleDescription(names.join(QLatin1Char('\n')));
        folder->setToolTip(folder->accessibleDescription().toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")));
        folder->summarize();
    }
    expand(expanded_, previousTop != top_);
    setVisible(active && !top_.isEmpty());
    return active && !top_.isEmpty();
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
    caption_->setToolTip(name.toHtmlEscaped());
    if (changed || previous != inside_) {
        finish(false);
        arrange();
        if (!inside_.isEmpty() && isVisible() && previous != inside_) {
            grid_->activate();
            viewport_->ensureWidgetVisible(inside_.front(), 6, 8);
        }
    }
}

void ExtensionApps::arrange()
{
    finish(false);
    columns_ = std::max(1, (width() + 4) / tileWidth);
    while (auto* entry = grid_->takeAt(0)) delete entry;
    int index = 0;
    const auto place = [this, &index](AppTile* tile) {
        grid_->addWidget(tile, index / columns_, index % columns_);
        tile->show();
        ++index;
    };
    const int current = top_.indexOf(folders_.value(expanded_));
    const int split = current < 0 ? top_.size() : std::min(top_.size(), (current / columns_ + 1) * columns_);
    for (int i = 0; i < split; ++i) place(top_[i]);
    if (!inside_.isEmpty()) {
        const int row = (index + columns_ - 1) / columns_;
        grid_->addWidget(heading_, row, 0, 1, columns_);
        index = (row + 1) * columns_;
        for (auto* tile : std::as_const(inside_)) place(tile);
        index = (index + columns_ - 1) / columns_ * columns_;
    }
    for (int i = split; i < top_.size(); ++i) place(top_[i]);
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
    if (columns_ != std::max(1, (width() + 4) / tileWidth)) arrange();
}

QWidget* ExtensionApps::reveal(const QString& id)
{
    auto* tile = apps_.value(id);
    if (tile && !searching_ && tile->isHidden()) expand(folderFor(id));
    return tile;
}

bool ExtensionApps::escape()
{
    if (dragged_) {
        finish(false);
        return true;
    }
    if (inside_.isEmpty()) return false;
    auto* folder = folders_.value(expanded_);
    expand({});
    if (folder) folder->setFocus(Qt::ShortcutFocusReason);
    return true;
}

void ExtensionApps::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) escape();
    QWidget::mousePressEvent(event);
}

void ExtensionApps::contextMenuEvent(QContextMenuEvent* event)
{
    event->accept();
    if (backgroundMenu) backgroundMenu(event->globalPos());
}

void ExtensionApps::hideEvent(QHideEvent* event)
{
    finish(false);
    QWidget::hideEvent(event);
}

QStringList ExtensionApps::sequence() const
{
    QStringList order;
    for (auto* tile : top_) order += tile->ids();
    return order;
}

void ExtensionApps::saveSequence(QStringList order)
{
    if (order.isEmpty() || searching_) return;
    const auto saved = order_->data().toStringList();
    for (int index = 0; index < saved.size(); ++index)
        if (!apps_.contains(saved[index])) order.insert(std::min(index, order.size()), saved[index]);
    if (!manual_->isChecked()) manual_->trigger();
    order_->setData(order);
}

bool ExtensionApps::move(const QStringList& ids, const QString& destination, QStringList order)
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
    saveSequence(std::move(order));
    preference_->setData(settings);
    return true;
}

void ExtensionApps::insert(AppTile* from, AppTile* target, bool after, bool inside)
{
    if (!from || !target || from == target || searching_ || (inside && from->folder)) return;
    auto order = sequence();
    const auto block = from->ids();
    if (block.isEmpty()) return;
    const int origin = order.indexOf(block.front());
    if (origin < 0) return;
    for (const auto& key : block) order.removeAll(key);
    const auto anchors = target->ids();
    int index = -1;
    if (after) {
        for (const auto& key : anchors) index = std::max(index, order.indexOf(key));
        if (index >= 0) ++index;
    } else {
        for (const auto& key : anchors)
            if ((index = order.indexOf(key)) >= 0) break;
    }
    if (index < 0) index = std::min(origin, order.size());
    for (const auto& key : block) order.insert(index++, key);
    if (from->folder) {
        // 拖动整个文件夹仅改变顺序，不触碰未安装成员的归属。
        saveSequence(std::move(order));
    } else move(block, inside ? expanded_ : QString{}, order);
}

void ExtensionApps::navigate(AppTile* tile, int offset, bool reorder)
{
    const bool inside = inside_.contains(tile);
    const auto& siblings = inside ? inside_ : top_;
    const int index = siblings.indexOf(tile);
    const int next = index + offset;
    if (index < 0 || (reorder && searching_)) return;
    AppTile* focus = tile;
    if (!reorder && !inside && tile->isChecked() && offset == columns_ && !inside_.isEmpty()) {
        focus = inside_[std::min(index % columns_, inside_.size() - 1)];
    } else if (next >= 0 && next < siblings.size()) {
        if (reorder) insert(tile, siblings[next], offset > 0, inside);
        else focus = siblings[next];
    } else if (!reorder && inside && next < 0) focus = folders_.value(expanded_);
    else if (!reorder && !inside && tile->isChecked() && !inside_.isEmpty() && offset > 0) focus = inside_.front();
    if (focus) {
        grid_->activate();
        viewport_->ensureWidgetVisible(focus, 8, 8);
        focus->setFocus(Qt::ShortcutFocusReason);
    }
}

void ExtensionApps::drag(AppTile* source, const QPoint& position)
{
    if (searching_ || !source->isVisible()) return;
    if (!dragged_) {
        const auto scale = source->devicePixelRatioF();
        QPixmap preview(source->size() * scale);
        preview.setDevicePixelRatio(scale);
        preview.fill(Qt::transparent);
        QPainter painter(&preview);
        painter.setOpacity(.72);
        source->render(&painter, {}, {}, QWidget::DrawChildren);
        painter.end();
        dragged_ = source;
        ghost_->setPixmap(preview);
        ghost_->resize(source->size());
        ghost_->raise();
        ghost_->show();
        scroll_->start();
        source->update();
    }
    pointer_ = mapToGlobal(position);
    ghost_->move(position - QPoint(ghost_->width() / 2, ghost_->height() - 12));
    AppTile* hit = nullptr;
    auto mark = AppTile::Drop::None;
    auto* viewport = viewport_->viewport();
    const bool within = viewport->rect().contains(viewport->mapFromGlobal(pointer_));
    insideDrop_ = within && !inside_.isEmpty() && position.y() >= heading_->y() &&
        position.y() <= inside_.last()->geometry().bottom() + 3;
    if (within && !(insideDrop_ && source->folder)) {
        const auto& choices = insideDrop_ ? inside_ : top_;
        for (auto* tile : choices) {
            if (!tile->geometry().adjusted(-2, -2, 2, 2).contains(position)) continue;
            hit = tile;
            const int x = position.x() - tile->x();
            const bool center = x >= tile->width() / 4 && x < tile->width() * 3 / 4;
            if (hit != source) {
                if (center && !source->folder && !insideDrop_ && !(tile->folder && tile->members.contains(source)))
                    mark = AppTile::Drop::Join;
                else mark = x < tile->width() / 2 ? AppTile::Drop::Before : AppTile::Drop::After;
            }
            break;
        }
        if (!hit && !choices.isEmpty()) {
            // 行末及网格下方的留白允许把成员拖出文件夹，或放到本行末尾。
            for (auto* tile : choices)
                if (tile->y() <= position.y() + 2) hit = tile;
            if (hit && hit != source) mark = AppTile::Drop::After;
        }
    }
    if (target_ && target_ != hit) target_->mark(AppTile::Drop::None);
    target_ = hit;
    if (target_) target_->mark(mark);
}

void ExtensionApps::finish(bool commit)
{
    if (!dragged_) return;
    auto* from = std::exchange(dragged_, nullptr);
    auto* to = std::exchange(target_, nullptr);
    scroll_->stop();
    ghost_->hide();
    ghost_->clear();
    from->cancelGesture();
    from->update();
    if (!to) return;
    const auto drop = to->drop;
    to->mark(AppTile::Drop::None);
    if (!commit || drop == AppTile::Drop::None || from == to || !from->isVisible() || !to->isVisible()) return;
    if (drop == AppTile::Drop::Join) {
        if (to->folder) {
            expanded_ = to->id;
            insert(from, to, true, true);
        } else nameFolder({to->id, from->id});
    } else insert(from, to, drop == AppTile::Drop::After, insideDrop_);
}

void ExtensionApps::nameFolder(QStringList ids, QString previous, std::function<bool()> current,
                               std::function<void()> created)
{
    if (ids.isEmpty()) return;
    const auto before = preference_->data().toJsonObject();
    auto* dialog = new QInputDialog(this);
    bindWorkbenchPalette(dialog, ElaThemeType::PopupBase);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName("PluginRuntimeNameFolder");
    dialog->setWindowTitle(desktopText(previous.isEmpty() ? "extensions.newFolder" : "extensions.renameFolder"));
    dialog->setLabelText(desktopText("extensions.folderName"));
    dialog->setOkButtonText(desktopText("configuration.save"));
    dialog->setCancelButtonText(desktopText("extensions.cancel"));
    QString proposal = previous;
    if (proposal.isEmpty()) {
        const auto base = desktopText("extensions.folder");
        proposal = base;
        for (int index = 2; before.contains(proposal); ++index)
            proposal = base + QLatin1Char(' ') + QString::number(index);
    }
    dialog->setTextValue(proposal);
    const auto valid = [before, previous](const QString& text) {
        const auto name = text.trimmed();
        return validName(name) && (name == previous || !before.contains(name));
    };
    connect(dialog, &QInputDialog::textValueChanged, dialog, [dialog, valid](const QString& text) {
        const bool ok = valid(text);
        if (auto* box = dialog->findChild<QDialogButtonBox*>())
            if (auto* button = box->button(QDialogButtonBox::Ok)) button->setEnabled(ok);
        dialog->setLabelText(desktopText(ok ? "extensions.folderName" : "extensions.invalidFolderName"));
    });
    connect(dialog, &QInputDialog::textValueSelected, this,
            [this, before, ids, previous, current, created, valid](const QString& value) {
        const auto name = value.trimmed();
        if (name == previous || !valid(value) || preference_->data().toJsonObject() != before) return;
        if (current && !current()) return;
        if (previous.isEmpty() && !current &&
            std::any_of(ids.begin(), ids.end(), [this](const auto& id) { return !apps_.contains(id); })) return;
        QStringList order;
        // 拖动建组以被覆盖的图标为锚点，命名取消时不动手动排列。
        if (previous.isEmpty() && !current && ids.size() == 2 && !searching_) {
            order = sequence();
            if (!order.removeOne(ids.back()) || !order.contains(ids.front())) return;
            order.insert(order.indexOf(ids.front()) + 1, ids.back());
        }
        if (move(ids, name, std::move(order)) && created) created();
    });
    dialog->open();
    if (auto* edit = dialog->findChild<QLineEdit*>()) edit->selectAll();
}

bool ExtensionApps::available(const ExtensionItem& item, ExtensionAction action) const
{
    if (!request || (item.update && item.update->downloading) || !extensionOffers(&item, action)) return false;
    if (action == ExtensionAction::Restart) return canRestart_;
    if (action == ExtensionAction::Uninstall)
        return !item.builtin && !item.pending && (!item.missing || missingRemoval(&item) == MissingRemoval::Package);
    return true;
}

void ExtensionApps::showActions(AppTile* tile, const QPoint& position)
{
    if (!tile || !tile->isVisible() || !tile->isEnabled()) return;
    for (auto* active : findChildren<QMenu*>("PluginRuntimeAppActions"))
        if (active->isVisible()) active->close();
    auto* menu = extensionMenu(this, "PluginRuntimeAppActions", tile->accessibleName());
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    const auto id = tile->id;
    const QPointer<AppTile> source(tile);
    connect(tile, &QObject::destroyed, menu, &QMenu::close);
    const auto snapshot = order_->data();
    const auto group = preference_->data().toJsonObject();
    const auto live = [this, source, snapshot, group] {
        return source && source->isEnabled() && source->isVisible() && order_->data() == snapshot &&
            preference_->data().toJsonObject() == group;
    };
    if (tile->folder) {
        const auto ids = group.value(id).toVariant().toStringList();
        const bool hasUpdates = std::any_of(tile->members.cbegin(), tile->members.cend(), [](const auto* member) {
            return !member->item.pending && extensionOffers(&member->item, ExtensionAction::Update);
        });
        if (hasUpdates && review) {
            menu->addAction(actionSymbol(ElaIconType::Download), desktopText("extensions.reviewFolderUpdates"), this, [this, ids, live] {
                if (review && live()) review(ids);
            })->setObjectName("PluginRuntimeReviewFolderUpdates");
        }
        if (manage) {
            menu->addAction(actionSymbol(ElaIconType::LayerGroup), desktopText("extensions.manageSuite"), this, [this, ids, live] {
                if (manage && live()) manage(ids, preference_);
            })->setObjectName("PluginRuntimeManageSuite");
        }
        menu->addAction(actionSymbol(ElaIconType::Pen), desktopText("extensions.renameFolder"), this, [this, ids, id, live] {
            if (live()) nameFolder(ids, id);
        })->setObjectName("PluginRuntimeRenameFolder");
        menu->addAction(actionSymbol(ElaIconType::FolderMinus), desktopText("extensions.dissolveFolder"), this, [this, ids, live] {
            if (live()) move(ids, {});
        })->setObjectName("PluginRuntimeDissolveFolder");
        menu->addSeparator();
        for (auto* member : std::as_const(tile->members)) {
            const auto& entry = member->item;
            const bool update = !entry.pending && extensionOffers(&entry, ExtensionAction::Update);
            const auto status = update ? extensionPackageDescription(ExtensionAction::Update, entry.update) : entry.state;
            const auto text = status.isEmpty() ? entry.name : entry.name + QStringLiteral(" · ") + status;
            const auto icon = QIcon(extensionArtwork("extension:" + entry.id, entry.icon, 16, devicePixelRatioF()));
            auto* action = menu->addAction(icon, menuText(text.simplified()), this, [this, key = entry.id, update, live] {
                auto* current = apps_.value(key);
                if (!live() || !current) return;
                if (update) {
                    if (available(current->item, ExtensionAction::Update)) request(key, ExtensionAction::Update);
                } else if (current->independent) {
                    if (inspect && current->instances.front().canInspect) inspect({}, current->instances.front().id, false);
                } else if (inspect) inspect(key, {}, false);
            });
            action->setProperty("PluginRuntimeExtensionId", entry.id);
        }
    } else {
        const auto& item = tile->item;
        if (!tile->independent || tile->instances.front().canInspect)
            menu->addAction(actionSymbol(ElaIconType::CircleInfo), desktopText("extensions.details"), tile, &QAbstractButton::click)
                ->setObjectName("PluginRuntimeAppDetails");
        if (tile->independent) {
            menu->addAction(tile->configure);
            menu->addAction(tile->power);
        } else {
            for (const auto& instance : std::as_const(tile->instances)) {
                const auto key = instance.id;
                const auto label = instance.title + QStringLiteral(" · ") + key + QStringLiteral(" · ") + instance.subtitle;
                auto* action = menu->addAction(tile->indicator(instance), menuText(label), this, [this, id, key, source] {
                    if (!inspect || !source || !source->isEnabled()) return;
                    for (const auto& present : std::as_const(source->instances))
                        if (present.id == key && present.canInspect) {
                            inspect(id, key, false);
                            return;
                        }
                });
                action->setProperty("PluginRuntimeInstanceKey", key);
            }
            const auto offer = [this, menu, id, &item, source](ExtensionAction action, const QString& title,
                                                              ElaIconType::IconName symbol) {
                if (!available(item, action)) return;
                auto* entry = menu->addAction(title, this, [this, id, action, source] {
                    if (!source || !source->isVisible() || !source->isEnabled() || !available(source->item, action)) return;
                    const auto invoke = request;
                    invoke(id, action);
                });
                entry->setIcon(actionSymbol(symbol, action == ExtensionAction::Uninstall));
                entry->setProperty("PluginRuntimeExtensionAction", static_cast<int>(action));
            };
            offer(ExtensionAction::AddInstance, desktopText("extensions.addInstance"), ElaIconType::CirclePlus);
            offer(ExtensionAction::ShowLogs, desktopText("extensions.viewLogs"), ElaIconType::FileLines);
            menu->addSeparator();
            if (!item.current)
                offer(ExtensionAction::UseDesktop, desktopText("extensions.useDesktopOnNextLaunch"), ElaIconType::Laptop);
            offer(ExtensionAction::Enable, desktopText("configuration.enable"), ElaIconType::Play);
            offer(ExtensionAction::Disable, desktopText("configuration.disable"), ElaIconType::Pause);
            const auto package = extensionPackageAction(&item);
            if (package != ExtensionAction::Uninstall)
                offer(package, extensionPackageDescription(package, item.update),
                      package == ExtensionAction::Restart ? ElaIconType::ArrowsRotate : ElaIconType::Download);
            offer(ExtensionAction::Uninstall, extensionPackageCaption(ExtensionAction::Uninstall), ElaIconType::TrashCan);
            const auto module = item.moduleId.isEmpty() ? id : item.moduleId;
            menu->addAction(actionSymbol(ElaIconType::Copy), desktopText("extensions.copyModuleID"), this, [module] {
                QApplication::clipboard()->setText(module);
            });
        }
        menu->addSeparator();
        if (!folderFor(id).isEmpty())
            menu->addAction(actionSymbol(ElaIconType::ArrowRightFromBracket), desktopText("extensions.moveOut"), this, [this, id, live] {
                if (live()) move({id}, {});
            })->setObjectName("PluginRuntimeMoveOut");
        auto* target = menu->addMenu(actionSymbol(ElaIconType::Folder), desktopText("extensions.moveToFolder"));
        target->setAttribute(Qt::WA_TranslucentBackground);
        target->setObjectName("PluginRuntimeMoveToFolder");
        target->addAction(actionSymbol(ElaIconType::FolderPlus), desktopText("extensions.newFolder"), this, [this, id, live] {
            if (live()) nameFolder({id});
        })->setObjectName("PluginRuntimeNewFolder");
        for (const auto& name : group.keys()) {
            if (name == folderFor(id)) continue;
            target->addAction(actionSymbol(ElaIconType::Folder), menuText(name), this, [this, id, name, live] {
                if (live()) move({id}, name);
            });
        }
    }
    if (!searching_) {
        const auto& siblings = inside_.contains(tile) ? inside_ : top_;
        const int index = siblings.indexOf(tile);
        if (siblings.size() > 1 && index >= 0) {
            menu->addSeparator();
            const auto positionAction = [this, menu, source, live](const char* key, const char* name, int offset, bool allowed) {
                auto* action = menu->addAction(desktopText(key), this, [this, source, live, offset] {
                    if (live()) navigate(source, offset, true);
                });
                action->setObjectName(name);
                action->setIcon(actionSymbol(offset < 0 ? ElaIconType::ArrowLeft : ElaIconType::ArrowRight));
                action->setEnabled(allowed);
            };
            positionAction("extensions.moveEarlier", "PluginRuntimeAppEarlier", -1, index > 0);
            positionAction("extensions.moveLater", "PluginRuntimeAppLater", 1, index + 1 < siblings.size());
        }
    }
    menu->popup(position);
}
} // namespace plugin_runtime::ui::detail

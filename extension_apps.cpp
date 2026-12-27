/** @file extension_apps.cpp
 * @brief 管理应用网格、文件夹归属和本窗口内的排序，不执行安装事务。
 */
#include "app_tile_p.hpp"
#include "app_drag_p.hpp"
#include "appearance_p.hpp"
#include "workbench_dialog_p.hpp"
#include "workbench_styled_controls_p.hpp"
#include "app_menu_p.hpp"
#include "extension_actions_p.hpp"
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QGraphicsDropShadowEffect>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QToolButton>
#include <utility>

namespace plugin_runtime::ui::detail {
namespace {
constexpr int tileWidth = 124;
constexpr int folderGap = 9;
/** @brief 过滤用户输入中的不可见控制字符，菜单按纯文本展示名称。 */
bool validName(const QString& text)
{
    return !text.isEmpty() && text == text.trimmed() && text.size() <= 32 &&
        std::all_of(text.begin(), text.end(), [](QChar c) { return c.isPrint() || c.isSurrogate(); });
}

} // namespace

/** @brief 浮层底板截住被遮住的桌面按钮，成员和标题仍与桌面共用坐标系。 */
class FolderPanel final : public QWidget {
public:
    explicit FolderPanel(QWidget* parent) : QWidget(parent)
    {
        setObjectName("PluginRuntimeFolderPanel");
        setAttribute(Qt::WA_NoMousePropagation);
        auto* shadow = new QGraphicsDropShadowEffect(this);
        shadow->setColor(QColor(0, 0, 0, 68));
        shadow->setOffset(0, 4);
        shadow->setBlurRadius(18);
        setGraphicsEffect(shadow);
        connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { update(); });
        hide();
    }

    /** @brief 在边缘平移底板时，指向标记仍对准原图标的中心。 */
    void pointTo(QRect body, int center, bool above)
    {
        above_ = above;
        tip_ = center - body.x();
        setGeometry(body.adjusted(0, above ? 0 : -tail, 0, above ? tail : 0));
        show();
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const auto mode = eTheme->getThemeMode();
        const QRectF body = QRectF(rect()).adjusted(.5, above_ ? .5 : tail + .5, -.5, above_ ? -tail - .5 : -.5);
        const qreal edge = above_ ? body.bottom() : body.top();
        const qreal dy = above_ ? tail : -tail;
        QPainterPath shape, pointer;
        shape.addRoundedRect(body, 14, 14);
        pointer.moveTo(tip_ - 10, edge - dy / 4);
        pointer.lineTo(tip_, edge + dy);
        pointer.lineTo(tip_ + 10, edge - dy / 4);
        pointer.closeSubpath();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(eTheme->getThemeColor(mode, ElaThemeType::PopupBorderHover));
        painter.setBrush(eTheme->getThemeColor(mode, ElaThemeType::BasicBase));
        painter.drawPath(shape.united(pointer));
    }

private:
    static constexpr int tail = 9;
    int tip_ = 0;
    bool above_ = false;
};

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
      grid_(new QGridLayout(this)), panel_(new FolderPanel(this)),
      heading_(new QWidget(this)), caption_(new StatusBarText({}, heading_)),
      preview_(new AppDrag(this)), scroll_(new QTimer(this))
{
    setObjectName("PluginRuntimeExtensionApps");
    // 列数随视口收缩，上一帧的列宽之和不能成为滚动区的最小宽度。
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    grid_->setSizeConstraint(QLayout::SetNoConstraint);
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setSpacing(4);
    grid_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    auto* row = new QHBoxLayout(heading_);
    caption_->setObjectName("PluginRuntimeFolderCaption");
    auto font = caption_->font();
    font.setWeight(QFont::DemiBold);
    caption_->setFont(font);
    caption_->setTextFormat(Qt::PlainText);
    caption_->setMinimumWidth(0);
    caption_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    row->addWidget(caption_, 1);
    parent->installEventFilter(this);
    viewport_->viewport()->installEventFilter(this);
    auto* menu = overviewAction(heading_, "PluginRuntimeManageFolder", desktopText("workbench.manage"),
                                ElaIconType::Ellipsis);
    row->addWidget(menu);
    connect(menu, &QToolButton::clicked, this, [this, menu] {
        if (auto* folder = folders_.value(expanded_)) showActions(folder, menu->mapToGlobal(menu->rect().bottomLeft()));
    });
    auto* close = overviewAction(heading_, "PluginRuntimeCollapseFolder", desktopText("extensions.closeFolder"),
                                 ElaIconType::Xmark);
    row->addWidget(close);
    connect(close, &QToolButton::clicked, this, [this] { escape(); });
    heading_->hide();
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
    for (auto* folder : std::as_const(folders_)) {
        QStringList names{folder->id};
        for (auto* child : std::as_const(folder->members)) names << child->accessibleName();
        folder->setAccessibleDescription(names.join(QLatin1Char('\n')));
        folder->setToolTip(folder->accessibleDescription().toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")));
        folder->summarize();
    }
    // 先切换到新快照并结束失去目标的手势，再隐藏旧按钮，避免隐藏事件访问已移除的文件夹。
    expand(expanded_, previousTop != top_);
    const auto discard = [this](AppTile* tile) {
        tile->setEnabled(false);
        tile->hide();
        tile->deleteLater();
    };
    for (auto* tile : std::as_const(oldFolders)) discard(tile);
    for (auto* tile : std::as_const(oldApps)) discard(tile);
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
        if (current) {
            inside_ = folder->members;
        } else {
            for (auto* tile : std::as_const(folder->members)) tile->hide();
        }
    }
    caption_->setText(name);
    caption_->setAccessibleName(name);
    caption_->setToolTip(name.toHtmlEscaped());
    if (changed || previous != inside_) {
        finish(false);
        if (changed) arrange();
        else placeFolder();
        if (!inside_.isEmpty() && isVisible() && previous != inside_) {
            activateGrid();
            auto* viewport = viewport_->viewport();
            if (panel_->height() + 8 <= viewport->height())
                viewport_->ensureWidgetVisible(panel_, 4, 4);
            else
                viewport_->ensureWidgetVisible(inside_.front(), 6, 8);
        }
    }
}

void ExtensionApps::activateGrid()
{
    parentWidget()->layout()->activate();
    grid_->activate();
}

void ExtensionApps::arrange()
{
    finish(false);
    columns_ = std::max(1, (width() + 4) / tileWidth);
    while (auto* entry = grid_->takeAt(0)) delete entry;
    for (int i = 0; i < top_.size(); ++i) {
        grid_->addWidget(top_[i], i / columns_, i % columns_);
        top_[i]->show();
    }
    updateGeometry();
    activateGrid();
    placeFolder();
}

QRect ExtensionApps::folderBounds(int count) const
{
    const auto* folder = folders_.value(expanded_);
    if (!folder || !count) return {};
    const int span = std::min(columns_, std::max(2, count));
    const auto anchor = folder->geometry();
    const int w = span * tileWidth - grid_->horizontalSpacing();
    const int rows = (count + columns_ - 1) / columns_;
    const int h = heading_->height() + rows * (anchor.height() + grid_->verticalSpacing()) + 4;
    // 偶数列取离中心最近的整格，边框不从下层应用的图标中间穿过。
    const int first = std::clamp(anchor.x() / tileWidth - (span - 1) / 2, 0, columns_ - span);
    const int x = first * tileWidth;
    const int y = above_ ? std::max(0, anchor.top() - folderGap - h) : anchor.bottom() + 1 + folderGap;
    return {x, y, w, h};
}

QRect ExtensionApps::memberSlot(int index, int count) const
{
    const auto surface = folderBounds(count);
    const auto cell = inside_.front()->size();
    const int left = count == 1 ? (surface.width() - cell.width()) / 2 : index % columns_ * tileWidth;
    const int top = heading_->height() + grid_->verticalSpacing() +
        index / columns_ * (cell.height() + grid_->verticalSpacing());
    return {surface.topLeft() + QPoint(left, top), cell};
}

void ExtensionApps::placeFolder()
{
    if (inside_.isEmpty()) {
        panel_->hide();
        heading_->hide();
        setMinimumHeight(0);
        return;
    }
    const bool compact = columns_ == 1;
    auto* bar = heading_->layout();
    bar->setContentsMargins(compact ? 10 : 14, 8, compact ? 6 : 10, 0);
    bar->setSpacing(compact ? 2 : 6);
    heading_->resize(heading_->width(), bar->sizeHint().height());
    const auto anchor = folders_.value(expanded_)->geometry();
    const auto* viewport = viewport_->viewport();
    const int top = mapFromGlobal(viewport->mapToGlobal({})).y();
    const int required = folderBounds(inside_.size()).height() + folderGap;
    above_ = anchor.bottom() + 1 + required > top + viewport->height() &&
             anchor.top() - required >= std::max(0, top);
    updatePanel();
    panel_->raise();
    heading_->raise();
    for (int i = 0; i < inside_.size(); ++i) {
        inside_[i]->move(memberSlot(i, inside_.size()).topLeft());
        inside_[i]->raise();
    }
    if (!preview_->isHidden()) preview_->raise();
}

void ExtensionApps::updatePanel()
{
    if (inside_.isEmpty()) return;
    // 离开浮层后收回底板，原来被盖住的桌面图标也能成为落点。取消时恢复原成员。
    const bool leaving = dragged_ && inside_.contains(dragged_) && !insideDrop_;
    for (auto* member : std::as_const(inside_))
        if (member != dragged_) member->setVisible(!leaving);
    heading_->setVisible(!leaving);
    if (leaving) return panel_->hide();
    const bool entering = inside_.contains(target_) && top_.contains(dragged_) && !dragged_->folder;
    const auto bounds = folderBounds(inside_.size() + int(entering));
    panel_->pointTo(bounds, folders_.value(expanded_)->geometry().center().x(), above_);
    heading_->setGeometry(QRect(bounds.topLeft(), QSize(bounds.width(), heading_->height())));
    // 浮层只增加可滚动的末尾空间，不参与桌面各行的高度分配。
    const int bottom = std::max(grid_->sizeHint().height(), bounds.bottom() + 10);
    setMinimumHeight(dragged_ ? std::max(minimumHeight(), bottom) : bottom);
}

bool ExtensionApps::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == parentWidget() && event->type() == QEvent::MouseButtonPress &&
        static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton && isVisible())
        escape();
    if (event->type() == QEvent::Resize && watched != parentWidget() &&
        !inside_.isEmpty() && !dragged_) placeFolder();
    return QWidget::eventFilter(watched, event);
}

void ExtensionApps::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (columns_ != std::max(1, (width() + 4) / tileWidth)) {
        arrange();
        preview_->clear();
    } else if (event->oldSize().width() != width() && !inside_.isEmpty() && !dragged_) {
        placeFolder();
    }
    if (preview_->isVisible()) preview_->setGeometry(rect());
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
    if (!inside_.isEmpty() && panel_->geometry().contains(event->pos())) return;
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
    preview_->clear();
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

ExtensionApps::Insertion ExtensionApps::insertion(AppTile* from, AppTile* target, bool after, bool inside) const
{
    auto* folder = inside && target->folder ? target : folders_.value(expanded_);
    Insertion result{top_, folder ? folder->members : QList<AppTile*>{}, folder};
    result.top.removeOne(from);
    result.members.removeOne(from);
    auto& level = inside ? result.members : result.top;
    // 投到封面时追加到该文件夹，投到成员两侧时以该成员为锚点。
    const int index = inside && target == folder ? level.size() : level.indexOf(target) + int(after);
    level.insert(index, from);
    if (folder && result.members.isEmpty()) result.top.removeOne(folder);
    return result;
}

QHash<AppTile*, QPoint> ExtensionApps::positions(const Insertion& result) const
{
    QHash<AppTile*, QPoint> positions;
    for (int i = 0; i < result.members.size(); ++i)
        positions.insert(result.members[i], memberSlot(i, result.members.size()).topLeft());
    for (int i = 0; i < std::min(top_.size(), result.top.size()); ++i)
        positions.insert(result.top[i], top_[i]->pos());
    if (result.top.size() > top_.size()) {
        // 从文件夹拖出时，满行后直接在桌面的下一行预留位置。
        const auto last = top_.back()->geometry();
        auto next = last.topRight() + QPoint(1 + grid_->horizontalSpacing(), 0);
        if (top_.size() % columns_ == 0)
            next = {top_.front()->x(), last.bottom() + 1 + grid_->verticalSpacing()};
        positions.insert(result.top.back(), next);
    }
    return positions;
}

void ExtensionApps::insert(AppTile* from, AppTile* target, bool after, bool inside)
{
    if (!from || !target || from == target || searching_ || (inside && from->folder)) return;
    const auto result = insertion(from, target, after, inside);
    QStringList order;
    for (auto* tile : result.top) {
        if (tile == result.folder) {
            for (auto* member : result.members) order << member->id;
        } else if (tile->folder && !from->folder) {
            // 从已展开文件夹直接拖到另一封面时，来源只保留其余成员。
            for (auto* member : tile->members)
                if (member != from) order << member->id;
        } else order += tile->ids();
    }
    if (from->folder) saveSequence(std::move(order));
    else move({from->id}, inside ? result.folder->id : QString{}, std::move(order));
}

void ExtensionApps::navigate(AppTile* tile, int offset, bool reorder)
{
    const bool inside = inside_.contains(tile);
    const auto& siblings = inside ? inside_ : top_;
    const int index = siblings.indexOf(tile);
    const int next = index + offset;
    if (index < 0 || (reorder && searching_)) return;
    AppTile* focus = tile;
    const int towardPanel = above_ ? -columns_ : columns_;
    if (!reorder && !inside && tile->isChecked() && offset == towardPanel && !inside_.isEmpty()) {
        const int column = std::max(0, (tile->x() - heading_->x()) / tileWidth);
        const int row = above_ ? (inside_.size() - 1) / columns_ : 0;
        focus = inside_[std::min(row * columns_ + column, inside_.size() - 1)];
    } else if (!reorder && inside && offset == -towardPanel && (next < 0 || next >= siblings.size())) {
        focus = folders_.value(expanded_);
    } else if (next >= 0 && next < siblings.size()) {
        if (reorder) insert(tile, siblings[next], offset > 0, inside);
        else focus = siblings[next];
    } else if (!reorder && inside && next < 0) focus = folders_.value(expanded_);
    else if (!reorder && !inside && tile->isChecked() && !inside_.isEmpty() && offset > 0) focus = inside_.front();
    if (focus) {
        activateGrid();
        viewport_->ensureWidgetVisible(focus, 8, 8);
        focus->setFocus(Qt::ShortcutFocusReason);
    }
}

void ExtensionApps::drag(AppTile* source, const QPoint& position)
{
    if (searching_ || !source->isVisible()) return;
    if (!dragged_) {
        dragged_ = source;
        preview_->begin(source);
        scroll_->start();
    }
    pointer_ = mapToGlobal(position);
    AppTile* hit = nullptr;
    auto mark = AppTile::Drop::None;
    auto* viewport = viewport_->viewport();
    const bool within = viewport->rect().contains(viewport->mapFromGlobal(pointer_));
    const bool wasInside = insideDrop_;
    insideDrop_ = within && !panel_->isHidden() && panel_->geometry().contains(position);
    if (within && !(insideDrop_ && source->folder)) {
        const auto& choices = insideDrop_ ? inside_ : top_;
        for (auto* tile : choices) {
            auto bounds = tile->geometry().adjusted(-2, -2, 2, 2);
            if (insideDrop_ && choices.size() == 1) {
                bounds.setLeft(heading_->x());
                bounds.setWidth(heading_->width());
            }
            if (!bounds.contains(position)) continue;
            hit = tile;
            const int x = position.x() - tile->x();
            const bool center = tile->artworkRect().adjusted(-3, -5, 3, 5).contains(position - tile->pos());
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
    const bool moved = target_ != hit;
    target_ = hit;
    if (target_) target_->mark(mark);
    if (moved || wasInside != insideDrop_ || (!insideDrop_ && !panel_->isHidden() && inside_.contains(source)))
        updatePanel();
    preview_->follow(position, target_);
}

void ExtensionApps::finish(bool commit)
{
    if (!dragged_) return;
    auto* from = std::exchange(dragged_, nullptr);
    auto* to = std::exchange(target_, nullptr);
    const bool inside = std::exchange(insideDrop_, false);
    scroll_->stop();
    from->cancelGesture();
    setMinimumHeight(0);
    updatePanel();
    const auto drop = to ? to->drop : AppTile::Drop::None;
    if (to) to->mark(AppTile::Drop::None);
    if (!commit || drop == AppTile::Drop::None || from == to || !from->isVisible() || !to->isVisible())
        return preview_->settle();
    if (drop == AppTile::Drop::Join) {
        preview_->hold();
        if (to->folder) {
            expanded_ = to->id;
            insert(from, to, true, true);
        } else {
            auto* dialog = nameFolder({to->id, from->id});
            connect(dialog, &QDialog::finished, this, [this](int result) {
                activateGrid();
                preview_->settle(result == QDialog::Accepted ? folders_.value(expanded_) : nullptr);
            });
            return;
        }
    } else insert(from, to, drop == AppTile::Drop::After, inside);
    activateGrid();
    preview_->settle(drop == AppTile::Drop::Join ? to : nullptr);
}

QDialog* ExtensionApps::nameFolder(QStringList ids, QString previous, std::function<bool()> current,
                                  std::function<void()> created)
{
    if (ids.isEmpty()) return nullptr;
    const auto before = preference_->data().toJsonObject();
    auto* dialog = createWorkbenchDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName("PluginRuntimeNameFolder");
    dialog->setWindowTitle(desktopText(previous.isEmpty() ? "extensions.newFolder" : "extensions.renameFolder"));
    const auto hint = desktopText("extensions.folderName");
    auto* caption = new ElaText(hint, 14, dialog);
    caption->setObjectName("PluginRuntimeFolderNameHint");
    caption->setTextFormat(Qt::PlainText);
    auto* edit = createWorkbenchLineEdit(dialog);
    edit->setObjectName("PluginRuntimeFolderNameEdit");
    edit->setAccessibleName(hint);
    auto* save = new ActionButton(desktopText("configuration.save"), dialog);
    save->setObjectName("PluginRuntimeSaveFolder");
    primaryButton(save);
    auto* cancel = new ActionButton(desktopText("extensions.cancel"), dialog);
    cancel->setObjectName("PluginRuntimeCancelFolder");
    QString proposal = previous;
    if (proposal.isEmpty()) {
        const auto base = desktopText("extensions.folder");
        proposal = base;
        for (int index = 2; before.contains(proposal); ++index)
            proposal = base + QLatin1Char(' ') + QString::number(index);
    }
    edit->setText(proposal);
    const auto valid = [before, previous](const QString& text) {
        const auto name = text.trimmed();
        return validName(name) && (name == previous || !before.contains(name));
    };
    const auto validate = [edit, caption, save, valid, hint] {
        const bool ok = valid(edit->text());
        save->setEnabled(ok);
        caption->setText(ok ? hint : desktopText("extensions.invalidFolderName"));
        edit->setAccessibleDescription(caption->text());
    };
    connect(edit, &QLineEdit::textChanged, dialog, validate);
    validate();
    prepareWorkbenchInput(*dialog, caption, edit, save, cancel, 372);
    connect(dialog, &QDialog::accepted, this,
            [this, edit, before, ids, previous, current, created, valid] {
        const auto value = edit->text();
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
    edit->selectAll();
    return dialog;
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
    auto* menu = new AppMenu(this, "PluginRuntimeAppActions", tile->accessibleName());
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
            menu->command(ElaIconType::Download, desktopText("extensions.reviewFolderUpdates"), this, [this, ids, live] {
                if (review && live()) review(ids);
            })->setObjectName("PluginRuntimeReviewFolderUpdates");
        }
        if (manage) {
            menu->command(ElaIconType::LayerGroup, desktopText("extensions.manageSuite"), this, [this, ids, live] {
                if (manage && live()) manage(ids, preference_);
            })->setObjectName("PluginRuntimeManageSuite");
        }
        menu->command(ElaIconType::Pen, desktopText("extensions.renameFolder"), this, [this, ids, id, live] {
            if (live()) nameFolder(ids, id);
        })->setObjectName("PluginRuntimeRenameFolder");
        menu->command(ElaIconType::FolderMinus, desktopText("extensions.dissolveFolder"), this, [this, ids, live] {
            if (live()) move(ids, {});
        })->setObjectName("PluginRuntimeDissolveFolder");
        menu->addSeparator();
        for (auto* member : std::as_const(tile->members)) {
            const auto& entry = member->item;
            const bool update = !entry.pending && extensionOffers(&entry, ExtensionAction::Update);
            const auto status = update ? extensionPackageDescription(ExtensionAction::Update, entry.update) : entry.state;
            const auto text = status.isEmpty() ? entry.name : entry.name + QStringLiteral(" · ") + status;
            const auto icon = QIcon(extensionArtwork("extension:" + entry.id, entry.icon, 22, devicePixelRatioF()));
            auto* action = menu->addAction(icon, menu->caption(text), this, [this, key = entry.id, update, live] {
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
            menu->command(ElaIconType::CircleInfo, desktopText("extensions.details"), tile, &QAbstractButton::click)
                ->setObjectName("PluginRuntimeAppDetails");
        if (tile->independent) {
            menu->addAction(tile->configure);
            menu->addAction(tile->power);
        } else {
            for (const auto& instance : std::as_const(tile->instances)) {
                const auto key = instance.id;
                const auto label = instance.title + QStringLiteral(" · ") + key + QStringLiteral(" · ") + instance.subtitle;
                auto* action = menu->addAction(tile->indicator(instance), menu->caption(label), this, [this, id, key, source] {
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
                auto* entry = menu->command(symbol, title, this, [this, id, action, source] {
                    if (!source || !source->isVisible() || !source->isEnabled() || !available(source->item, action)) return;
                    const auto invoke = request;
                    invoke(id, action);
                });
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
            menu->command(ElaIconType::Copy, desktopText("extensions.copyModuleID"), this, [module] {
                QApplication::clipboard()->setText(module);
            });
        }
        menu->addSeparator();
        if (!folderFor(id).isEmpty())
            menu->command(ElaIconType::ArrowRightFromBracket, desktopText("extensions.moveOut"), this, [this, id, live] {
                if (live()) move({id}, {});
            })->setObjectName("PluginRuntimeMoveOut");
        auto* target = new AppMenu(menu, "PluginRuntimeMoveToFolder");
        target->setTitle(desktopText("extensions.moveToFolder"));
        target->menuAction()->setProperty("ElaIconType", QChar(ElaIconType::Folder));
        menu->addMenu(target);
        target->command(ElaIconType::FolderPlus, desktopText("extensions.newFolder"), this, [this, id, live] {
            if (live()) nameFolder({id});
        })->setObjectName("PluginRuntimeNewFolder");
        for (const auto& name : group.keys()) {
            if (name == folderFor(id)) continue;
            target->command(ElaIconType::Folder, target->caption(name), this, [this, id, name, live] {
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
                const auto symbol = offset < 0 ? ElaIconType::ArrowLeft : ElaIconType::ArrowRight;
                auto* action = menu->command(symbol, desktopText(key), this, [this, source, live, offset] {
                    if (live()) navigate(source, offset, true);
                });
                action->setObjectName(name);
                action->setEnabled(allowed);
            };
            positionAction("extensions.moveEarlier", "PluginRuntimeAppEarlier", -1, index > 0);
            positionAction("extensions.moveLater", "PluginRuntimeAppLater", 1, index + 1 < siblings.size());
        }
    }
    menu->popup(position);
}
} // namespace plugin_runtime::ui::detail

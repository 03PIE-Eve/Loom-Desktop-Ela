/** @file app_drag.cpp
 * @brief 用网格的原始槽位计算拖放预览，动画不写入布局或更改应用成员。
 */
#include "app_drag_p.hpp"
#include <ElaTheme.h>
#include <QPainter>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace plugin_runtime::ui::detail {
QRect AppDrag::iconAt(const AppTile& tile)
{
    return tile.artworkRect().translated(tile.pos());
}

AppDrag::AppDrag(ExtensionApps* owner) : QWidget(owner), owner_(owner)
{
    setObjectName("PluginRuntimeAppDragPreview");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
    motion_.setStartValue(0.);
    motion_.setEndValue(1.);
    motion_.setEasingCurve(QEasingCurve::OutCubic);
    connect(&motion_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        if (reduced()) {
            motion_.stop();
            if (settling_) clear();
            else advance(1.);
        } else advance(value.toReal());
    });
    connect(&motion_, &QVariantAnimation::finished, this, [this] {
        if (settling_) clear();
    });
    dwell_.setSingleShot(true);
    dwell_.setInterval(150);
    connect(&dwell_, &QTimer::timeout, this, &AppDrag::combine);
}

bool AppDrag::reduced() const
{
    return window()->property("PluginRuntimeReducedMotion").toBool();
}

void AppDrag::begin(AppTile* source)
{
    clear();
    source_ = source;
    progress_ = -1;
    setGeometry(parentWidget()->rect());
    for (auto* tile : owner_->top_ + owner_->inside_) shifts_.append({tile, tile->pos()});
    source->inMotion_ = true;
    source->update();
    startIcon_ = iconAt(*source);
    raise();
    show();
}

void AppDrag::follow(QPoint pointer, AppTile* hit)
{
    const auto drop = hit ? hit->drop : AppTile::Drop::None;
    const bool changed = hit_ != hit || drop_ != drop;
    pointer_ = pointer;
    if (!changed && progress_ >= 0) {
        update();
        return;
    }
    dwell_.stop();
    hit_ = hit;
    drop_ = drop;
    gap_ = {};
    if (drop == AppTile::Drop::Join && !reduced()) {
        dwell_.start();
        // 快速穿过图标中心时让已启动的让位动画继续，避免相邻图标逐个弹回。
        if (progress_ >= 0 && !targetIcon_.isValid()) return update();
    }
    if (progress_ >= 0) startIcon_ = floatingRect();
    QHash<AppTile*, QPoint> destinations;
    if (drop == AppTile::Drop::Before || drop == AppTile::Drop::After) {
        const auto result = owner_->insertion(source_, hit, drop == AppTile::Drop::After, owner_->insideDrop_);
        destinations = owner_->positions(result);
        gap_ = source_->artworkRect().translated(destinations.value(source_));
    }
    int bottom = 0;
    for (auto& shift : shifts_) {
        if (!shift.tile) continue;
        shift.destination = destinations.value(shift.tile, shift.tile->pos());
        shift.finalMerge = 0;
        shift.finalOpacity = destinations.isEmpty() || destinations.contains(shift.tile) ? 1. : 0.;
        bottom = std::max(bottom, qRound(shift.destination.y()) + shift.tile->height());
    }
    // 末行已经排满时先给新槽位留出画布，拖动期间保持滚动范围稳定。
    if (bottom > owner_->height()) owner_->setMinimumHeight(bottom);
    targetIcon_ = {};
    if (drop == AppTile::Drop::Join && reduced()) return combine();
    animate(185);
}

void AppDrag::combine()
{
    if (!source_ || !hit_ || drop_ != AppTile::Drop::Join || settling_) return;
    startIcon_ = floatingRect();
    const auto icon = iconAt(*hit_);
    const int cell = hit_->folder ? std::min(3, hit_->members.size()) : 1;
    targetIcon_ = AppTile::folderCell(icon, cell);
    for (auto& shift : shifts_) {
        if (!shift.tile) continue;
        shift.destination = shift.tile->pos();
        shift.finalMerge = shift.tile == hit_ ? 1. : 0.;
        shift.finalOpacity = 1;
    }
    animate(170);
}

void AppDrag::hold()
{
    if (dwell_.isActive()) {
        dwell_.stop();
        combine();
    }
}

void AppDrag::settle(AppTile* group)
{
    dwell_.stop();
    if (!source_ || !source_->isVisible() || reduced()) return clear();
    startIcon_ = floatingRect();
    settling_ = true;
    setGeometry(parentWidget()->rect());
    targetIcon_ = iconAt(*source_);
    gap_ = {};
    joined_ = group && group->members.contains(source_) && (group == hit_ || group->members.contains(hit_));
    if (joined_) {
        const int cell = std::min(3, group->members.indexOf(source_));
        targetIcon_ = AppTile::folderCell(iconAt(*group), cell);
        // 收起的文件夹原先只有封面参与排布，新增的成员从展开区域内部出现。
        QSet<AppTile*> hidden(group->members.begin(), group->members.end());
        QPointF origin = group->pos();
        for (const auto& shift : shifts_) {
            hidden.remove(shift.tile);
            if (shift.tile == hit_) origin = shift.position;
        }
        if (group != hit_) shifts_.append({group, origin});
        for (auto* member : hidden) {
            shifts_.append({member, member->pos()});
            shifts_.last().reveal = true;
        }
    }
    for (auto& shift : shifts_) {
        if (!shift.tile) continue;
        shift.destination = shift.tile->pos();
        shift.finalMerge = 0;
        shift.finalOpacity = 1;
        // 展开时避免上下两行的标题穿过文件夹栏。水平邻位仍沿原来的轨迹让位。
        if (joined_ && (shift.tile == source_ || (shift.tile == hit_ && !hit_->folder) ||
                        (shift.tile != group && std::abs(shift.destination.y() - shift.position.y()) >= shift.tile->height()))) {
            shift.reveal = true;
            shift.merge = 0;
        }
    }
    animate(joined_ ? 260 : 210);
}

void AppDrag::animate(int duration)
{
    motion_.stop();
    for (auto& shift : shifts_) {
        if (!shift.tile) continue;
        shift.start = shift.position;
        shift.initialMerge = shift.merge;
        shift.initialOpacity = shift.opacity;
        // 上一次让位已经停稳时，起点和终点会相同，但原按钮可能仍在另一格。
        const QPointF actual = shift.tile->pos();
        const bool preview = shift.reveal || shift.tile == source_ ||
            shift.start != actual || shift.destination != actual ||
            shift.initialMerge > 0 || shift.finalMerge > 0 || shift.initialOpacity < 1 || shift.finalOpacity < 1;
        if (shift.tile->inMotion_ != preview) {
            shift.tile->inMotion_ = preview;
            shift.tile->update();
        }
    }
    if (reduced()) return advance(1.);
    motion_.setDuration(duration);
    advance(0.);
    motion_.start();
}

void AppDrag::advance(qreal progress)
{
    progress_ = progress;
    for (auto& shift : shifts_) {
        if (!shift.tile || !shift.tile->inMotion_) continue;
        if (shift.reveal) {
            shift.opacity = std::clamp((progress - .36) / .64, 0., 1.);
            shift.position = shift.destination - QPointF(0, 14 * (1 - shift.opacity));
            continue;
        }
        shift.merge = shift.initialMerge + (shift.finalMerge - shift.initialMerge) * progress;
        const auto delta = shift.destination - shift.start;
        shift.opacity = shift.initialOpacity + (shift.finalOpacity - shift.initialOpacity) * progress;
        if (std::abs(delta.x()) > shift.tile->width() * 1.4 && delta.y() != 0) {
            // 换行不横穿整片网格，在各自行末和行首衔接。
            const auto edge = QPointF(std::copysign(shift.tile->width() * .8, delta.x()), 0);
            shift.position = progress < .5 ? shift.start - edge * progress
                                             : shift.destination + edge * (1 - progress);
            shift.opacity *= std::abs(1 - progress * 2);
        } else shift.position = shift.start + delta * progress;
    }
    update();
}

QRectF AppDrag::floatingRect() const
{
    if (targetIcon_.isValid()) {
        return QRectF(startIcon_.topLeft() + (targetIcon_.topLeft() - startIcon_.topLeft()) * progress_,
                      startIcon_.size() + (targetIcon_.size() - startIcon_.size()) * progress_);
    }
    // 跟手优先，动画只调节抬起的高度和尺寸，不对鼠标坐标做延迟插值。
    constexpr qreal liftSize = 7;
    const auto normal = source_->artworkRect().width();
    const auto side = startIcon_.width() + (normal + liftSize - startIcon_.width()) * std::max(0., progress_);
    QRectF icon(0, 0, side, side);
    const auto lift = std::clamp((side - normal) / liftSize, 0., 1.);
    icon.moveCenter(pointer_ - QPointF(0, 8 + 8 * lift));
    // 命中仍按未修正的指针计算，首行、末行和自动滚动期间都让整个图标留在视口内。
    const auto visible = QRectF(visibleRegion().boundingRect()).adjusted(6, 5, -6, -9);
    if (visible.width() >= side)
        icon.moveLeft(std::clamp(icon.x(), visible.left(), visible.right() - side));
    if (visible.height() >= side)
        icon.moveTop(std::clamp(icon.y(), visible.top(), visible.bottom() - side));
    return icon;
}

void AppDrag::paintEvent(QPaintEvent*)
{
    if (!source_) return;
    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const auto accent = eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::PrimaryNormal);
    if (gap_.isValid()) {
        auto tint = accent;
        tint.setAlpha(30);
        painter.setPen(QPen(accent, 1.5, Qt::DashLine));
        painter.setBrush(tint);
        painter.drawRoundedRect(gap_.adjusted(-2, -2, 2, 2), 14, 14);
    }
    for (const auto& shift : shifts_) {
        auto* tile = shift.tile.data();
        if (!tile || !tile->inMotion_ || (tile == source_ && !joined_) || !tile->isVisible()) continue;
        painter.save();
        // 拖动层始终在最上方，桌面让位时也要遵守浮层的遮挡关系。
        if (!owner_->heading_->isHidden() && owner_->top_.contains(tile)) {
            const int count = owner_->inside_.size() + int(owner_->insideDrop_ && owner_->top_.contains(source_));
            painter.setClipRegion(QRegion(rect()).subtracted(owner_->folderBounds(count)));
        }
        painter.translate(shift.position);
        painter.setOpacity(shift.opacity);
        tile->drawTile(painter, shift.merge, shift.reveal ? shift.opacity : 1.);
        painter.restore();
    }
    // 停留预览已经落入缩略图时只需展开成员，快速释放才需要继续缩入。
    if (joined_ && startIcon_.width() <= targetIcon_.width()) return;
    const auto flying = floatingRect();
    const auto art = source_->artworkRect();
    painter.translate(flying.center());
    painter.scale(flying.width() / art.width(), flying.height() / art.height());
    painter.translate(-QRectF(art).center());
    painter.setPen(Qt::NoPen);
    painter.setOpacity(settling_ ? 1 - progress_ : 1);
    for (int i = 5; i > 0; --i) {
        painter.setBrush(QColor(0, 0, 0, 13));
        painter.drawRoundedRect(art.adjusted(-i, 3 - i, i, i + 3), 13 + i, 13 + i);
    }
    painter.setOpacity(joined_ ? 1 - progress_ : 1);
    if (settling_ && !joined_) source_->drawTile(painter, 0, std::max(0., 4 * progress_ - 3));
    else source_->drawArtwork(painter, art);
}

void AppDrag::clear()
{
    dwell_.stop();
    motion_.stop();
    for (const auto& shift : shifts_) {
        if (!shift.tile || !shift.tile->inMotion_) continue;
        shift.tile->inMotion_ = false;
        shift.tile->update();
    }
    shifts_.clear();
    source_.clear();
    hit_.clear();
    drop_ = AppTile::Drop::None;
    gap_ = {};
    targetIcon_ = {};
    settling_ = joined_ = false;
    hide();
}
} // namespace plugin_runtime::ui::detail

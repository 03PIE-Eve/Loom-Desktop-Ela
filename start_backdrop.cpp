/** @file start_backdrop.cpp
 * @brief 从会话属性驱动绳结运动，在普通窗口中合成后台完成的图像。
 */
#include "start_gl_p.hpp"
#include "knot_motion_p.hpp"
#include "start_backdrop_p.hpp"
#include "desktop_text.hpp"
#include <QApplication>
#include <QDynamicPropertyChangeEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPlatformSurfaceEvent>
#include <QSignalBlocker>
#include <algorithm>

namespace plugin_runtime::ui::detail {
namespace {
constexpr char activityProperty[] = "PluginRuntimeStartPageActivity";
constexpr char readingProperty[] = "PluginRuntimeStartPageReadingBottom";
constexpr char areaProperty[] = "PluginRuntimeStartPageReadingArea";
constexpr char glassProperty[] = "PluginRuntimeStartPageGlass";
constexpr char bubblesProperty[] = "PluginRuntimeStartPageBubbles";
constexpr char strengthProperty[] = "PluginRuntimeStartPageStrength";
constexpr char solidProperty[] = "PluginRuntimeReducedTransparency";
// 原型画布覆盖 40 像素的页签栏，实际页签由工作台绘制，合成时裁去这一段。
constexpr int tabHeight = 40;
}

StartBackdrop::StartBackdrop(QWidget* parent) : QWidget(parent)
{
    setObjectName("PluginRuntimeHomeBanner");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    motion_.chatMix = 0;
    QEasingCurve curve(QEasingCurve::BezierSpline);
    curve.addCubicBezierSegment({.25, .72}, {.25, 1}, {1, 1});
    fold_.setEasingCurve(curve);
    connect(&fold_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        folded_ = value.toDouble();
        update();
    });
    frame_.setTimerType(Qt::PreciseTimer);
    frame_.setInterval(16);
    connect(&frame_, &QTimer::timeout, this, [this] {
        if (rendering_) pendingTick_ = true;
        else requestFrame();
    });
}

StartBackdrop::~StartBackdrop()
{
    frame_.stop();
    if (surface_) surface_->removeEventFilter(this);
    worker_.quit();
    worker_.wait();
}

void StartBackdrop::place(int divider, bool browsing)
{
    if (divider_ == divider && browsing_ == browsing) return;
    divider_ = divider;
    if (browsing_ != browsing) {
        browsing_ = browsing;
        processingNs_ = 0;
        fold_.stop();
        const double target = browsing ? 1. : 0.;
        if (!isVisible() || !view_ || window()->property("PluginRuntimeReducedMotion").toBool()) {
            folded_ = target;
            motion_.chatMix = 1. - target;
        } else {
            const QSignalBlocker block(fold_);
            fold_.setDuration(std::max(1, qRound(720 * std::abs(target - folded_))));
            fold_.setStartValue(folded_);
            fold_.setEndValue(target);
            fold_.setCurrentTime(0);
            fold_.start();
        }
        readGlass();
        syncMotion();
    }
    update();
}

void StartBackdrop::watch(QWidget* view)
{
    processingNs_ = 0;
    if (view_) view_->removeEventFilter(this);
    view_ = view;
    if (view_) view_->installEventFilter(this);
    else if (browsing_) {
        fold_.stop();
        folded_ = 1.;
        motion_.chatMix = 0.;
        update();
    }
    readGlass();
    readViewHints();
}

void StartBackdrop::readGlass()
{
    const auto region = [this](const char* key) {
        return !view_ || browsing_ ? QRegion{} : view_->property(key).value<QRegion>().intersected(rect());
    };
    GlassAreas next{region(glassProperty), region(bubblesProperty)};
    if (next.panels == glass_.panels && next.messages == glass_.messages) return;
    const bool missing = (!next.panels.isEmpty() && front_.panels.isNull()) ||
                         (!next.messages.isEmpty() && front_.messages.isNull());
    update(glass_.panels | glass_.messages | next.panels | next.messages);
    glass_ = std::move(next);
    // 移动遮罩无需重新计算流场。静帧首次出现玻璃时才补算模糊层。
    if (missing && !frame_.isActive() && isVisible()) requestFrame();
}

void StartBackdrop::readViewHints()
{
    const auto area = view_ ? view_->property(areaProperty) : QVariant{};
    const auto available = area.type() == QVariant::Rect ? area.toRect() : QRect{};
    if (available != readingArea_) {
        readingArea_ = available;
        update();
    }
    const auto hint = view_ ? view_->property(activityProperty) : QVariant{};
    const auto value = hint.type() == QVariant::String ? hint.toString() : QString{};
    const auto next = value == QStringLiteral("work") ? StartActivity::Work :
                value == QStringLiteral("approval") ? StartActivity::Approval : StartActivity::Idle;
    const auto bottom = view_ ? view_->property(readingProperty) : QVariant{};
    const int readingBottom = bottom.type() == QVariant::Int ? bottom.toInt() : 0;
    const auto strength = view_ ? view_->property(strengthProperty).toString() : QString{};
    const double dispersion = strength == QStringLiteral("light") ? .25 :
                              strength == QStringLiteral("strong") ? .92 : .50;
    if (next == activity_ && readingBottom == readingBottom_ && dispersion == dispersion_) return;
    dispersion_ = dispersion;
    if (next != activity_) {
        processingNs_ = 0;
        update();
    }
    activity_ = next;
    readingBottom_ = readingBottom;
    // 阅读区随输入框连续变化。动态帧在下一拍采样，避免丢弃所有在途帧。
    if (!frame_.isActive()) syncMotion();
}

void StartBackdrop::showEvent(QShowEvent*)
{
    if (host_ != window()) {
        if (host_) host_->removeEventFilter(this);
        host_ = window();
        host_->installEventFilter(this);
    }
    syncMotion();
}

void StartBackdrop::hideEvent(QHideEvent*)
{
    frame_.stop();
    fold_.stop();
    folded_ = browsing_ ? 1. : 0.;
}

void StartBackdrop::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange) syncMotion();
}

void StartBackdrop::resizeEvent(QResizeEvent*) { readGlass(); syncMotion(); }

bool StartBackdrop::eventFilter(QObject* watched, QEvent* event)
{
    // Qt 可能在移除显示器时重建离屏表面。先让已提交的帧结束，再交还原生窗口。
    if (watched == surface_.get() && event->type() == QEvent::PlatformSurface
        && static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
        QMetaObject::invokeMethod(renderer_, &StartRenderer::release, Qt::BlockingQueuedConnection);
        syncMotion();
    }
    if (event->type() == QEvent::DynamicPropertyChange) {
        const auto name = static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName();
        if (watched == host_ && name == "PluginRuntimeReducedMotion") syncMotion();
        if (watched == host_ && name == "PluginRuntimeWallpaperVisible") update();
        if (watched == host_ && name == solidProperty) {
            syncMotion();
            update();
        }
        if (watched == view_ && (name == activityProperty || name == readingProperty ||
                                  name == strengthProperty || name == areaProperty))
            readViewHints();
        if (watched == view_ && (name == glassProperty || name == bubblesProperty)) readGlass();
    }
    if (watched == host_ && (event->type() == QEvent::WindowStateChange
                             || event->type() == QEvent::ScreenChangeInternal)) syncMotion();
    if (watched == view_ && event->type() == QEvent::Destroy) watch(nullptr);
    return false;
}

void StartBackdrop::syncMotion()
{
    if (!isVisible() || !host_ || host_->isMinimized()) {
        frame_.stop();
        return;
    }
    if (host_->property("PluginRuntimeReducedMotion").toBool()) {
        frame_.stop();
        fold_.stop();
        folded_ = browsing_ ? 1. : 0.;
        motion_.settle(activity_, browsing_, dispersion_);
    } else if (!frame_.isActive()) {
        clock_.start();
        frame_.start();
    }
    requestFrame();
}

QRectF StartBackdrop::artArea() const
{
    const bool narrow = width() <= 580;
    const double scale = 1 - folded_ * (narrow ? .37 : .35);
    const double fullY = .5 * (height() - tabHeight);
    const double foldedY = .5 * std::min(narrow ? 111 : 148, height() / 3) - 8.;
    QRectF area(0, 0, width() * scale, (height() + tabHeight) * scale);
    double x = width() * (.5 + (narrow ? .17 * folded_ : 0));
    // 常规窗口维持全页中心。仅在侧栏会遮挡绳结时让出空间，展开后平滑回到全幅。
    const auto visible = rect().intersected(readingArea_);
    if (!visible.isEmpty() && folded_ < 1. && motion_.openness < 1.) {
        const double radius = std::min({width() * .24 + 6., 192., visible.width() * .5});
        const auto fit = std::clamp(width() * .5, visible.x() + radius, visible.x() + visible.width() - radius);
        const double weight = (1. - motion_.openness) * (1. - folded_);
        x += (fit - width() * .5) * weight * weight;
    }
    area.moveCenter({x, fullY + (foldedY - fullY) * folded_});
    return area;
}

void StartBackdrop::requestFrame()
{
    if (rendering_) {
        refresh_ = true;
        return;
    }
    const QSize size(width(), height() + tabHeight);
    if (size.isEmpty()) return;
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const bool transparent = !window()->property(solidProperty).toBool();
    const bool panels = transparent && (browsing_ || !glass_.panels.isEmpty());
    const bool messages = transparent && !glass_.messages.isEmpty();
    // StartLayout 以画布上边缘为原点。阅读区的上、下边缘都要加回页签高度。
    const int bottom = readingBottom_ > 0 && readingBottom_ < height() ? readingBottom_ + 2 * tabHeight : 0;
    // 忙帧仅排一个请求。按实际提交时间采样，避免复用过时的定时器相位。
    if (frame_.isActive()) {
        const auto elapsed = std::min<qint64>(clock_.nsecsElapsed(), 90000000);
        clock_.restart();
        motion_.advance(double(elapsed) * 1e-9, activity_, browsing_, dispersion_);
        if (!browsing_ && activity_ == StartActivity::Work) processingNs_ += elapsed;
    }
    if (!renderer_) {
        worker_.start();
        if (!worker_.isRunning()) {
            frame_.stop();
            motion_.settle(activity_, browsing_, dispersion_);
            StartLiquid{}.render(front_.clear, motion_, size, devicePixelRatioF(), dark, bottom);
            front_.frost(size, panels, messages);
            update();
            return;
        }
        surface_ = StartRenderer::createSurface();
        renderer_ = new StartRenderer(surface_.get());
        renderer_->moveToThread(&worker_);
        connect(&worker_, &QThread::finished, renderer_, &QObject::deleteLater);
        if (surface_) surface_->installEventFilter(this);
    }
    rendering_ = true;
    pendingTick_ = false;
    // 工作者只读值快照并写背面图像。界面线程交换两块缓冲，尺寸或主题过期时丢弃旧帧。
    QMetaObject::invokeMethod(renderer_, [this, size, dark, bottom, panels, messages, ratio = devicePixelRatioF(), motion = motion_] {
        const bool gpu = renderer_->render(back_.clear, motion, size, ratio, dark, bottom);
        back_.frost(size, panels, messages);
        QMetaObject::invokeMethod(this, [this, gpu] {
            rendering_ = false;
            if (front_.clear.isNull() || usingGl_ != gpu) {
                usingGl_ = gpu;
                setProperty("PluginRuntimeStartRenderer", gpu ? QStringLiteral("OpenGL") : QStringLiteral("CPU"));
            }
            if (refresh_) {
                refresh_ = false;
                syncMotion();
                return;
            }
            std::swap(front_, back_);
            if (browsing_ && folded_ == 1.) update(artArea().toAlignedRect());
            else update();
            // 慢帧完成时立即取最新相位，不累积请求，也不再空等一整个定时周期。
            if (pendingTick_ && frame_.isActive()) requestFrame();
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void StartBackdrop::paintSurface(QPainter& painter) const
{
    const auto area = artArea();
    auto panels = front_.panels.isNull() ? QRegion{} : glass_.panels;
    if (browsing_ && !front_.panels.isNull()) panels |= QRect(0, divider_, width(), height() - divider_);
    const auto messages = front_.messages.isNull() ? QRegion{} : glass_.messages - panels;
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    if (palette().color(QPalette::Window).lightness() >= 128)
        painter.setCompositionMode(QPainter::CompositionMode_Multiply);
    const auto draw = [&](const QImage& image, const QRegion& region) {
        if (region.isEmpty()) return;
        painter.setClipRegion(region);
        painter.drawImage(area, image);
    };
    draw(front_.clear, QRegion(rect()) - panels - messages);
    draw(front_.panels, panels);
    draw(front_.messages, messages);
    painter.restore();
}

void StartBackdrop::paintEvent(QPaintEvent* event)
{
    QPainter painter(this);
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const bool solid = window()->property(solidProperty).toBool();
    const bool wallpaper = !solid && window()->property("PluginRuntimeWallpaperVisible").toBool();
    if (!wallpaper) painter.fillRect(event->rect(), dark ? QColor(27, 28, 31) : QColor(245, 247, 250));
    if (!front_.clear.isNull() && artArea().intersects(event->rect())) paintSurface(painter);
    auto ink = palette().color(QPalette::WindowText);
    if (!wallpaper && (browsing_ || divider_ < height() - 24)) {
        const auto panel = solid ? (dark ? QColor(37, 37, 37) : QColor(Qt::white))
                                 : (dark ? QColor(22, 22, 22, 102) : QColor(255, 255, 255, 122));
        painter.fillRect(0, divider_, width(), height() - divider_, panel);
    }
    auto border = ink;
    border.setAlpha(42);
    painter.setPen(border);
    painter.drawLine(0, divider_, width(), divider_);
    // 仅在声明底栏的会话中显示。右端留给处理标记，不覆盖左侧用量或中央手柄。
    if (!browsing_ && activity_ == StartActivity::Work && view_ && width() >= 160 &&
        view_->property("PluginRuntimeStartPageFooter").toInt() == 24) {
        const auto mark = window()->property("PluginRuntimeReducedMotion").toBool()
            ? KnotFrame::installation(1.) : KnotFrame::growth(processingNs_ / 1000000);
        mark.paint(painter, QRectF(width() - 48, height() - 21, 36, 18), dark);
    }
    if (folded_ <= .4) return;
    const bool narrow = width() <= 580;
    painter.setOpacity(std::clamp((folded_ - .4) / .6, 0., 1.));
    const auto title = desktopText("home.tagline");
    const auto draw = [&](const QString& text, int y, int size, int weight, int alpha) {
        auto font = this->font();
        font.setPixelSize(size);
        font.setWeight(weight);
        painter.setFont(font);
        ink.setAlpha(alpha);
        painter.setPen(ink);
        const int span = std::min(256, qRound(width() * (narrow ? .41 : .31)));
        const QRect bounds(narrow ? 14 : 22, y, span, size + 9);
        painter.drawText(bounds, Qt::AlignLeft | Qt::AlignVCenter,
                         painter.fontMetrics().elidedText(text, Qt::ElideRight, bounds.width()));
    };
    const int y = std::max(0, (divider_ - 107) / 2);
    if (!narrow && divider_ >= 85) draw(QApplication::applicationDisplayName(), y, 14, QFont::DemiBold, 185);
    draw(title, y + (divider_ >= 85 && !narrow ? 23 : 6), narrow ? 20 : 26, QFont::Bold, 255);
    if (divider_ >= 105 && title != QStringLiteral("Build like water"))
        draw(QStringLiteral("Build like water"), y + (narrow ? 34 : 57), 12, QFont::Medium, 170);
    if (divider_ >= 100)
        draw(desktopText("home.description"), y + (narrow ? 56 : 83), 13, QFont::Normal, 185);
}
}

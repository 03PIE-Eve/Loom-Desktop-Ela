#include "start_backdrop_p.hpp"
#include "desktop_text.hpp"
#include <QApplication>
#include <QDynamicPropertyChangeEvent>
#include <QPainter>
#include <QPaintEvent>
#include <algorithm>

namespace plugin_runtime::ui::detail {
namespace {
constexpr char activityProperty[] = "PluginRuntimeStartPageActivity";
constexpr char readingProperty[] = "PluginRuntimeStartPageReadingBottom";
}

StartBackdrop::StartBackdrop(QWidget* parent) : QWidget(parent)
{
    setObjectName("PluginRuntimeHomeBanner");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    worker_.setMaxThreadCount(1);
    frame_.setInterval(40);
    connect(&frame_, &QTimer::timeout, this, [this] {
        const double dt = double(std::min<qint64>(clock_.restart(), 90)) / 1000.;
        motion_.advance(dt, activity_, browsing_);
        if (!rendering_) requestFrame();
    });
}

StartBackdrop::~StartBackdrop()
{
    frame_.stop();
    // 先收回唯一的后台任务，避免卸载桌面模块后仍有渲染代码执行。
    worker_.waitForDone();
}

void StartBackdrop::place(int divider, bool browsing)
{
    if (divider_ == divider && browsing_ == browsing) return;
    divider_ = divider;
    browsing_ = browsing;
    front_ = {};
    syncMotion();
    update();
}

void StartBackdrop::watch(QWidget* view)
{
    if (view_) view_->removeEventFilter(this);
    view_ = view;
    if (view_) view_->installEventFilter(this);
    readViewHints();
}

void StartBackdrop::readViewHints()
{
    const auto hint = view_ ? view_->property(activityProperty) : QVariant{};
    const auto value = hint.type() == QVariant::String ? hint.toString() : QString{};
    const auto next = value == QStringLiteral("work") ? StartActivity::Work :
                value == QStringLiteral("approval") ? StartActivity::Approval : StartActivity::Idle;
    const auto bottom = view_ ? view_->property(readingProperty) : QVariant{};
    const int readingBottom = bottom.type() == QVariant::Int ? bottom.toInt() : 0;
    if (next == activity_ && readingBottom == readingBottom_) return;
    activity_ = next;
    readingBottom_ = readingBottom;
    syncMotion();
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

void StartBackdrop::hideEvent(QHideEvent*) { frame_.stop(); }

void StartBackdrop::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange) syncMotion();
}

void StartBackdrop::resizeEvent(QResizeEvent*) { syncMotion(); }

bool StartBackdrop::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::DynamicPropertyChange) {
        const auto name = static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName();
        if (watched == host_ && name == "PluginRuntimeReducedMotion") syncMotion();
        if (watched == view_ && (name == activityProperty || name == readingProperty)) readViewHints();
    }
    if (watched == host_ && event->type() == QEvent::WindowStateChange) syncMotion();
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
        motion_.settle(activity_, browsing_);
    } else if (!frame_.isActive()) {
        clock_.start();
        frame_.start();
    }
    requestFrame();
}

QRect StartBackdrop::artArea() const
{
    if (!browsing_) return {0, 0, width(), divider_};
    const int span = std::min({width() / 2, divider_ * 3, 480});
    const int center = std::max(width() / 2, width() - span / 2 - std::max(0, (width() - 820) / 2));
    return {center - span / 2, 0, span, divider_};
}

void StartBackdrop::requestFrame()
{
    if (rendering_) {
        refresh_ = true;
        return;
    }
    const auto size = artArea().size();
    if (size.isEmpty()) return;
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    rendering_ = true;
    // 工作者只读值快照并写背面图像。界面线程交换两块缓冲，尺寸或主题过期时丢弃旧帧。
    const int readingBottom = browsing_ ? 0 : readingBottom_;
    worker_.start([this, size, dark, readingBottom, ratio = devicePixelRatioF(), motion = motion_] {
        liquid_.render(back_, motion, size, ratio, dark, readingBottom);
        QMetaObject::invokeMethod(this, [this, opacity = motion.opacity] {
            rendering_ = false;
            if (refresh_) {
                refresh_ = false;
                syncMotion();
            } else {
                front_.swap(back_);
                frontOpacity_ = opacity;
                update(artArea());
            }
        }, Qt::QueuedConnection);
    });
}

void StartBackdrop::paintEvent(QPaintEvent* event)
{
    QPainter painter(this);
    const auto area = artArea();
    if (!front_.isNull() && area.intersects(event->rect())) {
        painter.save();
        painter.setOpacity(frontOpacity_);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(area, front_);
        painter.restore();
    }
    auto ink = palette().color(QPalette::WindowText);
    auto border = ink;
    border.setAlpha(42);
    painter.setPen(border);
    painter.drawLine(0, divider_, width(), divider_);
    if (!browsing_) return;
    const auto title = desktopText("home.tagline");
    const auto draw = [&](const QString& text, int y, int size, int weight, int alpha) {
        auto font = this->font();
        font.setPixelSize(size);
        font.setWeight(weight);
        painter.setFont(font);
        ink.setAlpha(alpha);
        painter.setPen(ink);
        const QRect bounds(20, y, std::max(0, area.left() - 30), size + 9);
        painter.drawText(bounds, Qt::AlignLeft | Qt::AlignVCenter,
                         painter.fontMetrics().elidedText(text, Qt::ElideRight, bounds.width()));
    };
    const int y = std::max(0, (divider_ - 107) / 2);
    if (divider_ >= 85) draw(QApplication::applicationDisplayName(), y, 14, QFont::DemiBold, 185);
    draw(title, y + (divider_ >= 85 ? 23 : 6), width() < 500 ? 20 : 26, QFont::Bold, 255);
    if (divider_ >= 105 && title != QStringLiteral("Build like water"))
        draw(QStringLiteral("Build like water"), y + 57, 12, QFont::Medium, 170);
    if (divider_ >= 112)
        draw(desktopText("home.description"), y + 83, 13, QFont::Normal, 185);
}
}

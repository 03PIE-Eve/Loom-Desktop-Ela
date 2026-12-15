#include "start_backdrop_p.hpp"
#include "desktop_text.hpp"
#include <QApplication>
#include <QDynamicPropertyChangeEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QVector>
#include <algorithm>
#include <cmath>

namespace plugin_runtime::ui::detail {
namespace {
#include "start_centerlines.inc"

// The same fixed-resolution density field is used for the small and large mark.
// Compute path progress and distance once. Frame cost is bounded by the mark itself.
constexpr int columns = 142;
constexpr int rows = 70;
struct Sample {
    int x, y;
    double distance, progress;
};
template<std::size_t N>
void nearest(const QPoint (&path)[N], QPointF p, bool reverse, Sample& sample)
{
    for (std::size_t i = 1; i < N; ++i) {
        const QPointF a(path[i - 1]);
        const auto delta = QPointF(path[i]) - a;
        const auto length2 = QPointF::dotProduct(delta, delta);
        if (length2 == 0) continue;
        const auto t = std::clamp(QPointF::dotProduct(p - a, delta) / length2, 0., 1.);
        const auto offset = p - a - t * delta;
        const auto distance2 = QPointF::dotProduct(offset, offset);
        if (distance2 < sample.distance) {
            sample.distance = distance2;
            const double progress = (double(i - 1) + t) / double(N - 1);
            sample.progress = reverse ? 1.39 - progress : progress;
        }
    }
}
const QVector<Sample>& knot()
{
    static const auto pixels = [] {
        QVector<Sample> points;
        for (int y = 0; y < rows; ++y) {
            for (int x = 0; x < columns; ++x) {
                const QPointF p((x - columns / 2) * 7., (y - rows / 2) * 7.);
                Sample value{x, y, 70.*70., 0.};
                nearest(strandA, p, false, value);
                nearest(strandB, p, true, value);
                if (value.distance >= 70.*70.) continue;
                value.distance = std::sqrt(value.distance);
                points.append(value);
            }
        }
        return points;
    }();
    return pixels;
}
}

StartBackdrop::StartBackdrop(QWidget* parent)
    : QWidget(parent), stamp_(columns * 3, rows * 3, QImage::Format_ARGB32_Premultiplied)
{
    setObjectName("PluginRuntimeHomeBanner");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    frame_.setInterval(40);
    connect(&frame_, &QTimer::timeout, this, [this] { update(knotArea()); });
}

void StartBackdrop::place(int divider, bool browsing)
{
    if (divider_ == divider && browsing_ == browsing) return;
    divider_ = divider;
    browsing_ = browsing;
    update();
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

bool StartBackdrop::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == host_ && (event->type() == QEvent::WindowStateChange ||
        (event->type() == QEvent::DynamicPropertyChange &&
         static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() == "PluginRuntimeReducedMotion")))
        syncMotion();
    return false;
}

void StartBackdrop::syncMotion()
{
    if (!isVisible() || !host_ || host_->isMinimized() || host_->property("PluginRuntimeReducedMotion").toBool()) {
        frame_.stop();
    } else if (!frame_.isActive()) {
        clock_.start();
        frame_.start();
    }
    update();
}

QRect StartBackdrop::knotArea() const
{
    const int span = browsing_ ? std::min({width() / 3, divider_ * 2 - 8, 248})
                               : std::min({width() * 2 / 5, divider_, 480});
    const int center = browsing_ ? std::max(width() / 2, width() - span / 2 - 18 -
                                                     std::max(0, (width() - 620) / 2)) : width() / 2;
    QRect box(0, 0, std::max(span, 1), std::max(1, span / 2));
    box.moveCenter(QPoint(center, browsing_ ? divider_ / 2 : divider_ * 43 / 100));
    return box;
}

void StartBackdrop::renderKnot()
{
    const double time = frame_.isActive() ? double(clock_.elapsed()) / 1000. : 2.26;
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    stamp_.fill(Qt::transparent);
    for (const auto& sample : knot()) {
        const double pulse = 0.5 + 0.5 * std::cos(12.56637 * (sample.progress - time / 8.));
        const double ripple = std::sin(sample.x * .24 + sample.y * .135 - time * 1.45);
        const double edge = 22. + 13. * pulse + 7. * ripple;
        const double gain = std::clamp((edge + 16. - sample.distance) / 32., 0., 1.);
        if (gain == 0.) continue;
        const double fringe = std::clamp((sample.distance - edge + 14.) / 21., 0., 1.);
        const double shift = ripple * fringe;
        const int alpha = int((browsing_ ? 250. : 112.) * gain * (.45 + .55 * pulse));
        const int red = dark ? int(242 - 90 * fringe + 84 * shift) : int(24 + 76 * fringe + 66 * shift);
        const int green = dark ? int(244 - 61 * fringe) : int(31 + 85 * fringe);
        const int blue = dark ? int(252 - 90 * fringe - 86 * shift) : int(52 + 90 * fringe - 86 * shift);
        const QRgb color = qPremultiply(qRgba(red, green, blue, alpha));
        for (int j = 0; j < 2; ++j) {
            auto* line = reinterpret_cast<QRgb*>(stamp_.scanLine(3 * sample.y + j));
            line[3 * sample.x] = line[3 * sample.x + 1] = color;
        }
    }
}

void StartBackdrop::paintEvent(QPaintEvent* event)
{
    QPainter painter(this);
    const auto area = knotArea();
    if (area.intersects(event->rect())) {
        renderKnot();
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(area, stamp_);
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

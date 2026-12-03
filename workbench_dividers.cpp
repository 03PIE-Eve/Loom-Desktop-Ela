#include "workbench_dividers_p.hpp"
#include "preferences_p.hpp"
#include <ElaNavigationBar.h>
#include <ElaTheme.h>
#include <ElaWindow.h>
#include <QEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QProxyStyle>
#include <QSplitter>
#include <QStyleOption>
#include <algorithm>
#include <optional>

namespace plugin_runtime::ui::detail {
namespace {
constexpr int hitExtent = 8;

void drawDivider(QPainter& painter, const QRect& rect, Qt::Orientation axis, bool highlighted)
{
    const bool vertical = axis == Qt::Horizontal;
    const qreal length = std::min(32, vertical ? rect.height() : rect.width());
    const qreal thickness = highlighted ? 2 : 1;
    const QSizeF size = vertical ? QSizeF(thickness, length) : QSizeF(length, thickness);
    const auto center = QRectF(rect).center();
    const QRectF mark(center - QPointF(size.width() / 2, size.height() / 2), size);
    auto color = eTheme->getThemeColor(eTheme->getThemeMode(),
                                      highlighted ? ElaThemeType::PrimaryNormal : ElaThemeType::BasicBorderDeep);
    if (!highlighted) color.setAlpha(150);
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawRoundedRect(mark, thickness / 2, thickness / 2);
    painter.restore();
}

class PanelDividerStyle final : public QProxyStyle {
public:
    void drawControl(ControlElement element, const QStyleOption* option, QPainter* painter,
                     const QWidget* widget) const override
    {
        if (element == CE_Splitter) {
            drawDivider(*painter, option->rect, Qt::Vertical,
                        option->state & (State_MouseOver | State_Sunken));
            return;
        }
        QProxyStyle::drawControl(element, option, painter, widget);
    }
};

class NavigationDivider final : public QWidget {
public:
    NavigationDivider(ElaWindow* window, ElaNavigationBar* navigation)
        : QWidget(window), window_(window), navigation_(navigation)
    {
        setObjectName("PluginRuntimeNavigationResizeHandle");
        setFixedWidth(hitExtent);
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
        setCursor(Qt::SplitHCursor);
        navigation_->installEventFilter(this);
        connect(window_, &ElaWindow::pNavigationBarDisplayModeChanged, this, &NavigationDivider::syncAvailable);
        connect(window_, &ElaWindow::pNavigationBarWidthChanged, this, &NavigationDivider::syncAvailable);
        connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { update(); });
        syncAvailable();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        // Drag changes the widget geometry before the width notification reaches this handle.
        if (watched == navigation_ && event->type() == QEvent::Resize && !drag_) syncAvailable();
        return QWidget::eventFilter(watched, event);
    }

    bool event(QEvent* event) override
    {
        if (event->type() == QEvent::Hide || event->type() == QEvent::UngrabMouse) drag_.reset();
        if (event->type() == QEvent::Enter || event->type() == QEvent::Leave ||
            event->type() == QEvent::UngrabMouse) update();
        return QWidget::event(event);
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (!isEnabled() || event->button() != Qt::LeftButton) return QWidget::mousePressEvent(event);
        drag_ = Drag{event->globalX(), window_->getNavigationBarWidth()};
        event->accept();
        update();
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (!drag_ || !event->buttons().testFlag(Qt::LeftButton)) return QWidget::mouseMoveEvent(event);
        const int delta = event->globalX() - drag_->globalX;
        const int width = std::clamp(drag_->width + (isRightToLeft() ? -delta : delta),
                                     navigationWidthPixels.minimum, navigationWidthPixels.maximum);
        if (width != window_->getNavigationBarWidth()) window_->setNavigationBarWidth(width);
        event->accept();
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (!drag_ || event->button() != Qt::LeftButton) return QWidget::mouseReleaseEvent(event);
        drag_.reset();
        event->accept();
        update();
    }

    void paintEvent(QPaintEvent*) override
    {
        if (!isEnabled()) return;
        QPainter painter(this);
        drawDivider(painter, rect(), Qt::Horizontal, underMouse() || drag_.has_value());
    }

private:
    void syncAvailable()
    {
        const bool available = navigation_->getDisplayMode() == ElaNavigationType::Maximal &&
                               navigation_->width() == window_->getNavigationBarWidth();
        if (!available) drag_.reset();
        setEnabled(available);
        if (available) setCursor(Qt::SplitHCursor);
        else unsetCursor();
        update();
    }

    struct Drag { int globalX; int width; };
    ElaWindow* window_;
    ElaNavigationBar* navigation_;
    std::optional<Drag> drag_;
};
}

void installWorkbenchPanes(ElaWindow* window, ElaNavigationBar* navigation, QWidget* panel)
{
    window->setWorkbenchWidgets(nullptr, panel, new NavigationDivider(window, navigation));

    auto* splitter = window->findChild<QSplitter*>("ElaWorkbenchPanelSplitter");
    splitter->setHandleWidth(hitExtent);
    auto* handle = splitter->handle(1);
    auto* style = new PanelDividerStyle;
    style->setParent(splitter);
    // Qt draws the handle through its parent splitter's style.
    splitter->setStyle(style);
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, handle, [handle] { handle->update(); });
}
}

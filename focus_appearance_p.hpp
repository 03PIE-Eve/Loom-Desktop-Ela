#pragma once

#include <QAbstractItemView>
#include <QApplication>
#include <QFocusEvent>
#include <QVariant>
#include <QWidget>

namespace plugin_runtime::ui::detail {
/** Distinguish pointer and keyboard input for a workbench-owned window, including repeated clicks on the focused widget. */
class WorkbenchFocusAppearance final : public QObject {
public:
    explicit WorkbenchFocusAppearance(QWidget* window) : QObject(window), window_(window)
    {
        window_->setProperty("ElaKeyboardFocus", false);
        qApp->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* receiver, QEvent* event) override
    {
        bool keyboard = false;
        switch (event->type()) {
        case QEvent::FocusIn:
            // Qt also uses TabFocusReason when moving focus away from a disabled control.
            if (static_cast<QFocusEvent*>(event)->reason() != Qt::MouseFocusReason) return false;
            break;
        case QEvent::KeyPress:
        case QEvent::ShortcutOverride:
            keyboard = true;
            break;
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::TabletPress:
        case QEvent::TouchBegin:
            break;
        default:
            return false;
        }

        const auto* widget = qobject_cast<const QWidget*>(receiver);
        if (!widget || widget->window() != window_ ||
            window_->property("ElaKeyboardFocus").toBool() == keyboard)
            return false;
        window_->setProperty("ElaKeyboardFocus", keyboard);
        if (auto* focus = QApplication::focusWidget(); focus && focus->window() == window_) {
            focus->update();
            if (auto* view = qobject_cast<QAbstractItemView*>(focus))
                view->viewport()->update();
        }
        return false;
    }

private:
    QWidget* const window_;
};
}

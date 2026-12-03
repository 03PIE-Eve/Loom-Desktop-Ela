#include "appearance_p.hpp"
#include "desktop_text.hpp"
#include <QAccessibleWidget>
#include <QMetaObject>
#include <QSignalBlocker>

namespace plugin_runtime::ui::detail
{
namespace
{
class AccessibleToggle final : public QAccessibleWidget
{
public:
    explicit AccessibleToggle(KeyboardToggleSwitch* toggle) : QAccessibleWidget(toggle, QAccessible::CheckBox) {}

    QAccessible::State state() const override
    {
        auto result = QAccessibleWidget::state();
        result.checkable = true;
        result.checked = control()->getIsToggled();
        return result;
    }

    QStringList actionNames() const override
    {
        auto names = QAccessibleWidget::actionNames();
        if (control()->isEnabled())
            names.append(toggleAction());
        return names;
    }

    void doAction(const QString& name) override
    {
        if (name == toggleAction()) {
            if (control()->isEnabled())
                control()->setIsToggled(!control()->getIsToggled());
        } else {
            QAccessibleWidget::doAction(name);
        }
    }

    QStringList keyBindingsForAction(const QString& name) const override
    {
        return name == toggleAction() ? QStringList{desktopText("accessibility.spaceKey"), desktopText("accessibility.enterKey")}
                                      : QAccessibleWidget::keyBindingsForAction(name);
    }

private:
    KeyboardToggleSwitch* control() const { return static_cast<KeyboardToggleSwitch*>(widget()); }
};
} // namespace

KeyboardToggleSwitch::KeyboardToggleSwitch(QWidget* parent) : ElaToggleSwitch(parent)
{
    setFocusPolicy(Qt::StrongFocus);
    QAccessible::registerAccessibleInterface(new AccessibleToggle(this));
    connect(this, &ElaToggleSwitch::toggled, this, &KeyboardToggleSwitch::announceCheckedState);
}

void KeyboardToggleSwitch::syncChecked(bool checked)
{
    const bool animate = hasCheckedState_ && isVisible();
    hasCheckedState_ = true;
    const bool changed = getIsToggled() != checked;
    if (!changed && animate) return;
    const QSignalBlocker blocked(this);
    if (animate) setIsToggled(checked);
    else setToggledImmediately(checked);
    if (changed) announceCheckedState();
}

void KeyboardToggleSwitch::announceCheckedState()
{
    // Present the checked state after any action callback has reconciled the control.
    QMetaObject::invokeMethod(this, [this] {
        const bool checked = getIsToggled();
        if (announcedChecked_ == checked) return;
        announcedChecked_ = checked;
        QAccessible::State changed;
        changed.checked = true;
        QAccessibleStateChangeEvent event(this, changed);
        QAccessible::updateAccessibility(&event);
    }, Qt::QueuedConnection);
}
} // namespace plugin_runtime::ui::detail

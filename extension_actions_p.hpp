#pragma once
#include "appearance_p.hpp"
#include "desktop_text.hpp"
#include <ElaProgressBar.h>
#include <QStackedWidget>
#include <QVariantAnimation>
#include <plugin_runtime/ui/extensions.hpp>
#include <algorithm>

namespace plugin_runtime::ui::detail {
inline bool extensionOffers(const ExtensionItem* item, ExtensionAction action)
{
    if (!item) return false;
    if (action == ExtensionAction::Update) return item->update && !item->update->downloading;
    return std::find(item->actions.begin(), item->actions.end(), action) != item->actions.end();
}

/** @brief 区分没有安装记录的引用和仍能按包摘要卸载的损坏安装。 */
enum class MissingRemoval { None, Reference, Package };

/** @brief 管理器有权禁止冲突、受保护或等待重启的条目被移除。 */
inline MissingRemoval missingRemoval(const ExtensionItem* item)
{
    if (!item || !item->missing || item->builtin || item->pending ||
        !extensionOffers(item, ExtensionAction::Uninstall)) return MissingRemoval::None;
    if (!item->packageHash.isEmpty()) return MissingRemoval::Package;
    return item->version.isEmpty() ? MissingRemoval::Reference : MissingRemoval::None;
}

inline bool extensionRemovesWorkspaceReference(const ExtensionItem* item)
{
    return missingRemoval(item) == MissingRemoval::Reference;
}

inline bool extensionEnabled(const ExtensionItem* item)
{
    if (!item) return false;
    if (item->kind == ExtensionKind::Desktop) return item->current;
    if (item->enablement == ExtensionEnablement::Unspecified)
        return extensionOffers(item, ExtensionAction::Disable) && !extensionOffers(item, ExtensionAction::Enable);
    return item->enablement == ExtensionEnablement::Enabled || item->enablement == ExtensionEnablement::Mixed;
}

inline ExtensionAction extensionActivationAction(bool enabled)
{
    return enabled ? ExtensionAction::Enable : ExtensionAction::Disable;
}

inline ExtensionAction extensionPackageAction(const ExtensionItem* item)
{
    using Action = ExtensionAction;
    if (item && item->update && item->update->downloading) return Action::Update;
    if (item && item->pending && extensionOffers(item, Action::Restart)) return Action::Restart;
    if (item && item->update) return Action::Update;
    return extensionOffers(item, Action::Install) &&
        (item->missing || (item->packageHash.isEmpty() && !extensionOffers(item, Action::Uninstall)))
        ? Action::Install : Action::Uninstall;
}

inline KeyboardToggleSwitch* createExtensionSwitch(QWidget* parent, const char* name)
{
    auto control = new KeyboardToggleSwitch(parent);
    control->setObjectName(name);
    control->setAccessibleName(plugin_runtime::desktopText("configuration.enable"));
    control->setAttribute(Qt::WA_NoMousePropagation);
    return control;
}

inline QString extensionPackageCaption(ExtensionAction action)
{
    if (action == ExtensionAction::Install) return plugin_runtime::desktopText("extensions.install");
    if (action == ExtensionAction::Update) return plugin_runtime::desktopText("extensions.update");
    if (action == ExtensionAction::Restart) return plugin_runtime::desktopText("configuration.restart");
    auto caption = plugin_runtime::desktopText("extensions.uninstall").trimmed();
    if (caption.endsWith(QChar(0x2026))) caption.chop(1);
    else if (caption.endsWith(QLatin1String("..."))) caption.chop(3);
    return caption.trimmed();
}

inline QString extensionPackageDescription(ExtensionAction action, const std::optional<ExtensionUpdate>& update)
{
    if (action == ExtensionAction::Update && update)
        return plugin_runtime::desktopText("extensions.updateToVersion").arg(update->version);
    if (action == ExtensionAction::Restart) return plugin_runtime::desktopText("extensions.restartWorkbench");
    return extensionPackageCaption(action);
}

inline int downloadPercent(qint64 received, qint64 total)
{
    return total > 0 ? static_cast<int>(100.0 * static_cast<double>(std::clamp(received, qint64{0}, total)) /
                                       static_cast<double>(total)) : 0;
}

class ExtensionPackageControl final : public QStackedWidget {
public:
    ExtensionPackageControl(QWidget* parent, const char* name)
        : QStackedWidget(parent), button_(new ActionButton({}, this)), progress_(new ElaProgressBar(this))
    {
        button_->setObjectName(name);
        button_->setAttribute(Qt::WA_NoMousePropagation);
        progress_->setObjectName(QString::fromLatin1(name) + QStringLiteral("Progress"));
        progress_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        progress_->setFixedHeight(button_->height());
        progress_->setFont(button_->font());
        progress_->setFocusPolicy(Qt::NoFocus);
        progress_->setAttribute(Qt::WA_NoMousePropagation);
        progress_->setTextVisible(true);
        animation_.setDuration(140);
        animation_.setEasingCurve(QEasingCurve::OutCubic);
        connect(&animation_, &QVariantAnimation::valueChanged, progress_, [progress = progress_](const QVariant& value) {
            progress->setProperty("ElaProgressSurfaceValue", value);
            progress->update();
        });
        addWidget(button_);
        addWidget(progress_);
    }

    ActionButton* button() const { return button_; }

    void sync(ExtensionAction action, const std::optional<ExtensionUpdate>& update, bool available)
    {
        button_->setText(extensionPackageCaption(action));
        if (action == ExtensionAction::Update || action == ExtensionAction::Restart) primaryButton(button_);
        else secondaryButton(button_);
        const bool busy = update && update->downloading;
        button_->setEnabled(available && !busy);
        if (!busy) {
            animation_.stop();
            progress_->setMaximum(100);
            setCurrentWidget(button_);
            return;
        }
        const auto caption = plugin_runtime::desktopText("extensions.updating");
        progress_->setFormat(caption);
        progress_->setAccessibleName(caption);
        progress_->setProperty("ElaProgressSurfaceRadius", button_->getBorderRadius());
        const bool determinate = update->total > 0;
        const bool continuing = progress_->isVisible() && progress_->maximum() > 0;
        progress_->setMaximum(determinate ? 100 : 0);
        if (determinate) {
            const auto value = downloadPercent(update->received, update->total);
            if (!continuing || progress_->value() != value) {
                animation_.stop();
                progress_->setValue(value);
                if (continuing) {
                    animation_.setStartValue(progress_->property("ElaProgressSurfaceValue").toReal());
                    animation_.setEndValue(qreal(value));
                    animation_.start();
                } else {
                    progress_->setProperty("ElaProgressSurfaceValue", qreal(value));
                    progress_->update();
                }
            }
        } else {
            animation_.stop();
        }
        setCurrentWidget(progress_);
    }

private:
    ActionButton* button_;
    ElaProgressBar* progress_;
    QVariantAnimation animation_;
};
}

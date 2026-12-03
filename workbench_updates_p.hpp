#pragma once

#include "platform_update_access_p.hpp"
#include <plugin_runtime/qt/scheduler.hpp>
#include <QObject>
#include <QPointer>
#include <atomic>

class QAction;
class ElaDialog;
class ElaProgressRing;
class ElaToolButton;
class ElaWindow;
class QWidget;

namespace plugin_runtime::ui::detail {
class WorkbenchUpdates final : public QObject {
public:
    WorkbenchUpdates(ElaWindow* window, std::shared_ptr<qt::QtScheduler> scheduler,
                     std::shared_ptr<ExtensionControls> controls, QAction* check, QAction* update, PlatformUpdateAccess access);
    ~WorkbenchUpdates() override;
    void check();
    void activate();
    void refresh();
    void resumeAfterCloseCancellation();
    void close();
    workbench::PlatformUpdateStatus status() const;
    void setStatusObserver(std::function<void()> observer);
    bool busy() const;

private:
    enum class State { Idle, Reviewing, Downloading, Installing };

    void present();
    void progress(qint64 received, qint64 total);
    void showReview(const ExtensionRelease& candidate, const QString& markdown);
    void showMessage(const QString& message);
    void beginDownload(const ExtensionRelease& reviewed);
    void install();

    QPointer<ElaWindow> window_;
    QPointer<ElaToolButton> icon_;
    QPointer<ElaProgressRing> ring_;
    QPointer<QWidget> availableDot_;
    QPointer<ElaDialog> dialog_;
    QPointer<QAction> checkAction_, updateAction_;
    std::shared_ptr<qt::QtScheduler> scheduler_;
    std::shared_ptr<ExtensionControls> controls_;
    PlatformUpdateAccess access_;
    workbench::PlatformUpdateStatus status_;
    std::function<void()> statusObserver_;
    std::shared_ptr<std::atomic_bool> cancelled_;
    std::optional<ExtensionRelease> available_;
    State state_ = State::Idle;
    bool checking_ = false, open_ = true;
};
} // namespace plugin_runtime::ui::detail

#include "workbench_updates_p.hpp"

#include "appearance_p.hpp"
#include "desktop_text.hpp"
#include "brand_p.hpp"
#include <QApplication>
#include "extension_actions_p.hpp"
#include "extension_readme_p.hpp"
#include "workbench_dialog_p.hpp"
#include <ElaDialog.h>
#include <ElaProgressRing.h>
#include <ElaToolButton.h>
#include <ElaWindow.h>
#include <QAction>
#include <QHBoxLayout>
#include <QScreen>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <algorithm>

namespace plugin_runtime::ui::detail {
namespace {
bool sameRelease(const ExtensionRelease& a, const ExtensionRelease& b)
{
    return a.version == b.version && a.sha256 == b.sha256 && a.repositoryId == b.repositoryId &&
           a.repository == b.repository && a.url == b.url && a.name == b.name && a.bytes == b.bytes &&
           a.moduleId == b.moduleId && a.platform == b.platform && a.workbenchVersion == b.workbenchVersion &&
           a.workbenchContract == b.workbenchContract;
}

void placeDialog(ElaDialog& dialog, const ElaWindow& owner)
{
    const auto screen = owner.screen()->availableGeometry();
    auto frame = dialog.frameGeometry();
    frame.moveCenter(owner.frameGeometry().center());
    frame.moveLeft(std::clamp(frame.left(), screen.left(), std::max(screen.left(), screen.right() - frame.width() + 1)));
    frame.moveTop(std::clamp(frame.top(), screen.top(), std::max(screen.top(), screen.bottom() - frame.height() + 1)));
    dialog.move(frame.topLeft());
    dialog.open();
}

ElaDialog* updateDialog(ElaWindow* owner)
{
    auto dialog = createWorkbenchDialog(owner);
    dialog->setObjectName("PluginRuntimePlatformUpdateDialog");
    dialog->setWindowTitle(productText("workbench.platformUpdate"));
    dialog->setIsStayTop(false);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    return dialog;
}
}

WorkbenchUpdates::WorkbenchUpdates(ElaWindow* window, std::shared_ptr<qt::QtScheduler> scheduler,
                                   std::shared_ptr<ExtensionControls> controls, QAction* check, QAction* update,
                                   PlatformUpdateAccess access)
    : QObject(window), window_(window),
      icon_(window->findChild<ElaToolButton*>("PluginRuntimePlatformUpdate")),
      ring_(icon_->findChild<ElaProgressRing*>("PluginRuntimePlatformUpdateRing")),
      availableDot_(icon_->findChild<QWidget*>("PluginRuntimePlatformUpdateDot")), checkAction_(check), updateAction_(update),
      scheduler_(std::move(scheduler)), controls_(std::move(controls)), access_(std::move(access))
{
    connect(icon_, &QToolButton::clicked, updateAction_, &QAction::trigger);
    refresh();
}

WorkbenchUpdates::~WorkbenchUpdates()
{
    if (cancelled_) cancelled_->store(true);
}

void WorkbenchUpdates::resumeAfterCloseCancellation()
{
    if (!open_ || state_ != State::Installing) return;
    state_ = State::Idle;
    refresh();
}

void WorkbenchUpdates::close()
{
    open_ = false;
    if (cancelled_) cancelled_->store(true);
    if (dialog_) dialog_->reject();
    if (ring_) {
        ring_->setIsBusying(false);
        ring_->hide();
    }
    if (availableDot_) availableDot_->hide();
    if (icon_) icon_->setEnabled(false);
}

void WorkbenchUpdates::check()
{
    if (!open_ || checking_ || status_.checking || !status_.supported || !access_.check || busy()) return;
    checking_ = true;
    const QPointer<WorkbenchUpdates> self(this);
    const auto run = access_.check;
    const auto scheduler = scheduler_;
    present();
    if (!self || !open_) return;
    run().thenOn(scheduler, [self](const Result<void>&) {
        if (!self || !self->open_) return;
        self->checking_ = false;
        self->refresh();
    });
}

void WorkbenchUpdates::refresh()
{
    if (!open_) return;
    const QPointer<WorkbenchUpdates> self(this);
    const auto read = access_.status;
    auto snapshot = read ? read() : workbench::PlatformUpdateStatus{};
    if (!self || !open_) return;
    status_ = std::move(snapshot);
    if (state_ == State::Idle || state_ == State::Reviewing)
        available_ = status_.supported && controls_->preparePlatformUpdate && controls_->installPlatformUpdate
            ? status_.candidate : std::nullopt;
    present();
}

workbench::PlatformUpdateStatus WorkbenchUpdates::status() const
{
    auto result = status_;
    result.checking = result.checking || checking_;
    return result;
}

void WorkbenchUpdates::setStatusObserver(std::function<void()> observer)
{
    statusObserver_ = std::move(observer);
    const auto notify = statusObserver_;
    if (notify) notify();
}

bool WorkbenchUpdates::busy() const
{
    return state_ == State::Downloading || state_ == State::Installing;
}

void WorkbenchUpdates::present()
{
    if (!open_ || !window_ || !icon_) return;
    const bool available = available_.has_value();
    const bool updating = busy();
    const bool canActivate = available && state_ == State::Idle;
    checkAction_->setEnabled(status_.supported && access_.check && !status_.checking && !checking_ && !updating);
    icon_->setEnabled(canActivate);
    updateAction_->setVisible(available);
    updateAction_->setEnabled(canActivate);
    const auto caption = updating
        ? productText("workbench.aboutUpdating")
        : available ? productText("workbench.installPlatformVersion", available_->version) : QApplication::applicationDisplayName();
    icon_->setAccessibleName(caption);
    icon_->setToolTip(available ? caption : QString{});
    if (available) updateAction_->setText(caption);
    if (availableDot_) availableDot_->setVisible(available && !updating);
    if (ring_) {
        if (state_ != State::Downloading && ring_->getIsBusying()) ring_->setIsBusying(false);
        if (state_ == State::Installing && ring_->getValue() != 100) ring_->setValue(100);
        ring_->setVisible(updating);
    }
    const auto notify = statusObserver_;
    if (notify) notify();
}

void WorkbenchUpdates::progress(qint64 received, qint64 total)
{
    if (!ring_) return;
    const bool indeterminate = received <= 0 || total <= 0;
    if (ring_->getIsBusying() != indeterminate) ring_->setIsBusying(indeterminate);
    // The install stage owns 100%, after the downloaded file has been verified.
    ring_->setValue(std::min(99, downloadPercent(received, total)));
}

void WorkbenchUpdates::activate()
{
    if (!open_ || busy()) return;
    if (state_ == State::Reviewing && dialog_) {
        dialog_->raise();
        dialog_->activateWindow();
        return;
    }
    if (state_ != State::Idle) return;
    const QPointer<WorkbenchUpdates> self(this);
    refresh();
    if (self && open_ && state_ == State::Idle && available_)
        showReview(*available_, status_.candidateMarkdown);
}

void WorkbenchUpdates::beginDownload(const ExtensionRelease& reviewed)
{
    // No event loop is entered between review validation and handing off the captured provider candidate.
    const QPointer<WorkbenchUpdates> self(this);
    const auto read = access_.status;
    auto current = read ? read() : workbench::PlatformUpdateStatus{};
    if (!self || !open_ || state_ != State::Reviewing) return;
    if (!current.supported || !current.candidate || !sameRelease(reviewed, *current.candidate)) {
        state_ = State::Idle;
        refresh();
        if (self && open_) showMessage(productText("workbench.platformUpdateChanged"));
        return;
    }
    available_ = reviewed;
    status_ = std::move(current);
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    const auto cancelled = cancelled_;
    state_ = State::Downloading;
    const auto host = controls_;
    const auto scheduler = scheduler_;
    if (ring_) {
        const QSignalBlocker block(ring_.data());
        progress(0, reviewed.bytes);
    }
    present();
    if (!self || !open_) return;
    const auto pending = host->preparePlatformUpdate([cancelled] { return cancelled->load(); }, [self, cancelled](qint64 received, qint64 total) {
        if (self && self->open_ && self->state_ == State::Downloading && self->cancelled_ == cancelled)
            self->progress(received, total);
    });
    if (!self || !open_) return;
    pending.thenOn(scheduler, [self, cancelled](const Result<void>& result) {
        if (!self || !self->open_ || self->cancelled_ != cancelled) return;
        self->cancelled_.reset();
        if (cancelled->load() || !result.hasValue()) {
            self->state_ = State::Idle;
            self->refresh();
            if (self && self->open_ && !cancelled->load()) self->showMessage(QString::fromStdString(result.error().message));
            return;
        }
        self->install();
    });
}

void WorkbenchUpdates::showReview(const ExtensionRelease& candidate, const QString& markdown)
{
    const auto reviewed = candidate;
    const auto notes = markdown;
    if (dialog_) dialog_->reject();
    auto dialog = updateDialog(window_);
    dialog_ = dialog;
    state_ = State::Reviewing;
    auto layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(20, 16, 20, 16);
    auto text = new ElaText(productText("workbench.confirmPlatformUpdate", reviewed.version), 14, dialog);
    text->setTextFormat(Qt::PlainText);
    text->setWordWrap(true);
    layout->addWidget(text);
    auto reader = new ExtensionReadmeView(dialog);
    reader->setObjectName("PluginRuntimePlatformReleaseNotes");
    reader->setAccessibleName(productText("workbench.platformUpdate"));
    reader->setContent(notes, plugin_runtime::desktopText("workbench.platformUpdateNotesUnavailable"));
    layout->addWidget(reader, 1);
    auto buttons = new QHBoxLayout;
    buttons->addStretch();
    auto cancel = new ActionButton(plugin_runtime::desktopText("extensions.cancel"), dialog);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    buttons->addWidget(cancel);
    auto accept = new ActionButton(plugin_runtime::desktopText("workbench.installAndRestart"), dialog);
    accept->setObjectName("PluginRuntimePlatformUpdateConfirm");
    primaryButton(accept);
    connect(accept, &QPushButton::clicked, dialog, &QDialog::accept);
    buttons->addWidget(accept);
    layout->addLayout(buttons);
    connect(dialog, &QDialog::finished, this, [this, dialog, reviewed](int choice) {
        if (dialog_ != dialog) return;
        dialog_ = nullptr;
        if (!open_ || state_ != State::Reviewing) return;
        if (choice == QDialog::Accepted) beginDownload(reviewed);
        else {
            state_ = State::Idle;
            refresh();
        }
    });
    const auto screen = window_->screen()->availableGeometry();
    const auto owner = window_->frameGeometry().size().boundedTo(screen.size());
    dialog->resize(std::min(owner.width(), std::clamp(qRound(owner.width() * 0.74), 420, 760)),
                   std::min(owner.height(), std::clamp(qRound(owner.height() * 0.70), 320, 640)));
    const QPointer<WorkbenchUpdates> self(this);
    present();
    if (self && dialog_ == dialog && open_) placeDialog(*dialog, *window_);
}

void WorkbenchUpdates::showMessage(const QString& message)
{
    if (dialog_) dialog_->reject();
    auto dialog = updateDialog(window_);
    dialog_ = dialog;
    auto layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(20, 16, 20, 16);
    auto text = new ElaText(message, 14, dialog);
    text->setTextFormat(Qt::PlainText);
    text->setWordWrap(true);
    layout->addWidget(text);
    auto accept = new ActionButton(plugin_runtime::desktopText("workbench.dismissUpdateMessage"), dialog);
    primaryButton(accept);
    connect(accept, &QPushButton::clicked, dialog, &QDialog::accept);
    layout->addWidget(accept, 0, Qt::AlignRight);
    connect(dialog, &QDialog::finished, this, [this, dialog] { if (dialog_ == dialog) dialog_ = nullptr; });
    const auto screen = window_->screen()->availableGeometry();
    dialog->setFixedWidth(std::min(460, screen.width()));
    dialog->adjustSize();
    placeDialog(*dialog, *window_);
}

void WorkbenchUpdates::install()
{
    state_ = State::Installing;
    const QPointer<WorkbenchUpdates> self(this);
    const auto host = controls_;
    present();
    if (!self || !open_) return;
    const auto result = host->installPlatformUpdate();
    if (!self || !open_ || result.hasValue()) return;
    state_ = State::Idle;
    refresh();
    if (self && open_) showMessage(QString::fromStdString(result.error().message));
}
} // namespace plugin_runtime::ui::detail

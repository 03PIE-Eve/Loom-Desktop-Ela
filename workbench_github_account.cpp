#include "workbench_github_account_p.hpp"

#include "appearance_p.hpp"
#include "desktop_text.hpp"
#include "brand_p.hpp"
#include "workbench_dialog_p.hpp"
#include <ElaDialog.h>
#include <ElaIcon.h>
#include <ElaText.h>
#include <ElaTheme.h>
#include <ElaWindow.h>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QDesktopServices>
#include <QHBoxLayout>
#include <QImageReader>
#include <QPointer>
#include <QUrl>
#include <QVBoxLayout>
#include <utility>

namespace plugin_runtime::ui::detail {
namespace {
using State = workbench::GitHubAccountStatus::State;
constexpr int avatarSize = 64;

QPixmap genericAvatar()
{
    const auto color = eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::BasicText);
    return ElaIcon::getInstance()->getElaIcon(ElaIconType::CircleUser, 54, color).pixmap(avatarSize, avatarSize);
}

QPixmap decodeAvatar(const QByteArray& bytes)
{
    constexpr int maxAvatarBytes = 256 * 1024;
    constexpr int maxImageSide = 512;
    if (bytes.isEmpty() || bytes.size() > maxAvatarBytes) return {};
    QBuffer buffer;
    buffer.setData(bytes);
    if (!buffer.open(QIODevice::ReadOnly)) return {};
    QImageReader reader(&buffer);
    reader.setDecideFormatFromContent(true);
    const auto format = reader.format();
    if (format != "png" && format != "jpeg" && format != "jpg" && format != "gif" && format != "webp") return {};
    const auto dimensions = reader.size();
    if (dimensions.isEmpty() || dimensions.width() > maxImageSide || dimensions.height() > maxImageSide) return {};
    reader.setScaledSize(dimensions.scaled(avatarSize, avatarSize, Qt::KeepAspectRatio));
    return QPixmap::fromImage(reader.read());
}

QString accountHandle(const QString& login)
{
    return QStringLiteral("@") + login;
}

ElaText* accountText(QWidget* parent, const char* name, int size)
{
    auto label = new ElaText(QString{}, size, parent);
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

ActionButton* accountButton(QWidget* parent, const char* name, const char* key)
{
    auto button = new ActionButton(desktopText(key), parent);
    button->setObjectName(name);
    button->setAutoDefault(false);
    return button;
}
}

WorkbenchGitHubAccount::WorkbenchGitHubAccount(ElaWindow* window) : QObject(window), window_(window)
{
    window_->setUserInfoCardTitle(desktopText("workbench.notSignedIn"));
    window_->setUserInfoCardSubTitle(desktopText("workbench.userAccount"));
    presentAvatars();
    connect(eTheme, &ElaTheme::themeModeChanged, this, &WorkbenchGitHubAccount::presentAvatars);
    connect(window_, &ElaWindow::userInfoCardClicked, this, &WorkbenchGitHubAccount::showDialog);
}

void WorkbenchGitHubAccount::bind(ActionButton* settings, GitHubAccountAccess access)
{
    settings_ = settings;
    access_ = std::move(access);
    connect(settings_, &QPushButton::clicked, this, &WorkbenchGitHubAccount::showDialog);
    const QPointer<WorkbenchGitHubAccount> self(this);
    subscription_ = access_.observe([self] {
        if (self) QMetaObject::invokeMethod(self.data(), [self] { if (self) self->refresh(); }, Qt::QueuedConnection);
    });
    refresh();
}

void WorkbenchGitHubAccount::createDialog()
{
    dialog_ = createWorkbenchDialog(window_);
    dialog_->setObjectName("PluginRuntimeGitHubAccountDialog");
    dialog_->setWindowTitle(desktopText("githubAccount.title"));
    dialog_->setWindowButtonFlags(ElaAppBarType::CloseButtonHint);
    dialog_->setIsStayTop(false);
    dialog_->setMinimumWidth(360);

    auto layout = new QVBoxLayout(dialog_);
    layout->setContentsMargins(22, 18, 22, 18);
    layout->setSpacing(12);
    auto identity = new QHBoxLayout;
    identity->setSpacing(12);
    pendingAvatarLabel_ = new QLabel(dialog_);
    pendingAvatarLabel_->setObjectName("PluginRuntimeGitHubPendingAvatar");
    pendingAvatarLabel_->setFixedSize(48, 48);
    pendingAvatarLabel_->setAlignment(Qt::AlignCenter);
    identity->addWidget(pendingAvatarLabel_);
    statusLabel_ = accountText(dialog_, "PluginRuntimeGitHubAccountStatus", 14);
    identity->addWidget(statusLabel_, 1);
    layout->addLayout(identity);
    codeLabel_ = accountText(dialog_, "PluginRuntimeGitHubAccountCode", 22);
    codeLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    layout->addWidget(codeLabel_);
    feedbackLabel_ = accountText(dialog_, "PluginRuntimeGitHubAccountFeedback", 14);
    layout->addWidget(feedbackLabel_);

    auto buttons = new QHBoxLayout;
    connectButton_ = accountButton(dialog_, "PluginRuntimeGitHubAccountConnect", "githubAccount.connect");
    switchButton_ = accountButton(dialog_, "PluginRuntimeGitHubAccountSwitch", "githubAccount.switchAccount");
    confirmButton_ = accountButton(dialog_, "PluginRuntimeGitHubAccountConfirm", "githubAccount.confirmAccount");
    disconnectButton_ = accountButton(dialog_, "PluginRuntimeGitHubAccountDisconnect", "githubAccount.disconnect");
    copyButton_ = accountButton(dialog_, "PluginRuntimeGitHubAccountCopy", "githubAccount.copyCode");
    browserButton_ = accountButton(dialog_, "PluginRuntimeGitHubAccountBrowser", "githubAccount.openGitHub");
    closeButton_ = accountButton(dialog_, "PluginRuntimeGitHubAccountClose", "githubAccount.close");
    primaryButton(connectButton_);
    primaryButton(confirmButton_);
    primaryButton(browserButton_);
    buttons->addWidget(connectButton_);
    buttons->addWidget(switchButton_);
    buttons->addWidget(confirmButton_);
    buttons->addWidget(disconnectButton_);
    buttons->addWidget(copyButton_);
    buttons->addWidget(browserButton_);
    buttons->addStretch();
    buttons->addWidget(closeButton_);
    layout->addLayout(buttons);

    connect(connectButton_, &QPushButton::clicked, this, [this] { run(access_.begin); });
    connect(switchButton_, &QPushButton::clicked, this, [this] { run(access_.begin); });
    connect(confirmButton_, &QPushButton::clicked, this, [this] { run(access_.confirm); });
    connect(disconnectButton_, &QPushButton::clicked, this, [this] { run(access_.disconnect); });
    connect(copyButton_, &QPushButton::clicked, this, [this] {
        if (status_.state == State::Authorizing && !status_.userCode.isEmpty())
            QApplication::clipboard()->setText(status_.userCode);
    });
    connect(browserButton_, &QPushButton::clicked, this, [this] {
        if (status_.state != State::Authorizing || status_.userCode.isEmpty()) return;
        feedback_ = QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/login/device")))
            ? QString{} : desktopText("githubAccount.browserFailed");
        refresh();
    });
    connect(closeButton_, &QPushButton::clicked, dialog_, &QDialog::reject);
    connect(dialog_, &QDialog::finished, this, [this] { if (open_) cancelLogin(); });
}

void WorkbenchGitHubAccount::showDialog()
{
    if (!open_ || !access_.status) return;
    if (!dialog_) createDialog();
    refresh();
    if (!dialog_->isVisible()) {
        dialog_->adjustSize();
        dialog_->move(window_->frameGeometry().center() - dialog_->rect().center());
        dialog_->open();
    }
    dialog_->raise();
    dialog_->activateWindow();
}

void WorkbenchGitHubAccount::refresh()
{
    if (!open_) return;
    auto next = access_.status();
    if (next.state != status_.state) feedback_.clear();
    status_ = std::move(next);
    auto profile = access_.profile ? access_.profile() : workbench::GitHubAccountProfile{};
    if (profile.avatar != profile_.avatar) avatar_ = decodeAvatar(profile.avatar);
    if (profile.pendingAvatar != profile_.pendingAvatar) pendingAvatar_ = decodeAvatar(profile.pendingAvatar);
    if (profile.pendingLogin != profile_.pendingLogin && !profile.pendingLogin.isEmpty()) feedback_.clear();
    profile_ = std::move(profile);

    const bool connected = status_.state == State::Connected;
    const bool authorizing = status_.state == State::Authorizing;
    const bool hasAccount = !status_.login.isEmpty();
    const bool hasCandidate = authorizing && access_.confirm && !profile_.pendingLogin.isEmpty();
    const bool hasCode = authorizing && !hasCandidate && !status_.userCode.isEmpty();
    const auto login = hasAccount ? accountHandle(status_.login) : QString{};
    window_->setUserInfoCardTitle(hasAccount ? login : desktopText("workbench.notSignedIn"));
    window_->setUserInfoCardSubTitle(desktopText(hasAccount ? "githubAccount.title" : "workbench.userAccount"));
    settings_->setText(hasAccount ? login : desktopText("githubAccount.manage"));
    presentAvatars();
    if (!dialog_) return;

    QString caption;
    if (hasCandidate) caption = productText("githubAccount.reviewAccount", accountHandle(profile_.pendingLogin));
    else if (connected) caption = desktopText("githubAccount.connected").arg(login);
    else if (hasCode) caption = access_.confirm ? desktopText("githubAccount.selectAndEnterCode") : productText("githubAccount.enterCode");
    else if (authorizing) caption = desktopText("githubAccount.waitingForCode");
    else if (status_.state == State::Unavailable) caption = desktopText("githubAccount.unavailable");
    else caption = desktopText("githubAccount.purpose");
    statusLabel_->setText(caption);
    pendingAvatarLabel_->setVisible(hasCandidate);
    codeLabel_->setText(hasCode ? status_.userCode : QString{});
    codeLabel_->setVisible(hasCode);
    const auto feedback = feedback_.isEmpty() ? status_.error : feedback_;
    feedbackLabel_->setText(feedback);
    feedbackLabel_->setVisible(!feedback.isEmpty());
    connectButton_->setVisible(status_.state == State::Disconnected);
    switchButton_->setVisible(connected && bool(access_.confirm));
    confirmButton_->setVisible(hasCandidate);
    disconnectButton_->setVisible(connected);
    copyButton_->setVisible(hasCode);
    browserButton_->setVisible(hasCode);
    closeButton_->setText(desktopText(authorizing ? "githubAccount.cancel" : "githubAccount.close"));
}

void WorkbenchGitHubAccount::presentAvatars()
{
    if (!open_) return;
    const auto current = !status_.login.isEmpty() && !avatar_.isNull() ? avatar_ : genericAvatar();
    window_->setUserInfoCardPixmap(current);
    if (pendingAvatarLabel_)
        pendingAvatarLabel_->setPixmap((pendingAvatar_.isNull() ? genericAvatar() : pendingAvatar_)
            .scaled(pendingAvatarLabel_->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

void WorkbenchGitHubAccount::run(const std::function<Result<void>()>& action)
{
    if (!open_) return;
    const auto result = action();
    feedback_ = result.hasValue() ? QString{} : QString::fromStdString(result.error().message);
    refresh();
}

void WorkbenchGitHubAccount::cancelLogin()
{
    if (status_.state == State::Authorizing) access_.cancel();
}

void WorkbenchGitHubAccount::close()
{
    open_ = false;
    subscription_.reset();
    cancelLogin();
    if (dialog_) dialog_->reject();
}
}

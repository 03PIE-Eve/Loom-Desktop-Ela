#include "workbench_github_account_p.hpp"

#include "appearance_p.hpp"
#include "desktop_text.hpp"
#include "brand_p.hpp"
#include "github_mark_p.hpp"
#include "workbench_dialog_p.hpp"
#include <ElaDialog.h>
#include <ElaProgressBar.h>
#include "workbench_symbol_p.hpp"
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
    return workbenchSymbol(ElaIconType::CircleUser, 54, color).pixmap(avatarSize, avatarSize);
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
    button->setFixedHeight(32);
    button->setMinimumWidth(button->fontMetrics().horizontalAdvance(button->text()) + 28);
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
    dialog_->setIsFixedSize(true);

    auto layout = new QVBoxLayout(dialog_);
    layout->setContentsMargins(22, 14, 22, 20);
    layout->setSpacing(14);
    auto identity = new QHBoxLayout;
    identity->setSpacing(14);
    avatarLabel_ = new QLabel(dialog_);
    avatarLabel_->setObjectName("PluginRuntimeGitHubAccountAvatar");
    avatarLabel_->setFixedSize(48, 48);
    avatarLabel_->setAlignment(Qt::AlignCenter);
    identity->addWidget(avatarLabel_, 0, Qt::AlignTop);
    auto description = new QVBoxLayout;
    description->setSpacing(4);
    auto heading = accountText(dialog_, "PluginRuntimeGitHubAccountHeading", 18);
    heading->setIsBold(true);
    heading_ = heading;
    description->addWidget(heading_);
    statusLabel_ = accountText(dialog_, "PluginRuntimeGitHubAccountStatus", 14);
    description->addWidget(statusLabel_);
    identity->addLayout(description, 1);
    layout->addLayout(identity);

    codeRow_ = new QWidget(dialog_);
    codeRow_->setObjectName("PluginRuntimeGitHubCodeRow");
    codeRow_->setAttribute(Qt::WA_StyledBackground);
    codeRow_->setStyleSheet("#PluginRuntimeGitHubCodeRow { background: rgba(128,128,128,26); border-radius: 8px; }");
    auto codeLayout = new QHBoxLayout(codeRow_);
    codeLayout->setContentsMargins(16, 9, 10, 9);
    auto code = accountText(codeRow_, "PluginRuntimeGitHubAccountCode", 24);
    code->setIsBold(true);
    code->setWordWrap(false);
    code->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    codeLabel_ = code;
    codeLayout->addWidget(codeLabel_, 1);
    copyButton_ = accountButton(codeRow_, "PluginRuntimeGitHubAccountCopy", "githubAccount.copyCode");
    codeLayout->addWidget(copyButton_);
    layout->addWidget(codeRow_);
    progress_ = new ElaProgressBar(dialog_);
    progress_->setObjectName("PluginRuntimeGitHubAccountProgress");
    progress_->setTextVisible(false);
    progress_->setFixedHeight(4);
    progress_->setProperty("ElaProgressSurfaceRadius", 2.);
    layout->addWidget(progress_);
    feedbackLabel_ = accountText(dialog_, "PluginRuntimeGitHubAccountFeedback", 14);
    layout->addWidget(feedbackLabel_);

    auto buttons = new QHBoxLayout;
    connectButton_ = accountButton(dialog_, "PluginRuntimeGitHubAccountConnect", "githubAccount.connect");
    switchButton_ = accountButton(dialog_, "PluginRuntimeGitHubAccountSwitch", "githubAccount.switchAccount");
    confirmButton_ = accountButton(dialog_, "PluginRuntimeGitHubAccountConfirm", "githubAccount.confirmAccount");
    disconnectButton_ = accountButton(dialog_, "PluginRuntimeGitHubAccountDisconnect", "githubAccount.disconnect");
    confirmDisconnect_ = accountButton(dialog_, "PluginRuntimeGitHubAccountConfirmDisconnect", "githubAccount.confirmDisconnect");
    browserButton_ = accountButton(dialog_, "PluginRuntimeGitHubAccountBrowser", "githubAccount.openGitHub");
    closeButton_ = accountButton(dialog_, "PluginRuntimeGitHubAccountClose", "githubAccount.close");
    primaryButton(connectButton_);
    primaryButton(confirmButton_);
    primaryButton(browserButton_);
    buttons->setSpacing(8);
    buttons->addWidget(disconnectButton_);
    buttons->addStretch();
    buttons->addWidget(switchButton_);
    buttons->addWidget(closeButton_);
    buttons->addWidget(connectButton_);
    buttons->addWidget(browserButton_);
    buttons->addWidget(confirmButton_);
    buttons->addWidget(confirmDisconnect_);
    layout->addLayout(buttons);

    connect(connectButton_, &QPushButton::clicked, this, [this] { run(access_.begin); });
    connect(switchButton_, &QPushButton::clicked, this, [this] { run(access_.begin); });
    connect(confirmButton_, &QPushButton::clicked, this, [this] { run(access_.confirm); });
    connect(disconnectButton_, &QPushButton::clicked, this, [this] {
        reviewingDisconnect_ = true;
        presentDialog();
        closeButton_->setFocus();
    });
    connect(confirmDisconnect_, &QPushButton::clicked, this, [this] {
        refresh();
        if (!reviewingDisconnect_) return;
        reviewingDisconnect_ = false;
        run(access_.disconnect);
    });
    connect(copyButton_, &QPushButton::clicked, this, [this] {
        if (status_.state != State::Authorizing || status_.userCode.isEmpty()) return;
        QApplication::clipboard()->setText(status_.userCode);
        copyButton_->setText(desktopText("githubAccount.copied"));
    });
    connect(browserButton_, &QPushButton::clicked, this, [this] {
        if (status_.state != State::Authorizing || status_.userCode.isEmpty()) return;
        feedback_ = QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/login/device")))
            ? QString{} : desktopText("githubAccount.browserFailed");
        refresh();
    });
    connect(closeButton_, &QPushButton::clicked, this, [this] {
        if (!reviewingDisconnect_) return dialog_->reject();
        reviewingDisconnect_ = false;
        presentDialog();
        disconnectButton_->setFocus();
    });
    connect(dialog_, &QDialog::finished, this, [this] {
        reviewingDisconnect_ = false;
        if (open_) cancelLogin();
    });
}

void WorkbenchGitHubAccount::showDialog()
{
    if (!open_ || !access_.status) return;
    if (!dialog_) createDialog();
    refresh();
    if (!dialog_->isVisible()) dialog_->open();
    dialog_->raise();
    dialog_->activateWindow();
}

void WorkbenchGitHubAccount::refresh()
{
    if (!open_) return;
    auto next = access_.status();
    if (next.state != status_.state || next.login != status_.login || next.userCode != status_.userCode) {
        feedback_.clear();
        reviewingDisconnect_ = false;
    }
    status_ = std::move(next);
    auto profile = access_.profile ? access_.profile() : workbench::GitHubAccountProfile{};
    if (profile.avatar != profile_.avatar) avatar_ = decodeAvatar(profile.avatar);
    if (profile.pendingAvatar != profile_.pendingAvatar) pendingAvatar_ = decodeAvatar(profile.pendingAvatar);
    if (profile.pendingLogin != profile_.pendingLogin && !profile.pendingLogin.isEmpty()) feedback_.clear();
    profile_ = std::move(profile);

    const bool hasAccount = !status_.login.isEmpty();
    const auto login = hasAccount ? accountHandle(status_.login) : QString{};
    window_->setUserInfoCardTitle(hasAccount ? login : desktopText("workbench.notSignedIn"));
    window_->setUserInfoCardSubTitle(desktopText(hasAccount ? "githubAccount.title" : "workbench.userAccount"));
    settings_->setText(hasAccount ? login : desktopText("githubAccount.manage"));
    presentAvatars();
    if (dialog_) presentDialog();
}

/** @brief 浏览器授权、工作台确认与已保存登录分别展示，断开前明确显示所影响的账号。 */
void WorkbenchGitHubAccount::presentDialog()
{
    const bool connected = status_.state == State::Connected;
    const bool authorizing = status_.state == State::Authorizing;
    const bool hasCandidate = authorizing && access_.confirm && !profile_.pendingLogin.isEmpty();
    const bool hasCode = authorizing && !hasCandidate && !status_.userCode.isEmpty();
    const auto login = accountHandle(status_.login);
    QString caption;
    if (hasCandidate) caption = productText("githubAccount.reviewAccount", accountHandle(profile_.pendingLogin));
    else if (reviewingDisconnect_) caption = desktopText("githubAccount.disconnectNotice").arg(login);
    else if (connected) caption = desktopText("githubAccount.connected").arg(login);
    else if (hasCode) caption = access_.confirm ? desktopText("githubAccount.selectAndEnterCode") : productText("githubAccount.enterCode");
    else if (authorizing) caption = desktopText("githubAccount.waitingForCode");
    else if (status_.state == State::Unavailable) caption = desktopText("githubAccount.unavailable");
    else caption = desktopText("githubAccount.purpose");
    const auto title = reviewingDisconnect_ ? "githubAccount.reviewDisconnect" :
        connected ? "githubAccount.saved" : hasCandidate ? "githubAccount.review" :
        authorizing ? "githubAccount.authorize" : "workbench.notSignedIn";
    heading_->setText(desktopText(title));
    statusLabel_->setText(caption);
    if (codeLabel_->text() != status_.userCode) copyButton_->setText(desktopText("githubAccount.copyCode"));
    codeLabel_->setText(hasCode ? status_.userCode : QString{});
    codeRow_->setVisible(hasCode);
    const bool waiting = authorizing && !hasCandidate;
    progress_->setRange(0, waiting ? 0 : 100);
    progress_->setAccessibleName(heading_->text());
    progress_->setVisible(waiting);
    const auto feedback = feedback_.isEmpty() ? status_.error : feedback_;
    feedbackLabel_->setText(feedback);
    feedbackLabel_->setVisible(!feedback.isEmpty() && !reviewingDisconnect_);
    connectButton_->setVisible(status_.state == State::Disconnected);
    switchButton_->setVisible(connected && bool(access_.confirm) && !reviewingDisconnect_);
    confirmButton_->setVisible(hasCandidate);
    disconnectButton_->setVisible(connected && !reviewingDisconnect_);
    confirmDisconnect_->setVisible(reviewingDisconnect_);
    browserButton_->setVisible(hasCode);
    closeButton_->setText(desktopText(authorizing || reviewingDisconnect_ ? "githubAccount.cancel" : "githubAccount.close"));
    closeButton_->setDefault(connected);
    connectButton_->setDefault(status_.state == State::Disconnected);
    browserButton_->setDefault(hasCode);
    fitWorkbenchDialog(*dialog_, 456);
}

void WorkbenchGitHubAccount::presentAvatars()
{
    if (!open_) return;
    const auto current = !status_.login.isEmpty() && !avatar_.isNull() ? avatar_ : genericAvatar();
    window_->setUserInfoCardPixmap(current);
    if (!avatarLabel_) return;
    const bool pending = !profile_.pendingLogin.isEmpty();
    const auto& avatar = pending ? pendingAvatar_ : avatar_;
    const auto graphic = (!pending && status_.state != State::Connected) || avatar.isNull()
        ? githubMark(eTheme->getThemeMode()).pixmap(avatarSize, avatarSize) : avatar;
    avatarLabel_->setPixmap(graphic.scaled(avatarLabel_->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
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

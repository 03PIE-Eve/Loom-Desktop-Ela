#pragma once

#include "github_account_service.hpp"
#include <QObject>
#include <QPixmap>

class ElaDialog;
class ElaWindow;
class ElaProgressBar;
class QLabel;

namespace plugin_runtime::ui::detail {
class ActionButton;

struct GitHubAccountAccess {
    std::function<workbench::GitHubAccountStatus()> status;
    std::function<Result<void>()> begin, disconnect;
    std::function<void()> cancel;
    std::function<std::shared_ptr<void>(std::function<void()>)> observe;
    std::function<workbench::GitHubAccountProfile()> profile;
    std::function<Result<void>()> confirm;
};

class WorkbenchGitHubAccount final : public QObject {
public:
    explicit WorkbenchGitHubAccount(ElaWindow* window);
    void bind(ActionButton* settings, GitHubAccountAccess access);
    void close();

private:
    void showDialog();
    void createDialog();
    void refresh();
    void presentAvatars();
    void presentDialog();
    void run(const std::function<Result<void>()>& action);
    void cancelLogin();

    ElaWindow* window_;
    ActionButton* settings_ = nullptr;
    GitHubAccountAccess access_;
    std::shared_ptr<void> subscription_;
    workbench::GitHubAccountStatus status_;
    workbench::GitHubAccountProfile profile_;
    QPixmap avatar_, pendingAvatar_;
    QString feedback_;
    ElaDialog* dialog_ = nullptr;
    QLabel* heading_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    ElaProgressBar* progress_ = nullptr;
    QWidget* codeRow_ = nullptr;
    QLabel* avatarLabel_ = nullptr;
    QLabel* codeLabel_ = nullptr;
    QLabel* feedbackLabel_ = nullptr;
    ActionButton* connectButton_ = nullptr;
    ActionButton* switchButton_ = nullptr;
    ActionButton* confirmButton_ = nullptr;
    ActionButton* disconnectButton_ = nullptr;
    ActionButton* confirmDisconnect_ = nullptr;
    ActionButton* copyButton_ = nullptr;
    ActionButton* browserButton_ = nullptr;
    ActionButton* closeButton_ = nullptr;
    bool reviewingDisconnect_ = false;
    bool open_ = true;
};
}

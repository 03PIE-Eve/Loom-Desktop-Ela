/** @file extension_dialog_p.hpp
 * @brief 首页卡片共用的 Ela 详情窗口。目录和实例读取均由宿主提供。
 */
#pragma once
#include <plugin_runtime/qt/scheduler.hpp>
#include <plugin_runtime/ui/extensions.hpp>
#include "workbench_p.hpp"
#include "extension_catalog_p.hpp"
#include <QMap>
#include <QPointer>
#include <QObject>
#include <QSet>
#include <QSize>
#include <QStringList>
#include <atomic>
#include <optional>

class ElaDialog;
class ElaMenu;
class ElaPushButton;
class ElaProgressBar;
class ElaText;
class ElaToolButton;
class QBoxLayout;
class QCheckBox;
class QDialog;
class QPlainTextEdit;
class QScrollArea;
class QTabWidget;
class QTextEdit;
class QWidget;

namespace plugin_runtime::ui::detail {
class ExtensionFacts;
class ExtensionReadmeView;
class ExtensionIntroduction;
class ExtensionFeaturesView;
class ExtensionPackageControl;
class FixedDiagnosticsTabs;
class KeyboardToggleSwitch;
struct ExtensionWorkspace;

class ExtensionDialog final : public QObject {
public:
    using Workspace = std::function<ExtensionWorkspace(const QString& plugin)>;
    using Present = std::function<Result<void>(ExtensionAction, const QString& plugin, const QString& instance)>;
    using InstancePower = std::function<Result<void>(const QString& plugin, const QString& key, bool enabled, std::uint64_t revision)>;
    ExtensionDialog(std::shared_ptr<qt::QtScheduler> scheduler, std::shared_ptr<ExtensionControls> controls,
                    Workspace workspace, Present present, InstancePower power, std::function<void()> changed, QWidget* owner,
                    QString updateStateFile = {}, std::function<Task<qint64>(QString)> repositoryStars = {});
    ~ExtensionDialog() override;
    void openItem(const QString& moduleId, const QString& instanceKey = {});
    Result<void> requestAction(const QString& moduleId, ExtensionAction action);
    /** @brief 预览同一文件夹中的候选，提交仍逐项使用管理器的已审阅接口。 */
    Result<void> reviewUpdates(const QStringList& ids);
    /** @brief 从宿主取得成员归属与依赖，文件夹只约束用户看到的选择。 */
    Result<void> manageSuite(const QStringList& ids, QAction* layout);
    SuiteAccess suites;
    void choosePackage(const QString& expectedId = {}, bool catalogInstall = false);
    void chooseGitHub();
    QMap<QString, QString> projectCardUpdates(std::vector<ExtensionItem>& inventory);
    bool hasPackageUpdates() const { return !packageOperations_.isEmpty() || !groupReview_.isNull(); }
    /** @brief 管理器下线时撤销本代审阅、下载及详情入口。 */
    void managerOffline();
    void syncInventory(const std::vector<ExtensionItem>& inventory);
    std::function<void(const QString&)> categorySelected;
    std::function<void(const QMap<QString, QString>&)> organizeInstalled;
    QString visibleWorkspacePlugin() const;
    void refreshWorkspace(const QString& plugin, const ExtensionWorkspace& workspace);
private:
    class GroupReview;
    class SuiteReviewDialog;
    /** @brief 更新与组合操作共用窗口互斥、离线处置和自动更新屏障。 */
    Result<void> openGroupReview(const std::function<QDialog*(const std::vector<ExtensionItem>&)>& create);
    QPointer<QDialog> groupReview_;
    struct PackageOperation {
        ExtensionUpdate progress;
        std::shared_ptr<std::atomic_bool> cancelled;
        std::optional<ExtensionPreview> review;
    };
    struct RemovalReview {
        QString id;
        QString hash;
        ExtensionAction action;
    };
    struct InstancePage {
        HomePlugin instance;
        QWidget* page = nullptr;
        ElaText *identity = nullptr, *state = nullptr;
        ElaPushButton *power = nullptr, *configure = nullptr, *logs = nullptr;
    };
    bool eventFilter(QObject* watched, QEvent* event) override;
    /** @brief 在原有详情窗口中只读查看配套包，所有安装选择仍归主包所有。 */
    const ExtensionPreview* displayedPreview() const;
    const ExtensionItem* displayedItem() const;
    void showCompanion(std::optional<std::size_t> index);
    void updateIcon();
    void resetPresentation();
    /** @brief 只在打开详情窗口时按主窗口和可用屏幕定位。 */
    void placeWindow();
    void showWindow();
    void reloadItem(QString id, bool committed = false);
    void applyInventory(const QString& id, const std::vector<ExtensionItem>& inventory, bool committed = false);
    void previewFile(const QString& path, const QString& expectedId, const QString& legacyPlugin, bool catalogInstall);
    void findGitHub(const QString& url, const QString& catalogId = {});
    /** @brief 首帧绘制完毕后再通过宿主读取发布元数据。 */
    void readGitHub(const QString& url);
    /** @brief 选中发布仅开放下载操作，显式点击后才请求归档。 */
    void offerDownload(const ExtensionRelease& release);
    void previewGitHub(ExtensionRelease release, bool catalogInstall);
    void showCompanions();
    /** @brief 只标记用户选中的新装项，不移动已装、复用或未选的成员。 */
    QMap<QString, QString> newApplications() const;
    void completePreview(quint64 ticket, const Result<ExtensionPreview>& result, const QString& expectedId,
                         const QString& legacyPlugin, std::function<void()> retry);
    bool startReading(const QString& message);
    void cancelReading();
    bool packageActionsBusy(ExtensionAction action) const;
    bool canOfferAutomaticUpdates(const ExtensionItem* item) const;
    std::optional<ExtensionRelease> availablePackageUpdate(const ExtensionItem& installed) const;
    void setAutomaticUpdates(bool enabled);
    void queueAutomaticUpdates();
    void runAutomaticUpdates();
    const PackageOperation* selectedUpdate() const;
    PackageOperation* findPackageUpdate(const QString& id, const std::shared_ptr<std::atomic_bool>& cancelled);
    void startPackageUpdate(const ExtensionItem& installed, const ExtensionRelease& release, bool automatic);
    void installNextPackage();
    void finishPackageUpdate(const QString& id, const Result<void>& result);
    void rememberUpdatedChangelog(const QString& id, const QString& version);
    void acknowledgeShownChangelog();
    void discardUpdatedChangelogs(const QMap<QString, QString>& entries);
    void notifyPackageProgress();
    void showDownloadProgress(qint64 received, qint64 total);
    void dispatch(ExtensionAction action);
    void presentWorkspaceAction(ExtensionAction action, const QString& plugin, const QString& path);
    void submit(ExtensionAction action, const QString& id, const QString& path, const QString& digest);
    /** @brief 只有未找到兼容发行时，目录才将本地选择器作为明确的后续操作。 */
    void showFailure(const ErrorInfo& error, std::function<void()> retry, QString retryLabel = {});
    void clearFeedback();
    void render();
    void renderRepositoryStars(const ExtensionItem* item);
    void readRepositoryStars(const QString& id, quint64 request);
    void renderActions();
    QString workspacePlugin() const;
    void renderFeatures(const ExtensionItem* item, const ExtensionWorkspace& workspace);
    void renderInstances(const ExtensionWorkspace& workspace);
    void changeInstancePower(const QString& key);
    void openInstanceAction(ExtensionAction action, const QString& key);
    bool offers(ExtensionAction action) const;
    bool allowsRemoval(ExtensionAction action) const;
    QString removalCaption(ExtensionAction action) const;
    std::shared_ptr<qt::QtScheduler> scheduler_;
    std::shared_ptr<ExtensionControls> controls_;
    Workspace workspace_;
    Present present_;
    InstancePower instancePower_;
    std::function<void()> changed_;
    std::function<Task<qint64>(QString)> repositoryStars_;
    QString starsKey_;
    quint64 starsRequest_ = 0;
    std::optional<ExtensionItem> item_;
    std::optional<ExtensionSource> source_;
    std::optional<ExtensionPreview> preview_;
    std::optional<std::size_t> companion_;
    // 保存完整的重新审阅入口，避免失败重试丢失目录身份或既有引用。
    std::function<void()> repeatPreview_;
    QMap<QString, PackageOperation> packageOperations_;
    QString installingPackage_;
    std::optional<RemovalReview> removal_;
    std::function<void()> retry_;
    QString retryLabel_;
    std::shared_ptr<std::atomic_bool> cancelled_;
    ExtensionAction packageAction_ = ExtensionAction::Uninstall;
    std::optional<ExtensionAction> contextAction_;
    QString message_, instanceKey_;
    std::function<void()> afterPaint_;
    QString updateStateFile_;
    QSet<QString> automaticUpdates_;
    QMap<QString, QString> attemptedUpdates_;
    QMap<QString, QString> updatedChangelogs_;
    QSize ownerSize_;
    // Manual previews follow the presentation; an installed package update spans presentations.
    quint64 presentation_ = 0;
    bool reading_ = false, applying_ = false, pickingPackage_ = false, automaticUpdatesQueued_ = false;
    ElaDialog* window_;
    QTabWidget* tabs_;
    FixedDiagnosticsTabs* instanceTabs_;
    QWidget* management_;
    QScrollArea* reviewPage_;
    QTextEdit* review_;
    ElaText *icon_, *title_, *metadata_, *summary_, *status_, *scope_, *noInstances_;
    QWidget *metadataRow_, *headerActions_;
    ElaToolButton* back_;
    QPlainTextEdit* impact_;
    QWidget* companions_ = nullptr;
    QPointer<QCheckBox> organize_;
    ElaText* stars_;
    ExtensionIntroduction* body_;
    ExtensionReadmeView* changelog_;
    ExtensionFeaturesView* features_;
    ExtensionFacts* facts_;
    QMap<QString, InstancePage> instancePages_;
    KeyboardToggleSwitch* primary_;
    QCheckBox* autoUpdate_;
    ExtensionPackageControl* packageControl_;
    ElaPushButton *package_, *packageOptions_, *contextButton_, *download_, *confirm_, *cancel_;
    ElaPushButton *retryButton_, *logButton_, *add_, *logs_;
    QBoxLayout* feedback_;
    ElaProgressBar* downloadProgress_;
    ElaToolButton* more_;
    ElaMenu *packageMenu_, *menu_;
};
}

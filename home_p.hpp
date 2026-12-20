/** @file home_p.hpp
 * @brief 单一扩展列表与会话抽屉，操作由宿主重新校验。
 */
#pragma once
#include "workbench_p.hpp"
#include <QWidget>
#include <QMap>
#include <QPointer>
#include <QVariantAnimation>
#include <functional>
#include <vector>
class QActionGroup;
class ElaFlowLayout;
class ElaLineEdit;
class ElaScrollPageArea;
class ElaText;
class QBoxLayout;
class ElaPushButton;
class QScrollArea;
class QToolButton;
namespace plugin_runtime::ui::detail {
class StartBackdrop;
class ExtensionApps;
/** @brief 首页只保存插件值快照及宿主操作，不持有插件工厂或上下文。 */
class HomePage final : public QWidget {
public:
    /** @brief 复用 Ela 背景卡、流布局和区域组件创建首页。 */
    HomePage();
    /** @brief 绑定可打开的会话视图，保持列表筛选与排序。 */
    void attach(QWidget* view, std::function<bool()> available);
    /** @brief 解绑当前视图并回到同一列表。 */
    void detach(QWidget* view);
    /** @brief 在绑定仍有效时打开会话。 */
    bool reveal(QWidget* view);
    /** @brief 定位指定业务实例所在的卡片或实例灯。 */
    void focusInstance(const QString& key);
    /** @brief 展开并聚焦搜索框，可从详情传入目录中的分类。 */
    void focusExtensions(const QString& category = {});
    /** @brief 用户主动选择时，仅为已读回的本次新装应用提供建组入口。 */
    void organizeInstalled(const QMap<QString, QString>& packages);
    /** @brief 记录扩展目录与宿主权限，随后由 setPlugins 合并实例快照。 */
    void setExtensions(std::vector<ExtensionItem> inventory, bool canRestart, QMap<QString, QString> unreadChangelogs,
                       std::function<void(const QString&, const QString&)> showDetails,
                       std::function<Result<void>(const QString&, ExtensionAction)> requestAction,
                       std::function<Result<void>(const QStringList&)> reviewUpdates = {});
    /** @brief 增量更新卡片，未变化的实例保持悬停、布局和焦点。 */
    void setPlugins(const std::vector<HomePlugin>& plugins,
                    std::function<Result<void>(const QString&, bool, std::uint64_t)> power,
                    std::function<void(const std::function<void()>&)> access,
                    std::function<Result<void>(const QString&, bool)> manage);

private:
    /** @brief 调整抽屉、搜索栏和滚动区域。 */
    void resizeEvent(QResizeEvent* event) override;
    /** @brief Esc 优先收起搜索，再返回会话。 */
    void keyPressEvent(QKeyEvent* event) override;
    /** @brief 恢复扩展列表及其工具栏。 */
    void showPlugins(bool focus);
    /** @brief 切换抽屉时从当前位置接续，卸载或减少动效时立即就位。 */
    void moveDrawer(bool animate);
    /** @brief 按当前搜索状态和窗口的减少动效偏好展开或收起搜索框。 */
    void moveSearch(bool open);
    /** @brief 按窗口宽度将搜索框布置在放大镜与加号之间或工具栏下一行。 */
    void positionSurfaces();
    StartBackdrop* backdrop_ = nullptr;
    QToolButton* drawer_ = nullptr;
    QWidget* controls_ = nullptr;
    QToolButton* filter_ = nullptr;
    QToolButton* category_ = nullptr;
    QActionGroup* sort_ = nullptr;
    QAction* appLayout_ = nullptr;
    ExtensionApps* apps_ = nullptr;
    ExtensionApps* catalog_ = nullptr;
    bool orderDirty_ = false;
    QWidget* searchBar_ = nullptr;
    QVariantAnimation searchMotion_;
    double searchProgress_ = 0.;
    QScrollArea* plugins_ = nullptr;
    QPointer<QWidget> view_;
    std::function<bool()> available_;
    bool browsing_ = true;
    QVariantAnimation drawerMotion_;
    double drawerProgress_ = 1.;
    /** @brief 复用同一组卡片，在当前安装范围内应用关键词或分类。 */
    void applyExtensionFilter(bool layoutChanged);
    /** @brief 按目录时间稳定排列已有布局项，保留实例和控件。 */
    void orderCards();
    /** @brief 打开单个扩展详情或定位工作区实例。 */
    void openCard(const QString& extension, const QString& instance, bool configure = false);
    /** @brief 把操作交给宿主，继续使用原有确认流程。 */
    void requestCardAction(const QString& id, ExtensionAction action);
    /** @brief 宿主访问期间允许同步重入，返回后只更新仍存在的错误提示。 */
    void dispatchRequest(std::function<Result<void>()> request);
    QPointer<QWidget> cards_;
    QPointer<ElaText> count_;
    QPointer<QWidget> empty_;
    ElaLineEdit* search_ = nullptr;
    ElaText* noMatches_ = nullptr;
    ElaPushButton* add_ = nullptr;
    QWidget* installCard_ = nullptr;
    QBoxLayout* emptyRow_ = nullptr;
    QPointer<ElaText> error_;
    ElaFlowLayout* flow_ = nullptr;
    QMap<QString, QPointer<ElaScrollPageArea>> items_;
    std::function<Result<void>(const QString&, bool, std::uint64_t)> power_;
    std::function<void(const std::function<void()>&)> access_;
    std::function<Result<void>(const QString&, bool)> manage_;
    std::vector<ExtensionItem> extensions_;
    bool canRestart_ = true;
    QMap<QString, QString> unreadChangelogs_;
    std::function<void(const QString&, const QString&)> showDetails_;
    std::function<Result<void>(const QString&, ExtensionAction)> requestExtensionAction_;
};
} // namespace plugin_runtime::ui::detail

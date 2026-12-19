/** @file home_p.hpp
 * @brief Example 风格首页和状态卡片，电源操作由宿主重新校验。
 */
#pragma once
#include "workbench_p.hpp"
#include <QWidget>
#include <QMap>
#include <QPointer>
#include <QVariantAnimation>
#include <functional>
#include <vector>
class ElaComboBox;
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
/** @brief 首页只保存插件值快照及宿主操作，不持有插件工厂或上下文。 */
class HomePage final : public QWidget {
public:
    /** @brief 复用 Ela 背景卡、流布局和区域组件创建首页。 */
    HomePage();
    void attach(QWidget* view, std::function<bool()> available);
    void detach(QWidget* view);
    bool reveal(QWidget* view);
    void focusInstance(const QString& key);
    void focusExtensions(const QString& category = {});
    void setExtensions(std::vector<ExtensionItem> inventory, bool canRestart, QMap<QString, QString> unreadChangelogs,
                       std::function<void(const QString&, const QString&)> showDetails,
                       std::function<Result<void>(const QString&, ExtensionAction)> requestAction);
    /** @brief 增量更新卡片，未变化的实例保持悬停、布局和焦点。 */
    void setPlugins(const std::vector<HomePlugin>& plugins,
                    std::function<Result<void>(const QString&, bool, std::uint64_t)> power,
                    std::function<void(const std::function<void()>&)> access,
                    std::function<Result<void>(const QString&, bool)> manage);

private:
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void showPlugins(bool focus);
    /** @brief 切换抽屉时从当前位置接续，卸载或减少动效时立即就位。 */
    void moveDrawer(bool animate);
    bool offersOverview() const;
    /** @brief 概览只改变扩展卡片的展示密度，完整管理器继续拥有所有写操作。 */
    void selectExtensionView(bool detailed);
    void positionSurfaces();
    StartBackdrop* backdrop_ = nullptr;
    QToolButton* drawer_ = nullptr;
    QWidget* controls_ = nullptr;
    QWidget* overviewTools_ = nullptr;
    QToolButton* overviewSwitch_ = nullptr;
    bool detailed_ = false;
    QScrollArea* plugins_ = nullptr;
    QPointer<QWidget> view_;
    std::function<bool()> available_;
    bool browsing_ = true;
    QVariantAnimation drawerMotion_;
    double drawerProgress_ = 1.;
    void applyExtensionFilter(bool layoutChanged);
    void openCard(const QString& extension, const QString& instance, bool configure = false);
    void requestCardAction(const QString& id, ExtensionAction action);
    QPointer<QWidget> cards_;
    QPointer<ElaText> count_;
    QPointer<QWidget> empty_;
    ElaComboBox* category_ = nullptr;
    ElaLineEdit* search_ = nullptr;
    ElaText* noMatches_ = nullptr;
    ElaPushButton* add_ = nullptr;
    ElaPushButton* install_ = nullptr;
    QWidget* installCard_ = nullptr;
    QBoxLayout* bannerRow_ = nullptr;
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

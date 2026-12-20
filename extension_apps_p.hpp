/** @file extension_apps_p.hpp
 * @brief 应用图标与用户文件夹只投影首页已有的扩展快照。
 */
#pragma once
#include <plugin_runtime/ui/extensions.hpp>
#include <QJsonObject>
#include <QMap>
#include <QWidget>
#include <functional>

class QAction;
class QGridLayout;
class QLabel;
class QToolButton;
namespace plugin_runtime::ui::detail {
class AppTile;

/** @brief 共享卡片和应用的图标解码与高分屏采样，缺少图标时使用同一配色。 */
QPixmap extensionArtwork(const QString& id, const QByteArray& png, int side, qreal scale);
/** @brief 验证文件夹名称与模块归属，拒绝重复成员和含控制字符的名称。 */
bool validExtensionFolders(const QJsonValue& folders);

/** @brief 用同一组操作打开详情或请求宿主审阅，文件夹没有独立的安装权限。 */
class ExtensionApps final : public QWidget {
public:
    /** @brief 复用菜单动作的选中状态和布局数据，所有权留在首页。 */
    ExtensionApps(QAction* preference, QWidget* parent);
    /** @brief 输入已筛选且已排序的成员，不保存外部指针。 */
    void sync(const std::vector<const ExtensionItem*>& ordered, bool search, bool canRestart);
    /** @brief 定位实例所属应用，必要时打开文件夹。 */
    QWidget* reveal(const QString& id);
    /** @brief 返回当前偏好里的文件夹名称，供首页搜索用。 */
    QString folderFor(const QString& id) const;
    /** @brief 联装和手动整理共用命名入口。确认时重新检查成员，写入成功后才切换布局。 */
    void nameFolder(QStringList ids, QString previous = {}, std::function<bool()> current = {},
                    std::function<void()> created = {});
    std::function<void(const QString&)> inspect;
    std::function<void(const QStringList&)> review;
    std::function<void(const QStringList&, QAction*)> manage;
    std::function<void(const QString&, ExtensionAction)> request;

protected:
    /** @brief 按可用宽度重排，同一模块的按钮保持不变。 */
    void resizeEvent(QResizeEvent* event) override;
    /** @brief 仅为展开的文件夹投影一层跟随主题的底纹。 */
    void paintEvent(QPaintEvent* event) override;
private:
    /** @brief 切换当前展开的文件夹，显示全部成员的单独操作。 */
    void expand(const QString& name, bool changed = false);
    /** @brief 按可用宽度放置图标及展开区。 */
    void arrange();
    /** @brief 在最新偏好上提交一个纯排列变化，清理移空的文件夹。 */
    bool move(const QStringList& ids, const QString& destination);
    /** @brief 为当前扩展或文件夹提供键盘和鼠标共用的菜单。 */
    void showActions(AppTile* tile, const QPoint& position);
    QAction* preference_;
    QGridLayout* grid_;
    QWidget* heading_;
    QLabel* caption_;
    QToolButton* menu_;
    QMap<QString, AppTile*> apps_, folders_;
    QList<AppTile*> top_, inside_;
    QString expanded_;
    bool searching_ = false;
    bool canRestart_ = false;
    int columns_ = 0;
};
} // namespace plugin_runtime::ui::detail

/** @file extension_apps_p.hpp
 * @brief 桌面应用、文件夹和未安装目录共享同一次宿主快照。
 */
#pragma once
#include "workbench_p.hpp"
#include <QJsonObject>
#include <QPointer>
#include <QWidget>

class QAction;
class QGridLayout;
class QLabel;
class QMenu;
class QScrollArea;
class QTimer;
class QToolButton;

namespace plugin_runtime::ui::detail {
class AppTile;
class InstallTile;

/** @brief 模块按实例聚合，没有扩展身份的独立实例仍保留原来的管理权限。 */
struct HomeEntry {
    ExtensionItem item;
    std::vector<HomePlugin> instances;
    QString unread;
    bool independent = false;
    bool catalog = false;
    /** @brief 目录候选和仅剩工作区引用的项共用未安装页。 */
    bool uninstalled() const;
    /** @brief 搜索标题、发布者、模块、实例和当前文件夹。 */
    bool matches(const QString& query, const QString& folder) const;
};

/** @brief 共享图标解码和高分屏采样，空图标按标识生成固定配色。 */
QPixmap extensionArtwork(const QString& id, const QByteArray& png, int side, qreal scale);
/** @brief 首页工具栏、图标与目录复用同一套弹出菜单样式。 */
QMenu* extensionMenu(QWidget* parent, const char* name, const QString& title = {});
/** @brief 快捷操作的图形提示，移除操作使用警示色。 */
QIcon actionSymbol(ElaIconType::IconName icon, bool danger = false);
/** @brief 拒绝重复归属和含控制字符的名称。 */
bool validExtensionFolders(const QJsonValue& folders);
/** @brief 顺序中只能出现唯一的非空标识。 */
bool validAppOrder(const QJsonValue& order);

/** @brief 安装目录只派发显式审阅请求，不保存网络响应或安装授权。 */
class ExtensionCards final : public QWidget {
public:
    /** @brief 两个导入按钮在宿主绑定管理服务前也必须存在。 */
    explicit ExtensionCards(QWidget* parent);
    /** @brief 复用同一批卡片，在导入入口后排列命中项。 */
    bool sync(const std::vector<const HomeEntry*>& entries, const QString& query, bool active);
    /** @brief 定位缺失引用。 */
    QWidget* find(const QString& id) const;
    std::function<void(const QString&)> inspect;
    std::function<void(const QString&, ExtensionAction)> request;
protected:
    /** @brief 只在每行卡片数量变化时重排。 */
    void resizeEvent(QResizeEvent* event) override;
private:
    /** @brief 首格和所有安装项使用完全相同的行列间距。 */
    void arrange();
    QGridLayout* grid_;
    QWidget* import_;
    QMap<QString, InstallTile*> tiles_;
    QList<QWidget*> shown_;
    int columns_ = 0;
};

/** @brief 已安装应用的唯一布局。文件夹只表达位置，安装和运行权限仍由宿主决定。 */
class ExtensionApps final : public QWidget {
public:
    /** @brief 文件夹、手动顺序、排序模式由桌面偏好统一保存。 */
    ExtensionApps(QAction* folders, QAction* order, QAction* manual, QScrollArea* viewport, QWidget* parent);
    /** @brief 目录刷新时复用按钮。搜索只改变排列和可见性。 */
    bool sync(const std::vector<const HomeEntry*>& entries, const QString& query, bool active, bool canRestart);
    /** @brief 必要时展开目标所在的文件夹。 */
    QWidget* reveal(const QString& id);
    /** @brief 查找当前偏好中模块的归属。 */
    QString folderFor(const QString& id) const;
    /** @brief 联装和手动建组共用同一命名和成员复核入口。 */
    void nameFolder(QStringList ids, QString previous = {}, std::function<bool()> current = {},
                    std::function<void()> created = {});
    /** @brief 先结束手势，再收起文件夹。 */
    bool escape();
    /** @brief 分享宿主详情入口，实例定位与配置走现有路径。 */
    std::function<void(const QString&, const QString&, bool)> inspect;
    std::function<void(const QString&, bool, std::uint64_t)> power;
    std::function<void(const QStringList&)> review;
    std::function<void(const QStringList&, QAction*)> manage;
    std::function<void(const QString&, ExtensionAction)> request;
    std::function<void(const QPoint&)> backgroundMenu;

protected:
    /** @brief 按宽度换行，保持原按钮及其焦点。 */
    void resizeEvent(QResizeEvent* event) override;
    /** @brief 绘制展开文件夹的底纹。 */
    void paintEvent(QPaintEvent* event) override;
    /** @brief 空白处收起文件夹。 */
    void mousePressEvent(QMouseEvent* event) override;
    /** @brief 在空白处提供桌面排列菜单。 */
    void contextMenuEvent(QContextMenuEvent* event) override;
    /** @brief 离开页面时撤销未完成的拖动。 */
    void hideEvent(QHideEvent* event) override;
private:
    friend class AppTile;
    /** @brief 一次仅展开一个文件夹。 */
    void expand(const QString& name, bool changed = false);
    /** @brief 文件夹展开区域紧跟当前行。 */
    void arrange();
    /** @brief 组件稳定标识按显示顺序展开为模块序列。 */
    QStringList sequence() const;
    /** @brief 从当前显示顺序转为手动排列，保留暂时缺席的应用位置。 */
    void saveSequence(QStringList order);
    /** @brief 一次提交顺序和归属，移除空文件夹。 */
    bool move(const QStringList& ids, const QString& destination, QStringList order = {});
    /** @brief 打开针对当前快照的快捷菜单。 */
    void showActions(AppTile* tile, const QPoint& position);
    /** @brief 生成菜单与提交前共用当前宿主授权。 */
    bool available(const ExtensionItem& item, ExtensionAction action) const;
    /** @brief 处理相邻移动或焦点导航。 */
    void navigate(AppTile* tile, int offset, bool reorder);
    /** @brief 以相邻块为边界插入，文件夹作为整体参与排序。 */
    void insert(AppTile* from, AppTile* target, bool after, bool inside);
    /** @brief 只传递本窗口的控件身份，拖动期间不向系统剪贴板写入插件数据。 */
    void drag(AppTile* source, const QPoint& position);
    /** @brief 取消或提交最后一次命中。 */
    void finish(bool commit);
    QAction *preference_, *order_, *manual_;
    QScrollArea* viewport_;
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
    QLabel* ghost_;
    QTimer* scroll_;
    AppTile *dragged_ = nullptr, *target_ = nullptr;
    QPoint pointer_;
    bool insideDrop_ = false;
};
} // namespace plugin_runtime::ui::detail

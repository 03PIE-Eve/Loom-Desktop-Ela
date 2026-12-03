#ifndef ELAWORKSPACE_ELAWIDGETTOOLS_PRIVATE_ELANAVIGATIONBARPRIVATE_H_
#define ELAWORKSPACE_ELAWIDGETTOOLS_PRIVATE_ELANAVIGATIONBARPRIVATE_H_

#include "ElaPropertyMacro.h"
#include "ElaSuggestBox.h"
#include "ElaWidgetToolsDef.h"
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <functional>
class QLayout;
class ElaMenu;
class QVBoxLayout;
class QHBoxLayout;
class QLinearGradient;
class QPropertyAnimation;

class ElaNavigationBar;
class ElaNavigationNode;
class ElaNavigationModel;
class ElaNavigationView;
class ElaInteractiveCard;

class ElaBaseListView;
class ElaFooterModel;
class ElaFooterDelegate;
class ElaIconButton;
class ElaToolButton;
class ElaNavigationBarPrivate : public QObject
{
    Q_OBJECT
    ELA_PIMPL_D(ElaNavigationBar)
    ELA_PROPERTY_D(bool, IsTransparent)
    ELA_PROPERTY_D(bool, IsAllowPageOpenInNewWindow)
    ELA_PROPERTY_D(bool, IsRouteHistoryEnabled)
    ELA_PROPERTY_D(int, NavigationBarWidth)
    ELA_PROPERTY(int, NavigationViewWidth);
    ELA_PROPERTY(int, UserButtonSpacing);

public:
    std::function<bool(const QString&)> navigationGuard;
    explicit ElaNavigationBarPrivate(QObject* parent = nullptr);
    ~ElaNavigationBarPrivate() override;
    Q_SLOT void onNavigationOpenNewWindow(const QString& nodeKey);

    //核心跳转逻辑
    void onTreeViewClicked(const QModelIndex& index, bool isLogRoute = true, bool isRouteBack = false);
    void onFooterViewClicked(const QModelIndex& index, bool isLogRoute = true, bool isRouteBack = false);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    friend class ElaNavigationView;
    friend class ElaNavigationStyle;
    ElaThemeType::ThemeMode _themeMode;
    QList<ElaSuggestBox::SuggestData> _suggestDataList;
    mutable QList<ElaSuggestBox::SuggestData> _presentedSuggestDataList;
    bool _refreshingPresentation{false};
    QMap<QString, const QMetaObject*> _pageMetaMap;
    QMap<QString, int> _pageNewWindowCountMap;
    QMap<QString, ElaMenu*> _compactMenuMap;
    QMap<QString, QString> _expanderTargets;
    QVBoxLayout* _userCardLayout{nullptr};
    QVBoxLayout* _userButtonLayout{nullptr};

    ElaIconButton* _userButton{nullptr};
    ElaNavigationModel* _navigationModel{nullptr};
    ElaNavigationView* _navigationView{nullptr};
    ElaBaseListView* _footerView{nullptr};
    QPointer<QWidget> _footerWidget;
    ElaFooterModel* _footerModel{nullptr};
    ElaFooterDelegate* _footerDelegate{nullptr};
    ElaInteractiveCard* _userCard{nullptr};
    bool _isShowUserCard{true};

    QStringList _lastExpandedNodeKeys;

    QPointer<QPropertyAnimation> _navigationBarWidthAnimation;
    ElaNavigationType::NavigationDisplayMode _currentDisplayMode{ElaNavigationType::NavigationDisplayMode::Maximal};
    void _initNodeModelIndex(const QModelIndex& parentIndex);
    void _resetNodeSelected();
    void _expandSelectedNodeParent();
    void _expandOrCollapseExpanderNode(ElaNavigationNode* node, bool isExpand);

    void _addStackedPage(QWidget* page, QString pageKey);
    void _addFooterPage(QWidget* page, QString footKey);
    /** @brief 菜单只保存稳定页面键，触发时重新查找当前模型节点。 */
    void _addCompactPageAction(ElaNavigationNode* node);
    /** @brief 撤页时同步删除菜单入口及空菜单，防止旧入口与节点地址复用。 */
    void _pruneCompactMenus();

    void _raiseNavigationBar();
    void _smoothScrollNavigationView(const QModelIndex& index);

    void _doComponentAnimation(ElaNavigationType::NavigationDisplayMode displayMode, bool isAnimation);
    void _handleNavigationExpandState(bool isSave);
    void _resetLayout();

    void _doNavigationBarWidthAnimation(ElaNavigationType::NavigationDisplayMode displayMode, bool isAnimation);
    void _doNavigationViewWidthAnimation(bool isAnimation);
    void _doUserButtonAnimation(bool isCompact, bool isAnimation);
};

#endif // ELAWORKSPACE_ELAWIDGETTOOLS_PRIVATE_ELANAVIGATIONBARPRIVATE_H_



#include "ElaNavigationBar.h"
#include <utility>

#include "ElaBaseListView.h"
#include "ElaFooterDelegate.h"
#include "ElaFooterModel.h"
#include "ElaIconButton.h"
#include "ElaInteractiveCard.h"
#include "ElaMenu.h"
#include "ElaNavigationModel.h"
#include "ElaNavigationNode.h"

#include "ElaNavigationView.h"
#include "ElaSuggestBox.h"
#include "ElaTheme.h"
#include "ElaToolButton.h"
#include "private/ElaNavigationBarPrivate.h"
#include "private/ElaSuggestBoxPrivate.h"
#include <QEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QPropertyAnimation>
#include <QResizeEvent>
#include <QScroller>
#include <QSignalBlocker>
#include <QVBoxLayout>
ELA_PROPERTY_Q_CPP(ElaNavigationBar, bool, IsTransparent)
ELA_PROPERTY_Q_CPP(ElaNavigationBar, bool, IsAllowPageOpenInNewWindow)
ELA_PROPERTY_Q_CPP(ElaNavigationBar, bool, IsRouteHistoryEnabled)
void ElaNavigationBar::setExpanderNavigationTarget(const QString& groupKey, const QString& pageKey)
{
    Q_D(ElaNavigationBar);
    if (pageKey.isEmpty()) d->_expanderTargets.remove(groupKey);
    else d->_expanderTargets.insert(groupKey, pageKey);
}

void ElaNavigationBar::clearNavigationSelection()
{
    Q_D(ElaNavigationBar);
    QSignalBlocker mainBlocked(d->_navigationView->selectionModel());
    QSignalBlocker footerBlocked(d->_footerView->selectionModel());
    d->_navigationModel->setSelectedNode(nullptr);
    d->_navigationModel->setSelectedExpandedNode(nullptr);
    d->_footerModel->setSelectedNode(nullptr);
    d->_navigationView->selectionModel()->clear();
    d->_footerView->selectionModel()->clear();
    d->_navigationView->viewport()->update();
    d->_footerView->viewport()->update();
}

bool ElaNavigationBar::isNodePresentable(const QString& key) const
{
    Q_D(const ElaNavigationBar);
    auto node = d->_navigationModel->getNavigationNode(key);
    if (!node)
        node = d->_footerModel->getNavigationNode(key);
    return node && node->isPresentable();
}

bool ElaNavigationBar::nodeUsesPresentation(const QString& key) const
{
    Q_D(const ElaNavigationBar);
    auto node = d->_navigationModel->getNavigationNode(key);
    return node && node->usesPresentation();
}

QModelIndex ElaNavigationBar::getNavigationNodeIndex(const QString& key) const
{
    Q_D(const ElaNavigationBar);
    return d->_navigationModel->getNavigationNodeIndex(key);
}

void ElaNavigationBar::refreshNavigationPresentation()
{
    Q_D(ElaNavigationBar);
    if (d->_refreshingPresentation)
        return;
    const QPointer<ElaNavigationBar> alive(this);
    d->_refreshingPresentation = true;
    d->_navigationModel->refreshPresentation();
    if (!alive)
        return;
    d->_initNodeModelIndex({});
    for (auto menu : d->_compactMenuMap)
        for (auto action : menu->actions())
            action->setVisible(isNodePresentable(action->data().toString()));
    d->_resetNodeSelected();
    if (!alive)
        return;
    d->_refreshingPresentation = false;
    d->_navigationView->viewport()->update();
}

ElaNavigationBar::ElaNavigationBar(QWidget* parent)
    : QWidget{parent}, d_ptr(new ElaNavigationBarPrivate())
{
    Q_D(ElaNavigationBar);
    d->q_ptr = this;
    d->_pIsAllowPageOpenInNewWindow = true;
    d->_pIsRouteHistoryEnabled = true;
    d->_pNavigationBarWidth = 300;
    setFixedWidth(300);
    d->_pIsTransparent = true;

    //用户卡片
    d->_userCard = new ElaInteractiveCard(this);
    d->_userCard->setMinimumWidth(0);
    d->_userCard->setCardPixmap(QPixmap(":/include/Image/DefaultAvatar.png"));
    d->_userCard->setTitle("Ela Tool");
    d->_userCard->setSubTitle("Liniyous@gmail.com");
    connect(d->_userCard, &ElaInteractiveCard::clicked, this, &ElaNavigationBar::userInfoCardClicked);
    d->_userButton = new ElaIconButton(QPixmap(":/include/Image/DefaultAvatar.png"), this);
    d->_userButton->setFixedSize(36, 36);
    d->_userButton->setVisible(false);
    d->_userButton->setBorderRadius(8);
    d->_userButtonLayout = new QVBoxLayout();
    d->_userButtonLayout->setAlignment(Qt::AlignLeft);
    d->_userButtonLayout->setContentsMargins(0, 0, 0, 0);
    d->_userButtonLayout->setSpacing(0);
    d->_userButtonLayout->addWidget(d->_userButton);

    connect(d->_userButton, &ElaIconButton::clicked, this, &ElaNavigationBar::userInfoCardClicked);
    d->_userCardLayout = new QVBoxLayout();
    d->_userCardLayout->setContentsMargins(3, 10, 0, 5);
    d->_userCardLayout->addLayout(d->_userButtonLayout);
    d->_userCardLayout->addWidget(d->_userCard);

    // 搜索跳转
    //    connect(d->_navigationSuggestBox, &ElaSuggestBox::suggestionClicked, this, [=](QString suggestText, QVariantMap suggestData) {
    //        navigation(suggestData.value("ElaPageKey").toString());
    //    });

    // 导航模型
    d->_navigationModel = new ElaNavigationModel(this);
    d->_navigationView = new ElaNavigationView(this);
    d->_navigationView->setNavigationBarPrivate(d);
    d->_navigationView->setModel(d->_navigationModel);
    connect(d->_navigationView, &ElaNavigationView::navigationClicked, this, [=](const QModelIndex& index) {
        d->onTreeViewClicked(index);
    });
    connect(d->_navigationView, &ElaNavigationView::navigationOpenNewWindow, d, &ElaNavigationBarPrivate::onNavigationOpenNewWindow);

    // 页脚
    d->_footerView = new ElaBaseListView(this);
    d->_footerView->setFixedHeight(0);
    d->_footerModel = new ElaFooterModel(this);
    d->_footerView->setModel(d->_footerModel);
    d->_footerDelegate = new ElaFooterDelegate(d->_footerView);
    d->_footerDelegate->setElaListView(d->_footerView);
    d->_footerView->setItemDelegate(d->_footerDelegate);
    connect(d->_footerView, &ElaBaseListView::mousePress, this, [=](const QModelIndex& index) {
        d->_footerDelegate->setPressIndex(index);
        d->_footerView->viewport()->update();
    });
    connect(d->_footerView, &ElaBaseListView::mouseDoubleClick, this, [=](const QModelIndex& index) {
        d->_footerDelegate->setPressIndex(index);
        d->_footerView->viewport()->update();
    });
    connect(d->_footerView, &ElaBaseListView::mouseRelease, this, [=](const QModelIndex& index) {
        d->_footerDelegate->setPressIndex(QModelIndex());
        d->_footerView->viewport()->update();
    });
    connect(d->_footerView, &ElaBaseListView::clicked, this, [=](const QModelIndex& index) {
        d->onFooterViewClicked(index);
    });

    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setAlignment(Qt::AlignLeft);
    mainLayout->setSpacing(0);
    mainLayout->addLayout(d->_userCardLayout);
    mainLayout->addWidget(d->_navigationView);
    mainLayout->addWidget(d->_footerView);

    // 主题设置
    d->_themeMode = eTheme->getThemeMode();
    connect(eTheme, &ElaTheme::themeModeChanged, this, [=](ElaThemeType::ThemeMode themeMode) {
        d->_themeMode = themeMode;
    });
}

ElaNavigationBar::~ElaNavigationBar()
{
}
/** @brief 仅保存宿主门禁，插件不直接持有导航组件或回调入口。 */
void ElaNavigationBar::setNavigationGuard(std::function<bool(const QString&)> guard)
{
    d_ptr->navigationGuard = std::move(guard);
}

void ElaNavigationBar::setNavigationBarWidth(int navigationBarWidth)
{
    Q_D(ElaNavigationBar);
    if (navigationBarWidth < 180)
    {
        navigationBarWidth = 180;
    }
    d->_pNavigationBarWidth = navigationBarWidth;
    if (d->_currentDisplayMode == ElaNavigationType::NavigationDisplayMode::Maximal)
    {
        auto* animation = d->_navigationBarWidthAnimation.data();
        if (animation && animation->state() == QAbstractAnimation::Running)
            animation->setEndValue(navigationBarWidth);
        else
            setFixedWidth(navigationBarWidth);
    }
    Q_EMIT pNavigationBarWidthChanged();
}

int ElaNavigationBar::getNavigationBarWidth() const
{
    Q_D(const ElaNavigationBar);
    return d->_pNavigationBarWidth;
}

void ElaNavigationBar::setUserInfoCardVisible(bool isVisible)
{
    Q_D(ElaNavigationBar);
    d->_isShowUserCard = isVisible;
    if (d->_currentDisplayMode == ElaNavigationType::NavigationDisplayMode::Compact)
    {
        d->_userButton->setVisible(isVisible);
    }
    else
    {
        d->_userCard->setVisible(isVisible);
    }
    if (isVisible)
    {
        d->_userCardLayout->setContentsMargins(3, 10, 5, 5);
    }
    else
    {
        d->_userCardLayout->setContentsMargins(0, 0, 0, 0);
    }
}

void ElaNavigationBar::setUserInfoCardPixmap(const QPixmap& pix)
{
    Q_D(ElaNavigationBar);
    d->_userCard->setCardPixmap(pix);
    d->_userButton->setPixmap(pix);
}

void ElaNavigationBar::setUserInfoCardTitle(const QString& title)
{
    Q_D(ElaNavigationBar);
    d->_userCard->setTitle(title);
}

void ElaNavigationBar::setUserInfoCardSubTitle(const QString& subTitle)
{
    Q_D(ElaNavigationBar);
    d->_userCard->setSubTitle(subTitle);
}

ElaNavigationType::NodeResult ElaNavigationBar::addExpanderNode(const QString& expanderTitle, QString& expanderKey, ElaIconType::IconName awesome)
{
    return addExpanderNode(expanderTitle, expanderKey, awesome, std::function<bool()>{});
}

ElaNavigationType::NodeResult ElaNavigationBar::addExpanderNode(const QString& expanderTitle, QString& expanderKey,
                                                                const QString& targetExpanderKey,
                                                                ElaIconType::IconName awesome)
{
    return addExpanderNode(expanderTitle, expanderKey, targetExpanderKey, awesome, std::function<bool()>{});
}

ElaNavigationType::NodeResult ElaNavigationBar::addPageNode(const QString& pageTitle, QWidget* page,
                                                            ElaIconType::IconName awesome)
{
    return addPageNode(pageTitle, page, awesome, std::function<bool()>{});
}

ElaNavigationType::NodeResult ElaNavigationBar::addPageNode(const QString& pageTitle, QWidget* page, int keyPoints,
                                                            ElaIconType::IconName awesome)
{
    return addPageNode(pageTitle, page, keyPoints, awesome, std::function<bool()>{});
}

ElaNavigationType::NodeResult ElaNavigationBar::addPageNode(const QString& pageTitle, QWidget* page,
                                                            const QString& targetExpanderKey,
                                                            ElaIconType::IconName awesome)
{
    return addPageNode(pageTitle, page, targetExpanderKey, awesome, std::function<bool()>{});
}

ElaNavigationType::NodeResult ElaNavigationBar::addPageNode(const QString& pageTitle, QWidget* page,
                                                            const QString& targetExpanderKey, int keyPoints,
                                                            ElaIconType::IconName awesome)
{
    return addPageNode(pageTitle, page, targetExpanderKey, keyPoints, awesome, std::function<bool()>{});
}

ElaNavigationType::NodeResult ElaNavigationBar::addExpanderNode(const QString& expanderTitle, QString& expanderKey,
                                                                ElaIconType::IconName awesome,
                                                                std::function<bool()> presentation)
{
    const QPointer<ElaNavigationBar> alive(this);
    Q_D(ElaNavigationBar);
    ElaNavigationType::NodeResult result =
        d_ptr->_navigationModel->addExpanderNode(expanderTitle, expanderKey, awesome, std::move(presentation));
    if (!alive)
        return ElaNavigationType::PageInvalid;
    if (result == ElaNavigationType::Success)
    {
        d->_initNodeModelIndex(QModelIndex());
        d->_resetNodeSelected();
    }
    return result;
}

ElaNavigationType::NodeResult ElaNavigationBar::addExpanderNode(const QString& expanderTitle, QString& expanderKey,
                                                                const QString& targetExpanderKey,
                                                                ElaIconType::IconName awesome,
                                                                std::function<bool()> presentation)
{
    const QPointer<ElaNavigationBar> alive(this);
    Q_D(ElaNavigationBar);
    ElaNavigationType::NodeResult result = d->_navigationModel->addExpanderNode(
        expanderTitle, expanderKey, targetExpanderKey, awesome, std::move(presentation));
    if (!alive)
        return ElaNavigationType::PageInvalid;
    if (result == ElaNavigationType::Success)
    {
        d->_initNodeModelIndex(QModelIndex());
        d->_resetNodeSelected();
    }
    return result;
}

ElaNavigationType::NodeResult ElaNavigationBar::addPageNode(const QString& pageTitle, QWidget* page,
                                                            ElaIconType::IconName awesome,
                                                            std::function<bool()> presentation)
{
    const QPointer<ElaNavigationBar> alive(this);
    Q_D(ElaNavigationBar);
    if (!page)
    {
        return ElaNavigationType::PageInvalid;
    }
    QString pageKey;
    ElaNavigationType::NodeResult result =
        d_ptr->_navigationModel->addPageNode(pageTitle, pageKey, awesome, std::move(presentation));
    if (!alive)
        return ElaNavigationType::PageInvalid;
    if (result == ElaNavigationType::Success)
    {
        d->_pageMetaMap.insert(pageKey, page->metaObject());
        d->_pageNewWindowCountMap.insert(pageKey, 0);
        d->_addStackedPage(page, pageKey);
        if (!alive)
            return ElaNavigationType::PageInvalid;
        d->_initNodeModelIndex(QModelIndex());
        d->_resetNodeSelected();
    }
    return result;
}

ElaNavigationType::NodeResult ElaNavigationBar::addPageNode(const QString& pageTitle, QWidget* page, int keyPoints,
                                                            ElaIconType::IconName awesome,
                                                            std::function<bool()> presentation)
{
    const QPointer<ElaNavigationBar> alive(this);
    Q_D(ElaNavigationBar);
    if (!page)
    {
        return ElaNavigationType::PageInvalid;
    }
    QString pageKey;
    ElaNavigationType::NodeResult result =
        d_ptr->_navigationModel->addPageNode(pageTitle, pageKey, keyPoints, awesome, std::move(presentation));
    if (!alive)
        return ElaNavigationType::PageInvalid;
    if (result == ElaNavigationType::Success)
    {
        d->_pageMetaMap.insert(pageKey, page->metaObject());
        d->_pageNewWindowCountMap.insert(pageKey, 0);
        d->_addStackedPage(page, pageKey);
        if (!alive)
            return ElaNavigationType::PageInvalid;
        d->_initNodeModelIndex(QModelIndex());
        d->_resetNodeSelected();
    }
    return result;
}

ElaNavigationType::NodeResult ElaNavigationBar::addPageNode(const QString& pageTitle, QWidget* page,
                                                            const QString& targetExpanderKey,
                                                            ElaIconType::IconName awesome,
                                                            std::function<bool()> presentation)
{
    const QPointer<ElaNavigationBar> alive(this);
    Q_D(ElaNavigationBar);
    if (!page)
    {
        return ElaNavigationType::PageInvalid;
    }
    if (targetExpanderKey.isEmpty())
    {
        return ElaNavigationType::TargetNodeInvalid;
    }
    QString pageKey;
    ElaNavigationType::NodeResult result =
        d->_navigationModel->addPageNode(pageTitle, pageKey, targetExpanderKey, awesome, std::move(presentation));
    if (!alive)
        return ElaNavigationType::PageInvalid;
    if (result == ElaNavigationType::NodeResult::Success)
    {
        d->_pageMetaMap.insert(pageKey, page->metaObject());
        d->_pageNewWindowCountMap.insert(pageKey, 0);
        ElaNavigationNode* node = d->_navigationModel->getNavigationNode(pageKey);
        d->_addCompactPageAction(node);
        d_ptr->_addStackedPage(page, pageKey);
        if (!alive)
            return ElaNavigationType::PageInvalid;
        d->_initNodeModelIndex(QModelIndex());
        d->_resetNodeSelected();
    }
    return result;
}

ElaNavigationType::NodeResult ElaNavigationBar::addPageNode(const QString& pageTitle, QWidget* page,
                                                            const QString& targetExpanderKey, int keyPoints,
                                                            ElaIconType::IconName awesome,
                                                            std::function<bool()> presentation)
{
    const QPointer<ElaNavigationBar> alive(this);
    Q_D(ElaNavigationBar);
    if (!page)
    {
        return ElaNavigationType::PageInvalid;
    }
    if (targetExpanderKey.isEmpty())
    {
        return ElaNavigationType::TargetNodeInvalid;
    }
    QString pageKey;
    ElaNavigationType::NodeResult result = d_ptr->_navigationModel->addPageNode(
        pageTitle, pageKey, targetExpanderKey, keyPoints, awesome, std::move(presentation));
    if (!alive)
        return ElaNavigationType::PageInvalid;
    if (result == ElaNavigationType::Success)
    {
        d->_pageMetaMap.insert(pageKey, page->metaObject());
        d->_pageNewWindowCountMap.insert(pageKey, 0);
        ElaNavigationNode* node = d_ptr->_navigationModel->getNavigationNode(pageKey);
        d->_addCompactPageAction(node);
        d_ptr->_addStackedPage(page, pageKey);
        if (!alive)
            return ElaNavigationType::PageInvalid;
        d->_initNodeModelIndex(QModelIndex());
        d->_resetNodeSelected();
    }
    return result;
}

void ElaNavigationBar::setFooterWidget(QWidget* footer)
{
    Q_D(ElaNavigationBar);
    if (d->_footerWidget == footer) return;
    if (d->_footerWidget) {
        layout()->removeWidget(d->_footerWidget);
        d->_footerWidget->hide();
        d->_footerWidget->deleteLater();
    }
    d->_footerWidget = footer;
    d->_footerView->setVisible(!footer);
    if (footer) {
        layout()->addWidget(footer);
        footer->show();
    }
}

ElaNavigationType::NodeResult ElaNavigationBar::addFooterNode(const QString& footerTitle, QString& footerKey, int keyPoints, ElaIconType::IconName awesome)
{
    return addFooterNode(footerTitle, nullptr, footerKey, keyPoints, awesome);
}

ElaNavigationType::NodeResult ElaNavigationBar::addFooterNode(const QString& footerTitle, QWidget* page, QString& footerKey, int keyPoints, ElaIconType::IconName awesome)
{
    ElaNavigationType::NodeResult result = d_ptr->_footerModel->addFooterNode(footerTitle, footerKey, page != nullptr, keyPoints, awesome);
    if (result == ElaNavigationType::Success)
    {
        d_ptr->_addFooterPage(page, footerKey);
    }
    return result;
}

ElaNavigationType::NodeResult ElaNavigationBar::addCategoryNode(const QString& categoryTitle, QString& categoryKey)
{
    Q_D(ElaNavigationBar);
    ElaNavigationType::NodeResult result = d_ptr->_navigationModel->addCategoryNode(categoryTitle, categoryKey);
    if (result == ElaNavigationType::Success)
    {
        d->_initNodeModelIndex(QModelIndex());
        d->_resetNodeSelected();
        Q_EMIT navigationNodeAdded(ElaNavigationType::CategoryNode, categoryKey, nullptr);
    }
    return result;
}

ElaNavigationType::NodeResult ElaNavigationBar::addCategoryNode(const QString& categoryTitle, QString& categoryKey, const QString& targetExpanderKey)
{
    Q_D(ElaNavigationBar);
    ElaNavigationType::NodeResult result = d_ptr->_navigationModel->addCategoryNode(categoryTitle, categoryKey, targetExpanderKey);
    if (result == ElaNavigationType::Success)
    {
        d->_initNodeModelIndex(QModelIndex());
        d->_resetNodeSelected();
    }
    return result;
}

bool ElaNavigationBar::getNodeIsExpanded(const QString& expanderKey) const
{
    Q_D(const ElaNavigationBar);
    ElaNavigationNode* node = d->_navigationModel->getNavigationNode(expanderKey);
    if (!node || !node->getIsExpanderNode())
    {
        return false;
    }
    return d->_navigationView->isExpanded(node->getModelIndex());
}

void ElaNavigationBar::expandNode(const QString& expanderKey)
{
    Q_D(ElaNavigationBar);
    ElaNavigationNode* node = d->_navigationModel->getNavigationNode(expanderKey);
    if (!node || !node->getIsExpanderNode())
    {
        return;
    }
    if (!node->getModelIndex().isValid()) {
        node->setIsExpanded(true);
        return;
    }
    d->_expandOrCollapseExpanderNode(node, true);
    d->_resetNodeSelected();
}

void ElaNavigationBar::collapseNode(const QString& expanderKey)
{
    Q_D(ElaNavigationBar);
    ElaNavigationNode* node = d->_navigationModel->getNavigationNode(expanderKey);
    if (!node || !node->getIsExpanderNode())
    {
        return;
    }
    if (!node->getModelIndex().isValid()) {
        node->setIsExpanded(false);
        return;
    }
    d->_expandOrCollapseExpanderNode(node, false);
    d->_resetNodeSelected();
}

void ElaNavigationBar::removeNode(const QString& nodeKey)
{
    Q_D(ElaNavigationBar);
    ElaNavigationNode* node = d->_navigationModel->getNavigationNode(nodeKey);
    if (!node)
    {
        node = d->_footerModel->getNavigationNode(nodeKey);
    }
    if (!node)
    {
        return;
    }
    if (node->getIsFooterNode())
    {
        Q_EMIT navigationNodeRemoved(ElaNavigationType::FooterNode, nodeKey);
        d->_footerModel->removeNavigationNode(nodeKey);
        d->_footerView->setFixedHeight(40 * d->_footerModel->getFooterNodeCount());
    }
    else
    {
        if (node->getIsCategoryNode())
        {
            QStringList removeKeyList = d->_navigationModel->removeNavigationNode(nodeKey);
            d->_initNodeModelIndex(QModelIndex());
            for (const auto& removeKey: removeKeyList)
            {
                Q_EMIT navigationNodeRemoved(ElaNavigationType::CategoryNode, removeKey);
            }
        }
        else
        {
            QStringList removeKeyList = d->_navigationModel->removeNavigationNode(nodeKey);
            d->_initNodeModelIndex(QModelIndex());
            for (const auto& removeKey: removeKeyList)
            {
                d->_pageMetaMap.remove(removeKey);
                d->_pageNewWindowCountMap.remove(removeKey);
                Q_EMIT navigationNodeRemoved(ElaNavigationType::PageNode, removeKey);
            }
        }
    }
    d->_pruneCompactMenus();
    for (auto it = d->_suggestDataList.begin(); it != d->_suggestDataList.end();) {
        const auto key = it->getSuggestData().value("ElaPageKey").toString();
        if (!d->_navigationModel->getNavigationNode(key) && !d->_footerModel->getNavigationNode(key))
            it = d->_suggestDataList.erase(it);
        else
            ++it;
    }
}

void ElaNavigationBar::setNodeKeyPoints(const QString& nodeKey, int keyPoints)
{
    Q_D(ElaNavigationBar);
    ElaNavigationNode* node = d->_navigationModel->getNavigationNode(nodeKey);
    if (!node)
    {
        node = d->_footerModel->getNavigationNode(nodeKey);
    }
    else if (node->getIsExpanderNode() || keyPoints < 0)
    {
        return;
    }
    if (!node)
    {
        return;
    }
    node->setKeyPoints(keyPoints);
    if (node->getIsFooterNode())
    {
        d->_footerView->viewport()->update();
    }
    else
    {
        d->_navigationView->viewport()->update();
    }
}

int ElaNavigationBar::getNodeKeyPoints(const QString& nodeKey) const
{
    Q_D(const ElaNavigationBar);
    ElaNavigationNode* node = d->_navigationModel->getNavigationNode(nodeKey);
    if (!node)
    {
        node = d->_footerModel->getNavigationNode(nodeKey);
    }
    else if (node->getIsExpanderNode())
    {
        return -1;
    }
    if (!node)
    {
        return -1;
    }
    return node->getKeyPoints();
}

void ElaNavigationBar::setNodeTitle(const QString& nodeKey, const QString& nodeTitle)
{
    Q_D(ElaNavigationBar);
    ElaNavigationNode* node = d->_navigationModel->getNavigationNode(nodeKey);
    if (!node)
    {
        node = d->_footerModel->getNavigationNode(nodeKey);
    }
    if (!node)
    {
        return;
    }
    node->setNodeTitle(nodeTitle);
    update();
}

QString ElaNavigationBar::getNodeTitle(const QString& nodeKey) const
{
    Q_D(const ElaNavigationBar);
    ElaNavigationNode* node = d->_navigationModel->getNavigationNode(nodeKey);
    if (!node)
    {
        node = d->_footerModel->getNavigationNode(nodeKey);
    }
    if (!node)
    {
        return {};
    }
    return node->getNodeTitle();
}

void ElaNavigationBar::navigation(const QString& pageKey, bool isLogClicked, bool isRouteBack)
{
    const QPointer<ElaNavigationBar> alive(this);
    if (!isNodePresentable(pageKey))
        return;
    Q_D(ElaNavigationBar);
    ElaNavigationNode* node = d->_navigationModel->getNavigationNode(pageKey);
    if (node && !node->getModelIndex().isValid()) {
        refreshNavigationPresentation();
        if (!alive)
            return;
        node = d->_navigationModel->getNavigationNode(pageKey);
    }
    if (!node)
    {
        node = d->_footerModel->getNavigationNode(pageKey);
    }
    if (node)
    {
        if (node->getIsFooterNode())
        {
            d->onFooterViewClicked(node->getModelIndex(), isLogClicked, isRouteBack);
        }
        else
        {
            if (!node->getIsExpanderNode())
            {
                const QPointer<ElaNavigationBar> alive(this);
                const QPersistentModelIndex index(node->getModelIndex());
                d->onTreeViewClicked(index, isLogClicked, isRouteBack);
                if (alive && index.isValid()) d->_smoothScrollNavigationView(index);
            }
        }
    }
}

void ElaNavigationBar::setDisplayMode(ElaNavigationType::NavigationDisplayMode displayMode, bool isAnimation)
{
    Q_D(ElaNavigationBar);
    if (d->_currentDisplayMode == displayMode || displayMode == ElaNavigationType::Auto)
    {
        return;
    }
    if (displayMode == ElaNavigationType::Maximal)
    {
        d->_navigationModel->setIsMaximalMode(true);
    }
    else
    {
        d->_navigationModel->setIsMaximalMode(false);
    }
    d->_doComponentAnimation(displayMode, isAnimation);
    d->_raiseNavigationBar();
}

ElaNavigationType::NavigationDisplayMode ElaNavigationBar::getDisplayMode() const
{
    Q_D(const ElaNavigationBar);
    return d->_currentDisplayMode;
}

int ElaNavigationBar::getPageOpenInNewWindowCount(const QString& nodeKey) const
{
    Q_D(const ElaNavigationBar);
    if (!d->_pageNewWindowCountMap.contains(nodeKey))
    {
        return 0;
    }
    return d->_pageNewWindowCountMap[nodeKey];
}

const QList<ElaSuggestBox::SuggestData>& ElaNavigationBar::getSuggestDataList() const
{
    Q_D(const ElaNavigationBar);
    d->_presentedSuggestDataList.clear();
    for (const auto& entry : d->_suggestDataList)
        if (isNodePresentable(entry.getSuggestData().value("ElaPageKey").toString()))
            d->_presentedSuggestDataList.append(entry);
    return d->_presentedSuggestDataList;
}

void ElaNavigationBar::paintEvent(QPaintEvent* event)
{
    Q_D(ElaNavigationBar);
    if (!d->_pIsTransparent)
    {
        QPainter painter(this);
        painter.save();
        painter.setPen(ElaThemeColor(d->_themeMode, PopupBorder));
        painter.setBrush(ElaThemeColor(d->_themeMode, PopupBase));
        QRect baseRect = this->rect();
        baseRect.adjust(-1, 0, -1, 0);
        QPainterPath path;
        path.moveTo(baseRect.topLeft());
        path.lineTo(QPoint(baseRect.right() - 8, baseRect.y()));
        path.arcTo(QRectF(baseRect.right() - 16, baseRect.y(), 16, 16), 90, -90);
        path.lineTo(QPoint(baseRect.right(), baseRect.bottom() - 8));
        path.arcTo(QRectF(baseRect.right() - 16, baseRect.bottom() - 16, 16, 16), 0, -90);
        path.lineTo(baseRect.bottomLeft());
        path.closeSubpath();
        painter.drawPath(path);
        painter.restore();
    }
    QWidget::paintEvent(event);
}

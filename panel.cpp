/** @file panel.cpp
 * @brief 可检索命令与当前运行问题；错误有来源、详情及稳定身份定位。
 */
#include "desktop_text.hpp"
#include "workbench_styled_controls_p.hpp"
#include "panel_p.hpp"
#include "appearance_p.hpp"
#include "fixed_tabs_p.hpp"
#include "theme_palette_p.hpp"
#include <ElaComboBox.h>
#include <ElaListView.h>
#include <ElaPushButton.h>
#include <ElaText.h>
#include <ElaTheme.h>
#include <QApplication>
#include <QAbstractListModel>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QScopeGuard>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <set>
#include <map>
#include <algorithm>
#include <tuple>
#include <utility>

namespace plugin_runtime::ui::detail
{
namespace
{
class ProblemFocusDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        auto item = option;
        item.state.setFlag(QStyle::State_HasFocus, false);
        QStyledItemDelegate::paint(painter, item, index);
        if (option.state.testFlag(QStyle::State_HasFocus) && elaShowsKeyboardFocus(option.widget))
            elaDrawFocusOutline(*painter, option.rect.adjusted(1, 1, -1, -1));
    }
};

class QuickPageModel final : public QAbstractListModel
{
  public:
    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex& parent = {}) const override
    {
        return parent.isValid() ? 0 : static_cast<int>(pages_.size());
    }
    QVariant data(const QModelIndex& index, int role) const override
    {
        if (!index.isValid() || index.row() < 0 || index.row() >= rowCount()) return {};
        const auto& page = pages_[static_cast<std::size_t>(index.row())];
        if (role == Qt::UserRole) return page.key;
        if (role == Qt::DisplayRole || role == Qt::AccessibleTextRole)
            return page.category.isEmpty() ? page.title : page.title + QStringLiteral("  ·  ") + page.category;
        return {};
    }
    void setPages(std::vector<QuickAccessPage> pages)
    {
        const auto matches = [](const auto& a, const auto& b) {
            return a.key == b.key && a.title == b.title && a.category == b.category;
        };
        if (std::equal(pages_.begin(), pages_.end(), pages.begin(), pages.end(), matches)) return;
        QPointer<QuickPageModel> self(this);
        beginResetModel();
        if (!self) return;
        pages_ = std::move(pages);
        endResetModel();
    }

  private:
    std::vector<QuickAccessPage> pages_;
};

class QuickAccess final : public QWidget
{
  public:
    using Pages = std::function<std::vector<QuickAccessPage>()>;
    using ActivatePage = std::function<void(const QString&)>;

    QuickAccess(QWidget* host, QListView*& commandList) : QWidget(host)
    {
        setObjectName("PluginRuntimeCommandPanel");
        hide();
        auto layout = new QVBoxLayout(this);
        layout->setContentsMargins(10, 6, 10, 6);
        layout->setSpacing(4);
        auto toolbar = new QHBoxLayout;
        search_ = createWorkbenchLineEdit(this);
        search_->setProperty("ElaTranslucentFill", true);
        search_->setObjectName("PluginRuntimeCommandFilter");
        search_->setClearButtonEnabled(true);
        toolbar->addWidget(search_, 1);
        run_ = new ActionButton(plugin_runtime::desktopText("panel.run"), this);
        run_->setObjectName("PluginRuntimeRunCommand");
        run_->setFixedWidth(72);
        toolbar->addWidget(run_);
        layout->addLayout(toolbar);

        auto makeList = [this, layout](const char* id) {
            auto view = new ElaListView(this);
            view->setObjectName(id);
            view->setEditTriggers(QAbstractItemView::NoEditTriggers);
            view->setItemHeight(32);
            view->setFrameShape(QFrame::NoFrame);
            view->setIsTransparent(true);
            layout->addWidget(view, 1);
            return view;
        };
        commands_ = makeList("PluginRuntimeCommandList");
        commandList = commands_;
        commands_->setAccessibleName(plugin_runtime::desktopText("panel.commandResults"));
        pages_ = makeList("PluginRuntimeQuickPageList");
        pages_->setAccessibleName(plugin_runtime::desktopText("panel.pageResults"));
        model_ = new QuickPageModel(pages_);
        pages_->setModel(model_);
        commandResult_ = new ElaText(plugin_runtime::desktopText("panel.selectACommandAndPressEnterTo"), 12, this);
        commandResult_->setObjectName("PluginRuntimeCommandResult");
        pageResult_ = new ElaText(plugin_runtime::desktopText("panel.noMatchingPages"), 12, this);
        for (auto result : {commandResult_, pageResult_}) {
            result->setTextFormat(Qt::PlainText);
            result->setWordWrap(true);
            layout->addWidget(result);
        }
        setFocusProxy(search_);
        updateMode();

        bindWorkbenchPalette(this, ElaThemeType::PopupBase);
        connect(search_, &QLineEdit::textChanged, this, [this] {
            updateMode();
            refreshPages(false);
        });
        connect(search_, &QLineEdit::textEdited, this, [this](const QString& text) {
            // Real edits can remove the command prefix. Programmatic search updates in command
            // mode (including when the panel is hidden) continue to address the command model.
            if (!commandEntry_ || text.startsWith(QLatin1Char('>'))) return;
            commandEntry_ = false;
            updateMode();
            refreshPages(false);
        });
        connect(search_, &QLineEdit::returnPressed, this, [this] { activateCurrent(); });
        connect(run_, &QPushButton::clicked, this, [this] { activateCurrent(); });
        connect(pages_, &QListView::clicked, this, [this](const QModelIndex& index) { activatePage(index); });
        connect(pages_, &QListView::activated, this, [this](const QModelIndex& index) { activatePage(index); });
        connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* next) {
            if (isVisible() && next && !owns(next)) dismiss(false);
        });
        qApp->installEventFilter(this);
    }
    void configurePages(Pages source, ActivatePage activate)
    {
        source_ = std::move(source);
        activatePage_ = std::move(activate);
        refreshPages();
    }
    void present(QWidget* trigger, QuickAccessMode mode)
    {
        if (!isVisible()) {
            auto focus = QApplication::focusWidget();
            origin_ = focus && focus->window() == parentWidget()->window() ? focus : nullptr;
        }
        const auto ticket = ++generation_;
        anchor_ = trigger;
        commandEntry_ = mode == QuickAccessMode::Commands;
        QPointer<QuickAccess> self(this);
        search_->setText(commandEntry_ ? QStringLiteral(">") : QString{});
        if (!self || ticket != generation_) return;
        updateMode();
        place();
        show();
        if (!self || ticket != generation_ || !isVisible()) return;
        raise();
        search_->setFocus(Qt::ShortcutFocusReason);
        if (self && ticket == generation_) refreshPages(false);
    }
    void dismiss(bool restoreFocus = true)
    {
        if (!isVisible()) return;
        const auto ticket = ++generation_;
        QPointer<QuickAccess> self(this);
        const auto origin = origin_;
        origin_.clear();
        hide();
        if (self && ticket == generation_ && restoreFocus && origin && origin->isVisible() && origin->isEnabled())
            origin->setFocus(Qt::ShortcutFocusReason);
    }
    void refreshPages(bool restoreSelection = true)
    {
        if (!isVisible() || mode_ != QuickAccessMode::Pages) return;
        if (refreshingPages_) {
            pageRefreshPending_ = true;
            return;
        }
        const auto query = search_->text().simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const auto selected = restoreSelection ? pages_->currentIndex().data(Qt::UserRole).toString() : QString{};
        const auto ticket = generation_;
        QPointer<QuickAccess> self(this);
        refreshingPages_ = true;
        const auto refreshed = qScopeGuard([self] {
            if (!self) return;
            self->refreshingPages_ = false;
            if (std::exchange(self->pageRefreshPending_, false))
                QTimer::singleShot(0, self.data(), [self] { if (self) self->refreshPages(); });
        });
        const auto source = source_;
        auto pages = source ? source() : std::vector<QuickAccessPage>{};
        if (!self || ticket != generation_ || !isVisible() || mode_ != QuickAccessMode::Pages) return;
        pages.erase(std::remove_if(pages.begin(), pages.end(), [&](const auto& page) {
            return !std::all_of(query.cbegin(), query.cend(), [&](const QString& term) {
                return page.title.contains(term, Qt::CaseInsensitive) || page.category.contains(term, Qt::CaseInsensitive);
            });
        }), pages.end());
        const auto found = std::find_if(pages.cbegin(), pages.cend(), [&](const auto& page) { return page.key == selected; });
        const auto index = found == pages.cend() ? 0 : static_cast<int>(found - pages.cbegin());
        model_->setPages(std::move(pages));
        if (!self || ticket != generation_ || !isVisible() || mode_ != QuickAccessMode::Pages) return;
        pages_->setCurrentIndex(model_->index(index, 0));
        pageResult_->setVisible(model_->rowCount() == 0);
        run_->setEnabled(model_->rowCount() != 0);
    }

  protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        drawWorkbenchPopup(painter, rect());
    }

    bool eventFilter(QObject* object, QEvent* event) override
    {
        if (!isVisible())
            return false;
        auto widget = qobject_cast<QWidget*>(object);
        if ((object == parentWidget() || object == anchor_.data()) &&
            (event->type() == QEvent::Resize || event->type() == QEvent::Move))
            queuePlacement();
        if (object == parentWidget()->window() && event->type() == QEvent::WindowDeactivate) {
            const auto ticket = generation_;
            QTimer::singleShot(0, this, [this, ticket] {
                auto popup = QApplication::activePopupWidget();
                if (ticket == generation_ && isVisible() && !parentWidget()->window()->isActiveWindow() &&
                    (!popup || !owns(popup)))
                    dismiss(false);
            });
        }
        if (event->type() == QEvent::MouseButtonPress &&
            static_cast<QMouseEvent*>(event)->button() != Qt::NoButton && widget && !owns(widget)) {
            dismiss(false);
            return false;
        }
        if (widget && owns(widget) && (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride)) {
            const auto key = static_cast<QKeyEvent*>(event)->key();
            const bool changeSelection = widget == search_ && (key == Qt::Key_Down || key == Qt::Key_Up);
            if (key == Qt::Key_Escape || changeSelection) {
                event->accept();
                if (event->type() == QEvent::KeyPress) {
                    if (changeSelection) moveSelection(key == Qt::Key_Down ? 1 : -1);
                    else dismiss();
                }
                return true;
            }
        }
        return false;
    }

  private:
    ElaLineEdit* search_;
    QListView *commands_, *pages_;
    QuickPageModel* model_;
    ElaPushButton* run_;
    ElaText *commandResult_, *pageResult_;
    QPointer<QWidget> origin_, anchor_;
    Pages source_;
    ActivatePage activatePage_;
    QuickAccessMode mode_ = QuickAccessMode::Commands;
    bool commandEntry_ = true;
    bool placementQueued_ = false;
    bool refreshingPages_ = false, pageRefreshPending_ = false;
    quint64 generation_ = 0;

    bool owns(const QWidget* widget) const
    {
        for (auto candidate = widget; candidate; candidate = candidate->parentWidget())
            if (candidate == this) return true;
        return false;
    }
    void updateMode()
    {
        const bool commands = commandEntry_ || search_->text().startsWith(QLatin1Char('>'));
        mode_ = commands ? QuickAccessMode::Commands : QuickAccessMode::Pages;
        search_->setPlaceholderText(commands ? plugin_runtime::desktopText("panel.searchWorkbenchAndPluginCommandsByName") : plugin_runtime::desktopText("panel.searchPagesOrTypeToRunA"));
        search_->setAccessibleName(commands ? plugin_runtime::desktopText("panel.searchCommands") : plugin_runtime::desktopText("panel.searchPages"));
        commands_->setVisible(commands);
        pages_->setVisible(!commands);
        commandResult_->setVisible(commands);
        pageResult_->setVisible(!commands && model_->rowCount() == 0);
        run_->setText(commands ? plugin_runtime::desktopText("panel.run") : plugin_runtime::desktopText("panel.open"));
        run_->setEnabled(commands || model_->rowCount() != 0);
    }
    QListView* activeList() const { return mode_ == QuickAccessMode::Commands ? commands_ : pages_; }
    void moveSelection(int direction)
    {
        auto list = activeList();
        const auto* model = list->model();
        if (!model) return;
        const int total = model->rowCount();
        const int current = list->currentIndex().isValid() ? list->currentIndex().row() : direction < 0 ? 0 : -1;
        for (int step = 1; step <= total; ++step) {
            const auto candidate = model->index((current + step * direction + total) % total, 0);
            if (!candidate.flags().testFlag(Qt::ItemIsEnabled)) continue;
            list->setCurrentIndex(candidate);
            return;
        }
    }
    void activateCurrent()
    {
        auto list = activeList();
        const auto ticket = generation_;
        QPointer<QuickAccess> self(this);
        if (!list->currentIndex().isValid()) moveSelection(1);
        if (!self || ticket != generation_ || list != activeList()) return;
        const auto index = list->currentIndex();
        if (!index.isValid()) return;
        if (mode_ == QuickAccessMode::Commands) Q_EMIT commands_->activated(index);
        else activatePage(index);
    }
    void activatePage(const QModelIndex& index)
    {
        if (!isVisible() || mode_ != QuickAccessMode::Pages || index.model() != model_) return;
        const auto key = index.data(Qt::UserRole).toString();
        const auto activate = activatePage_;
        if (key.isEmpty() || !activate) return;
        QPointer<QuickAccess> self(this);
        dismiss();
        if (self) activate(key);
    }
    void queuePlacement()
    {
        if (placementQueued_) return;
        placementQueued_ = true;
        QTimer::singleShot(0, this, [this] {
            placementQueued_ = false;
            if (isVisible()) place();
        });
    }
    void place()
    {
        auto host = parentWidget();
        const int width = std::min(520, host->width());
        const auto contents = host->contentsRect();
        const auto point = anchor_ && anchor_->isVisibleTo(host) && !anchor_->visibleRegion().isEmpty()
            ? anchor_->mapTo(host, QPoint(anchor_->width() / 2, anchor_->height()))
            : QPoint(contents.center().x(), contents.top());
        const auto top = std::clamp(point.y(), 0, host->height());
        setGeometry(std::clamp(point.x() - width / 2, 0, host->width() - width), top, width,
                    std::min(280, host->height() - top));
    }
};
} // namespace
void configureQuickAccessPages(QWidget* panel, std::function<std::vector<QuickAccessPage>()> pages,
                               std::function<void(const QString&)> activate)
{
    if (auto access = dynamic_cast<QuickAccess*>(panel)) access->configurePages(std::move(pages), std::move(activate));
}
void refreshQuickAccessPages(QWidget* panel)
{
    if (auto access = dynamic_cast<QuickAccess*>(panel)) access->refreshPages();
}
void showQuickAccess(QWidget* panel, QWidget* anchor, QuickAccessMode mode)
{
    if (auto access = dynamic_cast<QuickAccess*>(panel)) access->present(anchor, mode);
}
void dismissQuickAccess(QWidget* panel)
{
    if (auto access = dynamic_cast<QuickAccess*>(panel)) access->dismiss();
}
void dismissCommandPanel(QWidget* list)
{
    if (list) dismissQuickAccess(list->parentWidget());
}
QWidget* createCommandPanel(QWidget* parent, QListView*& list)
{
    return new QuickAccess(parent, list);
}
namespace
{
struct Problem {
    QString id, source, message, detail;
    InstanceId instance;
    bool warning = false;
    QString path{};
};
using ProblemEvent = std::pair<std::uint64_t, QString>;
struct ProblemView {
    std::vector<Problem> problems;
    std::map<QString, ProblemEvent> events;
    QString fingerprint;
    std::optional<QString> diagnosticError;
    std::optional<std::tuple<QString, QString, ProblemSeverity, std::optional<QString>>> projected;
};
QString details(const ErrorInfo& error, unsigned depth = 0)
{
    auto text = QString::fromStdString(error.message);
    if (!error.phase.empty())
        text += " [" + QString::fromStdString(error.phase) + "]";
    if (depth < 4)
        for (std::size_t i = 0; i < error.causes.size() && i < 8; ++i)
            text += "\n" + QString((depth + 1) * 2, ' ') + details(error.causes[i], depth + 1);
    return text;
}
void setProblemFilters(QComboBox* selector, QLineEdit* search, ProblemSeverity severity, bool clearSearch)
{
    const auto index = selector->findData(static_cast<int>(severity));
    if (clearSearch) {
        if (index == selector->currentIndex()) {
            search->clear();
            return;
        }
        const QSignalBlocker block(search);
        search->clear();
    }
    selector->setCurrentIndex(index);
}
} // namespace
void selectProblemSeverity(QWidget* page, ProblemSeverity severity)
{
    setProblemFilters(page->findChild<QComboBox*>("PluginRuntimeProblemsSeverity"),
                      page->findChild<QLineEdit*>("PluginRuntimeProblemsFilter"), severity, severity != ProblemSeverity::All);
}

void installProblemsPanel(FixedDiagnosticsTabs* panel, std::shared_ptr<DiagnosticsService> diagnostics,
                          std::shared_ptr<OutputControl> output, WindowAccess access,
                          std::function<Result<void>(InstanceId, const QString&)> locate,
                          std::function<void(int, int, bool)> reportCounts)
{
    auto page = new QWidget(panel);
    page->setObjectName("PluginRuntimeProblemsPanel");
    auto layout = new QVBoxLayout(page);
    layout->setContentsMargins(10, 6, 10, 6);
    layout->setSpacing(4);
    auto filter = createWorkbenchLineEdit(page);
    filter->setProperty("ElaTranslucentFill", true);
    filter->setObjectName("PluginRuntimeProblemsFilter");
    filter->setPlaceholderText(plugin_runtime::desktopText("panel.filterProblemsByPluginPathOrError"));
    filter->setClearButtonEnabled(true);
    auto actions = new QHBoxLayout;
    auto severity = new ElaComboBox(page);
    severity->setObjectName("PluginRuntimeProblemsSeverity");
    severity->setAccessibleName(plugin_runtime::desktopText("panel.problemSeverity"));
    severity->addItem(plugin_runtime::desktopText("panel.allSeverities"), static_cast<int>(ProblemSeverity::All));
    severity->addItem(plugin_runtime::desktopText("panel.errors"), static_cast<int>(ProblemSeverity::Error));
    severity->addItem(plugin_runtime::desktopText("panel.warnings"), static_cast<int>(ProblemSeverity::Warning));
    actions->addWidget(severity);
    actions->addWidget(filter, 1);
    auto related = new ActionButton(plugin_runtime::desktopText("configuration.viewRelatedLogs"), page);
    related->setObjectName("PluginRuntimeProblemLog");
    // Ela's disabled fill keeps the subdued label readable over the window material.
    related->setProperty("ElaTranslucentFill", false);
    related->setEnabled(false);
    related->hide();
    actions->addWidget(related);
    layout->addLayout(actions);
    auto split = new QSplitter(Qt::Horizontal, page);
    split->setObjectName("PluginRuntimeProblemsContent");
    split->hide();
    auto tree = new QTreeWidget(split);
    tree->setObjectName("PluginRuntimeProblemsTree");
    tree->setItemDelegate(new ProblemFocusDelegate(tree));
    tree->setHeaderLabels({plugin_runtime::desktopText("panel.sourceProblem"), plugin_runtime::desktopText("panel.description")});
    tree->setRootIsDecorated(true);
    tree->setUniformRowHeights(true);
    tree->setFrameShape(QFrame::NoFrame);
    tree->setColumnWidth(0, 260);
    tree->header()->setStretchLastSection(true);
    auto detail = new QPlainTextEdit(split);
    detail->setReadOnly(true);
    detail->setFrameShape(QFrame::NoFrame);
    // QHeaderView and Qt's Windows style have their own section and selection
    // surfaces. Paint these leaf roles from the same Ela tokens as the page.
    const auto theme = [tree, detail, split](ElaThemeType::ThemeMode mode) {
        applyWorkbenchContentPalette(tree, mode);
        applyWorkbenchContentPalette(tree->header(), mode);
        applyWorkbenchContentPalette(detail, mode);
        const auto text = eTheme->getThemeColor(mode, ElaThemeType::BasicText).name();
        const auto selection = eTheme->getThemeColor(mode, ElaThemeType::PrimaryNormal).name();
        const auto selectedText = eTheme->getThemeColor(mode, ElaThemeType::BasicTextInvert).name();
        const QString editor = QStringLiteral(
            "background:transparent;color:%1;selection-background-color:%2;selection-color:%3;border:0;")
            .arg(text, selection, selectedText);
        tree->setStyleSheet(QStringLiteral(
            "QTreeWidget{%1}QHeaderView{background:transparent;color:%3;border:0;}"
            "QHeaderView::section{background:%2;color:%3;border:0;}"
            "QTreeWidget::item:selected{background:%4;color:%5;}")
            .arg(editor, eTheme->getThemeColor(mode, ElaThemeType::BasicBaseAlpha).name(QColor::HexArgb),
                 text, selection, selectedText));
        detail->setStyleSheet(QStringLiteral("QPlainTextEdit{%1}").arg(editor));
        split->setStyleSheet(QStringLiteral("QSplitter::handle{background:%1;}")
            .arg(eTheme->getThemeColor(mode, ElaThemeType::BasicBorder).name()));
    };
    theme(eTheme->getThemeMode());
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, page, theme);
    detail->setObjectName("PluginRuntimeProblemDetails");
    detail->setPlaceholderText(plugin_runtime::desktopText("panel.selectAProblemForDetailsDoubleClick"));
    split->addWidget(tree);
    split->addWidget(detail);
    split->setStretchFactor(0, 2);
    split->setStretchFactor(1, 1);
    layout->addWidget(split, 1);
    auto empty = new QWidget(page);
    empty->setObjectName("PluginRuntimeProblemsEmptyState");
    auto emptyLayout = new QVBoxLayout(empty);
    emptyLayout->setContentsMargins(8, 2, 8, 2);
    emptyLayout->setSpacing(6);
    emptyLayout->addStretch();
    auto emptyMessage = new ElaText(plugin_runtime::desktopText("panel.readingRuntimeDiagnostics"), 14, empty);
    emptyMessage->setObjectName("PluginRuntimeProblemsEmptyMessage");
    emptyMessage->setTextFormat(Qt::PlainText);
    emptyMessage->setAlignment(Qt::AlignCenter);
    emptyMessage->setWordWrap(true);
    secondaryText(emptyMessage);
    emptyLayout->addWidget(emptyMessage);
    auto emptyReason = new ElaText({}, 12, empty);
    emptyReason->setObjectName("PluginRuntimeProblemsEmptyReason");
    emptyReason->setTextFormat(Qt::PlainText);
    emptyReason->setAlignment(Qt::AlignCenter);
    emptyReason->setWordWrap(true);
    secondaryText(emptyReason);
    emptyReason->hide();
    emptyLayout->addWidget(emptyReason);
    auto clearFilters = new ActionButton(plugin_runtime::desktopText("panel.clearFilters"), empty);
    clearFilters->setObjectName("PluginRuntimeProblemsClearFilters");
    clearFilters->hide();
    emptyLayout->addWidget(clearFilters, 0, Qt::AlignHCenter);
    emptyLayout->addStretch();
    layout->addWidget(empty, 1);
    auto status = new ElaText({}, 12, page);
    status->setTextFormat(Qt::PlainText);
    status->setObjectName("PluginRuntimeProblemsStatus");
    status->hide();
    layout->addWidget(status);
    panel->addTab(page, plugin_runtime::desktopText("panel.problems"));
    auto model = std::make_shared<ProblemView>();
    const auto render = [panel, page, tree, detail, status, filter, severity, related, split, empty, emptyMessage,
                         emptyReason, clearFilters, model] {
        const auto query = filter->text();
        const auto selectedSeverity = static_cast<ProblemSeverity>(severity->currentData().toInt());
        const auto projection = std::make_tuple(model->fingerprint, query, selectedSeverity, model->diagnosticError);
        if (model->projected == projection) return;
        model->projected = projection;
        const auto selected = tree->currentItem() ? tree->currentItem()->data(0, Qt::UserRole).toString() : QString{};
        QSignalBlocker blocker(tree);
        tree->clear();
        std::map<QString, QTreeWidgetItem*> groups;
        QTreeWidgetItem* restore = nullptr;
        std::size_t visible = 0;
        for (const auto& problem : model->problems) {
            if (selectedSeverity != ProblemSeverity::All && problem.warning != (selectedSeverity == ProblemSeverity::Warning))
                continue;
            if (!query.isEmpty() && !(problem.source + problem.detail).contains(query, Qt::CaseInsensitive))
                continue;
            ++visible;
            auto& group = groups[problem.source];
            if (!group) {
                group = new QTreeWidgetItem(tree, {problem.source});
                group->setExpanded(true);
            }
            auto item = new QTreeWidgetItem(
                group, {problem.warning ? plugin_runtime::desktopText("notifications.warning") : plugin_runtime::desktopText("notifications.error"), problem.message});
            item->setData(0, Qt::UserRole, problem.id);
            item->setData(0, Qt::UserRole + 1, QVariant::fromValue<qulonglong>(problem.instance.value()));
            item->setData(0, Qt::UserRole + 2, problem.detail);
            item->setToolTip(1, problem.detail);
            item->setData(0, Qt::UserRole + 3, problem.path);
            const auto event = model->events.find(problem.id + problem.detail);
            if (event != model->events.end())
                item->setData(0, Qt::UserRole + 4, QVariant::fromValue<qulonglong>(event->second.first));
            if (problem.id == selected) restore = item;
        }
        if (restore) {
            tree->setCurrentItem(restore);
            detail->setPlainText(restore->data(0, Qt::UserRole + 2).toString());
        } else {
            detail->clear();
        }
        related->setEnabled(restore && restore->data(0, Qt::UserRole + 4).isValid());
        const bool hasRows = visible != 0;
        split->setVisible(hasRows);
        empty->setVisible(!hasRows);
        related->setVisible(hasRows);
        status->setVisible(hasRows);
        const auto stale = model->diagnosticError
            ? plugin_runtime::desktopText("panel.runtimeDiagnosticsUnavailableShowingPreviousResults") + *model->diagnosticError
            : QString{};
        if (hasRows) {
            status->setText(stale.isEmpty() ? plugin_runtime::desktopText("panel.runtimeProblemsDoubleClickToLocateAn").arg(visible)
                                            : stale);
        } else {
            const bool filtered = !model->problems.empty();
            const auto message = filtered ? "panel.noMatchingProblems"
                : model->diagnosticError ? "panel.diagnosticsUnavailable" : "panel.noCurrentProblems";
            const auto reason = filtered ? stale : model->diagnosticError.value_or(QString{});
            emptyMessage->setText(plugin_runtime::desktopText(message));
            emptyReason->setText(reason);
            emptyReason->setVisible(!reason.isEmpty());
            clearFilters->setVisible(filtered);
        }
        const auto tab = panel->indexOf(page);
        if (tab >= 0)
            panel->setTabText(tab, model->problems.empty() ? plugin_runtime::desktopText("panel.problems")
                                                          : plugin_runtime::desktopText("panel.problems2").arg(model->problems.size()));
    };
    auto refresh = [diagnostics, output, access, model, render,
                    reportCounts = std::move(reportCounts)] {
        auto result = diagnostics->snapshot();
        if (!result.hasValue()) {
            access([&] {
                reportCounts(0, 0, false);
                model->diagnosticError = QString::fromStdString(result.error().message);
                render();
            });
            return;
        }
        std::vector<Problem> problems;
        if (result.hasValue()) {
            std::set<QString> unique;
            const auto add = [&](QString id, QString source, const ErrorInfo& error, InstanceId instance = {},
                                 bool warning = false, QString path = {}) {
                const auto key = source + "/" + QString::number(static_cast<int>(error.code)) + "/" +
                                 QString::fromStdString(error.message);
                if (!unique.insert(key).second)
                    return;
                problems.push_back({std::move(id), std::move(source), QString::fromStdString(error.message),
                                    details(error), instance, warning, std::move(path)});
            };
            const auto& snapshot = result.value();
            for (const auto& row : snapshot.instances) {
                const auto prefix =
                    QString::number(row.instance.instance.value()) + "/" + QString::number(row.instance.epoch);
                const auto source =
                    QString::fromStdString(row.name) + QString(" #%1").arg(row.instance.instance.value());
                if (row.instance.failure)
                    add(prefix + "/failure", source, *row.instance.failure, row.instance.instance);
                for (const auto& error : row.instance.resources.errors)
                    add(prefix + "/resource/" + QString::fromStdString(error.message), source, error,
                        row.instance.instance);
                if (row.instance.state == InstanceState::Pending)
                    for (const auto& dependency : row.dependencies)
                        if (dependency.error)
                            add(prefix + "/dependency/" + QString::fromStdString(dependency.key.name), source,
                                *dependency.error, row.instance.instance, true);
            }
            if (snapshot.configurationError)
                add("configuration/source", plugin_runtime::desktopText("configuration.configuration"), *snapshot.configurationError);
            if (snapshot.configuration) {
                if (snapshot.configuration->error)
                    add("configuration/error", plugin_runtime::desktopText("configuration.configuration"), *snapshot.configuration->error);
                for (const auto& row : snapshot.configuration->entries)
                    if (row.error)
                        add("configuration/" + QString::fromStdString(row.path), QString::fromStdString(row.path),
                            *row.error, row.instance, false, QString::fromStdString(row.path));
            }
            for (const auto& command : snapshot.commands)
                if (command.deliveryBlocked)
                    add("command/" + QString::number(command.owner.instance.value()) + "/" +
                            QString::fromStdString(command.id),
                        QString::fromStdString(command.title),
                        makeError(ErrorCode::SchedulerClosed, "command delivery blocked"), command.owner.instance);
        }
        QString fingerprint;
        std::map<QString, ProblemEvent> active;
        for (const auto& problem : problems) {
            const auto key = problem.id + problem.detail;
            fingerprint += key + QChar(problem.warning ? 1 : 2);
            const auto old = model->events.find(key);
            if (old != model->events.end())
                active.emplace(key, old->second);
            else {
                const auto entry = appendOutput(output, {}, "platform",
                                                (problem.source + ": " + problem.detail).left(3500).toStdString(),
                                                problem.warning ? OutputLevel::Warning : OutputLevel::Error);
                if (entry.hasValue())
                    active.emplace(key, ProblemEvent{entry.value(), problem.source});
            }
        }
        for (const auto& old : model->events)
            if (!active.count(old.first))
                (void)appendOutput(output, {}, "platform",
                                   plugin_runtime::desktopText("panel.thePreviousProblemWasResolvedRecord")
                                       .arg(old.second.second)
                                       .arg(old.second.first)
                                       .toStdString());
        const auto warnings = static_cast<int>(std::count_if(problems.cbegin(), problems.cend(),
            [](const Problem& item) { return item.warning; }));
        access([&] {
            model->events = std::move(active);
            model->problems = std::move(problems);
            model->fingerprint = std::move(fingerprint);
            model->diagnosticError.reset();
            reportCounts(static_cast<int>(model->problems.size()) - warnings, warnings, true);
            render();
        });
    };
    QObject::connect(related, &QPushButton::clicked, page, [tree, related, output] {
        if (const auto item = tree->currentItem()) {
            const auto event = item->data(0, Qt::UserRole + 4);
            if (event.isValid())
                showOutput(output, event.toULongLong(), {}, related);
        }
    });
    QObject::connect(tree, &QTreeWidget::currentItemChanged, detail,
                     [detail, related, access](QTreeWidgetItem* item, QTreeWidgetItem*) {
                         const auto text = item ? item->data(0, Qt::UserRole + 2).toString() : QString{};
                         const bool canShow = item && item->data(0, Qt::UserRole + 4).isValid();
                         access([detail, text, related, canShow] {
                             detail->setPlainText(text);
                             related->setEnabled(canShow);
                         });
                     });
    QObject::connect(tree, &QTreeWidget::itemActivated, tree, [locate, status, access](QTreeWidgetItem* item, int) {
        if (item->data(0, Qt::UserRole).toString().isEmpty())
            return;
        auto id = item->data(0, Qt::UserRole + 1).toULongLong();
        auto result = locate(InstanceId{id}, item->data(0, Qt::UserRole + 3).toString());
        if (!result.hasValue())
            access([&] { status->setText(QString::fromStdString(result.error().message)); });
    });
    auto timer = new QTimer(page);
    timer->setInterval(500);
    QObject::connect(timer, &QTimer::timeout, page, refresh);
    const auto filterChanged = [access, model, render] {
        if (model->projected) access(render);
    };
    QObject::connect(filter, &QLineEdit::textChanged, page, filterChanged);
    QObject::connect(severity, QOverload<int>::of(&QComboBox::currentIndexChanged), page, filterChanged);
    QObject::connect(clearFilters, &QPushButton::clicked, page, [severity, filter] {
        filter->setFocus(Qt::OtherFocusReason);
        setProblemFilters(severity, filter, ProblemSeverity::All, true);
    });
    timer->start();
}
} // namespace plugin_runtime::ui::detail

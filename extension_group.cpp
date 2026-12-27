/** @file extension_group.cpp
 * @brief 文件夹更新先审阅各成员的实际包，独立提交，保留逐项生效结果。
 */
#include "extension_dialog_p.hpp"
#include "extension_review_p.hpp"
#include "extension_actions_p.hpp"
#include "theme_palette_p.hpp"
#include "appearance_p.hpp"
#include "workbench_styled_controls_p.hpp"
#include "workbench_dialog_p.hpp"
#include <ElaScrollBar.h>
#include <ElaDialog.h>
#include <QCheckBox>
#include <QAction>
#include <QButtonGroup>
#include <QTimer>
#include <QClipboard>
#include <QApplication>
#include <QDialogButtonBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

namespace plugin_runtime::ui::detail {
namespace {
/** @brief 仓库和插件提供的文字按纯文本展示，长摘要可换行复制。 */
QLabel* report(QWidget* parent)
{
    auto* text = new QLabel(parent);
    text->setTextFormat(Qt::PlainText);
    text->setWordWrap(true);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    text->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    return text;
}
/** @brief 窄屏分组显示长摘要。复制和辅助技术始终取原值，不把排版空格写回包记录。 */
void showDigest(QWidget* card, const QString& digest)
{
    auto* field = new QWidget(card);
    auto* line = new QHBoxLayout(field);
    line->setContentsMargins(0, 0, 0, 0);
    auto* text = report(field);
    text->setObjectName("PluginRuntimeGroupDigest");
    QStringList blocks;
    for (int i = 0; i < digest.size(); i += 8) blocks.append(digest.mid(i, 8));
    text->setText(QStringLiteral("SHA-256  ") + blocks.join(QLatin1Char(' ')));
    text->setAccessibleName(QStringLiteral("SHA-256 ") + digest);
    text->setToolTip(digest);
    auto* copy = new ActionButton(desktopText("ela.menu.copy"), field);
    copy->setObjectName("PluginRuntimeGroupCopyDigest");
    copy->setAutoDefault(false);
    copy->setAccessibleName(copy->text() + QStringLiteral(" SHA-256"));
    QObject::connect(copy, &QPushButton::clicked, field, [digest] { QApplication::clipboard()->setText(digest); });
    line->addWidget(text, 1);
    line->addWidget(copy);
    card->layout()->addWidget(field);
}
/** @brief 两种审阅窗口从同一主题实时读取背景、边框和状态颜色。 */
void styleReview(WorkbenchDialog* dialog)
{
    dialog->setWindowButtonFlags(ElaAppBarType::CloseButtonHint);
    dialog->setIsStayTop(false);
    const auto style = [dialog](ElaThemeType::ThemeMode mode) {
        const auto color = [mode](ElaThemeType::ThemeColor role) { return eTheme->getThemeColor(mode, role).name(); };
        dialog->setStyleSheet(QStringLiteral(
            "QScrollArea, QWidget#PluginRuntimeGroupPanel {background:%1;}"
            "QFrame#PluginRuntimeGroupCard {border-radius:10px; border:1px solid %2; background:%3;}"
            "QLabel {color:%4; background:transparent;}"
            "QLabel#PluginRuntimeGroupVersion, QLabel#PluginRuntimeGroupDigest {color:%5;}"
            "QLabel#PluginRuntimeGroupMode {color:%6; background:rgba(65,145,218,24); padding:3px 8px; border-radius:6px;}")
            .arg(color(ElaThemeType::WindowBase), color(ElaThemeType::BasicBorder),
                 color(ElaThemeType::BasicBase), color(ElaThemeType::BasicText), color(ElaThemeType::BasicDetailsText),
                 color(ElaThemeType::PrimaryNormal)));
    };
    style(eTheme->getThemeMode());
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, dialog, style);
}

/** @brief 复用滚动区域和卡片间距，窄窗口允许文案自动折行。 */
QVBoxLayout* reviewPanel(QDialog* dialog, QVBoxLayout* layout)
{
    auto* scroll = new QScrollArea(dialog);
    scroll->setVerticalScrollBar(new ElaScrollBar(scroll));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    layout->addWidget(scroll, 1);
    auto* panel = new QWidget(scroll);
    panel->setObjectName("PluginRuntimeGroupPanel");
    auto* list = new QVBoxLayout(panel);
    list->setSpacing(8);
    list->setContentsMargins(0, 0, 5, 0);
    scroll->setWidget(panel);
    return list;
}

/** @brief 共享卡片边框和内容留白。 */
QVBoxLayout* reviewCard(QVBoxLayout* list)
{
    auto* card = new QFrame(list->parentWidget());
    card->setObjectName("PluginRuntimeGroupCard");
    list->addWidget(card);
    auto* content = new QVBoxLayout(card);
    content->setContentsMargins(14, 12, 14, 12);
    content->setSpacing(5);
    return content;
}
} // namespace

/** @brief 本次窗口持有审阅租约，取消后到达的下载结果不能触发安装。 */
class ExtensionDialog::GroupReview final : public WorkbenchDialog {
public:
    /** @brief 不默认勾选，不依据同组关系给额外包授权。 */
    GroupReview(ExtensionDialog* owner, const QStringList& ids, const std::vector<ExtensionItem>& inventory)
        : WorkbenchDialog(owner->window_), owner_(owner), cancelled_(std::make_shared<std::atomic_bool>(false))
    {
        setObjectName("PluginRuntimeGroupReview");
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(desktopText("extensions.reviewFolderUpdates").remove(QChar(0x2026)));
        setWindowModality(Qt::WindowModal);
        resize(620, 570);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 16, 18, 14);
        auto* intro = report(this);
        intro->setText(desktopText("extensions.folderUpdateScope"));
        layout->addWidget(intro);
        auto* list = reviewPanel(this, layout);
        QSet<QString> shown;
        for (const auto& id : ids) {
            if (shown.contains(id)) continue;
            shown.insert(id);
            const auto item = std::find_if(inventory.begin(), inventory.end(), [&id](const auto& x) { return x.id == id; });
            if (item == inventory.end() || !item->update || item->missing || item->pending) continue;
            auto* content = reviewCard(list);
            auto* card = content->parentWidget();
            auto* heading = new QHBoxLayout;
            auto* select = createWorkbenchCheckBox({}, card);
            const auto versions = item->version + QStringLiteral(" → ") + item->update->version;
            const auto title = item->name + QStringLiteral("   ") + versions;
            select->setText(select->fontMetrics().elidedText(item->name, Qt::ElideRight, 240)
                .replace(QLatin1Char('&'), QStringLiteral("&&")));
            select->setAccessibleName(title);
            select->setToolTip(title);
            select->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            select->setObjectName("PluginRuntimeGroupMember");
            select->setProperty("PluginRuntimeExtensionId", id);
            select->setEnabled(false);
            connect(select, &QCheckBox::toggled, this, [this] { syncSelection(); });
            heading->addWidget(select, 1);
            auto* badge = new QLabel(card);
            badge->setTextFormat(Qt::PlainText);
            badge->setObjectName("PluginRuntimeGroupMode");
            badge->setProperty("PluginRuntimeExtensionId", id);
            badge->hide();
            heading->addWidget(badge);
            content->addLayout(heading);
            auto* version = report(card);
            version->setObjectName("PluginRuntimeGroupVersion");
            version->setText(versions + QStringLiteral("   ·   ") + item->id);
            content->addWidget(version);
            auto* state = report(card);
            state->setObjectName("PluginRuntimeGroupStatus");
            state->setProperty("PluginRuntimeExtensionId", id);
            state->setText(desktopText("extensions.downloadingPackage"));
            content->addWidget(state);
            rows_.push_back({*item, select, state, badge, {}});
        }
        list->addStretch();
        summary_ = report(this);
        summary_->setObjectName("PluginRuntimeGroupSummary");
        layout->addWidget(summary_);
        auto* buttons = new QDialogButtonBox(this);
        selectLive_ = new ActionButton(desktopText("extensions.onlyLiveUpdates"), buttons);
        buttons->addButton(selectLive_, QDialogButtonBox::ActionRole);
        selectLive_->setObjectName("PluginRuntimeOnlyLiveUpdates");
        selectLive_->setEnabled(false);
        selectLive_->setAutoDefault(false);
        connect(selectLive_, &QPushButton::clicked, this, [this] {
            for (auto& row : rows_) row.select->setChecked(row.canReplaceNow());
        });
        submit_ = new ActionButton(desktopText("extensions.applySelected"), buttons);
        primaryButton(submit_);
        buttons->addButton(submit_, QDialogButtonBox::ActionRole);
        submit_->setObjectName("PluginRuntimeApplySelected");
        submit_->setEnabled(false);
        submit_->setAutoDefault(false);
        close_ = new ActionButton(desktopText("extensions.cancel"), buttons);
        buttons->addButton(close_, QDialogButtonBox::RejectRole);
        close_->setDefault(true);
        connect(submit_, &QPushButton::clicked, this, [this] { apply(); });
        connect(buttons, &QDialogButtonBox::rejected, this, &GroupReview::reject);
        layout->addWidget(buttons);
        styleReview(this);
    }

    /** @brief 退出时同步撤销下载和未提交项，不中止已进入宿主事务的操作。 */
    ~GroupReview() override { cancelled_->store(true); }

    /** @brief 异步逐项审阅。一个包失败不影响其他独立成员。 */
    void nextPreview()
    {
        while (active() && next_ < rows_.size()) {
            const auto index = next_++;
            auto& row = rows_[index];
            const QPointer<GroupReview> self(this);
            if (row.item.builtin) {
                row.state->setText(desktopText("extensions.reviewBundledSeparately"));
                row.describeMode("extensions.groupSeparate");
                continue;
            }
            const auto release = owner_->availablePackageUpdate(row.item);
            if (!self || !active()) return;
            if (!release) {
                row.state->setText(desktopText("extensions.updateUnavailable"));
                row.describeMode("extensions.groupBlocked");
                continue;
            }
            // 取消本次审阅后，后台任务不得马上重提用户未选择的同一版本。
            owner_->attemptedUpdates_.insert(row.item.id, release->sha256);
            const auto scheduler = owner_->scheduler_;
            const auto controls = owner_->controls_;
            const auto cancel = cancelled_;
            const auto progress = [self, index](qint64 received, qint64 total) {
                if (!self || !self->active() || total <= 0 || index + 1 != self->next_ || self->ready_) return;
                auto* label = self->rows_[index].state;
                const int value = std::min(99, downloadPercent(received, total));
                label->setText(desktopText("extensions.downloadingPackage") + QStringLiteral(" %1%").arg(value));
            };
            controls->previewGitHub(*release, [cancel] { return cancel->load(); }, progress)
                .thenOn(scheduler, [self, index, release = *release](const Result<ExtensionPreview>& preview) {
                    if (!self || !self->active()) return;
                    self->describe(self->rows_[index], release, preview);
                    self->nextPreview();
                });
            return;
        }
        if (!active()) return;
        ready_ = true;
        selectLive_->setEnabled(std::any_of(rows_.begin(), rows_.end(), [](const auto& row) {
            return row.canReplaceNow();
        }));
        syncSelection();
    }

    /** @brief 提交期间关闭只取消后续选择，当前事务仍等待读回。 */
    void reject() override
    {
        if (applying_) {
            for (auto* row : std::as_const(pending_)) {
                row->preview.reset();
                row->describeMode("configuration.notApplied");
            }
            pending_.clear();
            close_->setEnabled(false);
            summary_->setText(desktopText("extensions.finishCurrent"));
            return;
        }
        QDialog::reject();
    }

    /** @brief 管理器离线时即使有回调在途，也立即废弃本次审阅。 */
    void done(int result) override
    {
        cancelled_->store(true);
        QDialog::done(result);
    }

private:
    /** @brief 仅可独立提交且校验通过的行持有确认凭据。 */
    struct Row {
        ExtensionItem item;
        QCheckBox* select;
        QLabel* state;
        QLabel* badge;
        std::optional<ExtensionPreview> preview;

        /** @brief 将决策文字同时呈现给视觉用户与键盘读屏用户。 */
        void describeMode(const char* key)
        {
            badge->setText(desktopText(key));
            badge->show();
            select->setAccessibleDescription(badge->text() + QLatin1Char('\n') + state->text());
        }

        /** @brief 宿主给出影响指纹且此刻空闲时，才能由快捷选择勾选。 */
        bool canReplaceNow() const
        {
            return preview && !preview->item.pending && !preview->waitingForIdle && !preview->impactFingerprint.isEmpty();
        }
    };

    /** @brief 父窗口可能先于异步任务退出。 */
    bool active() const { return owner_ && !cancelled_->load() && owner_->groupReview_.data() == this; }

    /** @brief 需要配套时保留原来的配套确认入口，禁止把它拆成独立写入。 */
    void describe(Row& row, const ExtensionRelease& release, const Result<ExtensionPreview>& result)
    {
        if (!result.hasValue()) {
            row.state->setText(QString::fromStdString(result.error().message));
            row.describeMode("extensions.groupBlocked");
            return;
        }
        const auto& review = result.value();
        if (review.item.builtin || !matchesUpdate(review, release, row.item.version, row.item.packageHash) ||
            (review.item.pending && !review.impactFingerprint.isEmpty()) ||
            (review.waitingForIdle && review.impactFingerprint.isEmpty())) {
            row.state->setText(desktopText("extensions.updateUnavailable"));
            row.describeMode("extensions.groupBlocked");
            return;
        }
        if (!review.companions.empty()) {
            row.state->setText(desktopText("extensions.reviewCompanionsSeparately"));
            row.describeMode("extensions.groupSeparate");
            return;
        }
        QStringList lines;
        if (!review.impactFingerprint.isEmpty()) {
            lines = impactLines(review);
            lines << desktopText("extensions.liveUpdateCancellation");
        } else if (review.item.pending) {
            lines << (review.item.state.isEmpty() ? desktopText("extensions.folderRestart") : review.item.state);
        } else {
            lines << desktopText("extensions.checkAfterInstall");
        }
        lines << review.sourceRepository;
        showDigest(row.state->parentWidget(), review.sha256);
        if (review.item.kind != ExtensionKind::Language)
            lines << desktopText("extensions.thisPackageRunsNativeCodeConfirmThat");
        row.state->setText(lines.join(QLatin1Char('\n')));
        row.preview = review;
        row.describeMode(row.canReplaceNow() ? "extensions.groupLive" :
            review.waitingForIdle ? "extensions.groupWaiting" :
            review.item.pending ? "extensions.groupRestart" : "extensions.groupVerify");
        row.select->setEnabled(true);
    }

    /** @brief 未取得全部预览前不可提交，避免后到的冲突改变选择范围。 */
    void syncSelection()
    {
        const auto count = std::count_if(rows_.begin(), rows_.end(), [](const auto& row) {
            return row.preview && row.select->isChecked();
        });
        submit_->setEnabled(ready_ && count > 0 && !applying_);
        if (ready_) summary_->setText(rows_.empty() ? desktopText("extensions.updateUnavailable")
            : desktopText("extensions.selectedCount").arg(static_cast<int>(count)));
    }

    /** @brief 宿主可能长期等待空闲，先提交其余选项。 */
    void apply()
    {
        if (!active() || !ready_ || applying_) return;
        applying_ = true;
        selectLive_->hide();
        submit_->setEnabled(false);
        close_->setText(desktopText("extensions.cancelRemaining"));
        for (auto& row : rows_) {
            row.select->setEnabled(false);
            if (!row.preview) continue;
            if (row.select->isChecked()) pending_.append(&row);
            else {
                row.preview.reset();
                row.describeMode("configuration.notApplied");
            }
        }
        std::stable_partition(pending_.begin(), pending_.end(), [](const auto* row) { return !row->preview->waitingForIdle; });
        nextCommit();
    }

    /** @brief 串行调用原有审阅接口。不可把一组独立结果描述为整体回滚。 */
    void nextCommit()
    {
        if (!active()) return;
        if (pending_.isEmpty()) {
            applying_ = false;
            ready_ = false;
            close_->setEnabled(true);
            close_->setText(desktopText("notifications.close"));
            submit_->hide();
            summary_->setText(desktopText("extensions.folderResults").arg(accepted_).arg(failed_));
            return;
        }
        auto* row = pending_.takeFirst();
        summary_->setText(row->item.name + QStringLiteral(" · ") + desktopText("extensions.applyingChanges"));
        const QPointer<GroupReview> self(this);
        const auto controls = owner_->controls_;
        const auto scheduler = owner_->scheduler_;
        const auto lease = row->preview->download;
        controls->installReviewed(*row->preview).thenOn(scheduler, [self, row, lease](const Result<void>& result) {
            (void)lease;
            if (!self || !self->active()) return;
            self->readBack(*row, result);
            if (self && self->active()) self->nextCommit();
        });
    }

    /** @brief 结果与当前目录不符时保持未知状态，不能把安装成功当成正在运行。 */
    void readBack(Row& row, const Result<void>& result)
    {
        const QPointer<GroupReview> self(this);
        const auto controls = owner_->controls_;
        const auto current = controls->list();
        if (!self || !active()) return;
        const auto& review = *row.preview;
        const ExtensionItem* actual = nullptr;
        if (current.hasValue())
            for (const auto& entry : current.value())
                if (entry.id == row.item.id) actual = &entry;
        if (!result.hasValue()) {
            ++failed_;
            row.state->setText(QString::fromStdString(result.error().message));
            row.describeMode("configuration.failed");
        } else if (!actual || actual->missing || actual->builtin ||
                   actual->version != review.item.version || actual->packageHash != review.sha256) {
            ++failed_;
            row.state->setText(desktopText("extensions.verifyInventory"));
            row.describeMode("extensions.groupUnverified");
        } else {
            ++accepted_;
            row.state->setText(actual->state.isEmpty() ? desktopText(actual->pending ? "extensions.folderRestart" :
                                                                                    "extensions.changesApplied") : actual->state);
            row.describeMode(actual->pending ? "extensions.groupRestart" : "extensions.groupChecked");
            owner_->rememberUpdatedChangelog(actual->id, review.item.version);
        }
        row.preview.reset();
        const auto changed = owner_->changed_;
        changed();
    }

    QPointer<ExtensionDialog> owner_;
    std::shared_ptr<std::atomic_bool> cancelled_;
    std::vector<Row> rows_;
    QList<Row*> pending_;
    std::size_t next_ = 0;
    ActionButton* selectLive_ = nullptr;
    ActionButton* submit_ = nullptr;
    ActionButton* close_ = nullptr;
    QLabel* summary_ = nullptr;
    bool ready_ = false, applying_ = false;
    int accepted_ = 0, failed_ = 0;
};

/** @brief 仅展示已核验的有效动作，原始识别符均作为纯文本。 */
QString suiteAction(host::Action action)
{
    if (action == host::Action::Enable) return desktopText("configuration.enable");
    if (action == host::Action::Disable) return desktopText("configuration.disable");
    return desktopText("extensions.suiteRemove");
}

/** @brief 成员的实际动作可能是仅停用本工作区，保留原因来自宿主。 */
QString suiteStatus(const workbench::SuiteMember& row, const QMap<QString, QString>& names)
{
    using Reason = workbench::SuiteReason;
    switch (row.reason) {
    case Reason::Ready: return suiteAction(row.action);
    case Reason::Independent: return desktopText("extensions.suiteIndependent");
    case Reason::OtherWorkspace: return desktopText("extensions.suiteOther");
    case Reason::Shared: return desktopText("extensions.suiteShared");
    case Reason::Protected: return desktopText("extensions.suiteProtected");
    case Reason::Already: return desktopText("extensions.suiteAlready");
    case Reason::InUse: return desktopText("extensions.suiteUsed").arg(names.value(row.related, row.related));
    case Reason::Dependency: return desktopText("extensions.suiteRequires").arg(names.value(row.related, row.related));
    case Reason::Conflict: return desktopText("extensions.suiteConflict");
    case Reason::Busy: return desktopText("extensions.suiteBusy");
    case Reason::Unknown: return desktopText("extensions.suiteUnknown");
    }
    return desktopText("extensions.suiteUnavailable");
}

/** @brief 组合操作与整组更新共用外观及窗口屏障。每次更改动作都清空选择。 */
class ExtensionDialog::SuiteReviewDialog final : public WorkbenchDialog {
public:
    /** @brief 使用菜单打开时选中的文件夹快照，目录或偏好变化后必须重新审阅。 */
    SuiteReviewDialog(ExtensionDialog* owner, const QStringList& ids, QAction* folders,
                      const std::vector<ExtensionItem>& inventory)
        : WorkbenchDialog(owner->window_), owner_(owner), folders_(folders), layoutAtOpen_(folders->data())
    {
        setObjectName("PluginRuntimeSuiteReview");
        setWindowTitle(desktopText("extensions.manageSuite").remove(QChar(0x2026)));
        setWindowModality(Qt::WindowModal);
        setAttribute(Qt::WA_DeleteOnClose);
        resize(585, 540);
        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(18, 16, 18, 14);
        outer->setSpacing(12);
        auto* actions = new QHBoxLayout;
        modes_ = new QButtonGroup(this);
        for (const auto action : {host::Action::Enable, host::Action::Disable, host::Action::Uninstall}) {
            auto* mode = new ActionButton(suiteAction(action), this);
            mode->setObjectName("PluginRuntimeSuiteMode");
            mode->setAutoDefault(false);
            mode->setCheckable(true);
            connect(mode, &QPushButton::toggled, mode, [mode](bool checked) {
                if (checked) primaryButton(mode);
                else secondaryButton(mode);
                mode->update();
            });
            mode->setChecked(action == host::Action::Enable);
            modes_->addButton(mode, static_cast<int>(action));
            connect(mode, &QPushButton::clicked, this, [this, action] {
                if (action == request_.action || progress_) return;
                request_.action = action;
                for (const auto& row : rows_) row.select->setChecked(false);
                refresh();
            });
            actions->addWidget(mode);
        }
        outer->addLayout(actions);
        intro_ = report(this);
        outer->addWidget(intro_);
        auto* list = reviewPanel(this, outer);
        request_.members = ids;
        request_.action = host::Action::Enable;
        for (const auto& item : inventory) names_.insert(item.id, item.name);
        for (const auto& id : ids) {
            auto* content = reviewCard(list);
            auto* card = content->parentWidget();
            auto* select = createWorkbenchCheckBox({}, card);
            select->setObjectName("PluginRuntimeSuiteMember");
            select->setProperty("PluginRuntimeExtensionId", id);
            select->setText(select->fontMetrics().elidedText(names_.value(id, id), Qt::ElideRight, 385)
                                .replace(QLatin1Char('&'), QStringLiteral("&&")));
            select->setAccessibleName(names_.value(id, id));
            select->setToolTip(id);
            select->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            connect(select, &QCheckBox::clicked, this, [this] { refresh(); });
            content->addWidget(select);
            auto* origin = report(card);
            origin->setObjectName("PluginRuntimeGroupVersion");
            auto* state = report(card);
            state->setObjectName("PluginRuntimeSuiteStatus");
            state->setProperty("PluginRuntimeExtensionId", id);
            content->addWidget(origin);
            content->addWidget(state);
            rows_.insert(id, {select, origin, state, {}});
        }
        list->addStretch();
        summary_ = report(this);
        summary_->setObjectName("PluginRuntimeSuiteSummary");
        outer->addWidget(summary_);
        auto* buttons = new QDialogButtonBox(this);
        select_ = new ActionButton(desktopText("extensions.suiteSelect"), buttons);
        select_->setObjectName("PluginRuntimeSuiteSelect");
        connect(select_, &QPushButton::clicked, this, [this] {
            for (const auto& row : rows_) row.select->setChecked(row.select->isEnabled());
            refresh();
        });
        apply_ = new ActionButton({}, buttons);
        apply_->setObjectName("PluginRuntimeSuiteApply");
        primaryButton(apply_);
        connect(apply_, &QPushButton::clicked, this, [this] { submit(); });
        close_ = new ActionButton(desktopText("extensions.cancel"), buttons);
        close_->setObjectName("PluginRuntimeSuiteClose");
        for (auto* button : {select_, apply_, close_}) {
            button->setAutoDefault(false);
            buttons->addButton(button, QDialogButtonBox::ActionRole);
        }
        close_->setDefault(true);
        connect(close_, &QPushButton::clicked, this, &SuiteReviewDialog::reject);
        outer->addWidget(buttons);
        styleReview(this);
        connect(folders, &QAction::changed, this, [this] { if (!current()) invalidate(); });
        connect(folders, &QObject::destroyed, this, [this] { invalidate(); });
        connect(&timer_, &QTimer::timeout, this, [this] { project(); });
        refresh();
    }

    /** @brief 父窗口销毁时仍允许已进入单项事务的操作安全结算。 */
    ~SuiteReviewDialog() override { if (progress_) progress_->stop = true; }

    /** @brief 运行中取消仅阻止后续项，保留每一步的可查回执。 */
    void reject() override
    {
        if (timer_.isActive()) {
            progress_->stop = true;
            close_->setEnabled(false);
            project();
        } else QDialog::reject();
    }

private:
    /** @brief 审阅项按稳定模块身份寻址，窗口不保持宿主对象指针。 */
    struct Row {
        QCheckBox* select;
        QLabel *origin, *status;
        QString effect;
    };
    /** @brief 防止确认后因移动、重命名或解散而变更操作范围。 */
    bool current() const { return owner_ && folders_ && folders_->data() == layoutAtOpen_ && !invalid_; }
    /** @brief 过期后清空指纹，阻断所有尚未提交的操作。 */
    void invalidate()
    {
        invalid_ = true;
        fingerprint_.clear();
        if (progress_) progress_->stop = true;
        apply_->setEnabled(false);
        select_->setEnabled(false);
        if (!progress_) summary_->setText(desktopText("extensions.suiteChanged"));
    }
    /** @brief 每次重新选择都从宿主取得执行顺序和真实保留原因。 */
    void refresh()
    {
        if (progress_) return;
        if (!current()) return invalidate();
        const bool removing = request_.action == host::Action::Uninstall;
        intro_->setText(desktopText(removing ? "extensions.suiteRemoval" : "extensions.suiteScope"));
        apply_->setText(desktopText(removing ? "extensions.suiteConfirmRemoval" : "extensions.suiteApply"));
        request_.selected.clear();
        for (const auto& id : request_.members) if (rows_[id].select->isChecked()) request_.selected.append(id);
        const QPointer<SuiteReviewDialog> self(this);
        const auto result = owner_->suites.review(request_);
        if (!self) return;
        if (!result.hasValue() || result.value().members.size() != rows_.size()) {
            invalidate();
            summary_->setText(desktopText("extensions.suiteUnavailable"));
            return;
        }
        const auto& review = result.value();
        fingerprint_ = review.fingerprint;
        bool available = false;
        bool disableOnly = removing && !request_.selected.isEmpty();
        for (const auto& item : review.members) {
            if (!rows_.contains(item.moduleId)) return invalidate();
            auto& row = rows_[item.moduleId];
            row.select->setEnabled(row.select->isChecked() || item.selectable());
            available |= row.select->isEnabled();
            const auto owner = item.root == item.moduleId ? desktopText("extensions.suiteEntry") :
                desktopText("extensions.suiteOwner").arg(names_.value(item.root, item.root));
            QStringList identity{item.version, item.moduleId};
            if (!item.root.isEmpty()) identity.append(owner);
            identity.removeAll(QString{});
            row.origin->setText(identity.join(QStringLiteral("  ·  ")));
            if (row.select->isChecked() && item.action != host::Action::Disable) disableOnly = false;
            row.effect = suiteAction(item.action);
            row.status->setText(suiteStatus(item, names_));
            row.select->setAccessibleDescription(row.status->text());
        }
        // 只勾选共享项时宿主仅停用本工作区，不能向用户承诺移除包。
        if (disableOnly) apply_->setText(suiteAction(host::Action::Disable));
        select_->setEnabled(available);
        apply_->setEnabled(!fingerprint_.isEmpty() && !request_.selected.isEmpty());
        QStringList order;
        for (const auto& id : review.order) order.append(names_.value(id, id));
        if (!order.isEmpty()) summary_->setText(desktopText("extensions.suiteOrder").arg(order.join(QStringLiteral(" → "))));
        else if (!request_.selected.isEmpty()) summary_->setText(desktopText("extensions.suiteInvalid"));
        else summary_->setText(desktopText(available ? "extensions.suiteEmpty" : "extensions.suiteRetained"));
    }
    /** @brief 只允许一个在途请求。用户重开窗口时不会延续上一次的选择。 */
    void submit()
    {
        if (fingerprint_.isEmpty() || progress_ || !current()) return invalidate();
        progress_ = std::make_shared<workbench::SuiteProgress>();
        for (const auto& row : rows_) row.select->setEnabled(false);
        for (auto* mode : modes_->buttons()) mode->setEnabled(false);
        select_->hide();
        apply_->hide();
        close_->setText(desktopText("extensions.suiteStop"));
        timer_.start(40);
        const QPointer<SuiteReviewDialog> self(this);
        const auto scheduler = owner_->scheduler_;
        const auto task = owner_->suites.apply(request_, fingerprint_, progress_);
        task.thenOn(scheduler, [self](const Result<void>& result) {
            if (!self) return;
            self->timer_.stop();
            if (!result.hasValue()) {
                if (result.error().code == ErrorCode::OperationCancelled) self->stopped_ = true;
                else if (result.error().code == ErrorCode::ConfigConflict) self->invalid_ = true;
                else self->failed_ = true;
                const auto& error = result.error();
                const auto detail = QString::fromStdString(error.phase + " " + error.message).trimmed();
                if (!detail.isEmpty()) self->summary_->setToolTip("<qt>" + detail.toHtmlEscaped() + "</qt>");
            }
            self->project();
            self->close_->setEnabled(true);
            self->close_->setText(desktopText("extensions.suiteClose"));
            if (self->owner_ && self->owner_->changed_) self->owner_->changed_();
        });
        if (self) project();
    }
    /** @brief 仅按读回成功的身份标为完成，失败项与未执行项分列。 */
    void project()
    {
        const auto& done = progress_->completed;
        for (const auto& id : request_.selected) {
            auto& row = rows_[id];
            if (done.contains(id)) row.status->setText(desktopText("extensions.suiteDone").arg(row.effect));
            else if (!stopped_ && id == progress_->current) row.status->setText(desktopText(
                timer_.isActive() ? "extensions.suiteWorking" : "extensions.suiteFailure"));
            else row.status->setText(desktopText("extensions.suitePending"));
        }
        auto summary = desktopText("extensions.suiteTotals").arg(done.size()).arg(request_.selected.size());
        if (invalid_) summary += "  " + desktopText("extensions.suiteChanged");
        else if (progress_->stop && timer_.isActive()) summary += "  " + desktopText("extensions.suiteStopping");
        else if (stopped_) summary += "  " + desktopText("extensions.suiteStopped");
        else if (failed_) summary += "  " + desktopText("extensions.suiteFailed");
        summary_->setText(summary);
    }

    QPointer<ExtensionDialog> owner_;
    QPointer<QAction> folders_;
    QVariant layoutAtOpen_;
    QMap<QString, QString> names_;
    QMap<QString, Row> rows_;
    workbench::SuiteRequest request_;
    std::shared_ptr<workbench::SuiteProgress> progress_;
    QString fingerprint_;
    QTimer timer_;
    QButtonGroup* modes_;
    QLabel *intro_, *summary_;
    ActionButton *select_, *apply_, *close_;
    bool invalid_ = false, failed_ = false, stopped_ = false;
};

Result<void> ExtensionDialog::manageSuite(const QStringList& ids, QAction* layout)
{
    if (!layout || !suites.review || !suites.apply)
        return Result<void>::failure(makeError(ErrorCode::DependencyMissing,
            desktopText("extensions.suiteUnavailable").toStdString()));
    return openGroupReview([&](const auto& inventory) { return new SuiteReviewDialog(this, ids, layout, inventory); });
}

Result<void> ExtensionDialog::reviewUpdates(const QStringList& ids)
{
    QPointer<GroupReview> guard;
    const auto result = openGroupReview([&](const auto& inventory) {
        guard = new GroupReview(this, ids, inventory);
        return guard.data();
    });
    if (guard) guard->nextPreview();
    return result;
}

Result<void> ExtensionDialog::openGroupReview(const std::function<QDialog*(const std::vector<ExtensionItem>&)>& create)
{
    if (groupReview_) {
        groupReview_->raise();
        groupReview_->activateWindow();
        return Result<void>::success();
    }
    if (packageActionsBusy(ExtensionAction::Install))
        return Result<void>::failure(makeError(ErrorCode::ConfigConflict,
            desktopText("home.anOperationIsAlreadyInProgress").toStdString()));
    const QPointer<ExtensionDialog> self(this);
    const auto controls = controls_;
    const auto inventory = controls->list();
    if (!inventory.hasValue()) return Result<void>::failure(inventory.error());
    if (!self) return Result<void>::success();
    auto* review = create(inventory.value());
    groupReview_ = review;
    connect(review, &QDialog::finished, this, [this] {
        groupReview_.clear();
        queueAutomaticUpdates();
    });
    review->open();
    return Result<void>::success();
}
} // namespace plugin_runtime::ui::detail

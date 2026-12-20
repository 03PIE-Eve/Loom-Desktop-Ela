/** @file extension_group.cpp
 * @brief 文件夹更新先审阅各成员的实际包，独立提交，保留逐项生效结果。
 */
#include "extension_dialog_p.hpp"
#include "extension_review_p.hpp"
#include "extension_actions_p.hpp"
#include "theme_palette_p.hpp"
#include <ElaDialog.h>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>
#include <algorithm>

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
} // namespace

/** @brief 本次窗口持有审阅租约，取消后到达的下载结果不能触发安装。 */
class ExtensionDialog::GroupReview final : public QDialog {
public:
    /** @brief 不默认勾选，不依据同组关系给额外包授权。 */
    GroupReview(ExtensionDialog* owner, const QStringList& ids, const std::vector<ExtensionItem>& inventory)
        : QDialog(owner->window_), owner_(owner), cancelled_(std::make_shared<std::atomic_bool>(false))
    {
        setObjectName("PluginRuntimeGroupReview");
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(desktopText("extensions.reviewFolderUpdates"));
        setWindowModality(Qt::WindowModal);
        bindWorkbenchPalette(this);
        resize(570, 470);
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(18, 16, 18, 14);
        auto* intro = report(this);
        intro->setText(desktopText("extensions.folderUpdateScope"));
        layout->addWidget(intro);
        auto* scroll = new QScrollArea(this);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        layout->addWidget(scroll, 1);
        auto* panel = new QWidget(scroll);
        auto* list = new QVBoxLayout(panel);
        list->setSpacing(7);
        scroll->setWidget(panel);
        QSet<QString> shown;
        for (const auto& id : ids) {
            if (shown.contains(id)) continue;
            shown.insert(id);
            const auto item = std::find_if(inventory.begin(), inventory.end(), [&id](const auto& x) { return x.id == id; });
            if (item == inventory.end() || !item->update || item->missing || item->pending) continue;
            auto* select = new QCheckBox(panel);
            select->setText(item->name + QStringLiteral("   ") + item->version + QStringLiteral(" → ") + item->update->version);
            select->setObjectName("PluginRuntimeGroupMember");
            select->setProperty("PluginRuntimeExtensionId", id);
            select->setEnabled(false);
            connect(select, &QCheckBox::toggled, this, [this] { syncSelection(); });
            list->addWidget(select);
            auto* state = report(panel);
            state->setObjectName("PluginRuntimeGroupStatus");
            state->setProperty("PluginRuntimeExtensionId", id);
            state->setText(desktopText("extensions.downloadingPackage"));
            state->setIndent(18);
            list->addWidget(state);
            list->addSpacing(8);
            rows_.push_back({*item, select, state, {}});
        }
        list->addStretch();
        summary_ = report(this);
        summary_->setObjectName("PluginRuntimeGroupSummary");
        layout->addWidget(summary_);
        auto* buttons = new QDialogButtonBox(this);
        selectLive_ = buttons->addButton(desktopText("extensions.onlyLiveUpdates"), QDialogButtonBox::ActionRole);
        selectLive_->setObjectName("PluginRuntimeOnlyLiveUpdates");
        selectLive_->setEnabled(false);
        selectLive_->setAutoDefault(false);
        connect(selectLive_, &QPushButton::clicked, this, [this] {
            for (auto& row : rows_) row.select->setChecked(row.canReplaceNow());
        });
        submit_ = buttons->addButton(desktopText("extensions.applySelected"), QDialogButtonBox::ActionRole);
        submit_->setObjectName("PluginRuntimeApplySelected");
        submit_->setEnabled(false);
        submit_->setAutoDefault(false);
        close_ = buttons->addButton(desktopText("extensions.cancel"), QDialogButtonBox::RejectRole);
        close_->setDefault(true);
        connect(submit_, &QPushButton::clicked, this, [this] { apply(); });
        connect(buttons, &QDialogButtonBox::rejected, this, &GroupReview::reject);
        layout->addWidget(buttons);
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
                continue;
            }
            const auto release = owner_->availablePackageUpdate(row.item);
            if (!self || !active()) return;
            if (!release) {
                row.state->setText(desktopText("extensions.updateUnavailable"));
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
        std::optional<ExtensionPreview> preview;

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
            return;
        }
        const auto& review = result.value();
        if (review.item.builtin || !matchesUpdate(review, release, row.item.version, row.item.packageHash) ||
            (review.item.pending && !review.impactFingerprint.isEmpty()) ||
            (review.waitingForIdle && review.impactFingerprint.isEmpty())) {
            row.state->setText(desktopText("extensions.updateUnavailable"));
            return;
        }
        if (!review.companions.empty()) {
            row.state->setText(desktopText("extensions.reviewCompanionsSeparately"));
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
        lines << review.item.id << review.sourceRepository << QStringLiteral("SHA-256  ") + review.sha256;
        if (review.item.kind != ExtensionKind::Language)
            lines << desktopText("extensions.thisPackageRunsNativeCodeConfirmThat");
        row.state->setText(lines.join(QLatin1Char('\n')));
        row.preview = review;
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
            if (row.preview && row.select->isChecked()) pending_.append(&row);
            else row.preview.reset();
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
        } else if (!actual || actual->missing || actual->builtin ||
                   actual->version != review.item.version || actual->packageHash != review.sha256) {
            ++failed_;
            row.state->setText(desktopText("extensions.verifyInventory"));
        } else {
            ++accepted_;
            row.state->setText(actual->state.isEmpty() ? desktopText(actual->pending ? "extensions.folderRestart" :
                                                                                    "extensions.changesApplied") : actual->state);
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
    QPushButton* selectLive_ = nullptr;
    QPushButton* submit_ = nullptr;
    QPushButton* close_ = nullptr;
    QLabel* summary_ = nullptr;
    bool ready_ = false, applying_ = false;
    int accepted_ = 0, failed_ = 0;
};

Result<void> ExtensionDialog::reviewUpdates(const QStringList& ids)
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
    auto* review = new GroupReview(this, ids, inventory.value());
    groupReview_ = review;
    connect(review, &QDialog::finished, this, [this] {
        groupReview_.clear();
        queueAutomaticUpdates();
    });
    const QPointer<GroupReview> guard(review);
    review->open();
    if (guard) guard->nextPreview();
    return Result<void>::success();
}
} // namespace plugin_runtime::ui::detail

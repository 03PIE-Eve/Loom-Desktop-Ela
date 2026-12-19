#include "workbench_status_p.hpp"
#include "appearance_p.hpp"
#include "desktop_text.hpp"
#include "output_p.hpp"
#include <ElaMenu.h>
#include <ElaStatusBarStyle.h>
#include <ElaToolButton.h>
#include <QAction>
#include <QEvent>
#include <QHBoxLayout>
#include <QPointer>
#include <QResizeEvent>
#include <QStackedWidget>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QTimer>
#include <algorithm>
#include <utility>

namespace plugin_runtime::ui::detail {
class StatusEntryButton final : public ElaToolButton {
public:
    using ElaToolButton::ElaToolButton;

    void setInteractive(bool interactive)
    {
        interactive_ = interactive;
        setFocusPolicy(interactive ? Qt::StrongFocus : Qt::NoFocus);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QStyleOptionToolButton option;
        initStyleOption(&option);
        if (option.toolButtonStyle != Qt::ToolButtonIconOnly) {
            const int iconSpace = option.toolButtonStyle == Qt::ToolButtonTextBesideIcon
                ? option.iconSize.width() + 12 : 10;
            option.text = option.fontMetrics.elidedText(option.text, Qt::ElideRight, std::max(0, width() - iconSpace));
        }
        QStylePainter painter(this);
        painter.drawComplexControl(QStyle::CC_ToolButton, option);
    }

    bool event(QEvent* event) override
    {
        if (!interactive_ &&
            (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick ||
             event->type() == QEvent::MouseButtonRelease)) {
            event->ignore();
            return true;
        }
        return ElaToolButton::event(event);
    }

private:
    bool interactive_ = true;
};

namespace {
constexpr int statusHeight = 24;
constexpr int horizontalGap = 4;

StatusEntryButton* statusButton(QWidget* parent, const char* name, ElaIconType::IconName icon = ElaIconType::None)
{
    auto button = new StatusEntryButton(parent);
    button->setObjectName(name);
    button->setIsTransparent(true);
    button->setBorderRadius(4);
    auto font = button->font();
    font.setPixelSize(13);
    button->setFont(font);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setFixedHeight(statusHeight);
    button->setIconSize(QSize(14, 14));
    if (icon != ElaIconType::None) button->setElaIcon(icon);
    return button;
}

void label(ElaToolButton* button, const QString& text, const QString& description,
           Qt::ToolButtonStyle style, int maximumWidth)
{
    button->setToolButtonStyle(style);
    button->setText(text.simplified());
    button->setAccessibleName(description);
    button->setToolTip(QStringLiteral("<span>%1</span>").arg(description.toHtmlEscaped()));
    button->setMaximumWidth(maximumWidth);
}

void bindAction(ElaToolButton* button, QAction* action)
{
    button->setEnabled(action && action->isEnabled());
    if (!action) return;
    QObject::connect(button, &QToolButton::clicked, action, &QAction::trigger);
    QObject::connect(action, &QAction::changed, button, [button, action] { button->setEnabled(action->isEnabled()); });
}
}

WorkbenchStatusBar::WorkbenchStatusBar(QWidget* parent)
    : QStatusBar(parent), strip_(new QWidget(this)), left_(new QHBoxLayout), right_(new QHBoxLayout),
      errors_(statusButton(strip_, "PluginRuntimeStatusErrors", ElaIconType::CircleXmark)),
      warnings_(statusButton(strip_, "PluginRuntimeStatusWarnings", ElaIconType::TriangleExclamation)),
      page_(statusButton(strip_, "PluginRuntimeCurrentPage")),
      bell_(statusButton(strip_, "PluginRuntimeShowNotifications", ElaIconType::Bell)),
      overflow_(statusButton(strip_, "PluginRuntimeStatusOverflow", ElaIconType::Ellipsis)),
      messageStack_(new QStackedWidget(strip_)),
      notification_(new StatusBarText({}, messageStack_)),
      feedback_(new StatusBarText({}, messageStack_)), feedbackTimer_(new QTimer(this))
{
    setObjectName("PluginRuntimeStatusBar");
    setFixedHeight(28);
    // setStyle 不接管所有权，样式表还可能包装当前样式。
    auto* statusStyle = new ElaStatusBarStyle;
    statusStyle->setParent(this);
    setStyle(statusStyle);
    setProperty("ElaRoundPanelCorners", true);
    setStyleSheet(QStringLiteral("#PluginRuntimeStatusBar{background:transparent;}"));
    setSizeGripEnabled(false);
    setContentsMargins(8, 0, 8, 0);
    auto row = new QHBoxLayout(strip_);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(horizontalGap);
    left_->setSpacing(horizontalGap);
    right_->setSpacing(horizontalGap);
    strip_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    strip_->installEventFilter(this);

    messageStack_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    messageStack_->setFixedHeight(statusHeight);
    notification_->setObjectName("PluginRuntimeNotification");
    feedback_->setObjectName("PluginRuntimeStatusFeedback");
    messageStack_->addWidget(notification_);
    messageStack_->addWidget(feedback_);
    feedbackTimer_->setSingleShot(true);
    connect(feedbackTimer_, &QTimer::timeout, this, [this] { messageStack_->setCurrentWidget(notification_); });

    bell_->setIconSize(QSize(17, 17));
    bell_->setMinimumWidth(30);
    bell_->setAccessibleName(plugin_runtime::desktopText("management.notificationCenter"));
    bell_->setToolTip(bell_->accessibleName());
    overflow_->setAccessibleName(plugin_runtime::desktopText("status.moreItems"));
    overflow_->setToolTip(overflow_->accessibleName());
    overflow_->setFixedWidth(26);
    overflow_->hide();
    connect(overflow_, &QToolButton::clicked, this, [this] { showOverflow(); });

    row->addWidget(errors_);
    row->addWidget(warnings_);
    row->addLayout(left_);
    row->addWidget(messageStack_, 1);
    row->addLayout(right_);
    row->addWidget(overflow_);
    row->addWidget(page_);
    row->addWidget(bell_);
    addPermanentWidget(strip_, 1);
    setPage(plugin_runtime::desktopText("workbench.noPageOpen"));
    setProblems(0, 0, false);
}

void WorkbenchStatusBar::bindActions(QAction* page, std::function<void(ProblemSeverity)> showProblems)
{
    bindAction(page_, page);
    connect(errors_, &QToolButton::clicked, this, [showProblems] { showProblems(ProblemSeverity::Error); });
    connect(warnings_, &QToolButton::clicked, this, [showProblems] { showProblems(ProblemSeverity::Warning); });
}

void WorkbenchStatusBar::setPage(QString title)
{
    label(page_, title, plugin_runtime::desktopText("status.openPage").arg(title), Qt::ToolButtonTextOnly, 190);
    fitEntries();
}

void WorkbenchStatusBar::setProblems(int errors, int warnings, bool available)
{
    if (problemsAvailable_ == available && (!available || (errorsCount_ == errors && warningsCount_ == warnings)))
        return;
    problemsAvailable_ = available;
    if (available) {
        errorsCount_ = errors;
        warningsCount_ = warnings;
    }
    const auto hint = [available](const char* key, int count) {
        const auto action = plugin_runtime::desktopText(key).arg(count);
        return available ? action : plugin_runtime::desktopText("status.problemCountsUnavailable").arg(action);
    };
    label(errors_, QString::number(errorsCount_), hint("status.openErrors", errorsCount_), Qt::ToolButtonTextBesideIcon, 90);
    label(warnings_, QString::number(warningsCount_), hint("status.openWarnings", warningsCount_), Qt::ToolButtonTextBesideIcon, 90);
    fitEntries();
}

void WorkbenchStatusBar::showFeedback(const QString& message, int timeout)
{
    feedback_->setText(message);
    messageStack_->setCurrentWidget(feedback_);
    feedbackTimer_->start(timeout);
}

void WorkbenchStatusBar::setPluginEntries(std::vector<StatusBarEntry> entries)
{
    const auto same = [](const auto& left, const auto& right) {
        return left.key == right.key && left.text == right.text && left.tooltip == right.tooltip &&
               left.icon == right.icon && left.left == right.left && left.enabled == right.enabled &&
               left.actionId == right.actionId && bool(left.trigger) == bool(right.trigger);
    };
    if (overflowMenu_ && !std::equal(entries_.begin(), entries_.end(), entries.begin(), entries.end(), same))
        overflowMenu_->hide();
    entries_ = std::move(entries);
    const auto keys = buttons_.keys();
    for (const auto& key : keys) {
        if (!findEntry(key)) {
            auto old = buttons_.take(key);
            left_->removeWidget(old);
            right_->removeWidget(old);
            old->hide();
            old->deleteLater();
        }
    }
    int leftIndex = 0, rightIndex = 0;
    for (const auto& entry : entries_) {
        auto button = buttons_.value(entry.key);
        if (!button) {
            button = statusButton(strip_, "PluginRuntimeStatusPluginEntry");
            button->setProperty("PluginRuntimeStatusEntryKey", entry.key);
            buttons_.insert(entry.key, button);
            connect(button, &QToolButton::clicked, this, [this, key = entry.key] { triggerEntry(key); });
        }
        if (entry.icon != ElaIconType::None) button->setElaIcon(entry.icon);
        const auto style = entry.icon == ElaIconType::None ? Qt::ToolButtonTextOnly : Qt::ToolButtonTextBesideIcon;
        label(button, entry.text, entry.tooltip.isEmpty() ? entry.text : entry.tooltip, style, 170);
        const bool interactive = !entry.actionId.isEmpty() || bool(entry.trigger);
        button->setEnabled(!interactive || entry.enabled);
        button->setInteractive(interactive);
        auto& index = entry.left ? leftIndex : rightIndex;
        auto layout = entry.left ? left_ : right_;
        if (layout->itemAt(index) && layout->itemAt(index)->widget() == button) {
            ++index;
            continue;
        }
        left_->removeWidget(button);
        right_->removeWidget(button);
        layout->insertWidget(index++, button);
    }
    fitEntries();
}

const StatusBarEntry* WorkbenchStatusBar::findEntry(const QString& key) const
{
    const auto found = std::find_if(entries_.cbegin(), entries_.cend(), [&key](const auto& entry) { return entry.key == key; });
    return found == entries_.cend() ? nullptr : &*found;
}

void WorkbenchStatusBar::triggerEntry(const QString& key)
{
    const auto entry = findEntry(key);
    if (!entry || !entry->enabled || !entry->trigger) return;
    const auto invoke = entry->trigger;
    invoke();
}

void WorkbenchStatusBar::fitEntries()
{
    constexpr int messageRoom = 45;
    const auto buttonWidth = [](const auto* button) {
        return std::clamp(button->sizeHint().width(), button->minimumWidth(), button->maximumWidth());
    };
    const int essential = buttonWidth(errors_) + buttonWidth(warnings_) + buttonWidth(page_) +
                          buttonWidth(bell_) + 5 * horizontalGap;
    int remaining = strip_->width() - essential - messageRoom;
    const auto entryWidth = [this, &buttonWidth](const StatusBarEntry& entry) {
        return buttonWidth(buttons_.value(entry.key)) + horizontalGap;
    };
    int total = 0;
    for (const auto& entry : entries_) total += entryWidth(entry);
    if (total > remaining && !entries_.empty()) remaining -= overflow_->width() + horizontalGap;
    std::vector<QString> overflowKeys;
    for (const auto& entry : entries_) {
        const auto button = buttons_.value(entry.key);
        const auto width = entryWidth(entry);
        const bool show = remaining >= width;
        if (show) remaining -= width;
        else overflowKeys.push_back(entry.key);
        button->setVisible(show);
    }
    if (overflowMenu_ && overflowKeys_ != overflowKeys)
        overflowMenu_->hide();
    overflowKeys_ = std::move(overflowKeys);
    overflow_->setVisible(!overflowKeys_.empty());
}

void WorkbenchStatusBar::showOverflow()
{
    if (overflowMenu_ && overflowMenu_->isVisible()) return;
    auto menu = new ElaMenu(overflow_);
    overflowMenu_ = menu;
    for (const auto& key : overflowKeys_) {
        const auto* entry = findEntry(key);
        if (!entry) continue;
        auto text = entry->text;
        text.replace(QLatin1Char('&'), QStringLiteral("&&"));
        auto action = entry->icon == ElaIconType::None ? menu->addAction(text) : menu->addElaIconAction(entry->icon, text);
        action->setEnabled(entry->enabled && bool(entry->trigger));
        connect(action, &QAction::triggered, menu, [this, key, actionId = entry->actionId] {
            if (const auto* current = findEntry(key); current && current->actionId == actionId)
                triggerEntry(key);
        });
    }
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    const auto anchor = overflow_->mapToGlobal(QPoint(0, 0));
    menu->popup(anchor - QPoint(0, menu->sizeHint().height()));
}

void WorkbenchStatusBar::resizeEvent(QResizeEvent* event)
{
    QStatusBar::resizeEvent(event);
    fitEntries();
}

bool WorkbenchStatusBar::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == strip_ && (event->type() == QEvent::LayoutRequest || event->type() == QEvent::Resize))
        fitEntries();
    return QStatusBar::eventFilter(watched, event);
}
}

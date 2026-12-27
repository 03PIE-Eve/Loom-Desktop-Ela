#pragma once

#include <QStatusBar>
#include <ElaWidgetToolsDef.h>
#include <QHash>
#include <QPointer>
#include <QString>
#include <functional>
#include <optional>
#include <vector>

class ElaMenu;
class ElaToolButton;
class QHBoxLayout;
class QResizeEvent;
class QStackedWidget;
class QTimer;

namespace plugin_runtime::ui::detail {
class StatusBarText;
class StatusEntryButton;
enum class ProblemSeverity;

struct StatusBarEntry {
    QString key, text, tooltip;
    ElaIconType::IconName icon = ElaIconType::None;
    bool left = true;
    bool enabled = false;
    std::function<void()> trigger;
    QString actionId;
};

/** Projects workbench actions and plugin contributions into a single status bar. */
class WorkbenchStatusBar final : public QStatusBar {
public:
    explicit WorkbenchStatusBar(QWidget* parent);
    void bindProblems(std::function<void(ProblemSeverity)> showProblems);
    /** @brief 更新只读的扩展和实例摘要，不随当前页签切换。 */
    void setSummary(const QString& text);
    void setProblems(int errors, int warnings, bool available);
    void setPluginEntries(std::vector<StatusBarEntry> entries);
    void showFeedback(const QString& message, int timeout);
    StatusBarText* notificationText() const { return notification_; }
    ElaToolButton* bell() const { return bell_; }

protected:
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    const StatusBarEntry* findEntry(const QString& key) const;
    void triggerEntry(const QString& key);
    void fitEntries();
    void showOverflow();
    QWidget* strip_;
    QHBoxLayout *left_, *right_;
    ElaToolButton *errors_, *warnings_, *bell_, *overflow_;
    StatusBarText* summary_;
    QStackedWidget* messageStack_;
    StatusBarText *notification_, *feedback_;
    QTimer* feedbackTimer_;
    QHash<QString, StatusEntryButton*> buttons_;
    QPointer<ElaMenu> overflowMenu_;
    std::vector<StatusBarEntry> entries_;
    std::vector<QString> overflowKeys_;
    int errorsCount_ = 0, warningsCount_ = 0;
    std::optional<bool> problemsAvailable_;
};
}

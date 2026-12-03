#pragma once

#include <ElaStatusBar.h>
#include <ElaWidgetToolsDef.h>
#include <QHash>
#include <QPointer>
#include <QString>
#include <functional>
#include <optional>
#include <vector>

class QAction;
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
class WorkbenchStatusBar final : public ElaStatusBar {
public:
    explicit WorkbenchStatusBar(QWidget* parent);
    void bindActions(QAction* page, std::function<void(ProblemSeverity)> showProblems);
    void setPage(QString title);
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
    ElaToolButton *errors_, *warnings_, *page_, *bell_, *overflow_;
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

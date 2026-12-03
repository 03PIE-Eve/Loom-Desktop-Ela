#pragma once

#include <QObject>
#include <QPointer>

class ElaDialog;
class ElaText;
class ElaPushButton;
class QWidget;

namespace plugin_runtime::ui::detail {
class ExtensionReadmeView;
class WorkbenchUpdates;

/** A single workbench-owned view of the installed platform and its updater. */
class AboutDialog final : public QObject {
public:
    explicit AboutDialog(QWidget* owner);
    void bindUpdates(WorkbenchUpdates* updates);
    void show();
    void close();

private:
    void render();

    ElaDialog* window_;
    QPointer<WorkbenchUpdates> updates_;
    ElaText* version_;
    ElaText* updateStatus_;
    ElaPushButton* check_;
    ElaPushButton* review_;
    ExtensionReadmeView* changelog_;
    bool positioned_ = false;
};
}

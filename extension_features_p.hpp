#pragma once
#include "workbench_p.hpp"
#include <ElaScrollArea.h>
#include <QStringList>
#include <vector>

class ElaText;
class QPlainTextEdit;

namespace plugin_runtime::ui { struct ExtensionItem; }
namespace plugin_runtime::ui::detail {
struct ExtensionContribution {
    QString id, title, instance;
    bool window = false;
};

/** Instance rows use stable host keys. Contributions belong to their exact instance generation. */
struct ExtensionWorkspace {
    std::vector<HomePlugin> instances;
    std::vector<ExtensionContribution> pages, commands;
};

class ExtensionFeaturesView final : public ElaScrollArea {
public:
    explicit ExtensionFeaturesView(QWidget* parent);
    bool setContent(const ExtensionItem* item, const ExtensionWorkspace& workspace);

private:
    QWidget *capabilities_, *desktop_, *language_, *configuration_, *pages_, *commands_;
    QPlainTextEdit* defaults_;
    ElaText *capabilityText_, *desktopText_, *runtimeVersion_, *pageList_, *commandList_;
    QString configSource_;
    bool hasDefaults_ = false;
};
}

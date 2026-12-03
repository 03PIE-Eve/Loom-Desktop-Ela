#pragma once
#include <plugin_runtime/qt/scheduler.hpp>
#include <plugin_runtime/ui/status_bar.hpp>
#include "output_p.hpp"

namespace plugin_runtime::ui::detail {
struct ServicesControl;
struct StatusContributions;
class WorkbenchStatusBar;

std::shared_ptr<StatusContributions> createStatusContributions(std::shared_ptr<qt::QtScheduler> scheduler,
    const std::shared_ptr<ServicesControl>& commands, WorkbenchStatusBar* bar, WindowAccess access);
std::shared_ptr<StatusBarServiceV1> statusBarService(const std::shared_ptr<StatusContributions>& control);
Task<void> closeStatusContributions(const std::shared_ptr<StatusContributions>& control);
}

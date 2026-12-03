#pragma once

#include "platform_update_service.hpp"
#include <functional>

namespace plugin_runtime::ui::detail {
struct PlatformUpdateAccess {
    std::function<workbench::PlatformUpdateStatus()> status;
    std::function<Task<void>()> check;
};
}

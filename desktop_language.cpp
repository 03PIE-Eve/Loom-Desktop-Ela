#include "desktop_language_p.hpp"
#include "desktop_text.hpp"
#include <QHash>

namespace plugin_runtime::ui::detail {
namespace {
class DesktopTranslator final : public plugin_runtime::detail::DesktopMessageTranslator {
public:
    using DesktopMessageTranslator::DesktopMessageTranslator;

    QString translate(const char* context, const char* source, const char*, int) const override
    {
        const QLatin1String domain(context);
        // Ela context menus still provide their upstream Chinese source labels.
        if (domain != QLatin1String("ElaLineEdit") && domain != QLatin1String("ElaSpinBox") &&
            domain != QLatin1String("ElaSpinBoxPrivate") &&
            domain != QLatin1String("ElaScrollBar") && domain != QLatin1String("ElaPlainTextEdit"))
            return {};
        static const QHash<QByteArray, const char*> labels{
            {"撤销", "ela.menu.undo"}, {"恢复", "ela.menu.redo"},
            {"剪切", "ela.menu.cut"}, {"复制", "ela.menu.copy"},
            {"粘贴", "ela.menu.paste"}, {"删除", "ela.menu.delete"},
            {"全选", "ela.menu.selectAll"}, {"增加", "ela.menu.increase"},
            {"减少", "ela.menu.decrease"}, {"滚动到此处", "ela.menu.scrollHere"},
            {"左边缘", "ela.menu.leftEdge"}, {"右边缘", "ela.menu.rightEdge"},
            {"顶端", "ela.menu.top"}, {"底部", "ela.menu.bottom"},
            {"向左翻页", "ela.menu.pageLeft"}, {"向右翻页", "ela.menu.pageRight"},
            {"向上翻页", "ela.menu.pageUp"}, {"向下翻页", "ela.menu.pageDown"},
            {"向左滚动", "ela.menu.scrollLeft"}, {"向右滚动", "ela.menu.scrollRight"},
            {"向上滚动", "ela.menu.scrollUp"}, {"向下滚动", "ela.menu.scrollDown"}
        };
        const auto id = labels.value(source);
        return id ? message(plugin_runtime::detail::MessageCatalog::Desktop, QString::fromLatin1(id)) : QString{};
    }

};
}

std::shared_ptr<QTranslator> acquireDesktopTranslator(const QJsonObject& translations)
{
    // Qt resolves translations process-wide. Keep one snapshot while any desktop window owns it.
    static std::weak_ptr<DesktopTranslator> installed;
    if (auto translator = installed.lock()) return translator;
    auto translator = std::make_shared<DesktopTranslator>(translations);
    installed = translator;
    QCoreApplication::installTranslator(translator.get());
    return translator;
}
}

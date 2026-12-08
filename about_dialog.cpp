#include "about_dialog_p.hpp"

#include "appearance_p.hpp"
#include "brand_p.hpp"
#include "desktop_text.hpp"
#include "extension_readme_p.hpp"
#include "fixed_tabs_p.hpp"
#include "workbench_dialog_p.hpp"
#include "workbench_updates_p.hpp"
#include <ElaDialog.h>
#include <ElaText.h>
#include <ElaTheme.h>
#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QScreen>
#include <QVBoxLayout>
#include <algorithm>

namespace plugin_runtime::ui::detail {
namespace {
ElaText* text(QWidget* parent, const QString& value, int size)
{
    auto label = new ElaText(value, size, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}
}

AboutDialog::AboutDialog(QWidget* owner)
    : QObject(createWorkbenchDialog(owner)), window_(static_cast<ElaDialog*>(parent()))
{
    window_->setObjectName("PluginRuntimeAboutDialog");
    window_->setWindowTitle(productText("workbench.about"));
    window_->setWindowIcon(QApplication::windowIcon());
    window_->setIsStayTop(false);
    window_->setWindowButtonFlags(ElaAppBarType::CloseButtonHint);

    auto layout = new QVBoxLayout(window_);
    layout->setContentsMargins(22, 18, 22, 18);
    layout->setSpacing(14);
    auto header = new QHBoxLayout;
    header->setSpacing(16);
    auto logo = new QLabel(window_);
    logo->setObjectName("PluginRuntimeAboutBrandIcon");
    const auto refreshLogo = [logo] {
        const auto art = themedProductIcon();
        logo->setVisible(!art.isNull());
        const QSize logicalSize(96, 48);
        const auto scale = logo->devicePixelRatioF();
        const auto qtScalesIcons = QApplication::testAttribute(Qt::AA_UseHighDpiPixmaps);
        auto pixmap = art.pixmap(logo->window()->windowHandle(), qtScalesIcons ? logicalSize : logicalSize * scale);
        if (!qtScalesIcons && !pixmap.isNull()) pixmap.setDevicePixelRatio(scale);
        logo->setPixmap(pixmap);
    };
    connect(eTheme, &ElaTheme::themeModeChanged, logo, refreshLogo);
    refreshLogo();
    header->addWidget(logo, 0, Qt::AlignVCenter);
    auto identity = new QVBoxLayout;
    identity->setSpacing(2);
    const auto studio = qApp->property("workbench.brand.studio").toString();
    auto title = text(window_, studio.isEmpty() ? QApplication::applicationDisplayName()
                                                 : productText("workbench.productByStudio", studio), 28);
    title->setObjectName("PluginRuntimeAboutProduct");
    title->setIsBold(true);
    identity->addWidget(title);
    version_ = text(window_, {}, 14);
    version_->setObjectName("PluginRuntimeAboutVersion");
    version_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    secondaryText(version_);
    identity->addWidget(version_);
    auto maintainer = text(window_, desktopText("workbench.maintainedBy").arg(QStringLiteral("03pie")), 14);
    secondaryText(maintainer);
    identity->addWidget(maintainer);
    header->addLayout(identity, 1);
    layout->addLayout(header);

    auto tabs = new FixedDiagnosticsTabs(window_);
    tabs->setObjectName("PluginRuntimeAboutTabs");
    auto overview = new QWidget(tabs);
    auto overviewLayout = new QVBoxLayout(overview);
    overviewLayout->setContentsMargins(8, 16, 8, 4);
    overviewLayout->setSpacing(10);
    auto updateHeading = text(overview, productText("workbench.platformUpdate"), 18);
    updateHeading->setIsBold(true);
    overviewLayout->addWidget(updateHeading);
    updateStatus_ = text(overview, {}, 14);
    updateStatus_->setObjectName("PluginRuntimeAboutUpdateStatus");
    updateStatus_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    overviewLayout->addWidget(updateStatus_);
    auto actions = new QHBoxLayout;
    actions->setSpacing(8);
    check_ = new ActionButton(productText("workbench.aboutCheckForUpdates"), overview);
    check_->setObjectName("PluginRuntimeAboutCheckForUpdates");
    review_ = new ActionButton(plugin_runtime::desktopText("workbench.aboutReviewUpdate"), overview);
    review_->setObjectName("PluginRuntimeAboutReviewUpdate");
    primaryButton(review_);
    actions->addWidget(check_);
    actions->addWidget(review_);
    actions->addStretch();
    overviewLayout->addLayout(actions);
    overviewLayout->addSpacing(10);
    auto runtimeHeading = text(overview, plugin_runtime::desktopText("workbench.runtimeEnvironment"), 18);
    runtimeHeading->setIsBold(true);
    overviewLayout->addWidget(runtimeHeading);
    auto runtime = text(overview, plugin_runtime::desktopText("workbench.runtimeVersions").arg(QString::fromLatin1(qVersion()),
        QStringLiteral(PLUGIN_RUNTIME_ELA_WIDGET_TOOLS_VERSION)), 14);
    secondaryText(runtime);
    runtime->setTextInteractionFlags(Qt::TextSelectableByMouse);
    overviewLayout->addWidget(runtime);
    overviewLayout->addStretch();
    tabs->addTab(overview, plugin_runtime::desktopText("workbench.overview"));
    changelog_ = new ExtensionReadmeView(tabs);
    changelog_->setObjectName("PluginRuntimeAboutChangelog");
    changelog_->setAccessibleName(plugin_runtime::desktopText("extensions.changelog"));
    tabs->addTab(changelog_, plugin_runtime::desktopText("extensions.changelog"));
    layout->addWidget(tabs, 1);

    connect(check_, &QPushButton::clicked, this, [this] { if (updates_) updates_->check(); });
    connect(review_, &QPushButton::clicked, this, [this] { if (updates_) updates_->activate(); });
    render();
}

void AboutDialog::bindUpdates(WorkbenchUpdates* updates)
{
    if (updates_ == updates) return;
    if (updates_) updates_->setStatusObserver({});
    updates_ = updates;
    if (updates_) {
        const QPointer<AboutDialog> self(this);
        updates_->setStatusObserver([self] { if (self) self->render(); });
    } else {
        render();
    }
}

void AboutDialog::show()
{
    if (!positioned_) {
        positioned_ = true;
        const auto owner = window_->parentWidget();
        const auto bounds = owner->screen()->availableGeometry();
        const auto parentSize = owner->frameGeometry().size();
        const auto minimum = QSize(420, 340).boundedTo(bounds.size());
        const auto size = QSize(600, 470).boundedTo(parentSize).boundedTo(bounds.size()).expandedTo(minimum);
        window_->setMinimumSize(minimum);
        const auto origin = owner->frameGeometry().center() - QPoint(size.width() / 2, size.height() / 2);
        window_->setGeometry(QRect(QPoint(std::clamp(origin.x(), bounds.left(), bounds.right() - size.width() + 1),
                                         std::clamp(origin.y(), bounds.top(), bounds.bottom() - size.height() + 1)), size));
    }
    window_->show();
    window_->raise();
    window_->activateWindow();
}

void AboutDialog::close()
{
    window_->reject();
}

void AboutDialog::render()
{
    const auto state = updates_ ? updates_->status() : workbench::PlatformUpdateStatus{};
    const auto current = state.currentVersion.isEmpty() ? QApplication::applicationVersion() : state.currentVersion;
    version_->setVisible(!current.isEmpty());
    version_->setText(current.isEmpty() ? QString{} : desktopText("workbench.aboutVersion").arg(current));
    const bool busy = updates_ && updates_->busy();
    QString caption;
    if (!state.supported) caption = plugin_runtime::desktopText("workbench.aboutUpdateUnavailable");
    else if (busy) caption = productText("workbench.aboutUpdating");
    else if (state.checking) caption = productText("workbench.aboutCheckingForUpdates");
    else if (state.candidate) caption = productText("workbench.aboutUpdateAvailable", state.candidate->version);
    else if (!state.error.isEmpty()) caption = state.error;
    else if (state.checked) caption = productText("workbench.aboutUpToDate");
    else caption = productText("workbench.aboutUpdatesUnchecked");
    updateStatus_->setText(caption);
    check_->setEnabled(state.supported && !state.checking && !busy);
    review_->setVisible(state.candidate.has_value());
    review_->setEnabled(state.candidate.has_value() && !busy);
    changelog_->setContent(state.currentMarkdown, plugin_runtime::desktopText("workbench.aboutChangelogUnavailable"));
}
}

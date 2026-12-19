/** @file output_view.cpp
 * @brief 输出运行与来源选择、分页、增量绘制、焦点和筛选结果。
 */
#include "desktop_text.hpp"
#include "workbench_styled_controls_p.hpp"
#include "output_state_p.hpp"
#include "panel_p.hpp"
#include "theme_palette_p.hpp"
#include "workbench_editor_p.hpp"
#include <ElaMenu.h>
#include <ElaText.h>
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QDynamicPropertyChangeEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QSaveFile>
#include <QShortcut>
#include <QUrl>
#include <QToolTip>
#include <QLabel>
#include <QResizeEvent>
#include <QRunnable>
#include <QThreadPool>
#include <QToolButton>
#include <ElaComboBox.h>
#include <ElaToolButton.h>
#include <QHBoxLayout>
#include <QPlainTextEdit>
#include <QPointer>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStringList>
#include <QTabWidget>
#include <algorithm>
#include <limits>
#include <utility>

namespace plugin_runtime::ui::detail
{
namespace
{
constexpr int maxVisibleOutputBlocks = 5000;

/** @brief 编辑器本身作为页签页面，以保留面板导航和分隔条的位置。 */
class OutputEditor final : public WorkbenchEditor
{
  public:
    /** @brief 限制可见日志行数，原始日志由提供者保管。 */
    explicit OutputEditor(QWidget* parent) : WorkbenchEditor(parent)
    {
        setMaximumBlockCount(maxVisibleOutputBlocks);
    }
    QWidget* toolbar = nullptr;
    ElaToolButton* filters = nullptr;
    void fitTools()
    {
        if (!toolbar)
            return;
        if (filters)
            filters->setToolButtonStyle(width() < 500 ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
        for (const char* id : {"PluginRuntimeCopyPanelOutput", "PluginRuntimeClearPanelOutput"})
            if (auto button = window()->findChild<QToolButton*>(id))
                button->setVisible(width() >= 1080 && isVisible());
        const int h = toolbar->sizeHint().height();
        setViewportMargins(0, h, 0, 0);
        toolbar->setGeometry(0, 0, width(), h);
    }

  protected:
    void showEvent(QShowEvent* event) override
    {
        WorkbenchEditor::showEvent(event);
        fitTools();
    }
    void resizeEvent(QResizeEvent* event) override
    {
        WorkbenchEditor::resizeEvent(event);
        fitTools();
    }
};

void syncFilterButton(const OutputControl& state, OutputEditor* editor)
{
    auto button = editor->filters;
    if (!button)
        return;
    QStringList active;
    const auto addSelection = [&](const QComboBox* control) {
        active.push_back(plugin_runtime::desktopText("output.activeFilterValue").arg(control->accessibleName(), control->currentText()));
    };
    if (!state.live())
        addSelection(state.runs);
    if (state.filter.instance || !state.filter.instanceKey.isEmpty())
        addSelection(state.instances);
    if (state.filter.minimumSeverity)
        addSelection(state.levels);
    const bool hasActiveFilters = !active.isEmpty();
    const auto caption = hasActiveFilters ? plugin_runtime::desktopText("output.activeFilters").arg(active.size())
                                          : plugin_runtime::desktopText("output.filtersAndMore");
    if (button->text() != caption)
        button->setText(caption);
    if (button->getIsSelected() != hasActiveFilters)
        button->setIsSelected(hasActiveFilters);
    const auto accessible = (QStringList{caption} + active).join(QLatin1Char('\n'));
    if (button->accessibleName() != accessible) {
        button->setAccessibleName(accessible);
        const auto tip = accessible.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"));
        button->setToolTip(QStringLiteral("<span>%1</span>").arg(tip));
    }
    const auto channel = state.targets->currentText();
    if (state.targets->accessibleDescription() != channel) {
        state.targets->setAccessibleDescription(channel);
        state.targets->setToolTip(QStringLiteral("<span>%1</span>").arg(channel.toHtmlEscaped()));
    }
}

bool exportWouldModifyArchive(const QString& path, const QString& logs)
{
    const QFileInfo file(path), root(logs);
#ifdef Q_OS_WIN
    const auto sensitivity = Qt::CaseInsensitive;
#else
    const auto sensitivity = Qt::CaseSensitive;
#endif
    const auto isWithin = [&](const QString& candidate, const QString& directory) {
        if (candidate.isEmpty() || directory.isEmpty())
            return false;
        const auto absolute = QDir::cleanPath(candidate);
        const auto rootPath = QDir::cleanPath(directory);
        return absolute.compare(rootPath, sensitivity) == 0 || absolute.startsWith(rootPath + '/', sensitivity);
    };
    const auto canonicalParent = file.absoluteDir().canonicalPath();
    return isWithin(file.absoluteFilePath(), root.absoluteFilePath()) ||
           isWithin(file.canonicalFilePath(), root.canonicalFilePath()) ||
           (!canonicalParent.isEmpty() && isWithin(canonicalParent + '/' + file.fileName(), root.canonicalFilePath()));
}
} // namespace
QPlainTextEdit* createOutputEditor(QWidget* parent) { return new OutputEditor(parent); }

void OutputControl::readHistory(bool older)
{
    if (!older) {
        history.clear();
        olderCursor.reset();
        notice.clear();
        browsingOlder = false;
    }
    if (!archive)
        return;
    if (live() && !older &&
        std::any_of(entries.begin(), entries.end(), [&](const auto& row) { return outputMatches(row, filter); }))
        return;
    quint64 before = 0;
    if (live() && !olderCursor && history.empty() && !entries.empty()) {
        before = std::numeric_limits<quint64>::max();
        for (const auto& row : entries)
            if (row.eventId)
                before = std::min(before, row.eventId);
    }
    const auto& query = archive->query();
    const auto page = query.page(olderCursor ? *olderCursor : query.begin(run, filter, before));
    olderCursor = page.older;
    notice = !page.warning.isEmpty() ? page.warning
             : !page.expired.empty() ? plugin_runtime::desktopText("output.someLogRecordsInTheSelectedRange")
             : !page.missing.empty() || page.missingIncomplete ? plugin_runtime::desktopText("output.someRecordsInTheSelectedRangeAre")
              : QString{};
    history.insert(history.begin(), page.rows.begin(), page.rows.end());
    if (older && !page.rows.empty()) {
        browsingOlder = true;
        if (history.size() > OutputService::historyLimit)
            history.resize(OutputService::historyLimit);
    }
}
QString OutputControl::lineFor(const LogRecord& row, bool memory)
{
    if (!memory)
        return formatLogText(row);
    auto [it, added] = liveLines.try_emplace(row.entry.sequence);
    if (added)
        it->second = formatLogText(row);
    return it->second;
}
QString OutputControl::text(std::vector<VisibleRecord>* positions)
{
    QStringList lines;
    int position = 0;
    auto append = [&](const LogRecord& row, bool memory) {
        if (!outputMatches(row, filter))
            return;
        if (live() && cleared.count(row.entry.sequence))
            return;
        const QString line = lineFor(row, memory);
        if (positions)
            positions->push_back({position, position + line.size(), row.entry.sequence, row.eventId, line});
        position += line.size() + 1;
        lines.push_back(line);
    };
    for (const auto& row : history)
        append(row, false);
    if (live() && !browsingOlder)
        for (const auto& row : entries)
            append(row, true);
    return lines.join('\n');
}
void OutputControl::renderText(bool preserve, bool rebuild, const std::vector<LogRecord>& added)
{
    if (!open || !editor)
        return;
    if (rebuild)
        syncFilterButton(*this, static_cast<OutputEditor*>(editor.data()));
    const QString warning = !notice.isEmpty() ? notice : archive ? archive->error() : QString{};
    if (feedback) {
        const auto message = warning.isEmpty() && unread ? plugin_runtime::desktopText("output.newRecords").arg(unread) : warning;
        feedback->setText(message);
        feedback->setToolTip(message);
        feedback->setVisible(!message.isEmpty());
    }
    const bool filtered = !live() || filter.instance || !filter.instanceKey.isEmpty() || filter.minimumSeverity || !filter.text.isEmpty();
    editor->setPlaceholderText(warning.isEmpty()
        ? plugin_runtime::desktopText(filtered ? "output.noMatchingRecordsChooseAnotherRunOr" : "output.noOutputForThisTargetYetRun")
        : warning);
    if (!rebuild) {
        QStringList lines;
        int blocks = editor->document()->blockCount();
        for (const auto& row : added) {
            lines.push_back(lineFor(row, true));
            blocks += 1 + lines.back().count('\n');
        }
        if (blocks <= maxVisibleOutputBlocks) {
            const bool hasRows = !visibleRecords.empty();
            int position = hasRows ? visibleRecords.back().end + 1 : 0;
            for (int i = 0; i < lines.size(); ++i) {
                visibleRecords.push_back({position, position + lines[i].size(), added[std::size_t(i)].entry.sequence,
                                          added[std::size_t(i)].eventId, lines[i]});
                position += lines[i].size() + 1;
            }
            const auto old = editor->verticalScrollBar()->value();
            const bool scroll = (!follow || follow->isChecked()) && !editor->textCursor().hasSelection();
            const int anchor = editor->textCursor().anchor(), cursorPosition = editor->textCursor().position();
            QTextCursor append(editor->document());
            append.movePosition(QTextCursor::End);
            append.insertText((hasRows ? QStringLiteral("\n") : QString{}) + lines.join('\n'));
            if (open && editor && !scroll) {
                auto cursor = editor->textCursor();
                cursor.setPosition(anchor);
                cursor.setPosition(cursorPosition, QTextCursor::KeepAnchor);
                editor->setTextCursor(cursor);
            }
            if (open && editor)
                editor->verticalScrollBar()->setValue(scroll ? editor->verticalScrollBar()->maximum() : old);
            return;
        }
    }
    const auto cursorLocation = [&](int position) {
        // 多行记录可能只保留后半段，距记录末尾的偏移在裁剪后仍然有效。
        for (const auto& row : visibleRecords)
            if (row.start <= position && position <= row.end)
                return std::make_pair(row.sequence, row.end - position);
        return std::make_pair(std::uint64_t{0}, 0);
    };
    const auto oldAnchor = cursorLocation(editor->textCursor().anchor());
    const auto oldPosition = cursorLocation(editor->textCursor().position());
    visibleRecords.clear();
    auto visible = text(&visibleRecords);
    if (visible.count('\n') >= maxVisibleOutputBlocks) {
        const auto length = visible.size();
        visible = visible.section('\n', -maxVisibleOutputBlocks);
        const auto offset = length - visible.size();
        visibleRecords.erase(std::remove_if(visibleRecords.begin(), visibleRecords.end(),
                                            [&](const auto& record) { return record.end < offset; }),
                             visibleRecords.end());
        for (auto& record : visibleRecords) {
            record.start = std::max(0, record.start - offset);
            record.end -= offset;
        }
    }
    const auto old = editor->toPlainText();
    if (old == visible)
        return;
    const auto prior = editor->verticalScrollBar()->value();
    auto cur = editor->textCursor();
    const bool scroll = (!follow || follow->isChecked()) && !cur.hasSelection();
    if (preserve && !old.isEmpty() && visible.startsWith(old + "\n")) {
        QTextCursor append(editor->document());
        append.movePosition(QTextCursor::End);
        append.insertText(visible.mid(old.size()));
    } else {
        editor->setPlainText(visible);
    }
    if (open && editor && preserve && !scroll) {
        const auto locate = [&](const auto& loc) {
            for (const auto& row : visibleRecords)
                if (row.sequence == loc.first)
                    return std::max(row.start, row.end - loc.second);
            return 0;
        };
        cur = editor->textCursor();
        cur.setPosition(locate(oldAnchor));
        cur.setPosition(locate(oldPosition), QTextCursor::KeepAnchor);
        editor->setTextCursor(cur);
    }
    if (open && editor)
        editor->verticalScrollBar()->setValue(scroll ? editor->verticalScrollBar()->maximum() : prior);
}
namespace
{
using Choices = std::vector<std::pair<QString, QString>>; // key, display label
constexpr int outputChannelRole = Qt::UserRole + 1;
void collectChannel(OutputChannels& channels, const LogRecord& row)
{
    const auto name = logicalLogChannel(row);
    if (!name.isEmpty() && !(row.sourceId == "platform" && name == "platform"))
        channels[row.sourceId].insert(name);
}
void syncChoices(QComboBox* combo, const Choices& choices)
{
    for (int i = 0; i < static_cast<int>(choices.size()); ++i) {
        const auto& choice = choices[static_cast<std::size_t>(i)];
        if (i >= combo->count())
            combo->addItem(choice.second, choice.first);
        else {
            if (combo->itemData(i).toString() != choice.first)
                combo->setItemData(i, choice.first);
            if (combo->itemText(i) != choice.second)
                combo->setItemText(i, choice.second);
        }
    }
    while (combo->count() > static_cast<int>(choices.size()))
        combo->removeItem(combo->count() - 1);
}
void syncCombo(QComboBox* combo, const Choices& choices, const QString& selected)
{
    const QSignalBlocker block(combo);
    syncChoices(combo, choices);
    combo->setCurrentIndex(combo->findData(selected));
}
QString instanceKey(const LogFilter& filter)
{
    if (!filter.instanceKey.isEmpty())
        return "config/" + filter.instanceKey;
    if (!filter.instance)
        return {};
    auto key = QString::number(filter.instance->value());
    if (filter.epoch)
        key += "/" + QString::number(*filter.epoch);
    return key;
}
void rebuildFilter(const std::shared_ptr<OutputControl>& state, bool updateSources = true)
{
    state->unread = 0;
    state->readHistory(false);
    state->channelsDirty |= updateSources || !state->live();
    state->textDirty = true;
    state->preserveText = false;
    refreshOutput(state);
}

void selectSource(OutputControl& state, const QString& source, const QString& channel = {})
{
    state.filter.sourceId = source;
    state.filter.channel = channel;
    state.filter.instance.reset();
    state.filter.epoch.reset();
    state.filter.instanceKey.clear();
}

class SavedOutputSource final : public QObject {
public:
    SavedOutputSource(QWidget* window, QWidget* editor, std::weak_ptr<OutputControl> state)
        : QObject(editor), state_(std::move(state))
    {
        window->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::DynamicPropertyChange &&
            static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() == "PluginRuntimeOutputSource") {
            const auto state = state_.lock();
            const auto source = watched->property("PluginRuntimeOutputSource").toString();
            if (state && state->open && source != state->filter.sourceId) {
                auto access = state->access;
                if (access) access([state, source] {
                    if (!state->open) return;
                    selectSource(*state, source);
                    rebuildFilter(state);
                });
            }
        }
        return false;
    }

private:
    std::weak_ptr<OutputControl> state_;
};

void syncRuns(OutputControl& state)
{
    Choices runs;
    if (state.archive)
        for (const auto& run : state.archive->runs())
            runs.emplace_back(run.id, run.id == state.archive->currentRun()
                                          ? plugin_runtime::desktopText("output.currentRun") + run.label
                                          : run.label);
    if (runs.empty())
        runs.emplace_back(state.run, plugin_runtime::desktopText("output.currentRun2"));
    syncCombo(state.runs, runs, state.run);
}
void clearFilterControls(OutputControl& state)
{
    LogFilter cleared;
    cleared.sourceId = state.filter.sourceId;
    cleared.channel = state.filter.channel;
    state.filter = std::move(cleared);
    QSignalBlocker search(state.search), level(state.levels);
    state.search->clear();
    state.levels->setCurrentIndex(0);
}
void returnFromOutput(OutputControl& state, bool returnToPanelPage)
{
    auto page = returnToPanelPage ? state.originPage : QPointer<QWidget>{};
    state.originPage.clear();
    if (page)
        state.panel->setCurrentWidget(page);
    else
        state.panel->hide();
    state.origin.restore(page ? page->findChild<QWidget*>("PluginRuntimeProblemsTree") : nullptr);
}
void capturePanelOrigin(OutputControl& state, QWidget* page, QWidget* origin)
{
    if (!origin) return;
    auto window = state.panel->window();
    const bool insidePanel = state.panel->isAncestorOf(origin);
    if ((origin->window() != window || !state.origin.hasSuspendedWindows()) &&
        (!insidePanel || state.panel->currentWidget() != page)) {
        state.originPage = insidePanel ? state.panel->currentWidget() : nullptr;
        state.origin.capture(origin, window);
    }
}
void revealPanelPage(OutputControl& state, QWidget* page, QWidget* focus)
{
    state.panel->setCurrentWidget(page);
    state.panel->show();
    auto window = state.panel->window();
    window->raise();
    window->activateWindow();
    if (focus) focus->setFocus();
}
} // namespace
void OutputControl::discoverArchivedChannels()
{
    if (channelDiscovery && channelDiscovery->run == run) return;
    if (channelDiscovery) channelDiscovery->cancelled.store(true);
    channelDiscovery.reset();
    archivedChannels.clear();
    if (live()) return;

    auto request = std::make_shared<ArchivedChannelDiscovery>();
    request->run = run;
    channelDiscovery = request;
    QThreadPool::globalInstance()->start(QRunnable::create(
        [weak = weak_from_this(), source = archive, owner = scheduler, request] {
            if (request->cancelled.load()) return;
            try {
                OutputChannels discovered;
                (void)source->scanDescending(request->run, 0, [&](const LogRecord& row) {
                    if (request->cancelled.load()) return false;
                    collectChannel(discovered, row);
                    return true;
                });
                if (request->cancelled.load()) return;
                (void)owner->post({[weak, request, discovered = std::move(discovered)]() mutable {
                    const auto state = weak.lock();
                    if (!state || !state->open || request != state->channelDiscovery) return;
                    state->archivedChannels = std::move(discovered);
                    state->channelsDirty = true;
                    refreshOutput(state);
                }, {}});
            } catch (...) {
                // Loaded pages still supply choices when an archive scan cannot finish.
            }
        }));
}

void OutputControl::syncSources()
{
    discoverArchivedChannels();
    auto channels = archivedChannels;
    if (live())
        for (const auto& record : entries) collectChannel(channels, record);
    for (const auto& record : history) collectChannel(channels, record);

    Choices sources{{QString{}, plugin_runtime::desktopText("output.allChannels")}};
    QStringList names{QString{}};
    const auto catalog = archive ? archive->sourceCatalog(run).sources : liveSources;
    const auto addSource = [&](const QString& key, const QString& label) {
        sources.emplace_back(key, label);
        names.append(QString{});
        auto found = channels.find(key);
        if (found != channels.end()) {
            for (const auto& name : found->second) {
                // The archived notification channel keeps its stored name for log queries.
                const auto caption = name == QStringLiteral("通知") ? plugin_runtime::desktopText("settings.notifications") : name;
                sources.emplace_back(key, plugin_runtime::desktopText("output.namedChannel").arg(label, caption));
                names.append(name);
            }
        }
    };
    if (!filter.sourceId.isEmpty() && !filter.channel.isEmpty())
        channels[filter.sourceId].insert(filter.channel);
    std::map<QString, QString> owners;
    for (auto it = catalog.cbegin(); it != catalog.cend(); ++it) {
        addSource(it.key(), it.key() == "platform" ? plugin_runtime::desktopText("output.platformSource") : it->name);
        if (!filter.sourceId.isEmpty() && it.key() != filter.sourceId)
            continue;
        for (const auto& [instance, epoch] : it->identities) {
            const auto id = QString::number(instance.value());
            owners[id] = plugin_runtime::desktopText("output.instance") + id;
            owners[id + "/" + QString::number(epoch)] = plugin_runtime::desktopText("output.generation").arg(id).arg(epoch);
        }
        for (const auto& key : it->instanceKeys)
            owners["config/" + key] = plugin_runtime::desktopText("output.configuredInstance") + key;
    }
    if (!filter.sourceId.isEmpty() && !catalog.contains(filter.sourceId))
        addSource(filter.sourceId, filter.sourceId == "platform" ? plugin_runtime::desktopText("output.platformSource") : filter.sourceId.section('/', 1));
    {
        const QSignalBlocker guard(targets.data());
        syncChoices(targets, sources);
        int selected = 0;
        for (int i = 0; i < names.size(); ++i) {
            if (targets->itemData(i, outputChannelRole).toString() != names.at(i))
                targets->setItemData(i, names.at(i), outputChannelRole);
            if (sources[static_cast<std::size_t>(i)].first == filter.sourceId && names.at(i) == filter.channel)
                selected = i;
        }
        targets->setCurrentIndex(selected);
    }
    Choices identities{{QString{}, plugin_runtime::desktopText("output.allInstances")}};
    const auto key = instanceKey(filter);
    if (!key.isEmpty() && !owners.count(key))
        owners[key] = filter.instanceKey.isEmpty() ? "#" + key : plugin_runtime::desktopText("output.configuredInstance") + filter.instanceKey;
    identities.insert(identities.end(), owners.begin(), owners.end());
    syncCombo(instances, identities, key);
}
void setOutputSourceResolver(const std::shared_ptr<OutputControl>& state, std::function<QString(InstanceId)> resolve)
{
    state->resolve = std::move(resolve);
}
Result<void> detachOutputArchive(const std::shared_ptr<OutputControl>& state)
{
    if (!state || !state->open || !state->archive)
        return Result<void>::failure(makeError(ErrorCode::InvalidArgument, "no output archive to detach"));
    settleOutput(state, false);
    const auto floor = state->archive->reserveSequence();
    if (!floor.hasValue()) return Result<void>::failure(floor.error());
    state->sequence = floor.value();
    state->archive->unsubscribePlatform();
    state->archive.reset();
    // 本代已归档的记录只能从旧运行读取，不能重复写入下一代。
    state->entries.clear();
    state->retainedChannels.clear();
    state->liveLines.clear();
    state->appended.clear();
    state->cleared.clear();
    state->run.clear();
    state->notice.clear();
    syncRuns(*state);
    rebuildFilter(state);
    return Result<void>::success();
}

Result<void> setOutputArchive(const std::shared_ptr<OutputControl>& state, std::shared_ptr<DesktopArchive> archive)
{
    if (!state || !state->open || state->archive || !archive)
        return Result<void>::failure(makeError(ErrorCode::InvalidArgument, "output cannot attach archive"));
    const bool fresh = archive->acceptedThrough(archive->currentRun()) == 0;
    if (fresh) {
        const auto seeded = archive->advanceSequence(state->sequence);
        if (!seeded.hasValue()) return seeded;
    }
    std::vector<std::uint64_t> bufferedSequences;
    bufferedSequences.reserve(state->entries.size());
    for (std::size_t index = 0; !fresh && index < state->entries.size(); ++index) {
        const auto sequence = archive->reserveSequence();
        if (!sequence.hasValue()) return Result<void>::failure(sequence.error());
        bufferedSequences.push_back(sequence.value());
    }
    const std::weak_ptr<OutputControl> weak = state;
    auto subscribed = archive->subscribePlatform([weak](const LogRecord& row) {
        if (auto output = weak.lock()) observePlatformOutput(output, row);
    });
    if (!subscribed.hasValue()) return subscribed;
    state->archive = std::move(archive);
    state->run = state->archive->currentRun();
    std::vector<LogRecord> startup;
    state->archive->scanDescending(state->run, 0, [&startup](const LogRecord& row) {
        startup.push_back(row);
        return startup.size() < OutputService::historyLimit;
    });
    // Desktop construction logs are buffered before service publication. Assign them their place after host startup.
    auto nextSequence = bufferedSequences.begin();
    for (auto& row : state->entries) {
        if (!fresh) {
            if (row.sourceSequence == row.entry.sequence) row.sourceSequence = *nextSequence;
            row.entry.sequence = *nextSequence++;
        }
        row.eventId = state->archive->append(row);
    }
    state->appended.clear();
    state->liveLines.clear();
    state->textDirty = true;
    for (auto it = startup.rbegin(); it != startup.rend(); ++it)
        state->admit(std::move(*it));
    state->liveSources.clear();
    syncRuns(*state);
    rebuildFilter(state);
    return Result<void>::success();
}
void installOutputTools(const std::shared_ptr<OutputControl>& self, QTabWidget* panel)
{
    self->panel = panel;
    auto editor = static_cast<OutputEditor*>(self->editor.data());
    auto tools = new QWidget(editor);
    editor->toolbar = tools;
    auto layout = new QHBoxLayout(tools);
    layout->setContentsMargins(6, 2, 6, 2);
    layout->setSpacing(4);
    const auto combo = [&](const char* id, const QString& name) {
        auto box = new ElaComboBox(tools);
        box->setProperty("ElaTranslucentFill", true);
        box->setObjectName(id);
        box->setAccessibleName(name);
        box->setToolTip(name);
        box->setFixedHeight(28);
        return box;
    };
    self->targets = combo("PluginRuntimeOutputTarget", plugin_runtime::desktopText("output.outputChannel"));
    self->targets->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    self->targets->setMinimumWidth(92);
    self->targets->setMaximumWidth(260);
    layout->addWidget(self->targets, 1);
    self->runs = combo("PluginRuntimeOutputRun", plugin_runtime::desktopText("output.runs"));
    self->instances = combo("PluginRuntimeOutputInstance", plugin_runtime::desktopText("output.instanceOrGeneration"));
    self->levels = combo("PluginRuntimeOutputLevel", plugin_runtime::desktopText("output.minimumLogLevel"));
    for (QComboBox* control : {self->runs.data(), self->instances.data(), self->levels.data()})
        control->hide();
    self->levels->addItem(plugin_runtime::desktopText("output.allLevels"));
    self->levels->addItem(plugin_runtime::desktopText("output.debugAndAbove"), static_cast<int>(LogSeverity::Debug));
    self->levels->addItem(plugin_runtime::desktopText("output.infoAndAbove"), static_cast<int>(LogSeverity::Info));
    self->levels->addItem(plugin_runtime::desktopText("output.warningAndAbove"), static_cast<int>(LogSeverity::Warning));
    self->levels->addItem(plugin_runtime::desktopText("output.errorsOnly"), static_cast<int>(LogSeverity::Error));
    self->search = createWorkbenchLineEdit(tools);
    self->search->setProperty("ElaTranslucentFill", true);
    self->search->setObjectName("PluginRuntimeOutputSearch");
    self->search->setPlaceholderText(plugin_runtime::desktopText("output.filterLogMessages"));
    self->search->setAccessibleName(self->search->placeholderText());
    self->search->setClearButtonEnabled(true);
    self->search->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    self->search->setMinimumWidth(72);
    self->search->setMaximumWidth(320);
    layout->addWidget(self->search, 1);
    self->follow = new ElaToolButton(tools);
    self->follow->setObjectName("PluginRuntimeOutputFollow");
    self->follow->setElaIcon(ElaIconType::ArrowDown);
    self->follow->setCheckable(true);
    self->follow->setChecked(true);
    self->follow->setFixedSize(30, 28);
    const auto syncFollow = [button = self->follow](bool following) {
        button->setIsSelected(following);
        button->setAccessibleName(plugin_runtime::desktopText(following ? "output.pauseFollowing" : "output.followLatestRecords"));
        button->setToolTip(button->accessibleName());
    };
    QObject::connect(self->follow, &QToolButton::toggled, self->follow, syncFollow);
    syncFollow(true);
    layout->addWidget(self->follow);
    auto more = new ElaToolButton(tools);
    editor->filters = more;
    more->setObjectName("PluginRuntimeOutputMore");
    more->setElaIcon(ElaIconType::Filter);
    more->setIconSize(QSize(16, 16));
    more->setFixedHeight(28);
    more->setPopupMode(QToolButton::InstantPopup);
    layout->addWidget(more);
    auto menu = new ElaMenu(more);
    more->setMenu(menu);
    auto feedback = new ElaText(QString{}, 12, tools);
    feedback->setWordWrap(false);
    self->feedback = feedback;
    self->feedback->setTextFormat(Qt::PlainText);
    self->feedback->setMaximumWidth(160);
    self->feedback->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    self->feedback->setObjectName("PluginRuntimeOutputFeedback");
    self->feedback->hide();
    layout->addWidget(self->feedback, 1);
    layout->addStretch();
    std::weak_ptr<OutputControl> weak = self;
    QObject::connect(self->runs, QOverload<int>::of(&QComboBox::currentIndexChanged), tools, [weak](int) {
        if (auto s = weak.lock(); s && s->open) {
            s->run = s->runs->currentData().toString();
            rebuildFilter(s);
        }
    });
    QObject::connect(self->targets, QOverload<int>::of(&QComboBox::currentIndexChanged), tools, [weak](int) {
        if (auto s = weak.lock(); s && s->open) {
            selectSource(*s, s->targets->currentData().toString(), s->targets->currentData(outputChannelRole).toString());
            s->editor->window()->setProperty("PluginRuntimeOutputSource", s->filter.sourceId);
            rebuildFilter(s);
        }
    });
    QObject::connect(self->instances, QOverload<int>::of(&QComboBox::currentIndexChanged), tools, [weak](int) {
        if (auto s = weak.lock(); s && s->open) {
            const auto id = s->instances->currentData().toString();
            s->filter.instance.reset();
            s->filter.epoch.reset();
            s->filter.instanceKey.clear();
            if (id.startsWith("config/")) {
                s->filter.instanceKey = id.mid(7);
            } else if (!id.isEmpty()) {
                s->filter.instance = InstanceId{id.section('/', 0, 0).toULongLong()};
                if (id.contains('/'))
                    s->filter.epoch = id.section('/', 1, 1).toULongLong();
            }
            rebuildFilter(s);
        }
    });
    QObject::connect(self->levels, QOverload<int>::of(&QComboBox::currentIndexChanged), tools, [weak](int index) {
        if (auto s = weak.lock(); s && s->open) {
            const auto selected = s->levels->itemData(index);
            s->filter.minimumSeverity = selected.isValid()
                ? std::optional<LogSeverity>{static_cast<LogSeverity>(selected.toInt())} : std::nullopt;
            rebuildFilter(s, false);
        }
    });
    QObject::connect(self->search, &QLineEdit::textChanged, tools, [weak](const QString& text) {
        if (auto s = weak.lock(); s && s->open) {
            s->filter.text = text;
            rebuildFilter(s, false);
        }
    });
    QObject::connect(self->follow, &QToolButton::toggled, tools, [weak](bool on) {
        if (auto s = weak.lock(); on && s && s->open) {
            if (s->browsingOlder)
                s->readHistory(false);
            s->unread = 0;
            s->textDirty = true;
            refreshOutput(s);
            s->editor->verticalScrollBar()->setValue(s->editor->verticalScrollBar()->maximum());
        }
    });
    // The menu uses the same state and selections when output is opened from another view.
    QObject::connect(menu, &QMenu::aboutToShow, menu, [weak, menu] {
        const auto s = weak.lock();
        if (!s || !s->open)
            return;
        for (auto* action : menu->actions()) {
            auto* submenu = action->menu();
            if (submenu && submenu->parentWidget() == menu)
                submenu->deleteLater();
        }
        menu->clear();
        for (QComboBox* box : {s->runs.data(), s->instances.data(), s->levels.data()}) {
            auto choices = menu->addMenu(box->accessibleName());
            for (int i = 0; i < box->count(); ++i) {
                auto a = choices->addAction(box->itemText(i));
                a->setCheckable(true);
                a->setChecked(i == box->currentIndex());
                const auto data = box->itemData(i);
                const auto label = box->itemText(i);
                QObject::connect(a, &QAction::triggered, box, [box, data, label] {
                    const auto current = data.isValid() ? box->findData(data) : box->findText(label);
                    if (current >= 0)
                        box->setCurrentIndex(current);
                });
            }
        }
        menu->addAction(plugin_runtime::desktopText("output.clearFilters"), [s] {
            clearFilterControls(*s);
            if (s->archive) {
                s->run = s->archive->currentRun();
                syncRuns(*s);
            }
            rebuildFilter(s);
        });
        menu->addSeparator();
        menu->addAction(plugin_runtime::desktopText("output.viewPreviousRun"), [s] { showPreviousOutput(s, s->origin.target()); });
        auto older = menu->addAction(plugin_runtime::desktopText("output.loadPreviousPage"), [s] {
            s->readHistory(true);
            if (s->browsingOlder)
                s->follow->setChecked(false);
            s->channelsDirty = s->textDirty = true;
            refreshOutput(s);
            s->editor->verticalScrollBar()->setValue(s->editor->verticalScrollBar()->minimum());
        });
        older->setEnabled(s->archive && (s->olderCursor || (s->live() && s->history.empty() && !s->entries.empty())));
        auto newest = menu->addAction(plugin_runtime::desktopText("output.goToLatestPage"), [s] { rebuildFilter(s); });
        newest->setEnabled(s->browsingOlder);
        menu->addSeparator();
        if (auto action = s->editor->window()->findChild<QAction*>("PluginRuntimeCopyOutput"))
            menu->addAction(action);
        if (auto action = s->editor->window()->findChild<QAction*>("PluginRuntimeClearOutput")) {
            auto clear = menu->addAction(plugin_runtime::desktopText("output.clearDisplayedRecords"), action, &QAction::trigger);
            clear->setEnabled(s->live() && action->isEnabled());
        }
        menu->addAction(plugin_runtime::desktopText("output.copyRecord"), [s] {
            const auto position = s->editor->textCursor().position();
            for (const auto& row : s->visibleRecords)
                if (position >= row.start && position <= row.end) {
                    QApplication::clipboard()->setText(desktopText("output.event")
                                                           .arg(s->run.isEmpty() ? QStringLiteral("session") : s->run)
                                                           .arg(row.eventId) +
                                                       row.line);
                    break;
                }
        });
        menu->addAction(plugin_runtime::desktopText("output.exportFilteredRecords"), [s] {
            const QString run = s->run;
            const LogFilter filter = s->filter;
            const auto archive = s->archive;
            const auto cursor = archive ? std::optional<LogCursor>(archive->query().begin(run, filter)) : std::nullopt;
            const auto memory = archive ? QString{} : s->text();
            const auto path =
                QFileDialog::getSaveFileName(s->editor, plugin_runtime::desktopText("output.exportFilteredRecords2"),
                                             QStringLiteral("plugin_runtime-output.txt"), desktopText("output.text").arg(QStringLiteral("*.txt")));
            if (path.isEmpty() || !s->open)
                return;
            if (archive && std::any_of(archive->readDirectories().cbegin(), archive->readDirectories().cend(),
                                       [&](const QString& root) { return exportWouldModifyArchive(path, root); })) {
                s->notice = plugin_runtime::desktopText("output.chooseAnExportLocationOutsideTheArchive");
                QToolTip::showText(s->editor->mapToGlobal(QPoint(8, 4)), s->notice, s->editor);
                return;
            }
            QSaveFile file(path);
            bool ok = file.open(QIODevice::WriteOnly);
            QString exportError;
            if (ok && cursor)
                ok = archive->query().exportText(*cursor, file, exportError);
            else if (ok) {
                const auto bytes = memory.toUtf8();
                ok = file.write(bytes) == bytes.size();
            }
            if (ok)
                ok = file.commit();
            if (!ok) {
                file.cancelWriting();
                s->notice = plugin_runtime::desktopText("output.couldNotExportLogs") +
                            (exportError.isEmpty() ? file.errorString() : exportError);
            }
            QToolTip::showText(s->editor->mapToGlobal(QPoint(8, 4)),
                               ok ? plugin_runtime::desktopText("output.exportedFilteredRecordsTo") + path : s->notice, s->editor);
        });
    });
    self->filter.sourceId = editor->window()->property("PluginRuntimeOutputSource").toString();
    new SavedOutputSource(editor->window(), editor, weak);
    syncRuns(*self);
    self->syncSources();
    syncFilterButton(*self, editor);
    editor->fitTools();
    auto escape = new QShortcut(QKeySequence(Qt::Key_Escape), panel);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    QObject::connect(escape, &QShortcut::activated, panel, [weak] {
        if (auto s = weak.lock(); s && s->open)
            returnFromOutput(*s, true);
    });
}
void showOutput(const std::shared_ptr<OutputControl>& s, std::optional<std::uint64_t> sequence, InstanceId instance,
                QWidget* returnFocus, const QString& runId, const QString& configurationPath, quint64 eventId, const QString& sourceId)
{
    if (!s || !s->open || !s->panel)
        return;
    capturePanelOrigin(*s, s->editor, returnFocus);
    const bool locating = sequence || eventId;
    if (locating || instance.valid() || !runId.isEmpty() || !configurationPath.isEmpty() || !sourceId.isEmpty()) {
        s->run = runId.isEmpty() && s->archive ? s->archive->currentRun() : runId;
        if (locating || instance.valid() || !configurationPath.isEmpty() || !sourceId.isEmpty()) {
            clearFilterControls(*s);
            selectSource(*s, {});
        }
        std::optional<LogRecord> target;
        std::optional<LogLookup> exact;
        bool inMemory = false;
        if (locating) {
            if (s->live())
                for (const auto& row : s->entries)
                    if (eventId ? row.eventId == eventId : row.entry.sequence == *sequence) {
                        target = row;
                        inMemory = true;
                        break;
                    }
            if (!target && s->archive) {
                if (eventId) {
                    exact = s->archive->query().locate(s->run, eventId);
                    target = exact->record;
                } else {
                    target = s->archive->locate(s->run, *sequence);
                }
            }
        }
        if (target)
            selectSource(*s, target->sourceId, target->sourceId == "platform" && logicalLogChannel(*target) == "platform"
                                               ? QString{} : logicalLogChannel(*target));
        else if (!sourceId.isEmpty())
            s->filter.sourceId = sourceId;
        if (instance.valid())
            s->filter.instance = instance;
        else if (!configurationPath.isEmpty() && !target)
            s->filter.instanceKey = configurationPath;
        syncRuns(*s);
        rebuildFilter(s);
        if (!instance.valid() && !configurationPath.isEmpty() && !target && s->notice.isEmpty() && s->text().isEmpty())
            s->notice = plugin_runtime::desktopText("output.configuredInstanceHasNoPublishedRuntimeLogs").arg(configurationPath);
        if (locating && !target) {
            if (exact && exact->status == LogLookupStatus::Expired)
                s->notice = plugin_runtime::desktopText("output.thisEventWasRemovedByTheLog");
            else if (exact && exact->status == LogLookupStatus::Unavailable)
                s->notice = exact->warning;
            else
                s->notice = plugin_runtime::desktopText("output.thisLogEventCouldNotBeFound");
        }
        if (target) {
            if (!inMemory && s->archive) {
                const auto& query = s->archive->query();
                const auto located = exact ? *exact : query.locate(s->run, target->eventId);
                if (located.neighborhood) {
                    const auto page = query.page(*located.neighborhood);
                    s->history = page.rows;
                    s->olderCursor = page.older;
                    s->notice = page.warning;
                }
                s->browsingOlder = true;
            }
            s->cleared.erase(target->entry.sequence);
        }
        s->textDirty = true;
        refreshOutput(s);
    }
    revealPanelPage(*s, s->editor, s->targets);
    if (locating) {
        for (const auto& row : s->visibleRecords)
            if (eventId ? row.eventId == eventId : row.sequence == *sequence) {
                auto cursor = s->editor->textCursor();
                cursor.setPosition(row.start);
                cursor.setPosition(row.end, QTextCursor::KeepAnchor);
                s->editor->setTextCursor(cursor);
                s->editor->ensureCursorVisible();
                break;
            }
    }
}
void showNotificationOutput(const std::shared_ptr<OutputControl>& s, std::uint64_t sequence,
                            const QString& runId, WorkbenchReturnPoint origin, quint64 eventId)
{
    if (!s || !s->open || !s->panel) {
        origin.restore();
        return;
    }
    auto target = origin.target();
    if (!s->origin.hasSuspendedWindows() || origin.hasSuspendedWindows())
        s->originPage = target && s->panel->isAncestorOf(target) && s->panel->currentWidget() != s->editor
                            ? s->panel->currentWidget() : nullptr;
    s->origin.take(std::move(origin));
    showOutput(s, sequence, {}, nullptr, runId, {}, eventId);
}
QString currentOutputText(const std::shared_ptr<OutputControl>& s)
{
    if (!s || !s->open || !s->scheduler->isCurrentThread())
        return {};
    settleOutput(s, false);
    return s->text();
}
void toggleOutputPanel(const std::shared_ptr<OutputControl>& s)
{
    if (!s || !s->open || !s->panel) return;
    if (!s->panel->isHidden()) {
        returnFromOutput(*s, false);
        return;
    }
    const auto page = s->panel->currentWidget();
    if (page && page != s->editor)
        showProblems(s, QApplication::focusWidget());
    else
        showOutput(s, {}, {}, QApplication::focusWidget());
}
void showProblems(const std::shared_ptr<OutputControl>& s, QWidget* returnFocus, std::optional<ProblemSeverity> severity)
{
    if (!s || !s->open || !s->panel) return;
    QPointer<QWidget> page = s->panel->findChild<QWidget*>("PluginRuntimeProblemsPanel");
    if (!page) return;
    capturePanelOrigin(*s, page, returnFocus);
    revealPanelPage(*s, page, page->findChild<QLineEdit*>("PluginRuntimeProblemsFilter"));
    if (s->open && page && severity) selectProblemSeverity(page, *severity);
}
void showPreviousOutput(const std::shared_ptr<OutputControl>& s, QWidget* origin)
{
    if (!s || !s->open || !s->panel)
        return;
    if (s->archive)
        for (const auto& run : s->archive->runs())
            if (run.id != s->archive->currentRun()) {
                showOutput(s, {}, {}, origin, run.id);
                return;
            }
    showOutput(s, {}, {}, origin);
    QToolTip::showText(s->editor->mapToGlobal(QPoint(8, 4)), plugin_runtime::desktopText("output.noPreviousRunIsAvailable"), s->editor);
}
void openOutputDirectory(const std::shared_ptr<OutputControl>& s)
{
    if (!s || !s->open || !s->editor)
        return;
    if (!s->archive || !QDesktopServices::openUrl(QUrl::fromLocalFile(s->archive->directory())))
        QToolTip::showText(s->editor->window()->mapToGlobal(QPoint(30, 50)),
                           plugin_runtime::desktopText("output.thisHostHasNoLogDirectoryTo"), s->editor->window());
}
void clearOutput(const std::shared_ptr<OutputControl>& s)
{
    if (!s || !s->open || !s->scheduler->isCurrentThread())
        return;
    settleOutput(s, false);
    if (s->live()) {
        for (const auto& row : s->entries)
            if (outputMatches(row, s->filter))
                s->cleared.insert(row.entry.sequence);
        for (const auto& row : s->history)
            if (outputMatches(row, s->filter))
                s->cleared.insert(row.entry.sequence);
    }
    s->history.clear();
    s->textDirty = true;
    s->preserveText = false;
    refreshOutput(s);
}
} // namespace plugin_runtime::ui::detail

#include "desktop_text.hpp"
#include "extension_readme_p.hpp"
#include "extension_links_p.hpp"
#include "theme_palette_p.hpp"
#include <ElaComboBox.h>
#include <ElaScrollBar.h>
#include <QDesktopServices>
#include <QImage>
#include <QLabel>
#include <QLocale>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTextBlock>
#include <QTextCursor>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace plugin_runtime::ui::detail {
namespace {
class ReadmeDocument final : public QTextDocument {
public:
    using QTextDocument::QTextDocument;

protected:
    QVariant loadResource(int type, const QUrl&) override
    {
        // A real (transparent) image also prevents Qt's image handler from trying the filename.
        if (type != ImageResource) return {};
        QImage placeholder(1, 1, QImage::Format_ARGB32_Premultiplied);
        placeholder.fill(Qt::transparent);
        return placeholder;
    }
};
}

ExtensionReadmeView::ExtensionReadmeView(QWidget* parent) : QTextBrowser(parent)
{
    setDocument(new ReadmeDocument(this));
    setAccessibleName(plugin_runtime::desktopText("extensions.extensionREADME"));
    setFrameShape(QFrame::NoFrame);
    setOpenLinks(false);
    setOpenExternalLinks(false);
    setLineWrapMode(QTextEdit::WidgetWidth);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBar(new ElaScrollBar(this));
    auto typeface = font();
    typeface.setPixelSize(16);
    setFont(typeface);
    document()->setDefaultFont(typeface);
    document()->setDocumentMargin(8);
    const auto applyTheme = [this](ElaThemeType::ThemeMode mode) {
        applyWorkbenchContentPalette(this, mode);
        formatDocument();
    };
    applyTheme(eTheme->getThemeMode());
    connect(eTheme, &ElaTheme::themeModeChanged, this, applyTheme);
    connect(this, &QTextBrowser::anchorClicked, this, [this](const QUrl& link) {
        if (link.isRelative() && link.path().isEmpty() && link.hasFragment()) {
            scrollToAnchor(link.fragment());
        } else if (isExtensionWebLink(link)) {
            QDesktopServices::openUrl(link);
        }
    });
}

void ExtensionReadmeView::setContent(const QString& markdown, const QString& fallback)
{
    const bool hasMarkdown = !markdown.isEmpty();
    const auto text = hasMarkdown ? markdown : fallback;
    if (markdown_ == hasMarkdown && content_ == text) return;
    markdown_ = hasMarkdown;
    content_ = text;
    if (hasMarkdown) {
        document()->setMarkdown(text, {QTextDocument::MarkdownDialectGitHub, QTextDocument::MarkdownNoHTML});
    } else {
        setPlainText(text);
    }
    formatDocument();
    // Markdown 导入后光标可能仍停在末尾。改变审阅窗口宽度时，Qt 会再次将光标滚入视口。
    moveCursor(QTextCursor::Start);
    verticalScrollBar()->setValue(0);
}

void ExtensionReadmeView::formatDocument()
{
    // Qt's Markdown importer supplies semantic blocks but very little space between them.
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    for (auto block = document()->begin(); block.isValid(); block = block.next()) {
        cursor.setPosition(block.position());
        auto format = block.blockFormat();
        const bool heading = format.headingLevel() > 0;
        format.setTopMargin(heading && block.previous().isValid() ? 18 : 0);
        format.setBottomMargin(block.textList() ? 3 : 9);
        format.setLineHeight(126, QTextBlockFormat::ProportionalHeight);
        cursor.setBlockFormat(format);
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto part = it.fragment();
            if (part.charFormat().anchorHref().isEmpty()) continue;
            cursor.setPosition(part.position());
            cursor.setPosition(part.position() + part.length(), QTextCursor::KeepAnchor);
            QTextCharFormat link;
            link.setForeground(palette().color(QPalette::Link));
            link.setFontUnderline(true);
            cursor.mergeCharFormat(link);
        }
    }
    cursor.endEditBlock();
}

ExtensionIntroduction::ExtensionIntroduction(QWidget* parent) : QWidget(parent)
{
    auto content = new QVBoxLayout(this);
    content->setContentsMargins(0, 0, 0, 0);
    content->setSpacing(6);
    languageRow_ = new QWidget(this);
    auto languageLayout = new QHBoxLayout(languageRow_);
    languageLayout->setContentsMargins(8, 0, 8, 0);
    auto label = new QLabel(plugin_runtime::desktopText("extensions.introductionLanguage"), languageRow_);
    language_ = new ElaComboBox(languageRow_);
    language_->setObjectName("PluginRuntimeExtensionIntroductionLanguage");
    language_->setAccessibleName(label->text());
    label->setBuddy(language_);
    bindWorkbenchContentPalette(label);
    languageLayout->addWidget(label);
    languageLayout->addWidget(language_);
    languageLayout->addStretch();
    content->addWidget(languageRow_);
    languageRow_->hide();
    browser_ = new ExtensionReadmeView(this);
    browser_->setObjectName("PluginRuntimeExtensionDescription");
    browser_->setAccessibleName(plugin_runtime::desktopText("extensions.extensionDocumentation"));
    content->addWidget(browser_, 1);
    connect(language_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] { renderSelection(); });
}

void ExtensionIntroduction::setContent(const QString& extension, const QString& markdown, const QString& fallback)
{
    if (extension_ == extension && markdown_ == markdown && fallback_ == fallback) return;
    const auto previous = extension_ == extension ? language_->currentData().toString() : QString{};
    extension_ = extension;
    markdown_ = markdown;
    fallback_ = fallback;
    const QSignalBlocker block(language_);
    language_->clear();
    documents_.clear();
    if (markdown.startsWith(QStringLiteral("<!-- plugin_runtime:readme-locales -->"))) {
        static const QRegularExpression marker(QStringLiteral(
            R"((?m)^<!-- plugin_runtime:locale ([A-Za-z]{2,8}(?:-[A-Za-z0-9]{1,8})*) -->\r?$)"));
        auto matches = marker.globalMatch(markdown);
        auto section = matches.next();
        while (section.hasMatch()) {
            const auto next = matches.hasNext() ? matches.next() : QRegularExpressionMatch{};
            const auto document = markdown.mid(section.capturedEnd(),
                next.hasMatch() ? next.capturedStart() - section.capturedEnd() : -1).trimmed();
            const auto tag = section.captured(1).toLower();
            if (!document.isEmpty() && language_->findData(tag) < 0) {
                const auto nativeName = QLocale(tag).nativeLanguageName();
                language_->addItem(nativeName.isEmpty() ? tag : QStringLiteral("%1 (%2)").arg(nativeName, tag), tag);
                documents_.push_back(document);
            }
            section = next;
        }
    }
    auto selected = language_->findData(previous);
    if (selected < 0) {
        const auto locale = QLocale().name().replace(QLatin1Char('_'), QLatin1Char('-')).toLower();
        selected = language_->findData(locale);
        if (selected < 0) selected = language_->findData(locale.section(QLatin1Char('-'), 0, 0));
    }
    if (!documents_.empty()) language_->setCurrentIndex(std::max(0, selected));
    languageRow_->setVisible(documents_.size() > 1);
    renderSelection();
}

void ExtensionIntroduction::renderSelection()
{
    const auto index = language_->currentIndex();
    browser_->setContent(index < 0 ? markdown_ : documents_.at(static_cast<std::size_t>(index)), fallback_);
}

void ExtensionIntroduction::resetScroll()
{
    browser_->verticalScrollBar()->setValue(0);
}
}

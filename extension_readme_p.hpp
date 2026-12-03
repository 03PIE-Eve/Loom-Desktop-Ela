#pragma once
#include <QTextBrowser>
#include <vector>

class ElaComboBox;

namespace plugin_runtime::ui::detail {
/** Offline extension documentation. Only user-activated web links leave the reader. */
class ExtensionReadmeView final : public QTextBrowser {
public:
    explicit ExtensionReadmeView(QWidget* parent);
    void setContent(const QString& markdown, const QString& fallback);

private:
    void formatDocument();
    QString content_;
    bool markdown_ = false;
};

class ExtensionIntroduction final : public QWidget {
public:
    explicit ExtensionIntroduction(QWidget* parent);
    void setContent(const QString& extension, const QString& markdown, const QString& fallback);
    void resetScroll();

private:
    void renderSelection();
    ElaComboBox* language_;
    ExtensionReadmeView* browser_;
    QWidget* languageRow_;
    QString extension_, markdown_, fallback_;
    std::vector<QString> documents_;
};
}

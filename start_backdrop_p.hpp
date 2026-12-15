#pragma once
#include <QElapsedTimer>
#include <QImage>
#include <QPointer>
#include <QTimer>
#include <QWidget>

namespace plugin_runtime::ui::detail {
class StartBackdrop final : public QWidget {
public:
    explicit StartBackdrop(QWidget* parent);
    void place(int divider, bool browsing);
private:
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent*) override;
    void syncMotion();
    QRect knotArea() const;
    void renderKnot();
    QPointer<QWidget> host_;
    QTimer frame_;
    QElapsedTimer clock_;
    QImage stamp_;
    int divider_ = 0;
    bool browsing_ = true;
};
}

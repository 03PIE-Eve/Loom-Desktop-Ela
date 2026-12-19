#pragma once
#include "start_liquid_p.hpp"
#include <QElapsedTimer>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>

namespace plugin_runtime::ui::detail {
class StartBackdrop final : public QWidget {
public:
    explicit StartBackdrop(QWidget* parent);
    ~StartBackdrop() override;
    void place(int divider, bool browsing);
    void watch(QWidget* view);
private:
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;
    void changeEvent(QEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent*) override;
    void readViewHints();
    void syncMotion();
    void requestFrame();
    QRect artArea() const;
    QPointer<QWidget> host_, view_;
    QTimer frame_;
    QElapsedTimer clock_;
    StartActivity activity_ = StartActivity::Idle;
    StartMotion motion_;
    StartLiquid liquid_;
    QThreadPool worker_;
    QImage front_, back_;
    double frontOpacity_ = 0;
    bool rendering_ = false;
    bool refresh_ = false;
    int divider_ = 0;
    int readingBottom_ = 0;
    bool browsing_ = true;
};
}

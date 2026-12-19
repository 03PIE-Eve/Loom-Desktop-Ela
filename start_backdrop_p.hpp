/** @file start_backdrop_p.hpp
 * @brief 首页背景的会话绑定、单帧调度和窗口合成。
 */
#pragma once
#include "start_liquid_p.hpp"
#include <QElapsedTimer>
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <QWidget>
#include <memory>

class QOffscreenSurface;

namespace plugin_runtime::ui::detail {
class StartRenderer;

/** @brief 页面拥有渲染线程，界面与工作线程交替持有两张图像。 */
class StartBackdrop final : public QWidget {
public:
    /** @brief 首次可见时按需启动渲染线程。 */
    explicit StartBackdrop(QWidget* parent);
    /** @brief 退出渲染线程后才可销毁离屏表面。 */
    ~StartBackdrop() override;
    /** @brief 切换聊天区和插件页头时立即作废旧尺寸。 */
    void place(int divider, bool browsing);
    /** @brief 切换活动提示来源，解除旧视图的监听。 */
    void watch(QWidget* view);
    /** @brief 仅在首个 GL 帧交付后报告成功，供渲染验收区分软件回退。 */
    bool usesOpenGL() const { return usingGl_; }
private:
    /** @brief 重挂时重新关联宿主窗口。 */
    void showEvent(QShowEvent*) override;
    /** @brief 隐藏期间不请求帧。 */
    void hideEvent(QHideEvent*) override;
    /** @brief 主题切换时重画静帧。 */
    void changeEvent(QEvent*) override;
    /** @brief 丢弃与新画布不兼容的在途图像。 */
    void resizeEvent(QResizeEvent*) override;
    /** @brief 监听视图提示、显示器和宿主窗口状态。 */
    bool eventFilter(QObject* watched, QEvent* event) override;
    /** @brief 在 QWidget 上合成最后完成的透明帧，不等待 GPU。 */
    void paintEvent(QPaintEvent*) override;
    /** @brief 无效活动按空闲处理，缺省阅读区使用全高。 */
    void readViewHints();
    /** @brief 在动画与减少动效静帧间切换。 */
    void syncMotion();
    /** @brief 只允许一帧在途，布局变更合并到最近一次。 */
    void requestFrame();
    /** @brief 按窗口可用空间限制绘制范围。 */
    QRect artArea() const;
    QPointer<QWidget> host_, view_;
    QTimer frame_;
    QElapsedTimer clock_;
    StartActivity activity_ = StartActivity::Idle;
    StartMotion motion_;
    std::unique_ptr<QOffscreenSurface> surface_;
    QThread worker_;
    StartRenderer* renderer_ = nullptr;
    QImage front_, back_;
    double frontOpacity_ = 0;
    bool usingGl_ = false;
    bool rendering_ = false;
    bool refresh_ = false;
    bool pendingTick_ = false;
    int divider_ = 0;
    int readingBottom_ = 0;
    bool browsing_ = true;
};
}

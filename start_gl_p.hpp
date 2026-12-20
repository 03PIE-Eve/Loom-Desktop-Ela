/** @file start_gl_p.hpp
 * @brief 在后台上下文中绘制 v83 双通道流场并导出透明图层。
 */
#pragma once
#include "start_liquid_p.hpp"
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLShaderProgram>
#include <QOpenGLTexture>
#include <QOpenGLVertexArrayObject>
#include <memory>

namespace plugin_runtime::ui::detail {
/** @brief 流场、可选的逐点色散及像素合成，共用一个上下文。 */
class StartGl final {
public:
    /** @brief 编译工作台着色器，分配固定尺寸的流场和绳结引导纹理。 */
    bool initialize();
    /** @brief 在逻辑坐标中布局，按物理像素生成供 QWidget 合成的预乘图层。 */
    bool draw(QImage& image, const StartMotion& motion, QSize viewport, double ratio,
              bool dark, int readingBottom);
private:
    /** @brief 采样检查与实际绘制使用同一流场程序和帧缓冲。 */
    bool drawField(double phase, float weave, float offset, const QImage* guide);
    StartKnot knot_;
    QOpenGLShaderProgram field_, dots_;
    QOpenGLVertexArrayObject triangle_;
    QOpenGLTexture guide_{QOpenGLTexture::Target2D};
    QOpenGLFramebufferObject flow_{152, 152, QOpenGLFramebufferObject::NoAttachment, GL_TEXTURE_2D,
                                   QOpenGLTexture::RGBA8_UNorm};
    std::unique_ptr<QOpenGLFramebufferObject> target_;
    std::unique_ptr<QOpenGLFramebufferObject> cells_;
    int maxSize_ = 0;
};

/** @brief 每个页面的渲染工作者。界面线程持有离屏表面直至工作线程退出。 */
class StartRenderer final : public QObject {
public:
    /** @brief 仅在界面线程上申请离屏表面。无可用图形平台时返回空指针。 */
    static std::unique_ptr<QOffscreenSurface> createSurface();
    /** @brief 构造后先移到渲染线程，再提交首帧。 */
    explicit StartRenderer(QOffscreenSurface* surface);
    /** @brief 由工作线程销毁，释放所持有的上下文。 */
    ~StartRenderer() override;
    /** @brief 失败时在同一快照上切到 CPU。返回是否使用了 GL。 */
    bool render(QImage& image, const StartMotion& motion, QSize viewport, double ratio,
                bool dark, int readingBottom);
    /** @brief 在渲染线程依次释放纹理和上下文，阻止在已销毁的表面继续绘制。 */
    void release();
private:
    /** @brief 在工作线程首次绘制时绑定上下文并核对驱动能力。 */
    bool initialize();
    QOffscreenSurface* surface_;
    QOpenGLContext* context_ = nullptr;
    std::unique_ptr<StartGl> gl_;
    StartLiquid cpu_;
};
}

/** @file start_gl.cpp
 * @brief 后台绘制，直接读入下一帧的缓冲，保留窗口本身的光栅合成。
 */
#include "start_gl_p.hpp"
#include <QOpenGLFunctions>
#include <cmath>
#include <QGuiApplication>
#include <algorithm>
#include <array>
#include <iterator>

namespace plugin_runtime::ui::detail {
namespace {
#include "start_shaders.inc"

/** @brief 兼容 Qt 动态选择的桌面 OpenGL 和 ANGLE。 */
bool buildProgram(QOpenGLShaderProgram& program, const char* fragment)
{
    const QByteArray version = QOpenGLContext::currentContext()->isOpenGLES()
        ? "#version 300 es\nprecision highp float;\nprecision highp int;\n"
        : "#version 330 core\n";
    return program.addShaderFromSourceCode(QOpenGLShader::Vertex, version + vertexSource)
        && program.addShaderFromSourceCode(QOpenGLShader::Fragment, version + fragment)
        && program.link();
}
}

bool StartGl::initialize()
{
    if (!flow_.isValid() || !triangle_.create() || !buildProgram(field_, fieldSource)
        || !buildProgram(dots_, dotSource) || !guide_.create()) return false;
    // 固定参数与 CPU 共用同一来源，每个上下文只上传一次。
    if (!field_.bind()) return false;
    field_.setUniformValue("uSwirl", LiquidPreset::swirl);
    field_.setUniformValue("uScale", LiquidPreset::scale);
    field_.setUniformValue("uSheen", LiquidPreset::sheen);
    if (!dots_.bind()) return false;
    dots_.setUniformValue("uDensity", LiquidPreset::density);
    dots_.setUniformValue("uRotation", LiquidPreset::rotation);
    dots_.setUniformValue("uDot", LiquidPreset::dot);
    dots_.setUniformValue("uFeather", LiquidPreset::feather);
    dots_.setUniformValue("uCorner", LiquidPreset::corner);
    dots_.setUniformValue("uVignette", LiquidPreset::vignette);
    auto* gl = QOpenGLContext::currentContext()->functions();
    gl->glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize_);
    gl->glActiveTexture(GL_TEXTURE0);
    gl->glBindTexture(GL_TEXTURE_2D, flow_.texture());
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl->glBindTexture(GL_TEXTURE_2D, 0);
    guide_.setFormat(QOpenGLTexture::RGBA8_UNorm);
    guide_.setSize(StartKnot::side, StartKnot::side);
    guide_.setWrapMode(QOpenGLTexture::ClampToEdge);
    guide_.setMinMagFilters(QOpenGLTexture::Linear, QOpenGLTexture::Linear);
    guide_.allocateStorage(QOpenGLTexture::RGBA, QOpenGLTexture::UInt8);
    if (!guide_.isStorageAllocated() || gl->glGetError() != GL_NO_ERROR) return false;

    // 一些驱动可以编译着色器，却算错四维噪声。首次绑定时只读回一行，不影响后续帧。
    QOpenGLVertexArrayObject::Binder vao(&triangle_);
    if (!drawField(5.329, 0.f, 0.f, nullptr)) return false;
    // 半调液态波浪原型，152² RGBA8，y=76，x 从 12 起每隔 32 像素一组亮度和流向。
    constexpr int samples[][3]{{7,119,103}, {33,108,157}, {62,123,142}, {65,164,134}, {11,3,119}};
    std::array<GLubyte, 152 * 4> row{};
    gl->glReadPixels(0, 76, 152, 1, GL_RGBA, GL_UNSIGNED_BYTE, row.data());
    for (size_t i = 0; i < std::size(samples); ++i)
        for (size_t channel = 0; channel < 3; ++channel)
            if (std::abs(row[4 * (12 + 32 * i) + channel] - samples[i][channel]) > 2) return false;
    return gl->glGetError() == GL_NO_ERROR;
}

bool StartGl::drawField(double phase, float weave, float offset, const QImage* guide)
{
    auto* gl = QOpenGLContext::currentContext()->functions();
    gl->glDisable(GL_BLEND);
    gl->glDisable(GL_DEPTH_TEST);
    gl->glDisable(GL_SCISSOR_TEST);
    gl->glDisable(GL_DITHER);
    gl->glActiveTexture(GL_TEXTURE0);
    if (!field_.bind() || !flow_.bind()) return false;
    gl->glViewport(0, 0, flow_.width(), flow_.height());
    guide_.bind();
    if (guide) {
        // 引导图的颜色与采样无关。直接上传 Qt 的预乘图像，只取第 4 个字节的透明度。
        gl->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, guide->width(), guide->height(),
                            GL_RGBA, GL_UNSIGNED_BYTE, guide->constBits());
    }
    field_.setUniformValue("uGuide", 0);
    field_.setUniformValue("uPhase", float(std::cos(phase)), float(std::sin(phase)));
    field_.setUniformValue("uFoldCenter", -float(std::sin(LiquidPreset::radians)) * offset,
                           float(std::cos(LiquidPreset::radians)) * offset);
    field_.setUniformValue("uIdle", weave);
    gl->glDrawArrays(GL_TRIANGLES, 0, 3);
    return true;
}

bool StartGl::draw(QImage& image, const StartMotion& motion, QSize viewport, double ratio,
                   bool dark, int readingBottom)
{
    // 4K 以内使用原生像素。超大窗口同时受设备纹理上限和单帧内存上限约束。
    const double area = double(viewport.width()) * viewport.height();
    const double scale = std::min({ratio, std::sqrt(8294400. / area),
        double(maxSize_) / std::max(viewport.width(), viewport.height())});
    const QSize pixels = viewport * scale;
    if (pixels.isEmpty()) return false;
    if (!target_ || target_->size() != pixels) {
        target_.reset();
        target_ = std::make_unique<QOpenGLFramebufferObject>(pixels, QOpenGLFramebufferObject::NoAttachment,
                                                             GL_TEXTURE_2D, QOpenGLTexture::RGBA8_UNorm);
        if (!target_->isValid()) return false;
    }
    auto* gl = QOpenGLContext::currentContext()->functions();
    const StartLayout layout(motion, viewport, readingBottom);
    const auto w = viewport.width();
    const float offset = float(.10 * layout.virtualHeight / layout.artHeight);
    const int nx = layout.gridRadius.width(), ny = layout.gridRadius.height();
    // 只有多个物理像素共享一个圆点时才预计算色散。固定上限 4 MiB，超宽或不支持浮点附件时直接绘制。
    // Qt 5.15 的浮点附件分配在 ES 上可能因上传类型不匹配而失败，即便驱动声明支持扩展。
    // ES 始终在最终着色器直接计算色散，保留硬件渲染。
    const bool cache = !QOpenGLContext::currentContext()->isOpenGLES() && motion.openness > .05 && nx <= 256 && ny <= 256
        && pixels.width() * pixels.height() >= nx * ny * 24;
    if (cache && !cells_) {
        cells_ = std::make_unique<QOpenGLFramebufferObject>(512, 512, QOpenGLFramebufferObject::NoAttachment,
                                                            GL_TEXTURE_2D, QOpenGLTexture::RGBA32F);
        if (!cells_->isValid()) return false;
    }
    QOpenGLVertexArrayObject::Binder vao(&triangle_);
    const auto* guide = layout.weave > 0
        ? &knot_.render(motion.weaveSeconds, w, layout.virtualHeight, motion.chatMix) : nullptr;
    if (!drawField(motion.phase, float(layout.weave), offset, guide)) return false;
    if (!dots_.bind()) return false;
    gl->glBindTexture(GL_TEXTURE_2D, flow_.texture());
    dots_.setUniformValue("uField", 0);
    dots_.setUniformValue("uCss", float(w), float(viewport.height()));
    dots_.setUniformValue("uArtHeight", float(layout.artHeight));
    dots_.setUniformValue("uCenterY", float(layout.centerY));
    dots_.setUniformValue("uSpreadX", float(layout.spread));
    dots_.setUniformValue("uOpen", float(motion.openness));
    dots_.setUniformValue("uWeave", float(layout.weave));
    dots_.setUniformValue("uChromatic", motion.chromatic());
    dots_.setUniformValue("uSaturation", motion.saturation());
    dots_.setUniformValue("uDark", int(dark));
    dots_.setUniformValue("uCellOrigin", cache ? float(nx) : 0.f, cache ? float(ny) : 0.f);
    if (cache) {
        if (!cells_->bind()) return false;
        gl->glViewport(0, 0, 2 * nx, 2 * ny);
        dots_.setUniformValue("uCellPass", 1);
        gl->glDrawArrays(GL_TRIANGLES, 0, 3);
        gl->glBindTexture(GL_TEXTURE_2D, cells_->texture());
    }
    dots_.setUniformValue("uCellPass", 0);
    if (!target_->bind()) return false;
    gl->glViewport(0, 0, pixels.width(), pixels.height());
    gl->glDrawArrays(GL_TRIANGLES, 0, 3);
    gl->glBindTexture(GL_TEXTURE_2D, 0);
    dots_.release();
    if (image.size() != pixels || image.format() != QImage::Format_ARGB32_Premultiplied)
        image = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) return false;
    gl->glReadPixels(0, 0, pixels.width(), pixels.height(), GL_RGBA, GL_UNSIGNED_BYTE, image.bits());
    return gl->glGetError() == GL_NO_ERROR;
}

std::unique_ptr<QOffscreenSurface> StartRenderer::createSurface()
{
    if (Q_BYTE_ORDER != Q_LITTLE_ENDIAN) return {};
    const auto platform = QGuiApplication::platformName();
    if (platform == "offscreen" || platform == "minimal" || qgetenv("LOOM_START_RENDERER") == "cpu"
        || !QOpenGLContext::supportsThreadedOpenGL()) return {};
    QSurfaceFormat format;
    const bool es = QOpenGLContext::openGLModuleType() == QOpenGLContext::LibGLES;
    format.setRenderableType(es ? QSurfaceFormat::OpenGLES : QSurfaceFormat::OpenGL);
    format.setVersion(3, es ? 0 : 3);
    if (!es) format.setProfile(QSurfaceFormat::CoreProfile);
    auto surface = std::make_unique<QOffscreenSurface>();
    surface->setFormat(format);
    surface->create();
    if (!surface->isValid()) return {};
    return surface;
}

StartRenderer::StartRenderer(QOffscreenSurface* surface) : surface_(surface)
{
    if (!surface_) return;
    // Windows 首次绑定需要给隐藏窗口设置像素格式。在窗口线程完成后再随工作者迁移。
    context_ = new QOpenGLContext(this);
    context_->setFormat(surface_->requestedFormat());
    if (context_->create() && context_->makeCurrent(surface_)) context_->doneCurrent();
    else release();
}

bool StartRenderer::initialize()
{
    if (!context_->makeCurrent(surface_)) return false;
    const auto format = context_->format();
    if (format.version() < qMakePair(3, context_->isOpenGLES() ? 0 : 3)) return false;
    const auto* name = context_->functions()->glGetString(GL_RENDERER);
    if (!name) return false;
    const auto driver = QByteArray(reinterpret_cast<const char*>(name)).toLower();
    // 软件 GL 仅在显式验证着色器时启用，默认直接走原生 CPU 算法。
    if (qgetenv("LOOM_START_RENDERER") != "opengl" &&
        (driver.contains("llvmpipe") || driver.contains("softpipe") || driver.contains("swiftshader")
         || driver.contains("software") || driver.contains("basic render") || driver.contains("warp"))) return false;
    gl_ = std::make_unique<StartGl>();
    return gl_->initialize();
}

void StartRenderer::release()
{
    // 上下文已被解除绑定时，仅为回收资源尝试重新绑定，不恢复渲染。
    if (gl_ && QOpenGLContext::currentContext() != context_ && context_->isValid())
        context_->makeCurrent(surface_);
    gl_.reset();
    if (context_ && QOpenGLContext::currentContext() == context_) context_->doneCurrent();
    delete context_;
    context_ = nullptr;
    surface_ = nullptr;
}

StartRenderer::~StartRenderer() { release(); }

bool StartRenderer::render(QImage& image, const StartMotion& motion, QSize viewport, double ratio,
                           bool dark, int readingBottom)
{
    if (surface_) {
        if ((gl_ || initialize()) && context_->isValid() && QOpenGLContext::currentContext() == context_
            && gl_->draw(image, motion, viewport, ratio, dark, readingBottom)) return true;
        release();
    }
    cpu_.render(image, motion, viewport, ratio, dark, readingBottom);
    return false;
}
}

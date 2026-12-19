/** @file start_gl.cpp
 * @brief 后台绘制，直接读入下一帧的缓冲，保留窗口本身的光栅合成。
 */
#include "start_gl_p.hpp"
#include <QOpenGLFunctions>
#include <cmath>
#include <QGuiApplication>
#include <algorithm>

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
    auto* gl = QOpenGLContext::currentContext()->functions();
    gl->glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize_);
    auto* context = QOpenGLContext::currentContext();
    floatTarget_ = !context->isOpenGLES() || context->hasExtension("GL_EXT_color_buffer_float");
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
    return guide_.isStorageAllocated() && gl->glGetError() == GL_NO_ERROR;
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
    constexpr double rotation = -4. * 3.141592653589793 / 180.;
    // 旋转前后都以网格中心为原点。外扩一格包住浮点舍入和奇数视口。
    const auto halfHeight = std::max(layout.centerY, viewport.height() - layout.centerY);
    const double c = std::cos(rotation), s = std::abs(std::sin(rotation));
    const int nx = 1 + int(std::ceil((w * .5 * c + halfHeight * s) * 180. / layout.artHeight));
    const int ny = 1 + int(std::ceil((w * .5 * s + halfHeight * c) * 180. / layout.artHeight));
    // 只有多个物理像素共享一个圆点时才预计算色散。固定上限 4 MiB，超宽或不支持浮点附件时直接绘制。
    const bool cache = floatTarget_ && motion.openness > .05 && nx <= 256 && ny <= 256
        && pixels.width() * pixels.height() >= nx * ny * 24;
    if (cache && !cells_) {
        cells_ = std::make_unique<QOpenGLFramebufferObject>(512, 512, QOpenGLFramebufferObject::NoAttachment,
                                                            GL_TEXTURE_2D, QOpenGLTexture::RGBA32F);
        if (!cells_->isValid()) {
            cells_.reset();
            floatTarget_ = false;
        } else {
            gl->glBindTexture(GL_TEXTURE_2D, cells_->texture());
            gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            gl->glBindTexture(GL_TEXTURE_2D, 0);
        }
    }
    QOpenGLVertexArrayObject::Binder vao(&triangle_);
    gl->glDisable(GL_BLEND);
    gl->glDisable(GL_DEPTH_TEST);
    gl->glDisable(GL_SCISSOR_TEST);
    gl->glDisable(GL_DITHER);
    gl->glActiveTexture(GL_TEXTURE0);
    if (!field_.bind() || !flow_.bind()) return false;
    gl->glViewport(0, 0, flow_.width(), flow_.height());
    guide_.bind();
    if (layout.weave > 0) {
        // 引导图的颜色与采样无关。直接上传 Qt 的预乘图像，只取第 4 个字节的透明度。
        const auto& guide = knot_.render(motion.weaveSeconds, w, layout.virtualHeight, motion.chatMix);
        gl->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, guide.width(), guide.height(),
                            GL_RGBA, GL_UNSIGNED_BYTE, guide.constBits());
    }
    field_.setUniformValue("uGuide", 0);
    field_.setUniformValue("uPhase", float(std::cos(motion.phase)), float(std::sin(motion.phase)));
    field_.setUniformValue("uFoldCenter", -float(std::sin(rotation)) * offset, float(std::cos(rotation)) * offset);
    field_.setUniformValue("uIdle", layout.weave);
    gl->glDrawArrays(GL_TRIANGLES, 0, 3);
    if (!dots_.bind()) return false;
    gl->glBindTexture(GL_TEXTURE_2D, flow_.texture());
    dots_.setUniformValue("uField", 0);
    dots_.setUniformValue("uCss", float(w), float(viewport.height()));
    dots_.setUniformValue("uArtHeight", float(layout.artHeight));
    dots_.setUniformValue("uCenterY", float(layout.centerY));
    dots_.setUniformValue("uSpreadX", float(layout.spread));
    dots_.setUniformValue("uOpen", float(motion.openness));
    dots_.setUniformValue("uWeave", layout.weave);
    dots_.setUniformValue("uChromatic", float(motion.chromatic));
    dots_.setUniformValue("uDark", int(dark));
    const bool cached = cache && cells_;
    dots_.setUniformValue("uCellOrigin", cached ? float(nx) : 0.f, cached ? float(ny) : 0.f);
    if (cached) {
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

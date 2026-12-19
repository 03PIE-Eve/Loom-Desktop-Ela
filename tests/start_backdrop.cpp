/** @file start_backdrop.cpp
 * @brief 用固定时间推进 v83 的时钟，另在原生 QWidget 上验证挂载和动态属性。
 */
#include "start_backdrop_p.hpp"
#include "start_gl_p.hpp"
#include <QOpenGLFunctions>
#include <QEventLoop>
#include <QApplication>
#include <QElapsedTimer>
#include <QTest>
#include <cmath>

namespace {
using namespace plugin_runtime::ui::detail;

/** @brief 固定步长检查工作、确认和反向过渡。 */
void timing()
{
    StartMotion motion;
    motion.advance(8, StartActivity::Idle, false);
    QVERIFY(motion.weaveSeconds == 0 && motion.openness == 0);
    motion.advance(.8, StartActivity::Work, false);
    QVERIFY(std::abs(motion.openness - .72196) < .0001);
    motion.advance(4., StartActivity::Work, false);
    QVERIFY(motion.openness == 1 && std::abs(motion.speed - 1.797) < .001);
    const double phase = motion.phase;
    motion.advance(.04, StartActivity::Approval, false);
    QVERIFY(motion.phase > phase && motion.phase - phase < .073);
    motion.advance(3.96, StartActivity::Approval, false);
    QVERIFY(motion.openness == 1 && std::abs(motion.speed - .088) < .001);
    motion.advance(2.4, StartActivity::Work, false);
    QVERIFY(motion.openness == 1 && motion.speed > 1.78);
    motion.advance(.8, StartActivity::Idle, false);
    QVERIFY(std::abs(motion.openness - .27804) < .0001);
    motion.advance(.04, StartActivity::Work, false);
    QVERIFY(motion.openness > .278 && motion.openness < .33);
    motion.advance(5., StartActivity::Idle, false);
    QVERIFY(motion.openness == 0);
}

/** @brief 统计透明度超过 20% 的物理像素数。 */
int coverage(const QImage& image)
{
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x)
            if (qAlpha(line[x]) > 51) ++count;
    }
    return count;
}

/** @brief 验证 CPU 后端的尺寸、阅读区、亮色和暗色。 */
void raster()
{
    StartLiquid liquid;
    StartMotion motion;
    QImage idle, open, light;
    const QSize size(480, 240);
    liquid.render(idle, motion, size, 1, true);
    const int knot = coverage(idle);
    QVERIFY(knot > 2000 && knot < 14000);
    QImage raised;
    liquid.render(raised, motion, size, 1, true, 160);
    const auto center = [](const QImage& image) {
        double mass = 0, moment = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                const auto alpha = qAlpha(image.pixel(x, y));
                mass += alpha;
                moment += y * alpha;
            }
        }
        return moment / mass;
    };
    QVERIFY(std::abs(center(idle) - center(raised) - 40.) < .1);
    liquid.render(raised, motion, size, 1, true, 241);
    QCOMPARE(raised, idle);
    motion.advance(4.8, StartActivity::Work, false);
    liquid.render(open, motion, size, 1, true);
    QVERIFY(coverage(open) > 3 * knot);
    liquid.render(raised, motion, size, 1, true, 160);
    QCOMPARE(raised, open);
    liquid.render(light, motion, size, 1, false);
    QVERIFY(coverage(open) == coverage(light) && light != open);
    liquid.render(open, motion, size, 2, true);
    QVERIFY(open.size() == size * 2);
    QVERIFY(std::abs(coverage(open) - 4 * coverage(light)) < 2000);
    liquid.render(open, motion, QSize(3840, 2160), 2, true);
    QVERIFY(open.width() * open.height() < 970000);
}

/** @brief 只监听当前视图，检查静帧、停表和重挂。 */
void binding()
{
    QWidget host;
    host.resize(480, 240);
    host.setProperty("PluginRuntimeReducedMotion", true);
    QWidget first, next;
    StartBackdrop backdrop(&host);
    backdrop.setGeometry(host.rect());
    backdrop.place(240, false);
    host.show();
    const auto frame = [&] { return backdrop.grab().toImage(); };
    const auto blank = frame();
    QTRY_VERIFY(frame() != blank);
    const auto idle = frame();
    constexpr char key[] = "PluginRuntimeStartPageActivity";
    constexpr char bottom[] = "PluginRuntimeStartPageReadingBottom";
    first.setProperty(bottom, 160);
    backdrop.watch(&first);
    QTRY_VERIFY(frame() != idle);
    first.setProperty(bottom, 240);
    QTRY_COMPARE(frame(), idle);
    first.setProperty(key, QStringLiteral("work"));
    QTRY_VERIFY(frame() != idle);
    const auto work = frame();
    first.setProperty(key, QStringLiteral("approval"));
    QTRY_VERIFY(frame() != work);
    QVERIFY(frame() != idle);
    backdrop.watch(&next);
    QTRY_VERIFY(frame() == idle);
    first.setProperty(key, QStringLiteral("work"));
    first.setProperty(bottom, 180);
    next.setProperty(key, QStringLiteral("unknown"));
    QTest::qWait(100);
    QCOMPARE(frame(), idle);
    next.setProperty(key, QStringLiteral("work"));
    QTRY_COMPARE(frame(), work);
    backdrop.watch(nullptr);
    QTRY_COMPARE(frame(), idle);
    host.setProperty("PluginRuntimeReducedMotion", false);
    QTRY_VERIFY(frame() != idle);
    host.hide();
    host.setProperty("PluginRuntimeReducedMotion", true);
    host.show();
    QTRY_COMPARE(frame(), idle);
}
}

/** @brief 自动化回归覆盖 CPU，原生图形会话可额外指定 openGL 与 cadence。 */
class BackdropTests : public QObject {
    Q_OBJECT
private Q_SLOTS:
    /** @brief 检查相位和过渡。 */
    void phases() { timing(); }
    /** @brief 检查兼容图像。 */
    void pixels() { raster(); }
    /** @brief 检查会话视图切换。 */
    void views() { binding(); }
    /** @brief 缺少表面时，应覆盖上一帧的 GL 图像格式并复现当前相位。 */
    void fallback()
    {
        StartRenderer renderer(nullptr);
        StartMotion motion;
        motion.advance(.75, StartActivity::Work, false);
        const QSize size(480, 240);
        QImage frame(size, QImage::Format_RGBA8888_Premultiplied), expected;
        StartLiquid cpu;
        cpu.render(expected, motion, size, 1, true, 176);
        QVERIFY(!renderer.render(frame, motion, size, 1, true, 176));
        QCOMPARE(frame, expected);
    }
    /** @brief 交替在提交首帧后、绘制中或隐藏后立即销毁背景。 */
    void lifetime()
    {
        QWidget host;
        host.resize(480, 240);
        host.show();
        QWidget view;
        for (int i = 0; i < 12; ++i) {
            StartBackdrop backdrop(&host);
            backdrop.setGeometry(host.rect());
            backdrop.place(240, false);
            backdrop.watch(&view);
            backdrop.show();
            view.setProperty("PluginRuntimeStartPageActivity", i % 2 ? "work" : "approval");
            if (i % 3) QTest::qWait(20);
            if (i % 2) backdrop.hide();
        }
        QCoreApplication::processEvents();
    }
    /** @brief 在有图形上下文的平台验证实际 GL 图像和运行中断开后的无缝回退。 */
    void openGL()
    {
        auto surface = StartRenderer::createSurface();
        QVERIFY2(surface, "No threaded OpenGL surface");
        StartRenderer renderer(surface.get());
        StartMotion motion;
        QImage idle, work, light, expected;
        const QSize viewport(920, 640);
        QVERIFY(renderer.render(idle, motion, viewport, 1.5, true, 524));
        QCOMPARE(idle.size(), QSize(1380, 960));
        auto* context = QOpenGLContext::currentContext();
        QVERIFY(context);
        qInfo() << context->format()
                << reinterpret_cast<const char*>(context->functions()->glGetString(GL_RENDERER));
        motion.advance(4.8, StartActivity::Work, false);
        QVERIFY(renderer.render(work, motion, viewport, 2, true, 524));
        QCOMPARE(work.size(), QSize(1840, 1280));
        QVERIFY(coverage(idle) > 1000 && coverage(work) > 4 * coverage(idle));
        QVERIFY(renderer.render(light, motion, viewport, 2, false, 524));
        QVERIFY(coverage(work) == coverage(light) && work != light);
        motion.advance(.6, StartActivity::Approval, false);
        context->doneCurrent();
        StartLiquid cpu;
        cpu.render(expected, motion, viewport, 1, true, 524);
        QVERIFY(!renderer.render(work, motion, viewport, 1, true, 524));
        QCOMPARE(work, expected);
        QVERIFY(!renderer.render(work, motion, viewport, 1, true, 524));
        QCOMPARE(work, expected);
    }
    /** @brief 独立测量整条显示路径。正常运行要求实际使用 GL，不能用 CPU 兜底通过。 */
    void cadence()
    {
        QWidget host, view;
        StartBackdrop backdrop(&host);
        backdrop.watch(&view);
        view.setProperty("PluginRuntimeStartPageActivity", "work");
        backdrop.installEventFilter(this);
        bool achieved = true;
        for (const QSize size : {QSize(920, 640), QSize(1920, 1080)}) {
            host.resize(size);
            backdrop.setGeometry(host.rect());
            backdrop.place(size.height(), false);
            host.show();
            QTRY_VERIFY_WITH_TIMEOUT(backdrop.usesOpenGL(), 5000);
            QEventLoop loop;
            QTimer::singleShot(4800, &loop, &QEventLoop::quit);
            loop.exec();
            paints_ = 0;
            QElapsedTimer elapsed;
            elapsed.start();
            QTimer::singleShot(5000, Qt::PreciseTimer, &loop, &QEventLoop::quit);
            loop.exec();
            const double fps = paints_ * 1000. / double(elapsed.elapsed());
            qInfo() << size << "DPR" << backdrop.devicePixelRatioF() << "paint/s" << fps;
            achieved = achieved && fps >= (size.width() == 920 ? 60. : 30.);
            QVERIFY(backdrop.usesOpenGL());
            host.hide();
            paints_ = 0;
            QTest::qWait(150);
            QCOMPARE(paints_, 0);
        }
        // 显式使用软件 GL 时仅记录吞吐量，硬件验收使用自动选择。
        if (qgetenv("LOOM_START_RENDERER") != "opengl")
            QVERIFY2(achieved, "Expected 60 and 30 background paints per second");
    }
private:
    /** @brief 只监听背景自身的原生绘制事件。 */
    bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() == QEvent::Paint) ++paints_;
        return false;
    }
    int paints_ = 0;
};
QTEST_MAIN(BackdropTests)
#include "start_backdrop.moc"

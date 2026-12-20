/** @file start_backdrop.cpp
 * @brief 用固定时间推进 v83 的时钟，另在原生 QWidget 上验证挂载和动态属性。
 */
#include "start_backdrop_p.hpp"
#include "start_gl_p.hpp"
#include "knot_motion_p.hpp"
#include <QOpenGLFunctions>
#include <QEventLoop>
#include <QApplication>
#include <QElapsedTimer>
#include <QPainter>
#include <QTest>
#include <algorithm>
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
    motion.advance(.2, StartActivity::Idle, true, 1.);
    QVERIFY(std::abs(motion.chatMix - std::exp(-1.)) < 1e-8);
    QVERIFY(std::abs(motion.strength - (1. - .50 * std::exp(-.92))) < 1e-8);
    motion.advance(2., StartActivity::Idle, false, 0.);
    QVERIFY(motion.strength == 0. && motion.chatMix == 1.);
    // 静止时工作与审批展开度相同。恢复时审批延用低速，工作延用高速。
    motion.settle(StartActivity::Work, false);
    const auto running = motion;
    motion.settle(StartActivity::Approval, false);
    QCOMPARE(motion.openness, running.openness);
    QCOMPARE(motion.phase, running.phase);
    QVERIFY(motion.speed * 20 < running.speed);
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

/** @brief 统计包含亚像素边缘的总墨量。 */
int opacity(const QImage& frame)
{
    int sum = 0;
    for (int y = 0; y < frame.height(); ++y)
        for (int x = 0; x < frame.width(); ++x) sum += qAlpha(frame.pixel(x, y));
    return sum;
}

/** @brief 在透明画布上分别检查绳结的轮廓与填充。 */
QImage render(KnotFrame state, bool dark = true)
{
    QImage frame(192, 96, QImage::Format_ARGB32_Premultiplied);
    frame.fill(Qt::transparent);
    QPainter painter(&frame);
    state.paint(painter, frame.rect(), dark);
    painter.end();
    return frame;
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

/** @brief 以原型的密度和角度定位点心及边角，检查奇数视口在 150% 缩放下的采样。 */
void verifyGrid(const QImage& frame)
{
    QCOMPARE(frame.size(), QSize(899, 509));
    const double angle = 32. * 3.141592653589793 / 180.;
    const double c = std::cos(angle), s = std::sin(angle);
    int centers = 0, corners = 0;
    double light = 0, dim = 0;
    for (int y = 0; y < frame.height(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(frame.constScanLine(y));
        const double v = (.53 - (y + .5) / frame.height()) * 159.;
        for (int x = 0; x < frame.width(); ++x) {
            if (qAlpha(row[x]) <= 164) continue;
            const double u = ((x + .5) / frame.width() - .5) * 599. / 339. * 159.;
            const auto offset = [](double a) { return a - std::floor(a) - .5; };
            const double dx = offset(u * c - v * s), dy = offset(u * s + v * c);
            const double d2 = dx * dx + dy * dy;
            if (d2 < .04) { ++centers; light += qGreen(row[x]); }
            if (d2 > .29) { ++corners; dim += qGreen(row[x]); }
        }
    }
    QVERIFY(centers > 19000 && corners > 20000);
    QVERIFY(std::abs(light / centers - 125.5) < 3.);
    QVERIFY(std::abs(dim / corners - 37.5) < 2.);
}

/** @brief 只监听当前视图，检查静帧、停表和重挂。 */
void binding()
{
    QWidget host;
    host.resize(480, 240);
    auto palette = host.palette();
    palette.setColor(QPalette::Window, QColor(38, 38, 38));
    host.setPalette(palette);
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
    QTest::qWait(120);
    QCOMPARE(frame(), work);
    QVERIFY(frame() != idle);
    constexpr char strength[] = "PluginRuntimeStartPageStrength";
    first.setProperty(strength, QStringLiteral("strong"));
    QTRY_VERIFY(frame() != work);
    const auto strong = frame();
    first.setProperty(strength, QStringLiteral("light"));
    QTRY_VERIFY(frame() != strong && frame() != work);
    // 中性底色上应只剩材质自身的冷色偏移（0.014 × 255），没有分色彩边。
    const auto light = frame().convertToFormat(QImage::Format_ARGB32_Premultiplied);
    int maxSpread = 0;
    for (int y = 0; y < light.height(); ++y) {
        const auto* row = reinterpret_cast<const QRgb*>(light.constScanLine(y));
        for (int x = 0; x < light.width(); ++x) {
            const auto range = std::minmax({qRed(row[x]), qGreen(row[x]), qBlue(row[x])});
            maxSpread = std::max(maxSpread, range.second - range.first);
        }
    }
    QVERIFY(maxSpread <= 4);
    first.setProperty(strength, QStringLiteral("normal"));
    QTRY_COMPARE(frame(), work);
    first.setProperty(strength, QStringLiteral("strong"));
    QTRY_COMPARE(frame(), strong);
    first.setProperty(strength, QStringLiteral("unknown"));
    QTRY_COMPARE(frame(), work);
    const auto region = QRect(120, 60, 210, 120);
    first.setProperty("PluginRuntimeStartPageGlass", QRegion(region));
    QTRY_VERIFY(frame() != work);
    const auto glass = frame();
    const QRect outside(0, 0, 100, 220);
    QCOMPARE(glass.copy(outside), work.copy(outside));
    host.setProperty("PluginRuntimeReducedTransparency", true);
    QTRY_COMPARE(frame(), work);
    host.setProperty("PluginRuntimeReducedTransparency", false);
    QTRY_COMPARE(frame(), glass);
    first.setProperty("PluginRuntimeStartPageGlass", QRegion{});
    QCOMPARE(frame(), work);
    first.setProperty("PluginRuntimeStartPageBubbles", QRegion(region));
    QTRY_VERIFY(frame() != work && frame() != glass);
    first.setProperty("PluginRuntimeStartPageBubbles", QRegion{});
    QCOMPARE(frame(), work);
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
    /** @brief 三档直接改变分色距离，切换、重置和反向拖动均保持原时钟。 */
    void modelStrength()
    {
        for (auto state : {StartActivity::Idle, StartActivity::Work, StartActivity::Approval}) {
            StartMotion fixed, moving;
            fixed.settle(state, false);
            moving.settle(state, false, 0.);
            QCOMPARE(fixed.chromatic(), .8f);
            QCOMPARE(moving.chromatic(), 0.f);
            for (double target : {1., 0., .5, 1.}) {
                const auto before = moving.chromatic();
                fixed.advance(.1, state, false);
                moving.advance(.1, state, false, target);
                const auto middle = moving.chromatic();
                const auto expected = float(1.6 * target);
                QVERIFY(middle > std::min(before, expected) && middle < std::max(before, expected));
                fixed.advance(2., state, false);
                moving.advance(2., state, false, target);
                QCOMPARE(moving.chromatic(), expected);
                QCOMPARE(moving.phase, fixed.phase);
                QCOMPARE(moving.speed, fixed.speed);
                QCOMPARE(moving.weaveSeconds, fixed.weaveSeconds);
                QCOMPARE(moving.openness, fixed.openness);
            }
        }
    }
    /** @brief 按 Loom Liquid 1.1 的 v83.csv 回放 17 秒，切换活动时不重置相位。 */
    void liquidReference()
    {
        StartMotion motion;
        int frame = 0;
        const auto advance = [&](int target, StartActivity state) {
            for (; frame < target; ++frame) motion.advance(1. / 60., state, false);
        };
        const auto check = [&](double phase, double speed, double height, double center) {
            const StartLayout layout(motion, {1120, 720}, 622);
            QVERIFY(std::abs(motion.phase - phase) < 1e-8);
            QVERIFY(std::abs(motion.speed - speed) < 1e-8);
            QVERIFY(std::abs(layout.virtualHeight - height) < 1e-8);
            QVERIFY(std::abs(layout.centerY - center) < 1e-8);
        };
        advance(180, StartActivity::Idle);
        check(.91, .19, 550., 338.5);
        advance(205, StartActivity::Work);
        check(1.22421990196, 1.16768428108, 631.57945586143, 359.18279145663);
        advance(420, StartActivity::Work);
        advance(600, StartActivity::Approval);
        check(2.00915576328, .08856723331, 720., 381.6);
        advance(780, StartActivity::Work);
        check(.35853304701, 1.79499063928, 720., 381.6);
        advance(820, StartActivity::Idle);
        check(.98734876651, .46429564928, 596.54618344440, 350.30082650855);
        advance(1020, StartActivity::Idle);
        check(1.72417480147, .19003998996, 550.00140643437, 338.50035657248);
        QVERIFY(std::abs(motion.weaveSeconds - 3.45) < 1e-8);
    }
    /** @brief 对照参考第 485 帧的平均通道极差，保留 Qt 预乘取整和 CPU 点阵边缘的余量。 */
    void reflection()
    {
        StartLiquid cpu;
        StartMotion motion;
        motion.openness = 1.;
        motion.phase = 1.804253043519271;
        const QSize viewport(1120, 720);
        const auto contrast = [&](double strength) {
            motion.strength = strength;
            QImage layer, frame(viewport, QImage::Format_RGB32);
            cpu.render(layer, motion, viewport, 1., true, 622);
            frame.fill(QColor(27, 28, 31));
            QPainter painter(&frame);
            painter.drawImage(0, 0, layer);
            painter.end();
            double sum = 0.;
            for (int y = 0; y < frame.height(); ++y) {
                const auto* row = reinterpret_cast<const QRgb*>(frame.constScanLine(y));
                for (int x = 0; x < frame.width(); ++x) {
                    const auto range = std::minmax({qRed(row[x]) - 27, qGreen(row[x]) - 28, qBlue(row[x]) - 31});
                    sum += range.second - range.first;
                }
            }
            return sum / (frame.width() * frame.height());
        };
        QVERIFY(std::abs(contrast(0.) - .402) < .3);
        QVERIFY(std::abs(contrast(.50) - 6.034) < .3);
        QVERIFY(std::abs(contrast(1.) - 8.229) < .3);
    }
    /** @brief 点阵转动时绳结仍应水平，展开后按屏幕上的网格中心取样。 */
    void rotatedGrid()
    {
        StartMotion motion;
        StartLiquid cpu;
        QImage frame;
        motion.settle(StartActivity::Idle, false);
        cpu.render(frame, motion, {1120, 720}, 1., true, 622);
        QRect bounds;
        for (int y = 0; y < frame.height(); ++y) {
            const auto* row = reinterpret_cast<const QRgb*>(frame.constScanLine(y));
            for (int x = 0; x < frame.width(); ++x)
                if (qAlpha(row[x]) > 51) bounds |= QRect(x, y, 1, 1);
        }
        QVERIFY(std::abs(bounds.width() - 350) < 10 && std::abs(bounds.height() - 179) < 10);
        QVERIFY((bounds.center() - QPoint(560, 311)).manhattanLength() < 8);
        motion.settle(StartActivity::Work, false, 1.);
        cpu.render(frame, motion, {599, 339}, 1.5, true);
        verifyGrid(frame);
    }
    /** @brief 同一个 33 毫秒区间的两帧必须有不同的波峰，回到相同相位应逐像素一致。 */
    void highlights()
    {
        StartKnot knot;
        const auto read = [&](double seconds) { return knot.render(seconds, 1152., 550., 0.); };
        const auto first = read(.001);
        const auto next = read(.017);
        QVERIFY(first != next);
        QCOMPARE(read(.001), first);
        QCOMPARE(read(.017), next);
        QCOMPARE(read(0.), read(8.));
    }
    /** @brief 两轮的领头股互换，收回后不留下安装进度的轮廓。 */
    void growth()
    {
        const auto empty = render(KnotFrame::growth(0));
        const auto full = render(KnotFrame::growth(2070));
        QCOMPARE(coverage(empty), 0);
        QVERIFY(coverage(full) > 3500);
        QCOMPARE(render(KnotFrame::growth(2659)), full);
        QCOMPARE(render(KnotFrame::growth(4140)), empty);
        QCOMPARE(render(KnotFrame::growth(4240)), empty);
        QVERIFY(render(KnotFrame::growth(970)) != render(KnotFrame::growth(5210)));
        const auto light = render(KnotFrame::growth(2070), false);
        QVERIFY(light != full);
        QCOMPARE(coverage(light), coverage(full));
        for (int ms = 0; ms < 4240; ms += 17) {
            const auto a = KnotFrame::growth(ms);
            const auto b = KnotFrame::growth(ms + 4240);
            QCOMPARE(a.first, b.second);
            QCOMPARE(a.second, b.first);
            QVERIFY(a.first >= 0 && a.first <= 1 && a.second >= 0 && a.second <= 1);
        }
    }
    /** @brief 安装从空心轮廓开始，填充只覆盖已经走过的轮廓。 */
    void installation()
    {
        const auto track = render(KnotFrame::installation(0));
        const auto light = render(KnotFrame::installation(0), false);
        const auto full = render(KnotFrame::installation(1.));
        QVERIFY(coverage(track) > 0 && coverage(track) < coverage(full) / 2);
        QCOMPARE(coverage(light), coverage(track));
        QVERIFY(light != track);
        const auto mid = KnotFrame::installation(.49);
        QCOMPARE(mid.first, 1.);
        QCOMPARE(mid.second, 0.);
        QCOMPARE(render(KnotFrame::installation(-1)), track);
        QCOMPARE(render(KnotFrame::installation(2)), full);
        QVERIFY(coverage(render(KnotFrame::installation(.12))) < coverage(render(mid)));
        QVERIFY(coverage(render(mid)) < coverage(render(KnotFrame::installation(.77))));
        QVERIFY(render(mid) != render(KnotFrame::growth(970)));
        const auto fill = render(KnotFrame::growth(2070));
        const auto half = render(mid);
        // 换股和收尾不应因突然撤掉裁剪而使整股增亮。
        const int tolerance = (opacity(full) - opacity(track)) / 1000;
        QVERIFY(std::abs(opacity(render(KnotFrame::installation(.489999))) - opacity(half)) < tolerance);
        QVERIFY(std::abs(opacity(render(KnotFrame::installation(.999999))) - opacity(full)) < tolerance);
        for (int y = 0; y < track.height(); ++y) {
            for (int x = 0; x < track.width(); ++x) {
                const int alpha = qAlpha(track.pixel(x, y));
                QVERIFY(alpha <= 118);
                QVERIFY(qAlpha(half.pixel(x, y)) >= alpha);
                QVERIFY(qAlpha(full.pixel(x, y)) >= std::max(alpha, qAlpha(fill.pixel(x, y))));
            }
        }
    }
    /** @brief 活动、审批和撤销同步处理标记，动态背景停止时仍能辨识完整结。 */
    void processing()
    {
        QWidget host, view;
        host.resize(720, 480);
        host.setProperty("PluginRuntimeReducedMotion", true);
        StartBackdrop backdrop(&host);
        backdrop.setGeometry(host.rect());
        view.setProperty("PluginRuntimeStartPageFooter", 24);
        view.setProperty("PluginRuntimeStartPageActivity", "work");
        backdrop.watch(&view);
        backdrop.place(456, false);
        host.show();
        const auto corner = [&] { return backdrop.grab(QRect(672, 459, 36, 18)).toImage(); };
        QTest::qWait(150);
        const auto busy = corner();
        QTest::qWait(40);
        QCOMPARE(corner(), busy);
        view.setProperty("PluginRuntimeStartPageActivity", "approval");
        QTRY_VERIFY(corner() != busy);
        view.setProperty("PluginRuntimeStartPageActivity", "work");
        QTRY_COMPARE(corner(), busy);
        backdrop.watch(nullptr);
        QTRY_VERIFY(corner() != busy);
    }
    /** @brief 逐点上报与合并上报共用同一时间轴，停顿不虚增，重置不留旧帧。 */
    void progressTimeline()
    {
        InstallMotion batch, stream;
        batch.report(99, 0, true);
        double previous = 0.;
        for (int step = 0; step < 99; ++step) {
            const auto now = step * InstallMotion::frameMs;
            stream.report(step + 1, now, true);
            const auto shown = stream.sample(now);
            QCOMPARE(shown, batch.sample(now));
            if (step) QVERIFY(shown > previous && shown - previous < .0101);
            QVERIFY(shown <= (step + 1) / 100.);
            previous = shown;
        }
        QCOMPARE(stream.sample(2000), .99);
        QVERIFY(!stream.active());
        QCOMPARE(stream.sample(8000), .99);
        stream.report(100, 8000, true);
        QCOMPARE(stream.sample(8135), .995);
        QCOMPARE(stream.sample(8270), 1.);
        QVERIFY(!stream.active());
        batch.report(0, 1600, true);
        QCOMPARE(batch.sample(1600), 0.);
        QVERIFY(!batch.active());
        batch.report(67, 1650, false);
        QCOMPARE(batch.sample(1650), .67);
        QVERIFY(!batch.active());
    }
    void progress_data()
    {
        QTest::addColumn<QSize>("logoSize");
        QTest::newRow("small") << QSize(20, 10);
        QTest::newRow("regular") << QSize(24, 12);
        QTest::newRow("large") << QSize(36, 18);
    }

    /** @brief 安装状态可读值不等待补间，减少动效和重新打开不继承旧百分比。 */
    void progress()
    {
        QFETCH(QSize, logoSize);
        QWidget window;
        window.resize(64, 48);
        KnotProgress mark(&window);
        mark.resize(logoSize);
        mark.setRange(0, 0);
        window.show();
        QTest::qWait(25);
        const auto waiting = mark.grab().toImage();
        QImage ink(waiting.size(), QImage::Format_ARGB32_Premultiplied);
        ink.setDevicePixelRatio(mark.devicePixelRatioF());
        const auto read = [&] {
            ink.fill(Qt::transparent);
            mark.render(&ink, {}, {}, QWidget::DrawChildren);
            return opacity(ink);
        };
        const int empty = read();
        QVERIFY(coverage(ink) > 32);
        mark.setRange(0, 100);
        mark.setValue(0);
        QCOMPARE(mark.grab().toImage(), waiting);
        paints_ = 0;
        mark.installEventFilter(this);
        mark.setValue(49);
        QCOMPARE(mark.value(), 49);
        // 只计控件主动请求的绘制，抓图自身也会触发绘制事件。
        QTRY_VERIFY(paints_ > 4);
        mark.removeEventFilter(this);
        QVERIFY(mark.grab().toImage() != waiting);
        mark.setValue(99);
        QCOMPARE(mark.value(), 99);
        mark.hide();
        window.setProperty("PluginRuntimeReducedMotion", true);
        mark.show();
        mark.setValue(100);
        const auto full = mark.grab().toImage();
        mark.setValue(49);
        QVERIFY(mark.grab().toImage() != full);
        // 在标题栏的真实尺寸逐点检查，下穿另一股时也要看得出进度变化。
        mark.setValue(0);
        QCOMPARE(read(), empty);
        int previous = empty;
        for (int percent = 1; percent <= 100; ++percent) {
            mark.setValue(percent);
            const int current = read();
            QVERIFY2(current > previous, qPrintable(QString::number(percent)));
            previous = current;
        }
        QCOMPARE(mark.grab().toImage(), full);
        mark.setRange(0, 0);
        mark.setValue(0);
        QCOMPARE(mark.grab().toImage(), waiting);
    }
    /** @brief 检查兼容图像。 */
    void pixels() { raster(); }
    /** @brief 两种后端的同一颜色在磨砂区域保持预乘、亮度和边缘。 */
    void glass()
    {
        for (auto format : {QImage::Format_ARGB32_Premultiplied, QImage::Format_RGBA8888_Premultiplied}) {
            BackdropFrame frame;
            frame.clear = QImage(88, 78, format);
            frame.clear.fill(QColor(234, 86, 40, 128));
            frame.frost({44, 39}, true, true);
            const auto expected = frame.clear.convertToFormat(QImage::Format_ARGB32_Premultiplied).pixel(0, 0);
            for (auto layer : {frame.panels, frame.messages}) {
                QVERIFY(!layer.isNull());
                for (int y = 0; y < layer.height(); ++y)
                    for (int x = 0; x < layer.width(); ++x)
                        QCOMPARE(layer.pixel(x, y), expected);
            }
            frame.frost({1, 1}, false, true);
            QVERIFY(frame.panels.isNull());
            QCOMPARE(frame.messages.size(), QSize(1, 1));
            frame.frost({44, 39}, false, false);
            QVERIFY(frame.messages.isNull());
        }
    }
    /** @brief 检查会话视图切换。 */
    void views() { binding(); }
    /** @brief 主题和壁纸由宿主合成，减少透明度时也沿用宿主选择的实色。 */
    void wallpaper()
    {
        QWidget host;
        host.setAutoFillBackground(true);
        host.resize(480, 320);
        host.setProperty("PluginRuntimeReducedMotion", true);
        StartBackdrop backdrop(&host);
        backdrop.setGeometry(host.rect());
        backdrop.place(105, true);
        auto palette = host.palette();
        // 前景使用独立的深色调色板，不能用它覆盖宿主已经绘制的背景。
        palette.setColor(QPalette::Window, Qt::black);
        backdrop.setPalette(palette);
        const auto sample = [&](const QColor& color) {
            palette.setColor(QPalette::Window, color);
            host.setPalette(palette);
            const auto frame = host.grab().toImage();
            return frame.pixelColor(frame.width() / 2, frame.height() * 9 / 10);
        };
        const QColor theme(48, 60, 82), blue(55, 78, 240), red(238, 75, 57);
        host.show();
        QCOMPARE(sample(theme), theme);
        host.setProperty("PluginRuntimeWallpaperVisible", true);
        QCOMPARE(sample(blue), blue);
        QCOMPARE(sample(red), red);
        host.setProperty("PluginRuntimeReducedTransparency", true);
        QCOMPARE(sample(theme), theme);
        host.setProperty("PluginRuntimeReducedTransparency", false);
        QCOMPARE(sample(red), red);
        host.setProperty("PluginRuntimeWallpaperVisible", false);
        QCOMPARE(sample(theme), theme);
    }
    /** @brief 核对最终合成亮度与阅读区重心，避免独立图层正确却被二次压暗或遮挡。 */
    void composition()
    {
        QWidget host, view;
        host.resize(800, 480);
        auto colors = host.palette();
        // 沿用 v83 深色参考帧的基底，单独比较 CPU 与 GL 的点阵亮度。
        const QColor base(27, 28, 31);
        colors.setColor(QPalette::Window, base);
        host.setPalette(colors);
        host.setProperty("PluginRuntimeReducedMotion", true);
        view.setProperty("PluginRuntimeStartPageReadingBottom", 360);
        StartBackdrop backdrop(&host);
        backdrop.setGeometry(host.rect());
        backdrop.watch(&view);
        backdrop.place(host.height(), false);
        host.show();
        const auto ratio = backdrop.devicePixelRatioF();
        struct Sample { double weight, x, y; };
        const auto measure = [ratio, base](QImage image) {
            Sample sum{};
            image = image.convertToFormat(QImage::Format_RGB32);
            for (int y = 0; y < image.height() - 2; ++y) {
                const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
                for (int x = 0; x < image.width(); ++x) {
                    const double intensity = std::abs(qRed(row[x]) - base.red()) + std::abs(qGreen(row[x]) - base.green())
                                           + std::abs(qBlue(row[x]) - base.blue());
                    sum.weight += intensity;
                    sum.x += intensity * x;
                    sum.y += intensity * y;
                }
            }
            sum.x /= std::max(1., sum.weight) * ratio;
            sum.y /= std::max(1., sum.weight) * ratio;
            return sum;
        };
        const auto expected = [&](StartActivity state) {
            StartMotion motion;
            motion.settle(state, false);
            QImage layer, composed(host.size() * ratio, QImage::Format_RGB32);
            StartLiquid{}.render(layer, motion, {800, 520}, ratio, true, 440);
            composed.fill(base);
            QPainter painter(&composed);
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawImage(QRectF(0, -40 * ratio, 800 * ratio, 520 * ratio), layer);
            painter.end();
            return measure(composed);
        };
        const auto sample = [&] { return measure(host.grab().toImage()); };
        const auto idle = expected(StartActivity::Idle);
        QTRY_VERIFY(sample().weight > idle.weight * .88);
        const auto normal = sample();
        QVERIFY(normal.weight < idle.weight * 1.12);
        QVERIFY(std::abs(normal.y - idle.y) < 4 && std::abs(normal.x - idle.x) < 4);
        view.setProperty("PluginRuntimeStartPageReadingArea", QRect(120, 0, 680, 360));
        QCOMPARE(sample().x, normal.x);
        view.setProperty("PluginRuntimeStartPageReadingArea", QRect(300, 0, 500, 360));
        QVERIFY(sample().x > normal.x + 70);
        const auto work = expected(StartActivity::Work);
        view.setProperty("PluginRuntimeStartPageActivity", "work");
        QTRY_VERIFY(sample().weight > work.weight * .88);
        const auto open = sample();
        QVERIFY(open.weight < work.weight * 1.12);
        QVERIFY(std::abs(open.x - work.x) < 6 && std::abs(open.y - work.y) < 6);
        view.setProperty("PluginRuntimeStartPageReadingArea", QRect{});
        QCOMPARE(sample().x, open.x);
    }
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
        // 超宽视口越出格点缓存范围，切回直接采样，再返回常规尺寸不能留下旧帧或错误的纹理绑定。
        QImage wide, again;
        QVERIFY(renderer.render(wide, motion, {1850, 280}, 1, true, 0));
        QVERIFY(coverage(wide) > 10000);
        QVERIFY(renderer.render(again, motion, viewport, 2, true, 524));
        QCOMPARE(again, work);
        motion.settle(StartActivity::Work, false, 1.);
        QVERIFY(renderer.render(again, motion, {599, 339}, 1.5, true, 0));
        verifyGrid(again);
        motion.advance(.6, StartActivity::Approval, false);
        context->doneCurrent();
        StartLiquid cpu;
        cpu.render(expected, motion, viewport, 1, true, 524);
        QVERIFY(!renderer.render(work, motion, viewport, 1, true, 524));
        QCOMPARE(work, expected);
        QVERIFY(!renderer.render(work, motion, viewport, 1, true, 524));
        QCOMPARE(work, expected);
    }
    /** @brief 在支持 EGL 的图形会话显式请求 ES，验证展开时不会因可选浮点缓存而回退。 */
    void openGLES()
    {
        QSurfaceFormat format;
        format.setRenderableType(QSurfaceFormat::OpenGLES);
        format.setVersion(3, 0);
        QOffscreenSurface surface;
        surface.setFormat(format);
        surface.create();
        QVERIFY(surface.isValid());
        StartRenderer renderer(&surface);
        StartMotion motion;
        QImage idle, work;
        const QSize viewport(920, 640);
        QVERIFY(renderer.render(idle, motion, viewport, 2, true, 524));
        QVERIFY(QOpenGLContext::currentContext()->isOpenGLES());
        motion.advance(4.8, StartActivity::Work, false);
        QVERIFY(renderer.render(work, motion, viewport, 2, true, 524));
        QCOMPARE(work.size(), QSize(1840, 1280));
        QVERIFY(coverage(idle) > 1000 && coverage(work) > 4 * coverage(idle));
        motion.settle(StartActivity::Work, false, 1.);
        QVERIFY(renderer.render(work, motion, {599, 339}, 1.5, true, 0));
        verifyGrid(work);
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
            view.setProperty("PluginRuntimeStartPageGlass",
                             QRegion(QRect((size.width() - 590) / 2, size.height() - 140, 590, 106)));
            view.setProperty("PluginRuntimeStartPageBubbles",
                             QRegion(QRect((size.width() - 520) / 2, size.height() - 270, 520, 102)));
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
    /** @brief 仅统计被测控件自己的绘制事件。 */
    bool eventFilter(QObject*, QEvent* event) override
    {
        if (event->type() == QEvent::Paint) ++paints_;
        return false;
    }
    int paints_ = 0;
};
QTEST_MAIN(BackdropTests)
#include "start_backdrop.moc"

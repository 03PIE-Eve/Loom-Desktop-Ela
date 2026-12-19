/** @file start_backdrop.cpp
 * @brief 用固定时间推进 v83 的时钟，另在原生 QWidget 上验证挂载和动态属性。
 */
#include "start_backdrop_p.hpp"
#include <QApplication>
#include <QElapsedTimer>
#include <QTest>
#include <cmath>

namespace {
using namespace plugin_runtime::ui::detail;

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

class BackdropTests : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void phases() { timing(); }
    void pixels() { raster(); }
    void views() { binding(); }
};
QTEST_MAIN(BackdropTests)
#include "start_backdrop.moc"

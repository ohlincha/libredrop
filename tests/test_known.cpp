// Drops of known angle, volume and size in the pictures that once gave wrong numbers without a word (0.3.3).
#include <QtTest>
#include <cmath>

#include "core/drop.h"
#include "core/pendant.h"
#include "core/report.h"
#include "known.h"

using namespace ld;

namespace {
DropAnalysis look(KnownDrop& d) {
    const DropAnalysis a = analyzeDrop(draw(d));
    QString checks;
    for (const Check& c : a.checks) checks += c.id + (c.level == Check::Error ? QStringLiteral("! ") : QStringLiteral(" "));
    auto m = [&](const char* n) { const AngleResult* r = a.method(QString::fromLatin1(n)); return r && r->ok ? r->mean() : kNaN; };
    qInfo("%.0f deg: %.1f +- %.1f (tangent %.1f, h-w %.1f), base %.1f of %.1f, height %.1f of %.1f, volume %.3f, bond %.3f, needle %d %.0f, points %d, %s%s", d.left,
          angleOf(a), a.angleUncertainty, m("tangent"), m("height-width"), a.baseWidthPx, d.base, a.heightPx, d.high, a.volumePx3 / d.volume, a.bond, a.needleTouches,
          a.needleWidthPx, int(a.outline.size()), qPrintable(checks), qPrintable(a.error));
    return a;
}
}  // namespace

class TestKnown : public QObject {
    Q_OBJECT
private slots:
    // Near 90 degrees drop and mirror image are one smooth outline: the surface is in its middle, not at the stage below.
    void reflectingNear90() {
        int given = 0, all = 0;
        for (double t : {78.0, 86.0, 90.0, 94.0, 102.0})
            for (double strength : {0.2, 0.6, 0.95, 1.0})
                for (int k = 0; k < 3; ++k) {
                    KnownDrop d;
                    d.left = d.right = t, d.mirror = true, d.strength = strength, d.half = 95, d.baseY = 330.4, d.seed = unsigned(++all);
                    d.tilt = k == 1 ? 1.5 : 0, d.needle = k == 2 ? 18 : 0, d.blur = k == 1 ? 2 : 1;
                    const DropAnalysis a = analyzeDrop(draw(d));
                    if (!usable(a)) continue;
                    ++given;
                    QVERIFY2(std::abs(angleOf(a) - t) < 2, qPrintable(QStringLiteral("%1 deg, mirror image %2, kind %3: %4").arg(t).arg(strength).arg(k).arg(angleOf(a))));
                }
        QVERIFY2(given >= all - 2, qPrintable(QStringLiteral("%1 of %2").arg(given).arg(all)));
    }
    // The baseline that is given wins over the mirror image.
    void baselineByHandWins() {
        KnownDrop d;
        d.mirror = true, d.baseY = 330.4;
        const GrayImage im = draw(d);
        DropOptions o;
        o.baseline = Baseline{};
        o.baseline->p0 = {320, 320.4}, o.baseline->found = true, o.baselineByHand = true;
        QCOMPARE(analyzeDrop(im, o).baseline.p0.y, 320.4);
    }
    // A round drop on a dark sample is nearly symmetrical, too: its widest row is not the surface.
    void roundDropOnDarkSample() {
        for (double t : {110.0, 130.0, 150.0}) {
            KnownDrop d;
            d.left = d.right = t;
            const DropAnalysis a = analyzeDrop(draw(d));
            QVERIFY(usable(a) && !a.baseline.reflection);
            QVERIFY(std::abs(angleOf(a) - t) < 1);
        }
    }

    void tiltedWithNeedle() {   // 1: the widest row is found, whichever side is lower
        for (double tilt : {-4.0, 4.0}) {
            KnownDrop d;
            d.left = d.right = 145, d.tilt = tilt, d.half = 90, d.needle = 75;
            const DropAnalysis a = look(d);
            QVERIFY(std::abs(angleOf(a) - 145) < 2);
            QVERIFY(std::abs(a.volumePx3 / d.volume - 1) < 0.03);
        }
    }
    void cutAtTheTop() {   // 2: not a needle; the user is told
        for (double cut : {5.0, 13.0, 60.0, 150.0}) {
            KnownDrop d;
            d.left = d.right = 135, d.half = 160, d.bond = 0.02;
            draw(d);
            d.baseY = d.high - cut;
            const DropAnalysis a = look(d);
            QVERIFY(!a.needleTouches);
            QVERIFY(a.hasCheck(QStringLiteral("top")));
            QVERIFY(std::abs(angleOf(a) - 135) < 1);
            QVERIFY(std::abs(a.heightPx - d.high) < 2);
        }
        KnownDrop d;   // a needle whose drop nearly reaches the frame's edge stays one
        d.left = d.right = 120, d.needle = 30, d.climb = 10;
        draw(d);
        d.baseY = d.high + 20;
        const DropAnalysis a = look(d);
        QVERIFY(a.needleTouches);
        QVERIFY(std::abs(angleOf(a) - 120) < 3);
    }
    void noNegativeBond() {   // 3
        int below = 0;
        for (unsigned s = 1; s <= 12; ++s) {
            KnownDrop d;
            d.left = d.right = s % 2 ? 15 : 140, d.bond = 0.005, d.noise = 3, d.seed = s;
            const DropAnalysis a = look(d);
            below += a.bond < 0;
            QVERIFY(std::abs(angleOf(a) - d.left) < 2);
        }
        QCOMPARE(below, 0);
    }
    void tangentOfHighAngles() {   // 4
        for (double t : {155.0, 160.0, 165.0, 170.0}) {
            KnownDrop d;
            d.left = d.right = t, d.bond = 0.05;
            const DropAnalysis a = look(d);
            const AngleResult* tg = a.method(QStringLiteral("tangent"));
            QVERIFY(tg && tg->ok);
            QVERIFY(std::abs(tg->mean() - t) < 6);
        }
    }
    void heightWithNeedle() {   // 5
        for (double t : {10.0, 15.0, 25.0, 60.0, 110.0}) {
            KnownDrop d;
            d.left = d.right = t, d.bond = 0.02, d.half = t < 20 ? 150 : 100, d.needle = 60;
            const DropAnalysis a = look(d);
            QVERIFY(std::abs(a.heightPx - d.high) < 1.5);
            const AngleResult* hw = a.method(QStringLiteral("height-width"));
            QVERIFY(hw && hw->ok && std::abs(hw->mean() - 2 * std::atan(2 * d.high / d.base) * 180 / M_PI) < 1.5);
        }
    }
    void neckNarrowerThanNeedle() {   // 6
        for (double beyond : {1.05, 1.1, 1.15}) {
            KnownPendant d;
            d.beta = -0.45, d.beyond = beyond;
            const GrayImage im = draw(d);
            PendantOptions o;
            o.pxPerMm = 60, o.densityDiff = 997;
            const PendantResult r = analyzePendant(im, o);
            qInfo("neck %.2f: tip %.1f of %.1f, needle %.1f of %.1f, volume %.3f, beta %.4f, Wo %.2f %s", beyond, r.needleTipY, d.tipY, r.needleWidthPx, d.needle,
                  r.volumePx3 / d.volume, r.bond, r.worthington, qPrintable(r.error));
            QVERIFY(r.ok);
            QVERIFY(std::abs(r.volumePx3 / d.volume - 1) < 0.03);
            QVERIFY(std::abs(r.bond / d.beta - 1) < 0.02);
        }
    }
    void needleThatNarrows() {   // 6: a wide hub, then the needle: its tip is where the drop begins, as before
        KnownPendant d;
        d.straight = 160;
        GrayImage im = draw(d);
        for (int y = 0; y < 60; ++y)
            for (int x = 0; x < im.w; ++x) if (std::abs(x - im.w / 2) < d.needle / 2 + 12) im.at(x, y) = 25;
        const PendantResult r = analyzePendant(im, {});
        qInfo("hub: tip %.1f of %.1f, beta %.4f %s", r.needleTipY, d.tipY, r.bond, qPrintable(r.error));
        QVERIFY(r.ok && r.needleTipY > d.tipY - 6);
    }
    void uncertaintyAtTheEnds() {   // 7: a surface 1.5 px off moves a high angle by several degrees
        KnownDrop d;
        d.left = d.right = 172, d.bond = 0.02;
        const DropAnalysis a = look(d);
        QVERIFY(a.angleUncertainty > 1.6);
        QVERIFY(std::abs(angleOf(a) - 172) < 2.5 * a.angleUncertainty);
    }
    void liquidOnTheNeedle() {   // 8
        for (double t : {40.0, 70.0, 100.0}) {
            KnownDrop d;
            d.left = d.right = t, d.needle = 60, d.climb = 14;
            const DropAnalysis a = look(d);
            QVERIFY(std::abs(angleOf(a) - t) < 3);
        }
    }
};

QTEST_GUILESS_MAIN(TestKnown)
#include "test_known.moc"

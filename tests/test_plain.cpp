// Plain drawn pictures, as anyone takes them: a drop of 10 to 170 degrees on a flat dark surface, three sizes, the camera
// level or tilted, the needle in the drop, above it, or away. The needle leans, is bent, hangs beside the drop's middle or
// has a droplet on its tip. Every angle is right within 2 degrees and within three times its uncertainty, or there is a
// reason why none is given. (LIBREDROP_PLAIN_LIST=1: every picture that is not right.)
#include <QtTest>
#include <atomic>
#include <cmath>
#include <thread>

#include "core/drop.h"
#include "core/image.h"
#include "core/report.h"

using namespace ld;

namespace {

struct Count {
    int right = 0, refused = 0, wrong = 0;
};

QString name(const SynthDrop& d) {
    return QStringLiteral("%1 deg, R %2, tilt %3, needle %4 (gap %5, leans %6, aside %7, bent %8, droplet %9)")
        .arg(d.thetaDeg).arg(d.apexRadiusPx).arg(d.tiltDeg).arg(d.needle).arg(d.needleGapPx).arg(d.needleTiltDeg).arg(d.needleOffsetPx)
        .arg(d.needleBendPx).arg(d.needleDropletPx);
}

Count look(const std::vector<SynthDrop>& pictures, QStringList* wrong) {
    std::vector<int> how(pictures.size());
    std::vector<QString> said(pictures.size());
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < std::clamp(std::thread::hardware_concurrency(), 1u, 4u); ++t)
        pool.emplace_back([&] {
            for (std::size_t i; (i = next++) < pictures.size();) {
                const SynthDrop& d = pictures[i];
                const DropAnalysis a = analyzeDrop(renderDrop(d));
                const AngleResult* yl = a.method(QStringLiteral("young-laplace"));
                if (!usable(a) || !yl || !yl->ok) {
                    how[i] = 1, said[i] = a.error;
                    for (const Check& c : a.checks)
                        if (c.level == Check::Error) said[i] += QStringLiteral(" [%1] %2").arg(c.id, c.message.left(60));
                    if (said[i].isEmpty()) how[i] = 2, said[i] = QStringLiteral("no reason");
                    continue;
                }
                const double off = std::abs(yl->mean() - d.thetaDeg);
                if (!(off < 2 && off < 3 * a.angleUncertainty)) how[i] = 2;
                if (d.needle && d.needleGapPx + 2 * d.needleDropletPx < 0 && !a.needleTouches) how[i] = 2;
                said[i] = QStringLiteral("%1 +- %2, rms %3, height %4%5").arg(yl->mean(), 0, 'f', 1).arg(a.angleUncertainty, 0, 'f', 1).arg(yl->rmsPx, 0, 'f', 2)
                              .arg(a.heightPx, 0, 'f', 1).arg(a.needleTouches ? QStringLiteral(", touches") : QString());
            }
        });
    for (std::thread& t : pool) t.join();
    Count n;
    for (std::size_t i = 0; i < pictures.size(); ++i) {
        ++(how[i] == 0 ? n.right : how[i] == 1 ? n.refused : n.wrong);
        if (how[i] == 2) *wrong << name(pictures[i]) + QStringLiteral(": ") + said[i];
        if (how[i] && qEnvironmentVariableIsSet("LIBREDROP_PLAIN_LIST")) qInfo().noquote() << (how[i] == 2 ? "WRONG  " : "refused") << name(pictures[i]) << said[i];
    }
    qInfo("%d pictures: right %d, refused %d, wrong %d", int(pictures.size()), n.right, n.refused, n.wrong);
    return n;
}

// A round drop with what lies below it: `grey(u, v, inside, mirrored)` is the picture, u to the right and v up from the
// middle between the contact points; inside: in the drop, mirrored: in its mirror image.
template <class F>
DropAnalysis round(double theta, double radius, F grey) {
    GrayImage im(640, 480);
    const double h = -radius * std::cos(theta * M_PI / 180);
    for (int y = 0; y < im.h; ++y)
        for (int x = 0; x < im.w; ++x) {
            double sum = 0;
            for (int k = 0; k < 16; ++k) {
                const double u = x - 320 + (k % 4 - 1.5) / 4, v = 330 - y + (k / 4 - 1.5) / 4;
                sum += grey(u, v, v >= 0 && std::hypot(u, v - h) < radius, v < 0 && std::hypot(u, -v - h) < radius);
            }
            im.at(x, y) = float(sum / 16);
        }
    return analyzeDrop(gaussianBlur(im, 0.8));
}

QString told(const DropAnalysis& a) {
    return usable(a) ? QStringLiteral("%1 +- %2").arg(angleOf(a), 0, 'f', 1).arg(a.angleUncertainty, 0, 'f', 1) : QStringLiteral("refused");
}

bool holds(const DropAnalysis& a, double theta) { return !usable(a) || std::abs(angleOf(a) - theta) < 3 * a.angleUncertainty; }

}  // namespace

class TestPlain : public QObject {
    Q_OBJECT

private slots:
    void plainDrops() {
        std::vector<SynthDrop> all;
        for (int theta : {10, 15, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120, 130, 140, 150, 160, 170})
            for (double r : {80., 130., 200.})
                for (auto [tilt, gap] : {std::pair{0., 0.}, {0., 60.}, {1., 60.}, {-1.5, 60.}}) {
                    SynthDrop d;
                    d.thetaDeg = theta, d.apexRadiusPx = theta < 25 ? 3 * r : r, d.tiltDeg = tilt, d.needle = true, d.needleGapPx = gap;
                    all.push_back(d);
                }
        QStringList wrong;
        const Count n = look(all, &wrong);
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join('\n')));
        QVERIFY(n.refused <= 10);   // (10 degrees and 80 px: lower than 4 px)
    }

    void needles() {
        std::vector<SynthDrop> all;
        for (int theta : {20, 35, 60, 90, 110, 140, 160})
            for (double r : {80., 130.})
                for (double lean : {-10., -4., 3., 8.})
                    for (double gap : {-12., 5., 25., 80.})
                        for (int kind = 0; kind < 4; ++kind) {
                            if (gap < 0 && kind == 3) continue;   // (a droplet in the drop is the drop)
                            SynthDrop d;
                            d.thetaDeg = theta, d.apexRadiusPx = theta < 25 ? 3 * r : r, d.needle = true, d.needleGapPx = gap, d.needleTiltDeg = lean;
                            d.tiltDeg = kind == 0 ? 0.5 * lean : 0, d.needleOffsetPx = kind == 1 ? 0.25 * r : 0, d.needleBendPx = kind == 2 ? 25 : 0;
                            d.needleDropletPx = kind == 3 ? 26 : 0;
                            all.push_back(d);
                        }
        QStringList wrong;
        const Count n = look(all, &wrong);
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join('\n')));
        QVERIFY(n.refused <= int(all.size()) / 20);
    }

    // Something else that is dark at the top or at the side of the picture: the angle all the same.
    void somethingElseInThePicture() {
        QStringList wrong;
        auto check = [&](const SynthDrop& d, const QString& what, int l, int t, int r, int b) {
            GrayImage im = renderDrop(d);
            for (int y = t; y < b; ++y)
                for (int x = l; x < r; ++x) im.at(x, y) = 25;
            const DropAnalysis a = analyzeDrop(im);
            QString said = what + QStringLiteral(", %1: ").arg(d.thetaDeg) + told(a);
            for (const Check& c : a.checks)
                if (c.level == Check::Error) said += QStringLiteral(" [%1] ").arg(c.id) + c.message.left(70);
            qInfo().noquote() << said << im.w << im.h << (a.needleTouches ? "touches" : "");
            if (!usable(a) || !holds(a, d.thetaDeg) || a.needleTouches != (d.needle && d.needleGapPx <= 0)) wrong << said;
        };
        for (double theta : {40., 70., 90., 120.})
            for (double lean : {0., 6.}) {
                SynthDrop d;
                d.thetaDeg = theta, d.apexRadiusPx = 110;
                const int base = int(d.baselineY);
                if (!lean) {
                    double h, half, v;
                    synthGeometry(d, &h, &half, &v);
                    check(d, QStringLiteral("holder close to the drop, down to the surface"), 0, 0, int(480 - std::max(half, theta > 90 ? 125. : 0.) - 30), base + 5);
                    check(d, QStringLiteral("the same on the right"), int(480 + std::max(half, theta > 90 ? 125. : 0.) + 30), 0, 960, base + 5);
                    check(d, QStringLiteral("holder at the side, down to the surface"), 0, 0, 60, base + 5);
                    check(d, QStringLiteral("holder at the side, above the surface"), 0, 0, 60, base - 100);
                    check(d, QStringLiteral("holder over the drop's edge"), 0, 0, 400, base - 250);
                }
                d.needle = true, d.needleTiltDeg = lean;
                for (double gap : {-12., 40.}) {
                    d.needleGapPx = gap;
                    check(d, QStringLiteral("needle (gap %1, leans %2) and a corner").arg(gap).arg(lean), 0, 0, 20, 20);
                    check(d, QStringLiteral("needle (gap %1, leans %2) and a second one").arg(gap).arg(lean), 150, 0, 190, 90);
                }
            }
        // a dark side that hides one contact point, by much or by little: no angle
        for (double theta : {40., 70., 90., 120.})
            for (double most : {0.05, 0.15, 0.3, 0.6})
                for (bool right : {false, true}) {
                    SynthDrop d;
                    d.thetaDeg = theta, d.apexRadiusPx = 100, d.centerX = right ? 760 : 200;
                    double h, half, v;
                    synthGeometry(d, &h, &half, &v);
                    const int hidden = int(200 - half + most * half);
                    GrayImage im = renderDrop(d);
                    for (int y = 0; y < 520; ++y)
                        for (int x = 0; x < hidden; ++x) im.at(right ? im.w - 1 - x : x, y) = 25;
                    const DropAnalysis a = analyzeDrop(im);
                    QString said = QStringLiteral("%1 of one side hidden, %2: ").arg(most).arg(theta) + told(a) + QStringLiteral(" ") + a.error;
                    for (const Check& c : a.checks)
                        if (c.level == Check::Error) said += QStringLiteral(" [%1] ").arg(c.id) + c.message.left(60);
                    qInfo().noquote() << said;
                    if (!holds(a, theta) || (usable(a) && most > 0.1)) wrong << said;
                }
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join('\n')));
    }

    // Something else in the outline, whatever it is: no angle, or an uncertainty that covers it.
    void aFitThatMissesItsOutline() {
        for (double theta : {40., 70., 110., 150.})
            for (double high : {10., 25., 60., 200.}) {
                SynthDrop d;
                d.thetaDeg = theta, d.apexRadiusPx = 130;
                const GrayImage im = renderDrop(d);
                const DropAnalysis clean = analyzeDrop(im);
                QVERIFY(usable(clean));
                DropOptions o;
                o.baseline = clean.baseline, o.outline = clean.outline;
                const double top = std::min_element(clean.outline.begin(), clean.outline.end(), [](Pt p, Pt q) { return p.y < q.y; })->y;
                for (double y = 0; y < high; ++y) o.outline.push_back({462, top - y}), o.outline.push_back({498, top - y});
                const DropAnalysis a = analyzeDrop(im, o);
                QVERIFY2(holds(a, theta), qPrintable(QStringLiteral("%1, needle %2: ").arg(theta).arg(high) + told(a)));
            }
    }
    void belowTheDrop() {
        QStringList wrong;
        auto check = [&](const QString& what, double theta, const DropAnalysis& a, double most = 90) {
            qInfo().noquote() << what << theta << told(a);
            if (!holds(a, theta) || (usable(a) && a.angleUncertainty > most)) wrong << what + QStringLiteral(" %1: ").arg(theta) + told(a);
        };
        // on a flat surface as dark as the drop
        for (double theta : {130., 140., 150.})
            check(QStringLiteral("flat dark surface"), theta, round(theta, 60, [](double, double v, bool in, bool) { return in || v < 0 ? 15 : 240; }), 1.7);
        // a film as dark as the drop, its rear edge above the contact points, the lamp seen through the drop to some way below that edge
        for (double theta : {120., 135., 147.})
            for (double rear : {5., 9., 13.})
                for (double window : {8., 12.})
                    check(QStringLiteral("window %1 below a rear edge at %2").arg(window).arg(rear), theta, round(theta, 100, [=](double u, double v, bool in, bool) {
                        return in ? (std::abs(u) < 25 && v > rear - window && v < rear + 60 ? 200 : 15) : v < rear ? 15 : 240;
                    }));
        // a thin film on glass, the drop's mirror image below it
        for (double theta : {60., 75., 85., 95.})
            for (double goes : {8., 10., 16., 100.})
                check(QStringLiteral("thin film, mirror image %1").arg(goes), theta, round(theta, 100, [=](double, double v, bool in, bool mirrored) {
                    return in || (v < 0 && v > -4) ? 20 : mirrored && v > -goes ? 40 : 240;
                }));
        // flat drops on clear glass
        for (double theta : {15., 18., 25., 35.})
            for (double r : {130., 250.})
                check(QStringLiteral("clear glass, R %1").arg(r), theta, round(theta, r, [](double, double, bool in, bool mirrored) { return in || mirrored ? 20 : 240; }));
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join('\n')));
    }
};

QTEST_GUILESS_MAIN(TestPlain)
#include "test_plain.moc"

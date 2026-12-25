// Pictures drawn for faults that a review of the code pointed out: each angle must come out right, or be refused.
#include <QtTest>
#include <cmath>
#include <random>

#include "core/drop.h"
#include "core/image.h"
#include "core/scene.h"

using namespace ld;

namespace {

struct Cap {
    double theta = 90, R = 80, x = 320, y = 300;   // y: of the contact points
    double film = 100, rear = 0;                   // grey of the film, its rear edge above the contact points
    double left = 1e4, right = 1e4;                // how far the film reaches beyond the drop's middle
    bool mirror = false;                           // clear glass: no film, the drop's mirror image below it
    bool needle = false;
    double blur = 1.2, tilt = 0;                   // px; of the glass with its mirror image, degrees
    double image = 20, noise = 1;                  // grey of the mirror image
    unsigned seed = 1;
};

GrayImage draw(const Cap& c) {
    const double a = c.theta * M_PI / 180, yc = c.y + c.R * std::cos(a);
    auto drop = [&](double x, double y) { return y <= c.y && std::hypot(x - c.x, y - yc) < c.R; };
    GrayImage im(640, 480);
    for (int y = 0; y < im.h; ++y)
        for (int x = 0; x < im.w; ++x) {
            double sum = 0;
            for (int k = 0; k < 16; ++k) {
                const double qx = x - 0.375 + 0.25 * (k % 4), qy = y - 0.375 + 0.25 * (k / 4);
                const double t = c.tilt * M_PI / 180, dx = qx - c.x, dy = qy - c.y;
                const double px = c.x + dx * std::cos(t) + dy * std::sin(t), py = c.y - dx * std::sin(t) + dy * std::cos(t);
                double g = 220;
                if (!c.mirror && py >= c.y - c.rear && px > c.x - c.left && px < c.x + c.right) g = c.film;
                if (c.needle && std::abs(px - c.x) < 11 && py < 40) g = 20;
                if (c.mirror && drop(px, 2 * c.y - py)) g = c.image;
                if (drop(px, py)) g = 20;
                sum += g;
            }
            im.at(x, y) = float(sum / 16);
        }
    im = gaussianBlur(im, c.blur);
    std::mt19937 rng(c.seed);
    std::normal_distribution<double> n(0, c.noise);
    for (float& v : im.px) v = float(std::clamp(v + n(rng), 0.0, 255.0));
    return im;
}

double angleOf(const DropAnalysis& a) {
    if (!a.ok) return kNaN;
    for (const Check& c : a.checks)
        if (c.level == Check::Error) return kNaN;
    for (const char* n : {"young-laplace", "tangent", "circle"})
        if (const AngleResult* m = a.method(QString::fromLatin1(n)); m && m->ok) return m->mean();
    return kNaN;
}

// right within `tol`, or refused (if that may be); said in every case
bool right(const Cap& c, const char* what, double tol, bool mayRefuse) {
    const DropAnalysis a = analyzeDrop(draw(c));
    const double v = angleOf(a);
    QString why = a.error;
    for (const Check& k : a.checks)
        if (k.level != Check::Info) why += QStringLiteral(" [%1]").arg(k.id);
    qInfo("%s: %.0f drawn, %.1f +- %.1f; %s", what, c.theta, v, a.angleUncertainty, qPrintable(why.left(110)));
    return std::isfinite(v) ? std::abs(v - c.theta) <= tol : mayRefuse;
}

}  // namespace

class TestReviewed : public QObject {
    Q_OBJECT
private slots:
    void mirrorOnClearGlass() {   // no surface is seen beside the drop: drop and mirror image are one dark shape
        int bad = 0;
        for (double t : {80., 85., 88., 90., 92., 95., 100., 120.})
            for (bool needle : {false, true}) {
                Cap c;
                c.theta = t, c.mirror = true, c.needle = needle;
                bad += !right(c, needle ? "mirror, needle" : "mirror", 4, true);
            }
        QCOMPARE(bad, 0);
    }
    void rearEdgeHigh() {   // the rear edge of the film crosses the drop above its contact points
        int bad = 0;
        for (double rear : {5., 7.5, 10.}) {
            Cap c;
            c.theta = 155, c.R = 100, c.rear = rear;
            bad += !right(c, "155, rear edge", 5, true);
        }
        for (double rear : {7., 11.3, 14.}) {
            Cap c;
            c.theta = 105, c.R = 50, c.rear = rear;
            bad += !right(c, "105, rear edge", 5, true);
        }
        QCOMPARE(bad, 0);
    }
    void filmEndsBesideFlatDrop() {
        int bad = 0;
        for (double beyond : {0., 20., 40., 1000.}) {
            Cap c;
            c.theta = 37.5, c.R = 170, c.rear = 15, c.right = 103.5 + beyond;
            bad += !right(c, "flat, film ends", 4, true);
        }
        QCOMPARE(bad, 0);
    }
    void lowDropOnDarkSurface() {   // must be seen
        int bad = 0;
        for (double t : {9., 12., 15., 20.})
            for (double half : {50., 100.}) {
                if (half * std::tan(t * M_PI / 360) < 4.5) continue;   // lower than what is told from the surface's roughness
                Cap c;
                c.theta = t, c.R = half / std::sin(t * M_PI / 180), c.film = 20;
                bad += !right(c, half < 60 ? "low, 100 px" : "low, 200 px", 3, false);
                c.needle = true;
                bad += !right(c, half < 60 ? "low, 100 px, needle" : "low, 200 px, needle", 3, false);
            }
        QCOMPARE(bad, 0);
    }
};

QTEST_GUILESS_MAIN(TestReviewed)
#include "test_reviewed.moc"

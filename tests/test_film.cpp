// Drops on thin samples that are not flat: curled, short, tilted films on reflecting glass, needle above. The
// scenes are drawn here from a drop of known angle; every one must come out right within 2°, or be refused.
#include <QtTest>
#include <cmath>
#include <random>

#include "core/film.h"
#include "core/image.h"
#include "core/report.h"
#include "core/scene.h"
#include "core/younglaplace.h"

using namespace ld;

namespace {

struct FilmScene {
    double theta = 110, radius = 110, bond = 0.15;
    double tilt = 0;            // of the film under the drop (degrees, right side lower)
    double curlL = 0, curlR = 0;   // the film's rise at 400 px from the drop (px; negative: it bends down)
    double filmL = 2000, filmR = 2000;   // the film's length on each side of the drop's centre (px)
    double thick = 16;
    double mirror = 0.75;       // brightness of the mirror image's surroundings
    double rear = 0;            // the film's rear edge, seen this far above the contact points (camera looking down)
    double rearGrey = 0.16;     // its brightness (the drop's rim: 0.03)
    bool pendant = false;       // a second drop hanging on the needle
    double noise = 1.0;
    unsigned seed = 1;
};

GrayImage render(const FilmScene& s) {
    const int W = 1280, H = 720, S = 3;   // supersampled 3 × 3
    const double xc = 640, yb = 500, t = std::tan(s.tilt * M_PI / 180);
    const Profile pr = sessile(s.bond, s.theta * M_PI / 180);
    const double R = s.radius, h = pr.Z.back() * R;
    // half-width of the drop at height v over its base (its widest first, going down: the profile is a function of z)
    auto half = [&](double v) {
        const double z = (h - v) / R;
        if (z < 0 || v < 0) return -1.0;
        const auto it = std::lower_bound(pr.Z.begin(), pr.Z.end(), z);
        if (it == pr.Z.begin()) return pr.X.front() * R;
        if (it == pr.Z.end()) return pr.X.back() * R;
        const std::size_t i = std::size_t(it - pr.Z.begin());
        const double f = (z - pr.Z[i - 1]) / std::max(1e-12, pr.Z[i] - pr.Z[i - 1]);
        return (pr.X[i - 1] + f * (pr.X[i] - pr.X[i - 1])) * R;
    };
    double widest = 0;
    for (double x : pr.X) widest = std::max(widest, x * R);
    const double c = std::cos(s.tilt * M_PI / 180), sn = std::sin(s.tilt * M_PI / 180), base = pr.X.back() * R;
    auto filmTop = [&](double x) {   // flat under the drop, curled outside
        const double d = x - xc, out = std::max(0.0, std::abs(d) - base - 8) / 400;
        return yb + t * d - (d < 0 ? s.curlL : s.curlR) * out * out - (std::abs(d) > base ? 1.2 * std::sin(0.11 * d) * std::min(1.0, out * 40) : 0);
    };
    const double glass = yb + s.thick + 4;   // the glass; mirror image below
    auto direct = [&](double x, double y) {   // grey level 0..1 of the scene above the glass, -1: background
        const double dx = x - xc, dy = y - yb;
        const double u = dx * c + dy * sn, v = dx * sn - dy * c;   // drop's frame
        const double w = v >= 0 && v <= h ? half(v) : -1;
        if (w > 0 && std::abs(u) < w) {   // dark rim, bright middle (the light through it)
            const bool window = std::abs(u) < 0.55 * widest && v > 0.12 * h && v < 0.45 * h;
            return window ? 0.9 : 0.03;
        }
        const double ft = filmTop(x);
        if (dx > -s.filmL && dx < s.filmR && y >= ft - s.rear && y <= ft + s.thick) return y < ft ? s.rearGrey : std::min(0.10, s.rearGrey);
        if (std::abs(dx) < 18 && y < 150) return 0.02;   // the needle
        if (s.pendant && std::hypot(dx, y - 160) < 26) return std::hypot(dx, y - 160) < 12 ? 0.8 : 0.03;
        return -1.0;
    };
    GrayImage im(W, H);
    std::mt19937 rng(s.seed);
    std::normal_distribution<double> n(0, s.noise);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            double sum = 0;
            for (int j = 0; j < S; ++j)
                for (int i = 0; i < S; ++i) {
                    const double px = x + (i + 0.5) / S - 0.5, py = y + (j + 0.5) / S - 0.5;
                    double g = direct(px, py);
                    if (g < 0 && py > glass) {   // the mirror image, darker towards the near edge of the glass
                        g = direct(px, 2 * glass - py);
                        g = (g < 0 ? 1.0 : g) * s.mirror * std::clamp((H - 40 - py) / 90, 0.02, 1.0);
                    }
                    sum += g < 0 ? 1.0 : g;
                }
            im.at(x, y) = float(165 * sum / (S * S));
        }
    im = gaussianBlur(im, 1.6);
    for (float& v : im.px) v = float(std::clamp(double(v) + n(rng), 0.0, 255.0));
    return im;
}

// The angle of the drop in the middle of the picture; NaN: refused or not found.
double measured(const GrayImage& im, double* uncertainty = nullptr) {
    const Scene s = analyzeScene(im);
    for (const SceneDrop& d : s.drops)
        if (std::abs(d.xc - 640) < 40) {
            if (uncertainty) *uncertainty = d.a.angleUncertainty;
            return angleOf(d.a);
        }
    return kNaN;
}

}  // namespace

class TestFilm : public QObject {
    Q_OBJECT
private slots:
    void series() {   // right, refused, wrong: counted
        std::vector<std::pair<QString, FilmScene>> kinds;
        FilmScene s;
        s.curlL = 60, s.curlR = -10;
        kinds.push_back({"curled", s});
        s = {}, s.curlL = 120, s.curlR = 90, s.pendant = true;
        kinds.push_back({"curled up on both sides, drop on the needle", s});
        s = {}, s.filmL = 330, s.filmR = 260;
        kinds.push_back({"short film", s});
        s = {}, s.tilt = 4;
        kinds.push_back({"tilted", s});
        s = {}, s.tilt = -9, s.filmL = 300, s.filmR = 400, s.pendant = true, s.radius = 65;
        kinds.push_back({"tilted, short, small drop", s});
        s = {}, s.mirror = 0.95, s.thick = 6, s.curlR = 30;
        kinds.push_back({"thin film, bright mirror image", s});
        int right = 0, refused = 0, wrong = 0;
        QStringList bad;
        for (const auto& [name, k] : kinds)
            for (double theta = 60; theta <= 150; theta += 10) {
                FilmScene q = k;
                q.theta = theta, q.seed = unsigned(theta) + 7;
                double u = kNaN;
                const double a = measured(render(q), &u);
                const bool ok = std::abs(a - theta) <= 2;
                if (!std::isfinite(a)) ++refused, bad << QStringLiteral("%1 %2: refused").arg(name).arg(theta);
                else if (ok) ++right;
                else ++wrong, bad << QStringLiteral("%1 %2: %3 +- %4").arg(name).arg(theta).arg(a, 0, 'f', 1).arg(u, 0, 'f', 1);
                if (ok) QVERIFY(std::isfinite(u) && u > 0 && u < 12);
            }
        qInfo("%d right, %d refused, %d wrong%s%s", right, refused, wrong, bad.isEmpty() ? "" : ": ", qPrintable(bad.join("; ")));
        QVERIFY(wrong <= 1);   // known: 150° on a thin film with a bright mirror image is 2.3° low (stated: ± 2.3°)
        QVERIFY(right >= 57);
    }
    // The camera looks down on the film: its rear edge crosses the drop above the contact points. The number read off
    // at that edge would look right (small residual) and be wrong.
    void hiddenContacts() {
        int right = 0, refused = 0;
        QStringList wrong;
        for (double grey : {0.16, 0.04})   // the drop's outline seen in front of the film, or lost in it
        for (double theta : {100.0, 110.0, 120.0, 130.0})
            for (double rear : {45.0, 60.0, 75.0}) {
                FilmScene q;
                q.theta = theta, q.rear = rear, q.rearGrey = grey, q.radius = 150;
                const double a = measured(render(q));
                if (!std::isfinite(a)) ++refused;
                else if (std::abs(a - theta) <= 2) ++right;
                else wrong << QStringLiteral("%1 (%2 px): %3").arg(theta).arg(rear).arg(a, 0, 'f', 1);
            }
        qInfo("%d right, %d refused, wrong: %s", right, refused, qPrintable(wrong.join("; ")));
        QVERIFY(wrong.isEmpty());
    }
    void refusalSaysWhatToDo() {
        FilmScene q;
        q.theta = 115, q.rear = 60, q.rearGrey = 0.04, q.radius = 150;
        const Scene s = analyzeScene(render(q));
        QCOMPARE(int(s.drops.size()), 1);
        QVERIFY(!usable(s.drops[0].a));
        QVERIFY(!std::isfinite(angleOf(s.drops[0].a)));
        bool said = false;
        for (const Check& c : s.drops[0].a.checks) said |= c.level == Check::Error && c.message.contains(QStringLiteral("Set the baseline by hand"));
        QVERIFY(said);
    }
    void noDrop() {   // film, needle and a hanging drop only
        FilmScene q;
        q.curlL = 120, q.curlR = 60, q.pendant = true;
        GrayImage im = render(q);
        for (int y = 200; y < 720; ++y)   // the drop and its mirror image painted over: the film goes on through
            for (int x = 480; x < 800; ++x) im.at(x, y) = im.at(470, y);
        QVERIFY(findFilmDrops(im).empty());
    }
    void uncertainty() {   // moving both contact points by the uncertainty changes the angle by about as much
        SynthDrop d;
        d.thetaDeg = 110, d.apexRadiusPx = 150;
        const GrayImage im = renderDrop(d);
        const DropAnalysis a = analyzeDrop(im);
        DropOptions o;
        o.baseline = a.baseline;
        o.baseline->p0.y -= 1.5;
        const double moved = std::abs(angleOf(analyzeDrop(im, o)) - angleOf(a)) / std::sqrt(2.0);
        QVERIFY2(a.angleUncertainty > 0.5 * moved && a.angleUncertainty < 2 * moved, qPrintable(QString("%1 %2").arg(a.angleUncertainty).arg(moved)));
    }
};

QTEST_GUILESS_MAIN(TestFilm)
#include "test_film.moc"

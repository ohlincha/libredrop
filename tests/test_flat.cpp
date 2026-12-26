// Flat drops (15 to 60 degrees) on films in single pictures, films without a drop, and the needle before recording.
// The scenes are drawn here from known angles: each must come out right, or be refused.
#include <QtTest>
#include <QImage>
#include <atomic>
#include <cmath>
#include <mutex>
#include <random>
#include <thread>

#include "noise.h"
#include "core/film.h"
#include "core/image.h"
#include "core/landing.h"
#include "core/report.h"
#include "core/scene.h"
#include "core/video.h"
#include "core/younglaplace.h"

using namespace ld;

namespace {

constexpr int W = 1280, H = 720;
constexpr int FILM_SEEDS = 4;   // pictures of each kind of short, wavy film (three times as many of the others)

struct Drop {
    double x = 640, theta = 30, half = 150, bond = 0.3;   // half: of the base (px)
    bool window = false;                                  // a bright middle
};

struct Picture {
    std::vector<Drop> drops;
    double tilt = 0, curlL = 0, curlR = 0;   // degrees; rise of the film 400 px from the middle (px)
    double filmL = 2000, filmR = 2000, thick = 16;
    double rough = 1, bumps = 0;             // the film's fine and long-waved unevenness (px)
    double rear = 0, rearBlur = 3;           // its rear edge seen this far above the front (px)
    double film = 0.18, texture = 0.02;      // grey of its surface
    double rim = 0;                          // light along the outline of the drop in front of the film
    double mirror = 0.75;                    // 0: no glass, the film lies on a dark stage
    double needleEnd = 230, needleTilt = 0, hanging = 0;   // px, degrees, radius of a drop on it
    double noise = 1.5;
    unsigned seed = 1;
    bool otherNoise = false;                 // the same noise, each pair of its numbers the other way round
};

struct Shape {
    std::vector<double> x, z;   // px, from the top down
    double h = 0, half = 0;
};

GrayImage render(const Picture& s, int threads = 0) {
    std::mt19937 rng(s.seed);
    Uniform uni(0, 2 * M_PI);
    double ph[12];
    for (double& p : ph) p = uni(rng);
    const double t = std::tan(s.tilt * M_PI / 180), yb = 500;
    auto base = [&](double x) {   // the film without its roughness
        const double d = x - 640, u = d / 400;
        return yb + t * d - (d < 0 ? s.curlL : s.curlR) * u * u;
    };
    auto uneven = [&](double x) {
        return s.rough * (std::sin(0.13 * x + ph[0]) + 0.7 * std::sin(0.29 * x + ph[1]) + 0.5 * std::sin(0.61 * x + ph[2])) / 1.3 +
               s.bumps * (std::sin(0.017 * x + ph[3]) + 0.6 * std::sin(0.031 * x + ph[4])) / 1.6;
    };
    std::vector<Shape> shapes;
    for (const Drop& d : s.drops) {
        const Profile pr = sessile(d.bond, d.theta * M_PI / 180);
        Shape q;
        const double R = d.half / pr.X.back();
        for (std::size_t i = 0; i < pr.X.size(); ++i) q.x.push_back(pr.X[i] * R), q.z.push_back(pr.Z[i] * R);
        q.h = q.z.back(), q.half = d.half;
        shapes.push_back(q);
    }
    struct At { int drop; double u, v, w; };
    auto inDrop = [&](double x, double y) {
        At a{-1, 0, 0, 0};
        for (std::size_t i = 0; i < s.drops.size(); ++i) {
            const Drop& d = s.drops[i];
            const double yl = base(d.x - d.half), yr = base(d.x + d.half), an = std::atan2(yr - yl, 2 * d.half);
            const double dx = x - d.x, dy = y - 0.5 * (yl + yr), u = dx * std::cos(an) + dy * std::sin(an), v = dx * std::sin(an) - dy * std::cos(an);
            const Shape& q = shapes[i];
            if (std::abs(u) > q.half + 6 || v < 0 || v > q.h + 6) continue;
            const double z = std::max(0.0, q.h - v);
            const auto it = std::lower_bound(q.z.begin(), q.z.end(), z);
            const double w = it == q.z.end() ? q.x.back() : q.x[std::size_t(it - q.z.begin())];
            if (v <= q.h && std::abs(u) < w) return At{int(i), u, v / q.h, w};
            if (v <= q.h + 2 && std::abs(u) < w + 4) a = At{int(i) + 1000, u, v / q.h, w};   // just outside
        }
        return a;
    };
    auto direct = [&](double x, double y) {
        const At a = inDrop(x, y);
        if (a.drop >= 0 && a.drop < 1000) {
            const bool light = s.drops[std::size_t(a.drop)].window && a.v > 0.15 && a.v < 0.6 && std::abs(a.u) < 0.5 * a.w;
            return light ? 0.8 : 0.03;
        }
        const double d = x - 640, f = base(x) + uneven(x), front = base(x);
        if (d > -s.filmL && d < s.filmR && y > f - s.rear && y < front + s.thick) {
            if (a.drop >= 1000 && s.rim > 0 && y > f - s.rear + 1) return s.rim;
            const double g = s.film + s.texture * (std::sin(0.21 * x + 0.13 * y + ph[5]) + std::sin(0.09 * x - 0.37 * y + ph[6]));
            const double soft = s.rear > 0 ? std::clamp((y - f + s.rear) / s.rearBlur, 0.0, 1.0) : 1.0;
            return (1 - soft) + soft * g;
        }
        const double nx = 640 + std::tan(s.needleTilt * M_PI / 180) * (y - s.needleEnd);
        if (std::abs(x - nx) < 22 && y < s.needleEnd) return 0.02;
        if (s.hanging > 0) {
            const double r = std::hypot(x - 640, y - s.needleEnd - 0.8 * s.hanging);
            if (r < s.hanging) return r < 0.4 * s.hanging ? 0.8 : 0.03;
        }
        return -1.0;
    };
    GrayImage im(W, H);
    Normal n(0, s.noise, s.otherNoise);
    auto row = [&](int y) {
        for (int x = 0; x < W; ++x) {
            double sum = 0;
            for (int k = 0; k < 4; ++k) {
                const double px = x - 0.25 + 0.5 * (k % 2), py = y - 0.25 + 0.5 * (k / 2), glass = base(px) + s.thick + 3;
                double g = direct(px, py);
                if (g < 0 && py > glass) {
                    g = s.mirror > 0 ? direct(px, 2 * glass - py) : 0.05;
                    if (s.mirror > 0) g = (g < 0 ? 1.0 : g) * s.mirror * std::clamp((H - 40 - py) / 90, 0.02, 1.0);
                }
                sum += g < 0 ? 1.0 : g;
            }
            im.at(x, y) = float(165 * sum / 4);
        }
    };
    std::vector<std::thread> pool;
    if (threads < 1) threads = int(std::max(1u, std::thread::hardware_concurrency()));
    for (int k = 0; k < threads; ++k)
        pool.emplace_back([&, k] {
            for (int y = k; y < H; y += threads) row(y);
        });
    for (std::thread& t : pool) t.join();
    im = gaussianBlur(im, 1.6);
    for (float& v : im.px) v = float(std::clamp(double(v) + n(rng), 0.0, 255.0));
    return im;
}

struct Count {
    int right = 0, refused = 0, wrong = 0;
    QStringList bad;
    void add(const QString& name, double theta, double a) {
        if (!std::isfinite(a)) ++refused, bad << QStringLiteral("%1 %2: refused").arg(name).arg(theta);
        else if (std::abs(a - theta) <= 3) ++right;
        else ++wrong, bad << QStringLiteral("%1 %2: %3").arg(name).arg(theta).arg(a, 0, 'f', 1);
    }
    void say(const char* what) const {
        qInfo("%s: %d right, %d refused, %d wrong%s%s", what, right, refused, wrong, bad.isEmpty() ? "" : ": ", qPrintable(bad.join("; ")));
    }
};

double angleAt(const Scene& s, double x) {
    for (const SceneDrop& d : s.drops)
        if (std::abs(d.xc - x) < 40) return angleOf(d.a);
    return kNaN;
}

void keep(const GrayImage& im, const QString& name) {   // LIBREDROP_TEST_PICTURES=folder: to look at
    if (const QString d = qEnvironmentVariable("LIBREDROP_TEST_PICTURES"); !d.isEmpty()) toQImage(im).save(d + '/' + name + QStringLiteral(".png"));
}

}  // namespace

class TestFlat : public QObject {
    Q_OBJECT
private slots:
    void drops() {
        std::vector<std::pair<QString, Picture>> kinds;
        Picture p;
        kinds.push_back({"flat film", p});
        p = {}, p.curlL = 60, p.curlR = -15;
        kinds.push_back({"curled", p});
        p = {}, p.rear = 12, p.rim = 0.7;
        kinds.push_back({"rear edge, bright rim", p});
        p = {}, p.rear = 12, p.film = 0.25;
        kinds.push_back({"rear edge, no rim", p});
        p = {}, p.rear = 14, p.rearBlur = 9, p.tilt = 2, p.film = 0.22, p.rim = 0.5;
        kinds.push_back({"rear edge out of focus, tilted", p});
        p = {}, p.filmL = 260, p.filmR = 330, p.hanging = 34;
        kinds.push_back({"short film, drop on the needle", p});
        p = {}, p.rough = 2.5, p.noise = 5;
        kinds.push_back({"rough film, noise", p});
        p = {}, p.mirror = 0, p.film = 0.06, p.texture = 0;
        kinds.push_back({"dark film on a dark stage", p});
        Count c;
        int n = 0, one = 0, two = 0;
        for (const auto& [name, k] : kinds)
            for (double theta = 15; theta <= 60; theta += 5)
                for (bool window : {false, true}) {
                    if (window && theta < 35) continue;
                    Picture q = k;
                    q.drops = {Drop{640, theta, theta > 45 ? 110.0 : 150.0, 0.3, window}};
                    q.seed = unsigned(theta) + 3;
                    const GrayImage im = render(q);
                    keep(im, QStringLiteral("%1 %2%3").arg(name).arg(theta).arg(window ? "w" : ""));
                    const Scene seen = analyzeScene(im);
                    c.add(name + (window ? " (bright middle)" : ""), theta, angleAt(seen, 640));
                    if (seen.drops.size() == 1 && usable(seen.drops[0].a)) {   // what the stated uncertainty holds
                        const double e = std::abs(angleOf(seen.drops[0].a) - theta), u = seen.drops[0].a.angleUncertainty;
                        ++n, one += e <= u, two += e <= 2 * u;
                    }
                }
        c.say("flat drops");
        qInfo("within +-: %.0f %%, within twice: %.0f %% of %d right", 100.0 * one / n, 100.0 * two / n, n);
        QVERIFY(c.wrong == 0);
        QVERIFY(c.right >= 100);
    }
    void severalDrops() {
        Count c;
        QTemporaryDir dir;
        for (double theta : {20.0, 30.0, 40.0, 55.0}) {
            Picture q;
            q.rear = theta < 25 ? 6 : 10, q.rim = 0.6;
            q.drops = {Drop{250, 45, 110}, Drop{640, theta, 140}, Drop{1010, 25, 130}};
            const GrayImage im = render(q);
            const Scene s = analyzeScene(im);
            c.add("left", 45, angleAt(s, 250)), c.add("middle", theta, angleAt(s, 640)), c.add("right", 25, angleAt(s, 1010));
            // the one below the needle is drop 1, the others follow
            const QString f = dir.filePath(QStringLiteral("several.png"));
            QVERIFY(toQImage(im).save(f));
            VideoOptions o;
            o.minPoints = 1, o.minDuration = 0;
            const VideoResult r = analyzeImages({f}, o);
            QVERIFY(r.ok);
            QCOMPARE(int(r.tracks.size()), 3);
            QVERIFY(std::abs(r.tracks[0].points[0].drop.xc - 640) < 40);
            QVERIFY(std::abs(angleOf(analyzeDrop(im)) - theta) < 3);
        }
        c.say("several drops");
        QCOMPARE(c.wrong, 0);
        QCOMPARE(c.refused, 0);
    }
    void noDrop() {
        std::vector<std::pair<QString, Picture>> kinds;
        Picture p;
        kinds.push_back({"flat", p});
        p = {}, p.rough = 3;
        kinds.push_back({"rough", p});
        p = {}, p.bumps = 9;
        kinds.push_back({"bumpy", p});
        p = {}, p.bumps = 16, p.rough = 2;
        kinds.push_back({"very bumpy", p});
        p = {}, p.curlL = 70, p.curlR = 50, p.hanging = 34;
        kinds.push_back({"curled up", p});
        p = {}, p.curlL = -50, p.curlR = -70;
        kinds.push_back({"curled down", p});
        p = {}, p.rear = 15, p.rearBlur = 8, p.bumps = 4;
        kinds.push_back({"rear edge", p});
        p = {}, p.filmL = 300, p.filmR = 250, p.bumps = 5;
        kinds.push_back({"short", p});
        const std::size_t usual = kinds.size();
        for (double bumps : {3.0, 5.0, 9.0, 14.0})   // short, wavy films: with their mirror image they can look like a low, wide drop
            for (double length : {150.0, 200.0, 250.0, 300.0, 350.0, 400.0}) {
                p = {}, p.filmL = length, p.filmR = std::fmod(length, 100) == 0 ? length - 50 : length, p.bumps = bumps;
                kinds.push_back({QStringLiteral("bumps %1 length %2").arg(bumps).arg(length), p});
            }
        // LIBREDROP_FILM_SEEDS=30 looks at more of them
        const unsigned seeds = unsigned(qMax(FILM_SEEDS, qEnvironmentVariableIntValue("LIBREDROP_FILM_SEEDS")));
        struct Case { std::size_t kind; unsigned seed; };
        std::vector<Case> cases;
        for (std::size_t k = 0; k < kinds.size(); ++k)
            for (unsigned seed = 1; seed <= (k < usual ? std::max(3u * FILM_SEEDS, seeds) : seeds); ++seed) cases.push_back({k, seed});
        std::atomic<std::size_t> next{0};
        std::mutex lock;
        int said = 0, silent = 0, angles = 0, differ = 0;
        QStringList bad;
        auto work = [&] {
            for (std::size_t i; (i = next++) < cases.size();) {
                const auto& [name, k] = kinds[cases[i].kind];
                Picture q = k;
                q.seed = (cases[i].seed + 1) / 2, q.otherNoise = cases[i].seed % 2 == 0;   // ("short", seeds 2 and 3 with the other noise once gave an angle)
                const GrayImage im = render(q, 1);
                const Scene s = analyzeScene(im);
                const DropAnalysis one = analyzeDrop(im);
                bool angle = std::isfinite(angleOf(one)), border = false;
                for (const SceneDrop& d : s.drops) angle |= usable(d.a), border |= d.a.hasCheck("border");
                const std::lock_guard<std::mutex> hold(lock);
                keep(im, QStringLiteral("none %1 %2%3").arg(name).arg(q.seed).arg(q.otherNoise ? "b" : ""));
                const QString what = QStringLiteral("%1, %2%3: ").arg(name).arg(q.seed).arg(q.otherNoise ? "b" : "");
                if (one.noDrop != s.noDrop || border) ++differ, bad << what + "not the same answer both ways, or a drop at the border";
                if (angle) ++angles, bad << what + QStringLiteral("an angle (%1 ± %2)").arg(angleOf(one)).arg(one.angleUncertainty) + QStringLiteral(" rms %1, height %2, bond %3, needle %4, %5").arg(one.methods[0].rmsPx).arg(one.heightPx).arg(one.bond).arg(one.needleTouches).arg(one.checks.empty() ? QString() : one.checks.back().id);
                else if (s.noDrop) ++said;
                else ++silent;
            }
        };
        std::vector<std::thread> pool;
        for (unsigned t = 0; t < std::clamp(std::thread::hardware_concurrency(), 1u, 4u); ++t) pool.emplace_back(work);
        for (std::thread& t : pool) t.join();
        qInfo("films without a drop: %d said so, %d not certain, %d with an angle%s%s", said, silent, angles, bad.isEmpty() ? "" : ": ", qPrintable(bad.join("; ")));
        QCOMPARE(angles, 0);
        QCOMPARE(differ, 0);
        QVERIFY(said >= int(0.6 * double(cases.size())));   // (the shortest films with bumps: "unclear")
    }
    // a drop is there: "no drop" must not be said, whatever else is
    void neverDenied() {
        int measured = 0, refused = 0, wrong = 0;
        QStringList denied;
        for (double theta : {15.0, 20.0, 30.0, 45.0, 60.0})
            for (double rear : {0.0, 12.0, 25.0, 45.0, 90.0})
                for (double rim : {0.0, 0.6})
                    for (double film : {0.12, 0.3}) {
                        Picture q;
                        q.rear = rear, q.rim = rim, q.film = film, q.thick = 14, q.rearBlur = 5;
                        q.drops = {Drop{650, theta, 140}};
                        const GrayImage im = render(q);
                        const QString what = QStringLiteral("%1 rear %2 rim %3 film %4").arg(theta).arg(rear).arg(rim).arg(film);
                        keep(im, "drop " + what);
                        const Scene s = analyzeScene(im);
                        const double a = angleAt(s, 650);
                        if (s.noDrop) denied << what;
                        else if (!std::isfinite(a)) ++refused;
                        else if (std::abs(a - theta) <= 3.5) ++measured;
                        else ++wrong, denied << what + QStringLiteral(": %1").arg(a, 0, 'f', 1);
                    }
        qInfo("drops behind a rear edge: %d right, %d refused, %d wrong or denied: %s", measured, refused, int(denied.size()), qPrintable(denied.join("; ")));
        QVERIFY(denied.isEmpty());
    }
    // The film as dark as the drop: its rear edge would not be seen, and a note says so. Never on a plain flat surface.
    void darkFilm() {
        for (double theta : {20.0, 35.0, 50.0}) {
            Picture q;
            q.film = 0.03, q.texture = 0, q.drops = {Drop{640, theta, 130}};
            for (double tilt : {0.0, 3.0}) {
                q.tilt = tilt;
                const GrayImage im = render(q);
                const DropAnalysis a = analyzeDrop(im);
                const Scene s = analyzeScene(im);
                QVERIFY2(std::abs(angleOf(a) - theta) < 3, qPrintable(QStringLiteral("%1: %2").arg(theta).arg(angleOf(a))));
                QVERIFY(a.hasCheck("dark-film"));
                QCOMPARE(int(s.drops.size()), 1);
                QVERIFY(s.drops[0].a.hasCheck("dark-film"));
            }
            q.tilt = 0, q.thick = 600;   // a block down to the picture's lower edge
            const GrayImage im = render(q);
            QVERIFY(std::abs(angleOf(analyzeDrop(im)) - theta) < 3);
            QVERIFY(!analyzeDrop(im).hasCheck("dark-film"));
            for (const SceneDrop& d : analyzeScene(im).drops) QVERIFY(!d.a.hasCheck("dark-film"));
        }
    }
    // The drop's dark goes on a little below the corners that are seen: the uncertainty takes in both baselines.
    void uncertainBaseline() {
        for (double theta : {25.0, 35.0, 45.0}) for (double film : {0.08, 0.12}) for (double thick : {1.0, 2.0, 3.0}) {
            Picture q;
            q.film = film, q.texture = 0, q.thick = thick, q.rear = 6, q.rearBlur = 2, q.drops = {Drop{640, theta, 150}};
            const DropAnalysis a = analyzeDrop(render(q));
            qInfo("%.0f: %.1f ± %.1f%s", theta, angleOf(a), a.angleUncertainty, a.hasCheck("dark-film") ? " as dark" : "");
            if (usable(a)) QVERIFY(std::abs(angleOf(a) - theta) <= a.angleUncertainty + 0.5);
        }
    }
    void soakedInPicture() {   // the whole way of a single picture
        QTemporaryDir dir;
        const QString f = dir.filePath(QStringLiteral("none.png"));
        QVERIFY(toQImage(render(Picture{})).save(f));
        VideoOptions o;
        o.minPoints = 1, o.minDuration = 0;
        const VideoResult r = analyzeImages({f}, o);
        QVERIFY(r.ok);
        QVERIFY(r.tracks.empty());
        QCOMPARE(r.landing.text(), QStringLiteral("No drop on the surface: soaked in or spread out."));
    }
    void setup() {
        const double scale = 94;   // px/mm: the needle is 0.47 mm wide
        auto hint = [&](const Picture& p, double ul) {
            const SetupView v = lookAtSetup(render(p));
            return setupHint(v, scale, ul);
        };
        Picture p;   // 270 px = 2.9 mm between needle and film
        const SetupView v = lookAtSetup(render(p));
        QVERIFY(v.needle && v.sample && v.sheet && v.even);
        QVERIFY2(std::abs(v.width - 44) < 1.5 && std::abs(v.end - 230) < 5 && std::abs(v.surface - 500) < 5 && std::abs(v.tilt) < 0.5,
                 qPrintable(QStringLiteral("%1 %2 %3 %4").arg(v.width).arg(v.end).arg(v.surface).arg(v.tilt)));
        QCOMPARE(hint(p, 4), QStringLiteral("Drop will not reach the sample. Raise the sample by about 1 mm."));
        QCOMPARE(hint(p, 0), QString());        // not noted: the largest drop may reach
        p.needleEnd = 120;                      // 4.0 mm
        QCOMPARE(hint(p, 4), QStringLiteral("Drop will not reach the sample. Raise the sample by about 2.5 mm."));
        QVERIFY(hint(p, 0).startsWith(QStringLiteral("Drop will not reach")));
        QCOMPARE(hint(p, 20), QString());       // it falls before that
        p.needleEnd = 330;                      // 1.8 mm: a drop of 4 µL is 2 mm wide
        QCOMPARE(hint(p, 4), QString());
        p.hanging = 60;
        QCOMPARE(hint(p, 4), QString());
        p.needleTilt = 1.5;
        QCOMPARE(hint(p, 4), QString());
        p.needleTilt = -7, p.hanging = 0;
        QCOMPARE(hint(p, 4), QStringLiteral("Needle tilted by 7°. Straighten it."));
        QCOMPARE(setupHint(lookAtSetup(render(p)), 0, 4), QString());   // no scale: nothing
        p.needleTilt = 0, p.needleEnd = 120;
        QCOMPARE(setupHint(lookAtSetup(render(p)), scale, 4, -1, -1), QString());   // a liquid without values
        p.drops = {Drop{640, 60, 100}};                                             // a drop lies there already
        QCOMPARE(hint(p, 4), QString());
    }
    void steadyHint() {
        const QString a = QStringLiteral("raise the sample by about 2 mm."), b = QStringLiteral("raise the sample by about 2.5 mm."), t = QStringLiteral("tilted");
        SteadyHint h;
        for (int ms = 0; ms < 6000; ms += 500) QCOMPARE(h.update(ms / 500 % 2 ? a : QString(), ms), QString());   // comes and goes: never shown
        SteadyHint s;
        QCOMPARE(s.update(a, 0), QString());
        QCOMPARE(s.update(b, 500), QString());
        QCOMPARE(s.update(a, 1000), a);                                              // the same advice for a second
        for (int ms = 1500; ms < 3500; ms += 500) QCOMPARE(s.update(ms / 500 % 2 ? b : a, ms), a);   // its number stands still
        QCOMPARE(s.update(b, 4000), a);
        QCOMPARE(s.update(b, 4500), a);
        QCOMPARE(s.update(b, 5000), b);
        QCOMPARE(s.update(QString(), 5500), b);                                      // one picture without it
        QCOMPARE(s.update(b, 6000), b);
        QCOMPARE(s.update(t, 6500), b);
        QCOMPARE(s.update(t, 7500), t);
        QCOMPARE(s.update(QString(), 8000), t);
        QCOMPARE(s.update(QString(), 9000), QString());
    }
};

QTEST_GUILESS_MAIN(TestFlat)
#include "test_flat.moc"

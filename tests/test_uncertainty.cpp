// The stated uncertainty holds what it says: over drawn drops the true angle lies within +- in about 68 % of the
// pictures and within twice that in about 90 % (a few drops in front of a film are read wrong). The factors in drop.cpp were set on the pictures with even numbers; the
// ones with odd numbers are the test. (LIBREDROP_UNCERTAINTY_DUMP=file: every picture and what the factors are applied to.)
#include <QtTest>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <random>
#include <thread>

#include "core/drop.h"
#include "core/image.h"
#include "core/younglaplace.h"

using namespace ld;

namespace {

struct Drawn {
    double theta = 90, size = 60, bond = 0;      // degrees; the widest half width (px)
    double tilt = 0, blur = 1.2, noise = 1.5;    // degrees, px, grey
    double film = 60, rear = 0, rough = 0;       // grey, rear edge above the contact points (px), unevenness (px)
    bool mirror = false;                         // clear glass
    double image = 20;                           // the mirror image's grey (the drop's is 20)
    double inner = 0;                            // the film's light in the drop's middle, brightest near the surface (grey)
    double window = 0;                           // the lamp seen through the drop's middle, down to the surface (grey)
    double shadow = 0;                           // the film gets darker under the drop, over this many pixels
    double fade = 0;                             // the film gets darker towards the camera by this part
};

Drawn sceneOf(int i) {
    std::mt19937 rng(unsigned(i) * 7919u + 17u);
    auto u = [&](double a, double b) { return a + (b - a) * double(rng() >> 5) / 134217728.0; };
    Drawn d;
    d.theta = u(15, 160), d.size = u(28, 115), d.bond = u(0, 0.5);
    if (u(0, 1) < 0.4) d.tilt = u(-6, 6);
    d.blur = u(0.8, 1.8);
    if (u(0, 1) < 0.25) d.blur = u(1.8, 3.2);
    d.noise = u(0.5, 3);
    const double kind = u(0, 1);
    if (kind < 0.2) d.mirror = true;                                          // glass
    else if (kind < 0.5) d.film = 20, d.rough = u(0, 0.5);                    // a dark, flat sample
    else d.film = u(45, 100), d.rough = u(0, 1), d.rear = u(0, 1) < 0.5 ? 0 : u(1, 12);   // a film
    return d;
}

GrayImage draw(const Drawn& s, int seed) {
    const Profile pr = sessile(s.bond, s.theta * M_PI / 180);
    const double k = s.size / *std::max_element(pr.X.begin(), pr.X.end()), h = pr.Z.back() * k, x0 = 322.3, y0 = 330.4;
    const double ca = std::cos(s.tilt * M_PI / 180), sa = std::sin(s.tilt * M_PI / 180);
    const double p1 = seed * 1.7, p2 = seed * 0.9;
    std::vector<double> w(std::size_t(h * 4) + 2, 0);   // half width at each quarter of a pixel above the sample
    for (std::size_t i = 0, j = pr.Z.size() - 1; i < w.size(); ++i) {
        while (j > 0 && pr.Z[j] * k > h - double(i) / 4) --j;
        w[i] = pr.X[std::min(j + 1, pr.X.size() - 1)] * k;
    }
    // (a drop is a lens: its rim is dark, its middle shows the film or the lamp)
    auto grey = [&](double u, double v) {
        const double half = w[std::size_t(v * 4)], foot = 0.03 * h + 0.012 * s.size * std::sin(0.35 * u + p2);
        if (s.window > 0 && std::abs(u) < 0.58 * s.size && v > foot && v < 0.58 * h) return s.window * (v > 0.45 * h ? 0.8 : 1.0);
        if (s.inner > 0 && std::abs(u) < 0.8 * half && v > 0.06 * h) {
            const double a = u / (0.8 * half);
            return 20 + s.inner * (1 - a * a) * std::clamp((v / h - 0.06) / 0.04, 0.0, 1.0) * std::max(0.0, 1 - v / (0.9 * h));
        }
        return 20.0;
    };
    auto drop = [&](double u, double v) { return v >= 0 && v < h && std::abs(u) < w[std::size_t(v * 4)]; };
    auto film = [&](double u, double deep) {
        const double g = s.film * (1 - s.fade * std::min(1.0, deep / 50));
        return s.shadow > 0 ? std::min(g, 20 + std::max(0.0, g - 20) * std::clamp((std::abs(u) - w[0]) / s.shadow + 0.7, 0.0, 1.0)) : g;
    };
    std::mt19937 rng(unsigned(seed) * 31u + 5u);
    std::normal_distribution<double> n(0, s.noise);
    GrayImage im(640, 480);
    for (int y = 0; y < im.h; ++y)
        for (int x = 0; x < im.w; ++x) {
            double sum = 0;
            for (int q = 0; q < 16; ++q) {
                const double dx = x - 0.375 + 0.25 * (q % 4) - x0, dy = y - 0.375 + 0.25 * (q / 4) - y0;
                const double u = dx * ca + dy * sa, v = dx * sa - dy * ca;
                const bool in = drop(u, v) || (s.mirror && drop(u, -v));
                const double edge = s.rear + s.rough * (std::sin(0.13 * u + p1) + 0.6 * std::sin(0.41 * u + p2));
                sum += in ? (v < 0 ? s.image : grey(u, v)) : !s.mirror && v < edge ? film(u, edge - v) : 200;
            }
            im.at(x, y) = float(sum / 16);
        }
    im = gaussianBlur(im, s.blur);
    for (float& v : im.px) v = float(std::clamp(v + n(rng), 0.0, 255.0));
    return im;
}

struct Seen {
    double angle = kNaN, u = kNaN;
    QString terms;
};

Seen measured(const GrayImage& im) {
    const DropAnalysis a = analyzeDrop(im);
    Seen s;
    if (!a.ok || std::any_of(a.checks.begin(), a.checks.end(), [](const Check& c) { return c.level == Check::Error; })) return s;
    for (const char* n : {"young-laplace", "tangent", "circle"})
        if (const AngleResult* m = a.method(QString::fromLatin1(n)); m && m->ok && !std::isfinite(s.angle)) s.angle = m->mean();
    s.u = a.angleUncertainty;
    for (const AngleResult& m : a.methods) s.terms += QStringLiteral(" %1 %2").arg(m.ok ? m.left : NAN).arg(m.ok ? m.right : NAN);
    s.terms += QStringLiteral(" %1 %2 %3 %4 %5").arg(a.edgeWidthPx).arg(a.apexRadiusPx).arg(a.baseWidthPx).arg(a.heightPx).arg(a.baseline.rmsPx);
    return s;
}

}  // namespace

class TestUncertainty : public QObject {
    Q_OBJECT
private slots:
    void holdsWhatItSays() {
        constexpr int N = 800;
        std::vector<Seen> r(N);
        std::atomic<int> next{0};
        std::vector<std::thread> pool;
        for (unsigned t = 0; t < std::clamp(std::thread::hardware_concurrency(), 1u, 4u); ++t)
            pool.emplace_back([&] { for (int i; (i = next++) < N;) r[std::size_t(i)] = measured(draw(sceneOf(i), i)); });
        for (std::thread& t : pool) t.join();
        if (qEnvironmentVariableIsSet("LIBREDROP_UNCERTAINTY_DUMP"))
            if (FILE* f = std::fopen(qPrintable(qEnvironmentVariable("LIBREDROP_UNCERTAINTY_DUMP")), "w")) {
                for (int i = 0; i < N; ++i) {
                    const Drawn d = sceneOf(i);
                    std::fprintf(f, "%d %.2f %.1f %.1f %.1f %.0f %.1f %d %.2f %.2f%s\n", i, d.theta, d.size, d.tilt, d.blur, d.film, d.rear, int(d.mirror),
                                 r[std::size_t(i)].angle, r[std::size_t(i)].u, qPrintable(r[std::size_t(i)].terms));
                }
                std::fclose(f);
            }
        for (int half = 0; half < 2; ++half) {
            int one = 0, two = 0, n = 0;
            std::vector<double> u;
            for (int i = half; i < N; i += 2) {
                const Seen& s = r[std::size_t(i)];
                if (!std::isfinite(s.angle)) continue;
                const double e = std::abs(s.angle - sceneOf(i).theta);
                ++n, one += e <= s.u, two += e <= 2 * s.u, u.push_back(s.u);
            }
            QVERIFY(n > N / 4);
            std::nth_element(u.begin(), u.begin() + long(u.size() / 2), u.end());
            const double p1 = 100.0 * one / n, p2 = 100.0 * two / n, mid = u[u.size() / 2];
            qInfo("%s half: %d of %d measured, within +-: %.0f %%, within twice: %.0f %%, median +- %.1f", half ? "test" : "calibration", n, N / 2, p1, p2, mid);
            if (!half) continue;
            QVERIFY(p1 >= 62 && p1 <= 78);
            QVERIFY(p2 >= 88);   // (the noise differs between compilers)
            QVERIFY(mid < 2.0);
        }
    }
    // Right within three times the stated +-, or no angle. (A mirror image: or a warning.)
    void noneWrongWithoutAWord() {
        std::vector<std::pair<Drawn, int>> all;
        int k = 0;
        auto add = [&](Drawn d) { ++k, d.bond = 0.5 * std::fmod(k * 0.618, 1.0), d.noise = 0.5 + 2.5 * std::fmod(k * 0.414, 1.0), all.push_back({d, k}); };
        for (double theta : {18.0, 24.0, 35.0, 120.0, 140.0, 160.0})   // the film's rear edge above the contact points
            for (double rear : {3.0, 6.0, 12.0})
                for (double size : {45.0, 90.0})
                    for (double film : {55.0, 100.0}) {
                        Drawn d;
                        d.theta = theta, d.rear = theta < 90 ? 0.5 * rear : rear, d.size = size, d.film = film, d.rough = 0.3, d.blur = k % 2 ? 1.0 : 2.2;
                        add(d);
                    }
        for (double theta : {80.0, 92.0, 100.0})   // on glass, with a lighter mirror image, or out of focus
            for (double blur : {1.0, 2.6})
                for (double size : {60.0, 100.0})
                    for (double image : {20.0, 70.0, 100.0}) {
                        Drawn d;
                        d.mirror = true, d.theta = theta, d.size = size, d.blur = blur, d.image = image;
                        add(d);
                    }
        const int plain = int(all.size());
        for (double size : {60.0, 100.0, 138.0})   // the drop is a lens: its middle shows the lit film, or the lamp
            for (double rear : {4.0, 14.0, 22.0}) {
                for (double theta : {50.0, 60.0, 70.0, 80.0}) {
                    Drawn d;
                    d.theta = theta, d.size = size, d.rear = rear, d.film = k % 2 ? 45 : 70, d.rough = 0.3, d.blur = k % 3 ? 2.2 : 1.2, d.inner = k % 4 ? 50 : 25, d.fade = k % 5 ? 0.5 : 0;
                    add(d);
                }
                for (double theta : {95.0, 109.0, 125.0}) {
                    Drawn d;
                    d.theta = theta, d.size = size, d.rear = 0.6 * rear, d.film = k % 2 ? 45 : 80, d.rough = 0.5, d.blur = k % 3 ? 2.2 : 1.2, d.window = k % 4 ? 170 : 110, d.fade = 0.5;
                    add(d);
                }
                for (double theta : {95.0, 109.0, 125.0}) {   // it stands on the film's edge, its shadow in front of it
                    Drawn d;
                    d.theta = theta, d.size = size, d.rear = k % 2, d.film = k % 3 ? 60 : 90, d.rough = 0.5, d.blur = k % 2 ? 2.2 : 1.2, d.window = 170, d.shadow = 8 + rear;
                    add(d);
                }
            }
        int right = 0, refused = 0, lens = 0;
        QStringList wrong;
        for (const auto& [d, seed] : all) {
            if (seed == plain + 1) lens = right;
            const Seen s = measured(draw(d, seed));
            if (!std::isfinite(s.angle)) ++refused;
            else if (std::abs(s.angle - d.theta) <= 3 * s.u) ++right;
            else wrong << QStringLiteral("%1, edge %2 up, size %3, blur %4, grey %5: %6 +- %7").arg(d.theta).arg(d.rear).arg(d.size).arg(d.blur).arg(d.mirror ? d.image : d.film).arg(s.angle).arg(s.u);
        }
        lens = right - lens;
        qInfo("%d right (%d of %d with a light middle), %d refused, %d wrong: %s", right, lens, int(all.size()) - plain, refused, int(wrong.size()), qPrintable(wrong.join("; ")));
        QVERIFY(wrong.isEmpty());
        QVERIFY(right - lens >= 65);
        QVERIFY(lens >= 72);
    }
};

QTEST_GUILESS_MAIN(TestUncertainty)
#include "test_uncertainty.moc"

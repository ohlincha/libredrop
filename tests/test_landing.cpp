// Landing and soaking in, on drawn recordings with known times: flat and curled films, noise; no drop, a drop that
// hangs until the end, a moved sample, a drop that touches the film and stays on the needle.
#include <QtTest>
#include <QTemporaryDir>
#include <cmath>
#include <random>

#include "core/landing.h"
#include "core/mjpeg.h"
#include "core/report.h"
#include "core/video.h"

using namespace ld;

namespace {

constexpr int W = 960, H = 540;
constexpr double kFps = 30, kDeg = M_PI / 180;

struct Film {
    bool curled = true;
    double fall = 1.0;        // s: the drop leaves the needle (< 0: never)
    double hang = 0.2;        // s: a hanging drop is seen from here on (< 0: never)
    double soak = 0.4;        // s after contact until it is gone (<= 0: stays)
    double moveAt = -1;       // s: the sample is pushed
    double touch = -1;        // s: the needle comes down for 0.3 s, touches the film, goes up again with its drop
    double theta = 70, base = 55;   // contact angle, base radius (px)
    double swell = 0;         // the wetted film stays higher (px)
    double second = -1;       // s: another drop leaves the needle (< 0: none)
    double again = -1;        // s: the next drop hangs on the needle from here on, and stays there
    double cling = 0;         // s: the needle is low, the drop on it touches the film for this long before it leaves (no fall)
    double seconds = 3, fps = kFps;
    bool even = false;        // the volume shrinks evenly (else the area on the film)
    static constexpr double contact = 0.1;   // s after leaving the needle
};

GrayImage draw(Film s, double t, int seed) {
    const bool wet = s.second >= 0 && t >= s.second - 0.5;   // the second drop is on its way, the first one is gone
    if (wet) s.fall = s.second, s.hang = s.second - 0.5;
    GrayImage im(W, H);
    static const std::vector<float> grain = [] {
        std::mt19937 rng{1};
        std::normal_distribution<float> n(0, 1.2f);
        std::vector<float> g(W * H + 7919);
        for (float& v : g) v = n(rng);
        return g;
    }();
    std::size_t gi = std::size_t(seed) * 1237 % 7919;
    const double xc = 500, yb = 400, shift = s.moveAt >= 0 && t >= s.moveAt ? 60 : 0;
    auto film = [&](double x) {
        x -= shift;
        if (s.curled && (x < 120 || x > 840)) return 1e9;
        double y = yb;
        if (s.curled) y += -40 * std::exp(-std::pow((x - 270) / 45, 2)) - 28 * std::pow(std::max(0.0, (x - 620) / 220), 2) + 5 * std::sin(x / 60) - 5 * std::sin(xc / 60);
        return y;
    };
    std::vector<double> edge;
    for (int x = 0; x < W; ++x) edge.push_back(film(x));
    double size = 1;
    const double tc = s.fall + (s.cling > 0 ? 0 : Film::contact), since = t - tc;
    const bool lands = s.fall >= 0;
    const bool on = lands && since >= 0;
    if (on && s.soak > 0) size = since >= s.soak ? 0 : s.even ? std::cbrt(1 - since / s.soak) : std::sqrt(1 - since / s.soak);
    const double b = s.base * size, R = b / std::sin(s.theta * kDeg), cy = yb + R * std::cos(s.theta * kDeg);
    double tip = 150;
    if (s.touch >= 0 && t >= s.touch && t < s.touch + 0.3) tip = yb - 50;
    if (s.cling > 0) tip = lands && t >= s.fall - s.cling ? yb - 50 : yb - 70;
    const bool hanging = s.hang >= 0 && t >= s.hang && (!lands || t < s.fall), next = s.again >= 0 && t >= s.again;
    const double fallY = lands && t >= s.fall && t < tc ? tip + 30 + (yb - 40 - tip - 30) * std::pow((t - s.fall) / Film::contact, 2) : -1;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            double d = -1e9;   // > 0: inside something dark (px)
            d = std::max(d, std::min(6 - std::abs(x - xc - 0.05 * (y - tip)), tip - y));
            if (hanging) d = std::max(d, 28 - std::hypot(x - xc, y - tip - 24));
            if (next) d = std::max(d, (46 - std::hypot(x - xc, y - tip - 40)) / 5);   // large and out of focus: a wide rim
            if (fallY > 0) d = std::max(d, 28 - std::hypot(x - xc, y - fallY));
            double f = edge[std::size_t(x)];
            if ((on || wet) && s.swell > 0 && std::abs(x - xc) < s.base) f -= s.swell;
            if (f < 1e8) d = std::max(d, std::min(y - f, (s.curled ? f + 14 : 1e9) - y));
            if (on && b > 1) d = std::max(d, std::min(R - std::hypot(x - xc, y - cy), yb + 4.0 - y));
            const double bg = y > 460 ? 5 : y > 425 ? 60 : 118;
            im.at(x, y) = std::clamp(float(5 + (bg - 5) * (1 - std::clamp(d / 3 + 0.5, 0.0, 1.0))) + grain[gi++], 0.0f, 255.0f);
        }
    return im;
}

Landing find(const Film& s) {
    std::vector<SmallFrame> f;
    for (int i = 0; i < int(s.seconds * s.fps); ++i) f.push_back(smallFrame(draw(s, i / s.fps, i + 1), i / s.fps));
    return findLanding(f);
}

}  // namespace

class TestLanding : public QObject {
    Q_OBJECT
private slots:
    void soaksIn_data() {
        QTest::addColumn<bool>("curled");
        QTest::addColumn<double>("soak");
        QTest::addColumn<double>("swell");
        for (bool c : {false, true})
            for (double s : {0.1, 0.4, 1.5})
                for (double w : {0.0, 5.0}) QTest::addRow("%s %.1f s, film %g px higher", c ? "curled" : "flat", s, w) << c << s << w;
    }
    void soaksIn() {
        QFETCH(bool, curled);
        QFETCH(double, soak);
        QFETCH(double, swell);
        Film s;
        s.curled = curled, s.soak = soak, s.swell = swell, s.seconds = 2.2 + soak;
        const Landing l = find(s);
        qInfo("%s | %.3f %.3f ± %.3f", qPrintable(l.text()), l.tLanded, l.duration(), l.sigma);
        QCOMPARE(l.kind, Landing::SoakedIn);
        QCOMPARE(l.flat, !curled);
        QVERIFY(std::abs(l.tLanded - 1.1) <= 1.5 / kFps);
        QVERIFY(std::abs(l.duration() - soak) <= 2 * l.sigma + 1 / kFps);
        QVERIFY(l.sigma < 0.05 + 0.15 * soak);
        QVERIFY(l.x0 < 480 && l.x1 > 520 && l.x1 - l.x0 < 160);
    }
    void fiveMinutes_data() {
        QTest::addColumn<bool>("curled");
        QTest::addColumn<double>("theta");
        QTest::addColumn<double>("left");   // part of the drop at the end of the recording
        for (bool c : {false, true})
            for (double a : {40.0, 70.0, 100.0})
                for (double l : {0.0, 0.25}) QTest::addRow("%s, %g degrees, %g left", c ? "curled" : "flat", a, l) << c << a << l;
    }
    void fiveMinutes() {   // one picture a second, the volume shrinks evenly
        QFETCH(bool, curled);
        QFETCH(double, theta);
        QFETCH(double, left);
        Film s;
        s.curled = curled, s.theta = theta, s.fps = 1, s.even = true, s.fall = 10, s.hang = 5;
        s.soak = left > 0 ? 300 / (1 - left) : 280, s.seconds = 310;
        const Landing l = find(s);
        qInfo("%s | %.3f %.3f ± %.3f", qPrintable(l.text()), l.tLanded, l.duration(), l.sigma);
        QCOMPARE(l.kind, left > 0 ? Landing::Stayed : Landing::SoakedIn);
        QVERIFY(std::abs(l.duration() - (left > 0 ? 299 : 280)) <= std::max(1.5, 2 * l.sigma));
        QVERIFY(l.later.empty());
    }
    void severalDrops_data() {
        QTest::addColumn<double>("soak");
        QTest::addColumn<double>("swell");
        QTest::addColumn<double>("cling");
        for (double s : {0.05, 0.4})
            for (double w : {0.0, 3.0, 6.0})
                for (double c : {0.0, 0.4}) QTest::addRow("%.2f s, film %g px higher, touching %.1f s", s, w, c) << s << w << c;
    }
    void severalDrops() {   // each by itself; the first leaves the film thicker
        QFETCH(double, soak);
        QFETCH(double, swell);
        QFETCH(double, cling);
        Film s;
        s.soak = soak, s.swell = swell, s.cling = cling, s.second = 2.5, s.seconds = 4;
        const Landing l = find(s);
        qInfo("%s", qPrintable(l.text()));
        const std::vector<const Landing*> all = l.all();
        QCOMPARE(int(all.size()), 2);
        const double fall = cling > 0 ? 0 : Film::contact;
        for (std::size_t i = 0; i < 2; ++i) {
            const double release = i ? s.second : s.fall;
            const Landing& d = *all[i];
            QCOMPARE(d.kind, Landing::SoakedIn);
            QCOMPARE(d.hung(), cling > 0);
            QVERIFY(std::abs(d.tLanded - (release + fall - cling)) <= 1.5 / kFps);
            QVERIFY(std::abs(d.tFree - release) <= 1.5 / kFps);
            QVERIFY(std::abs(d.duration() - soak) <= 2 * d.sigma + 1 / kFps);
            QCOMPARE(d.fasterThanCamera(), soak < 0.1);
        }
        const QStringList lines = l.text().split('\n');
        QCOMPARE(int(lines.size()), 2);
        QVERIFY(!lines[0].contains("already wet") && lines[1].contains("already wet"));
    }
    void nextDropAtOnce() {   // the drop that forms on the needle at once is not the one that has just been taken up
        for (bool curled : {true, false})
            for (double soak : {0.03, 0.4}) {
                Film s;
                s.curled = curled, s.soak = soak, s.again = s.fall + Film::contact + 0.03;
                const Landing l = find(s);
                qInfo("%s", qPrintable(l.text()));
                QCOMPARE(l.kind, Landing::SoakedIn);
                QVERIFY(l.later.empty() && std::abs(l.duration() - soak) <= 2 * l.sigma + 1 / kFps);
                QCOMPARE(l.fasterThanCamera(), soak < 0.1);
            }
    }
    void sentences() {
        Landing l;
        l.kind = Landing::SoakedIn, l.frame = l.sigma = 1 / kFps, l.tLanded = l.tFree = 2, l.tEnd = 2 + 2 / kFps;
        QCOMPARE(l.text(), QStringLiteral("Landed at 2.0 s. Soaked in faster than 0.1 s: the camera (30 frames/s) cannot show it better."));
        l.tFree = 2.47, l.tEnd = l.tFree + 1 / kFps;
        QCOMPARE(l.text(), QStringLiteral("Landed at 2.0 s. Touched the sample for 0.47 s before it left the needle; soaked in within 0.07 s."));
        l.tFree = 2, l.tEnd = 2.4;
        QCOMPARE(l.text(), QStringLiteral("Landed at 2.0 s. Soaked in 0.40 ± 0.03 s after it left the needle."));
        l.tFree = 1.9;
        QCOMPARE(l.text(), QStringLiteral("Landed at 2.0 s. Soaked in 0.40 ± 0.03 s after it touched the sample."));
        l.later.push_back(l);
        QVERIFY(l.text().contains(QStringLiteral("\nDrop 2: Landed at 2.0 s. The sample was already wet. Soaked in")));
    }
    void unevenTimes() {   // the file's times, not the frame number divided by a rate
        Film s;
        s.soak = 0.4;
        std::vector<SmallFrame> f;
        double t = 0;
        for (int i = 0; t < 2.6; ++i) {
            f.push_back(smallFrame(draw(s, t, i + 1), t));
            t += i % 7 == 3 ? 0.1 : 0.03;
        }
        const Landing l = findLanding(f);
        QCOMPARE(l.kind, Landing::SoakedIn);
        QVERIFY(std::abs(l.tLanded - 1.1) <= 0.11 && std::abs(l.tEnd - 1.5) <= 0.11);
    }
    // Recordings drawn for faults that a review of the code pointed out.
    void slowSoaking() {   // the last quarter takes seconds, not a moment
        for (double soak : {6.0, 20.0}) {
            Film s;
            s.soak = soak, s.seconds = soak + 4;
            const Landing l = find(s);
            qInfo("soaks in for %.0f s: %.2f s (+- %.2f)", soak, l.tEnd - l.tLanded, l.sigma);
            QCOMPARE(l.kind, Landing::SoakedIn);
            QVERIFY(std::abs(l.tEnd - 1.1 - soak) <= 0.08 * soak);
        }
    }
    void secondDropJoinsTheFirst() {   // neither has soaked in
        Film s;
        s.soak = 0;
        std::vector<SmallFrame> f;
        for (int i = 0; i < 100; ++i) {
            const double t = i / kFps;
            Film q = s;
            if (t >= 2.3) q.base *= 1.1;
            GrayImage im = draw(q, t, i + 1);
            if (t >= 2 && t < 2.3)
                for (int y = 140; y < 390; ++y)
                    for (int x = 470; x <= 530; ++x) im.at(x, y) = 5;
            f.push_back(smallFrame(im, t));
        }
        const Landing l = findLanding(f);
        qInfo("second drop: %s", qPrintable(l.text()));
        QVERIFY(l.kind == Landing::Stayed || l.kind == Landing::Moved);
        QVERIFY(std::abs(l.tLanded - 1.1) <= 1.5 / kFps);
    }
    void neckBrightens() {   // it touches the film for a second; the neck is blurred before it breaks
        Film s;
        s.fall = 2.0, s.cling = 1.0, s.soak = 0.4;
        std::vector<SmallFrame> f;
        for (int i = 0; i < 90; ++i) {
            const double t = i / kFps;
            GrayImage im = draw(s, t, i + 1);
            if (t > 1.88 && t < 1.999)
                for (int y = 352; y < 396; ++y)
                    for (int x = 440; x <= 560; ++x) im.at(x, y) = std::max(im.at(x, y), 45.0f);
            f.push_back(smallFrame(im, t));
        }
        const Landing l = findLanding(f);
        qInfo("neck: %s", qPrintable(l.text()));
        QVERIFY(std::abs(l.tLanded - 1.0) <= 0.1);
    }
    void hangsClose() {   // it swings so close above the film that the blurred gap is nearly dark now and then, then it touches
        Film s;
        s.fall = 2.0, s.cling = 1.0, s.soak = 0.4;
        std::vector<SmallFrame> f;
        for (int i = 0; i < 90; ++i) {
            const double t = i / kFps;
            GrayImage im = draw(s, t, i + 1);
            if (t > 0.99 && t < 1.6 && i % 9 > 1)
                for (int y = 352; y < 396; ++y)
                    for (int x = 440; x <= 560; ++x) im.at(x, y) = std::max(im.at(x, y), 45.0f);
            f.push_back(smallFrame(im, t));
        }
        const Landing l = findLanding(f);
        qInfo("close: %s", qPrintable(l.text()));
        QVERIFY(std::abs(l.tLanded - 1.6) <= 0.1);
    }
    void lightChanges() {   // automatic exposure: everything a quarter darker from 1.3 s on
        Film s;
        for (double soak : {0.4, 0.0}) {
            s.soak = soak;
            std::vector<SmallFrame> f;
            for (int i = 0; i < 90; ++i) {
                GrayImage im = draw(s, i / kFps, i + 1);
                if (i / kFps > 1.3)
                    for (float& v : im.px) v *= 0.72f;
                f.push_back(smallFrame(im, i / kFps));
            }
            const Landing l = findLanding(f);
            qInfo("light changes: %s", qPrintable(l.text()));
            QCOMPARE(l.kind, soak > 0 ? Landing::SoakedIn : Landing::Stayed);
            if (soak > 0) QVERIFY(std::abs(l.tEnd - 1.5) <= 0.1);
        }
    }
    void stays() {
        Film s;
        s.soak = 0;
        const Landing l = find(s);
        QCOMPARE(l.kind, Landing::Stayed);
        QVERIFY(std::abs(l.tLanded - 1.1) <= 1.5 / kFps);
    }
    void noDrop_data() {
        QTest::addColumn<bool>("curled");
        QTest::addColumn<double>("hang");
        QTest::addColumn<double>("moveAt");
        QTest::newRow("needle only") << true << -1.0 << -1.0;
        QTest::newRow("hangs until the end") << true << 0.2 << -1.0;
        QTest::newRow("hangs, flat") << false << 0.2 << -1.0;
        QTest::newRow("hangs, sample moved") << true << 0.2 << 1.5;
    }
    void noDrop() {
        QFETCH(bool, curled);
        QFETCH(double, hang);
        QFETCH(double, moveAt);
        Film s;
        s.curled = curled, s.hang = hang, s.moveAt = moveAt, s.fall = -1;
        const Landing l = find(s);
        QCOMPARE(l.kind, Landing::NoDrop);
        QCOMPARE(l.text(), QStringLiteral("No drop landed on the sample."));
    }
    void sampleMoved() {   // with the drop on it: no soaking time
        Film s;
        s.soak = 0, s.moveAt = 2.0;
        const Landing l = find(s);
        QCOMPARE(l.kind, Landing::Moved);
        QVERIFY(std::abs(l.tEnd - 2.0) <= 2 / kFps);
    }
    void backOnTheNeedle() {
        Film s;
        s.fall = -1, s.touch = 1.0;
        QCOMPARE(find(s).kind, Landing::NoDrop);
    }
    void recording_data() {
        QTest::addColumn<double>("fall");
        QTest::newRow("soaks in") << 1.0;
        QTest::newRow("no drop") << -1.0;
    }
    void recording() {   // the whole way: file, angles against time, table
        QFETCH(double, fall);
        QTemporaryDir dir;
        const QString path = dir.filePath("film.mkv");
        MjpegWriter w;
        QString err;
        QVERIFY2(w.open(path, W, H, &err), qPrintable(err));
        Film s;
        s.soak = 1.5, s.fall = fall;
        for (int i = 0; i < 90; ++i) QVERIFY(w.add(encodeJpeg(draw(s, i / kFps, i + 1), 92), i / kFps));
        QVERIFY(w.finish());
        VideoOptions o;
        o.step = 5;
        const VideoResult r = analyzeVideo(path, o);
        QVERIFY2(r.ok, qPrintable(r.error));
        const QStringList csv = tracksCsv(r, Units{0}).split('\n', Qt::SkipEmptyParts);
        for (const QString& line : csv) QCOMPARE(line.count(','), csv[0].count(','));
        SeriesSet back;
        QVERIFY2(readTracksCsv(tracksCsv(r, Units{0}), &back, &err), qPrintable(err));
        if (fall < 0) {   // bumps and curled ends of the film are not drops
            QCOMPARE(r.landing.kind, Landing::NoDrop);
            QVERIFY(r.tracks.empty() && back.drops.empty());
            QVERIFY(csv.size() == 2 && csv[1].endsWith("no-drop"));
            return;
        }
        QCOMPARE(r.landing.kind, Landing::SoakedIn);
        QCOMPARE(int(r.tracks.size()), 1);
        QVERIFY(csv.last().endsWith("soaked-in"));
        const SeriesSet set = seriesOf(r, Units{0});
        int good = 0;
        for (std::size_t i = 0; i < set.drops[0].t.size(); ++i) {
            if (!std::isfinite(set.drops[0].angle[i])) continue;
            QVERIFY(set.drops[0].t[i] >= 1.05 && set.drops[0].t[i] < 2.7);
            if (set.drops[0].t[i] < 2.0) QVERIFY2(std::abs(set.drops[0].angle[i] - s.theta) < 6, qPrintable(QString::number(set.drops[0].angle[i])));
            ++good;
        }
        QVERIFY(good >= 8);
    }
    void example() {   // Help > Open example: a drop spreads on clear glass whose dark lower edge is in view
        const VideoResult r = analyzeVideo(QStringLiteral(TEST_DATA "/../../examples/water_on_glass.mkv"), {});
        QCOMPARE(int(r.tracks.size()), 1);
        const DropTrack& d = r.tracks.front();
        QVERIFY(std::abs(d.tContact() - 2.75) < 0.1 && d.points.size() > 300);
        const double first = angleOf(d.points[3].drop.a), last = angleOf(d.points.back().drop.a);
        QVERIFY2(std::abs(first - 60) < 6 && std::abs(last - 20) < 2, qPrintable(QStringLiteral("%1 %2").arg(first).arg(last)));
    }

    void recordingOfTwo() {   // each drop has its own angles, times and lines in the table
        QTemporaryDir dir;
        const QString path = dir.filePath("two.mkv");
        MjpegWriter w;
        QString err;
        QVERIFY2(w.open(path, W, H, &err), qPrintable(err));
        Film s;
        s.soak = 0.7, s.second = 2.5;
        for (int i = 0; i < 115; ++i) QVERIFY(w.add(encodeJpeg(draw(s, i / kFps, i + 1), 92), i / kFps));
        QVERIFY(w.finish());
        const VideoResult r = analyzeVideo(path, {});
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(int(r.landing.all().size()), 2);
        QCOMPARE(int(r.tracks.size()), 2);
        const QStringList csv = tracksCsv(r, Units{0}).split('\n', Qt::SkipEmptyParts);
        const qsizetype n = csv[0].count(','), at = csv[0].split(',').indexOf(QStringLiteral("landing"));
        for (const QString& line : csv) QCOMPARE(line.count(','), n);
        for (int i = 0; i < 2; ++i) {
            const DropTrack& t = r.tracks[std::size_t(i)];
            QCOMPARE(t.id, i + 1);
            QVERIFY(t.points.front().t > (i ? 2.5 : 1.0) && t.points.back().t < (i ? 3.4 : 1.9));
        }
        QCOMPARE(csv[1].split(',')[at], QStringLiteral("1"));
        QCOMPARE(csv.last().split(',')[at], QStringLiteral("2"));
        QCOMPARE(csv.last().section(',', at + 1, at + 1).toDouble(), std::round(r.landing.later[0].tLanded * 1000) / 1000);
    }
};

QTEST_GUILESS_MAIN(TestLanding)
#include "test_landing.moc"

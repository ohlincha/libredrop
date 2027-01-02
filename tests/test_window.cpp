// The window with the instrument menu: a camera found is selected but never started, no camera measures nothing, the
// simulator records, and the choice is locked while it does.
#include "gui/instrumentmenu.h"
#include "core/recorder.h"
#include "gui/remote.h"
#include "gui/remoteclient.h"
#include <QLocalServer>
#include "gui/mainwindow.h"
#include "gui/plotwidget.h"
#include "gui/frameview.h"
#include "gui/needle.h"
#include "core/scene.h"
#include "core/video.h"
#include "known.h"
#include "exif.h"

#include <QCoreApplication>
#include <QBuffer>
#include <QCryptographicHash>
#include <QFileInfo>
#include <QImageReader>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QLabel>
#include <QSet>
#include <QPainter>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class TestWindow : public QObject {
    Q_OBJECT
    QTemporaryDir dir_;
    QTemporaryDir settings_;   // this process's settings
    static InstrumentMenu* menu(MainWindow& w) { return static_cast<InstrumentMenu*>(w.findChild<QComboBox*>("instrumentMenu")); }
    static QPushButton* top(const char* name) {
        for (QWidget* t : QApplication::topLevelWidgets())
            if (auto* b = t->findChild<QPushButton*>(QLatin1String(name)); b && b->window()->isVisible()) return b;
        return nullptr;
    }

private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        // the settings in files of this test process only (also on Windows, where they would be in the registry): copies
        // of the test running at the same time do not clear each other's
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings_.path());
        QCoreApplication::setOrganizationName("LibreDropTest");
        QCoreApplication::setApplicationName("test_window");
        QSettings().clear();
        QSettings().setValue("users/sign_in", false);
        qputenv("LIBREDROP_DATA_ROOT", dir_.path().toUtf8());
        qputenv("LIBREDROP_NO_THERMO", "1");
        qputenv("LIBREDROP_FFMPEG_CAMERA", "lavfi:testsrc2");   // a camera that is always there (listed, never opened here)
        qputenv("LIBREDROP_NO_DEVICE_CAMERAS", "1");   // a webcam on the test computer would be found first
    }
    // on a computer slower than the recording the pictures come later, but they are shown, each with its own time
    void playsOnASlowComputer() {
        qputenv("LIBREDROP_REMOTE", "ts-" + QByteArray::number(QCoreApplication::applicationPid()));
        const auto normal = qScopeGuard([] { qunsetenv("LIBREDROP_SLOW_FRAMES"); });
        MainWindow w;
        w.show();
        Remote& r = *w.remote();
        const auto good = [&](const QStringList& a) { return r.handle({{"cmd", a[0]}, {"args", QJsonArray::fromStringList(a.mid(1))}, {"cwd", dir_.path()}})["ok"].toBool(); };
        QVERIFY(good({"open", "example"}) && good({"wait", "120"}));
        good({"stop"});
        QVERIFY(good({"frame", "0"}));
        QTest::qWait(500);
        qputenv("LIBREDROP_SLOW_FRAMES", "150");
        auto* plot = w.findChild<PlotWidget*>("timePlot");
        auto* label = w.findChild<QLabel*>("frameTime");
        QVERIFY(plot && label && good({"play"}));
        QSet<double> shown;
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 3000) {
            QTest::qWait(40);
            QVERIFY2(label->text().startsWith(QString::number(plot->cursorTime(), 'f', 2) + " s"), qPrintable(label->text()));
            shown << plot->cursorTime();
        }
        good({"stop"});
        QVERIFY2(shown.size() >= 6, qPrintable(QString::number(shown.size())));
    }
    // driven from outside: every control has a command; every command answers, wrong arguments are refused
    void driven() {
        qputenv("LIBREDROP_REMOTE", "t-" + QByteArray::number(QCoreApplication::applicationPid()));   // short: macOS allows 104 bytes
        MainWindow w;
        w.show();
        Remote& r = *w.remote();
        const auto run = [&](const QString& line) {
            QStringList a = line.split(' ', Qt::SkipEmptyParts);
            const QString c = a.isEmpty() ? QString() : a.takeFirst();
            return r.handle({{"cmd", c}, {"args", QJsonArray::fromStringList(a)}, {"cwd", dir_.path()}});
        };
        const auto good = [&](const QString& line) {
            const QJsonObject o = run(line);
            if (!o["ok"].toBool()) qWarning().noquote() << line << QJsonDocument(o).toJson(QJsonDocument::Compact);
            return o["ok"].toBool();
        };
        for (const char* c : {"", "nonsense", "help nonsense", "open", "open none.mkv", "analyse", "results", "frame 1", "play", "baseline auto", "scale -1", "scale needle 9", "liquid tension x", "settings every 0", "settings angles x",
                              "export a.csv", "plot a.png", "save a.mkv", "picture a.txt", "project", "project open none", "compare analyse", "record", "camera", "theme pink", "wait 999", "stop", "conditions", "instrument none"}) {
            const QJsonObject o = run(c);
            QVERIFY2(!o["ok"].toBool() && !o["error"].toString().isEmpty(), c);
        }
        for (const char* c : {"help", "help page manual", "help about", "state", "scale 90", "liquid water", "settings every 4", "settings angles 0.1,1", "open example", "wait 120", "results", "frame 3", "frame at 0.1", "play 0.5", "stop", "tab soaking",
                              "export t.csv", "plot p.png", "picture w.png", "save c.mkv every=20", "wait 120", "project new study", "project add c.mkv", "compare c.mkv", "compare close", "instrument Simulator", "measure"}) QVERIFY2(good(c), c);
        QVERIFY(run("results")["shape"].toObject()["rows"].toArray().size() > 0);
        QVERIFY(!good("export t.csv") && good("export t.csv --replace"));
        QTRY_VERIFY2_WITH_TIMEOUT(run("record r1")["ok"].toBool() || run("state")["running"] == "recording", QJsonDocument(QJsonObject{{"r", run("record r1")}, {"s", run("state")}}).toJson().constData(), 10000);
        QVERIFY(!good("quit") && !good("measure close") && good("stop") && good("wait 60") && good("measure close"));
        const QStringList missing = r.uncovered();
        QVERIFY2(missing.isEmpty(), qPrintable(missing.join('\n')));
        QString why;
        QVERIFY2(r.listen(&why), qPrintable(why));
        MainWindow second;
        QVERIFY(!second.remote()->listen(&why) && !why.isEmpty());
#ifdef Q_OS_UNIX
        {   // the socket and its lock in a folder of this user that nobody else may enter (also on macOS)
            const QFileInfo at(dropSocketName());
            QVERIFY(at.exists() && QFileInfo::exists(at.filePath() + ".lock"));
            const QFileDevice::Permissions others = QFileDevice::ReadGroup | QFileDevice::WriteGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther | QFileDevice::WriteOther | QFileDevice::ExeOther;
            QVERIFY(!(QFileInfo(at.absolutePath()).permissions() & others));
        }
#endif
        QLocalSocket s;
        s.connectToServer(dropSocketName());
        s.write(QByteArray((1 << 20) + 10, 'x'));
        QTRY_VERIFY(s.canReadLine());
        QVERIFY(s.readLine().contains("too long"));
        QLocalSocket t;   // broken JSON is answered, and the next command is carried out
        t.connectToServer(dropSocketName());
        for (const char* c : {"{\"cmd\":\n", "[1,2]\n", "\n", "{}\n", "{\"cmd\":7,\"args\":\"x\"}\n"}) {
            t.write(c);
            QTRY_VERIFY(t.canReadLine());
            const QJsonObject o = QJsonDocument::fromJson(t.readLine()).object();
            QVERIFY2(!o["ok"].toBool() && !o["error"].toString().isEmpty(), c);
        }
        t.write("{\"cmd\":\"state\"}\n");
        QTRY_VERIFY(t.canReadLine());
        QVERIFY(QJsonDocument::fromJson(t.readLine()).object()["ok"].toBool());
    }
    // the project's tables, samples and recordings; nothing under an open dialog
    void drivenProject() {
        QSettings().remove("project");   // the last one is opened again otherwise
        MainWindow w;
        w.show();
        const auto run = [&](const QStringList& a) { return w.remote()->handle({{"cmd", a[0]}, {"args", QJsonArray::fromStringList(a.mid(1))}, {"cwd", dir_.path()}}); };
        const auto good = [&](const QStringList& a) {
            const QJsonObject o = run(a);
            if (!o["ok"].toBool()) qWarning().noquote() << a << QJsonDocument(o).toJson(QJsonDocument::Compact);
            return o["ok"].toBool();
        };
        for (const char* c : {"liquids", "calibration", "sample", "recording"}) QVERIFY(!run({c})["ok"].toBool());   // no project
        QVERIFY(good({"open", "example"}) && good({"wait", "120"}) && good({"save", "d.mkv", "every=20", "--replace"}) && good({"wait", "120"}));
        QVERIFY(good({"project", "new", "tables"}) && good({"project", "add", "d.mkv"}));
        for (const QStringList& a : {QStringList{"liquids", "set"}, {"liquids", "set", "x"}, {"liquids", "set", "x", "density=-1"}, {"liquids", "set", "x", "colour=red"}, {"liquids", "remove", "none"}, {"liquids", "what"},
                                     {"calibration", "add"}, {"calibration", "add", "width=1280"}, {"calibration", "add", "needle", "9"}, {"calibration", "add", "width=2.5", "scale=9"}, {"calibration", "set", "9", "scale=1"}, {"calibration", "remove", "0"},
                                     {"sample", "none"}, {"recording"}, {"recording", "none.mkv"}, {"recording", "d.mkv", "volume=101"}, {"recording", "d.mkv", "date=soon"}}) {
            const QJsonObject o = run(a);
            QVERIFY2(!o["ok"].toBool() && !o["error"].toString().isEmpty(), qPrintable(a.join(' ')));
        }
        const auto project = [&] { ld::Project p; QString e; ld::Project::load(dir_.filePath("tables"), &p, &e); return p; };   // from the file: it was saved
        QVERIFY(good({"liquids", "set", "salt water", "density=1020,5", "tension=73", "source=a table"}));
        QVERIFY(good({"liquids", "set", "salt water", "tension=74", "density="}));
        const ld::Project p1 = project();
        const auto l = std::find_if(p1.liquids.begin(), p1.liquids.end(), [](const ld::LiquidData& x) { return x.name == "salt water"; });
        QVERIFY(l != p1.liquids.end() && l->tension == 74 && !std::isfinite(l->density) && l->source == "a table" && l->temperature == 25);
        QVERIFY(good({"liquids", "remove", "salt water"}) && project().liquids.size() + 1 == p1.liquids.size());
        const std::size_t n = project().calibrations.size();
        QVERIFY(good({"scale", "90"}) && good({"calibration", "add", "scale"}) && good({"calibration", "add", "width=1280", "scale=94.2", "method=sphere"}));
        QVERIFY(project().calibrations.size() == n + 2 && project().calibrations[n].pxPerMm == 90 && project().calibrations[n + 1].method == "sphere");
        QVERIFY(good({"calibration", "set", QString::number(n + 2), "scale=95"}) && project().calibrations[n + 1].pxPerMm == 95);
        QVERIFY(good({"calibration", "remove", QString::number(n + 2)}) && project().calibrations.size() == n + 1);
        QVERIFY(good({"recording", "d.mkv", "sample=Glass A", "liquid=water", "volume=5", "notes=two words", "date=2026-01-31"}));
        QVERIFY(!run({"sample", "Glass A", "name="})["ok"].toBool() && !run({"sample", "Glass A", "control=yes"})["ok"].toBool());
        QVERIFY(good({"sample", "Glass A", "name=Glass B", "treatment=washed", "control=on"}));
        const ld::Project p2 = project();
        QVERIFY(p2.recordings[0].sample == "Glass B" && p2.recordings[0].volumeUl == 5 && p2.recordings[0].notes == "two words");
        QVERIFY(p2.samples.back().name == "Glass B" && p2.samples.back().control && p2.samples.back().treatment == "washed");
        // Compare: a name, a drop left out, one removed
        QVERIFY(good({"compare", "d.mkv"}) && good({"compare", "sample", "1", "Glass", "C"}) && good({"compare", "analyse"}) && good({"wait", "120"}));
        QCOMPARE(run({"compare"})["samples"].toObject()["rows"].toArray()[0].toArray()[0].toString(), QString("Glass C"));
        QVERIFY(!run({"compare", "drop", "1", "99", "off"})["ok"].toBool() && !run({"compare", "remove", "5"})["ok"].toBool());
        QVERIFY(good({"compare", "remove", "1"}) && run({"compare"})["recordings"].toObject()["rows"].toArray().isEmpty() && good({"compare", "close"}));
        {
            QDialog d(&w);
            d.setWindowTitle("Open dialog");
            d.setModal(true);
            d.show();
            QVERIFY(QApplication::activeModalWidget() == &d && run({"state"})["dialog"] == "Open dialog");
            for (const auto& c : w.remote()->commands())
                if (!QStringList{"state", "help", "picture", "stop"}.contains(c.name)) QVERIFY2(run({c.name})["error"].toString().contains("dialog is open"), qPrintable(c.name));
            QVERIFY(!run({"scale", "50"})["ok"].toBool() && !run({"liquids", "remove", "water"})["ok"].toBool() && !run({"open", "d.mkv"})["ok"].toBool());
        }
        QCOMPARE(run({"scale"})["scale_px_per_mm"].toDouble(), 90.0);
        QCOMPARE(project().liquids.size() + 1, p1.liquids.size());
    }
    void drivenUsers() {
        QTemporaryDir data;
        const QByteArray before = qgetenv("LIBREDROP_DATA_ROOT");
        qputenv("LIBREDROP_DATA_ROOT", data.path().toUtf8());
        const auto tidy = qScopeGuard([&] { qputenv("LIBREDROP_DATA_ROOT", before); QSettings().setValue("users/sign_in", false); QSettings().remove("users/auto_signout_min"); });
        MainWindow w;
        w.show();
        const auto run = [&](const QString& line) {
            QStringList a = line.split(' ', Qt::SkipEmptyParts);
            const QString c = a.takeFirst();
            return w.remote()->handle({{"cmd", c}, {"args", QJsonArray::fromStringList(a)}, {"cwd", data.path()}});
        };
        const auto ok = [&](const QString& line) { return run(line)["ok"].toBool(); };
        QVERIFY(!ok("user") && !ok("usage") && !ok("idle") && !ok("ask maybe") && !run("ask")["ask"].toBool());
        QVERIFY(ok("ask on") && run("state")["sign_in_page"].toBool());
        for (const char* c : {"open example", "scale 50", "usage", "idle never", "ask off", "user out", "user folder", "user problem x", "user Nobody Here", "user new"}) QVERIFY2(!ok(c), c);
        QVERIFY(ok("user new Test Person group=Test") && run("state")["user"] == "Test Person" && !run("state")["sign_in_page"].toBool());
        QVERIFY(ok("user problem no picture") && ok("user here") && QDir(run("user folder")["folder"].toString()).exists());
        QVERIFY(ok("user out") && run("state")["sign_in_page"].toBool() && run("user")["page"].toString().contains("no picture"));
        QVERIFY(!ok("user new test person") && !run("user new Test Persom")["choices"].toArray().isEmpty() && !ok("user Test") && ok("user new Test Persom --different"));
        QVERIFY(ok("user test person") && run("user")["signed_in"] == "Test Person");   // straight from one to the other
        const QJsonArray s = run("usage Test")["sessions"].toArray();
        QVERIFY(s.size() == 3 && s[0].toObject()["ended"] == "signed in" && run("usage none")["sessions"].toArray().isEmpty());
        QVERIFY(!run("usage session " + s[2].toObject()["log"].toString())["entries"].toArray().isEmpty() && !ok("usage session none"));
        QVERIFY(ok("usage export u.csv") && !ok("usage export u.csv") && ok("usage export u.csv --replace"));
        QVERIFY(!ok("idle 7") && ok("idle 30") && run("idle")["sign_out_after_min"].toInt() == 30 && run("idle never")["sign_out_after_min"] == "never");
        // a quit asked for before a sign-out does not close the window afterwards
        QVERIFY(ok("quit") && ok("user out"));
        QTest::qWait(500);
        QVERIFY(w.isVisible());
        QVERIFY(ok("user test person"));
        QVERIFY(ok("ask off") && run("state")["user"].toString().isEmpty() && !run("state")["sign_in_page"].toBool());
    }
    void aCameraIsSelectedNotStarted() {
        QSettings().remove("measure/camera");
        MainWindow w;
        w.show();
        QCOMPARE(menu(w)->itemText(0), QString("No camera"));
        QVERIFY(menu(w)->filesOnly());
        QVERIFY(!w.findChild<QPushButton*>("measure")->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(menu(w)->findData("ffmpeg:lavfi:testsrc2") > 0, 10000);
        QTRY_COMPARE(menu(w)->key(), QString("ffmpeg:lavfi:testsrc2"));   // found by itself
        menu(w)->choose("ffmpeg:lavfi:testsrc2");
        QVERIFY(!menu(w)->simulator());
        QCOMPARE(menu(w)->itemText(menu(w)->count() - 1), QString("Simulator"));
        QVERIFY(w.findChild<QPushButton*>("measure")->isEnabled());
        QVERIFY(!top("record"));   // no live view opened
        menu(w)->choose(InstrumentMenu::filesKey());
        w.openMeasure();
        QVERIFY(!top("record"));
        QVERIFY(!w.findChild<QPushButton*>("measure")->isEnabled());
    }
    void aCameraUsedBeforeIsSelected() {
        QSettings().setValue("measure/camera", "ffmpeg:lavfi:testsrc2");
        const auto tidy = qScopeGuard([] { QSettings().remove("measure/camera"); });
        MainWindow w;
        w.show();
        QTRY_COMPARE_WITH_TIMEOUT(menu(w)->key(), QString("ffmpeg:lavfi:testsrc2"), 10000);
        QVERIFY(!top("record"));
    }
    void theHintBeforeRecording() {   // a drawn film far below the needle, replayed as a camera; then one near enough
        QSettings().setValue("needleMm", 0.4745);
        auto shown = [&](int gap, double tilt) {
            const QString f = dir_.filePath(QStringLiteral("gap%1_%2.mkv").arg(gap).arg(tilt));
            ld::Recorder rec;
            QString err;
            if (!rec.start(f, 1280, 720, {}, &err)) return err;
            QImage im(1280, 720, QImage::Format_Grayscale8);
            im.fill(200);
            QPainter p(&im);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(20, 20, 20));
            p.drawRect(QRectF(0, 500, 1280, 14));                     // the film, light below it, the stage
            p.drawRect(QRectF(0, 620, 1280, 100));
            p.translate(640, 0);
            p.rotate(-tilt);
            p.drawRect(QRectF(-22.5, -100, 45, 600 - gap));           // 0.4745 mm: 94.8 px/mm
            p.end();
            QByteArray jpg;
            QBuffer b(&jpg);
            im.save(&b, "JPEG", 90);
            for (int i = 0; i < 90; ++i) rec.push({jpg, i / 30.0, i}, &err);
            rec.stop(&err);
            qputenv("LIBREDROP_CAMERA", ("sim:" + f).toUtf8());
            MainWindow w;
            w.show();
            w.useSimulator();
            w.openMeasure();
            for (int i = 0; i < 30; ++i) QTest::qWait(100);
            QString text;
            for (QWidget* t : QApplication::topLevelWidgets())
                if (t->windowTitle().startsWith("Measure") && t->isVisible())
                    if (auto* l = t->findChild<QLabel*>("soakHint")) text = l->text();
            qunsetenv("LIBREDROP_CAMERA");
            return text;
        };
        QCOMPARE(shown(380, 0), QString("Drop will not reach the sample. Raise the sample by about 2 mm."));
        QVERIFY2(shown(170, 0).startsWith("Live"), "near enough");
        QCOMPARE(shown(170, 5), QString("Needle tilted by 5°. Straighten it."));
    }
    // The baseline set by hand is used: single picture, playing, a series, and after the project is opened again. Where
    // the picture does not decide, the window and the export say what to do.
    void baselineByHandStays() {
        qputenv("LIBREDROP_REMOTE", "th-" + QByteArray::number(QCoreApplication::applicationPid()));
        const auto picture = [&](KnownDrop d, const QString& name) {
            const ld::GrayImage im = draw(d);
            return ld::toQImage(im).save(dir_.filePath(name));
        };
        KnownDrop d;
        d.left = d.right = 92, d.mirror = true, d.strength = 0.4, d.stage = 0, d.baseY = 330.4;
        QVERIFY(picture(d, "one.png"));
        KnownDrop doubtful;
        doubtful.left = doubtful.right = 124.5844, doubtful.bond = 0.3065, doubtful.half = 99.146, doubtful.strength = 0.3338, doubtful.tilt = 0.3471, doubtful.mirror = true;
        doubtful.line = -72.238, doubtful.shade = 0.0459, doubtful.dust = 12.002, doubtful.dustX = -122.954, doubtful.blur = 2.1439, doubtful.noise = 0.7689, doubtful.uneven = 0.0131, doubtful.baseY = 380.9389, doubtful.seed = 60093;
        QVERIFY(picture(doubtful, "two.png"));
        const auto drive = [&](MainWindow& w, const QString& line) {
            QStringList a = line.split(' ');
            const QString c = a.takeFirst();
            const QJsonObject o = w.remote()->handle({{"cmd", c}, {"args", QJsonArray::fromStringList(a)}, {"cwd", dir_.path()}});
            if (!o["ok"].toBool()) qWarning().noquote() << line << QJsonDocument(o).toJson(QJsonDocument::Compact);
            return o;
        };
        const auto good = [&](MainWindow& w, const QString& line) { return drive(w, line)["ok"].toBool(); };
        const auto height = [&](MainWindow& w) { return drive(w, "results")["shape"].toObject()["rows"].toArray(); };
        QJsonArray byHand;
        {
            MainWindow w;
            w.show();
            QVERIFY(good(w, "project new hand") && good(w, "project add one.png") && good(w, "open one.png") && good(w, "wait 60"));
            const QJsonArray found = height(w);
            QVERIFY(good(w, "baseline 5 315 635 315") && good(w, "wait 60"));
            byHand = height(w);
            QVERIFY(!byHand.isEmpty() && byHand != found && drive(w, "baseline")["by_hand"].toBool());
            QVERIFY(good(w, "open two.png") && good(w, "wait 60"));
            const auto said = [&] { return drive(w, "results")["messages"].toArray()[1].toString(); };   // (written when the picture is shown)
            QTRY_VERIFY2_WITH_TIMEOUT(said().contains("Set baseline by hand. Keep the dark edge of the stage out of the picture."), qPrintable(said()), 20000);
            QVERIFY(good(w, "export two.csv --replace"));
            QFile f(dir_.filePath("two.csv"));
            QVERIFY(f.open(QFile::ReadOnly));
            const QList<QByteArray> lines = f.readAll().trimmed().split('\n');
            QVERIFY(lines.size() == 2 && lines[0].endsWith(",message") && lines[1].contains("Set baseline by hand. Keep the dark edge"));
            QCOMPARE(lines[1].split(',')[6], QByteArray());   // (no angle)
        }
        MainWindow again;
        again.show();
        QVERIFY(good(again, "project open hand") && good(again, "open one.png") && good(again, "wait 60"));
        QVERIFY(drive(again, "baseline")["by_hand"].toBool());
        QCOMPARE(height(again), byHand);
        ld::VideoOptions series;   // several pictures
        series.scene.surface = ld::Baseline{}, series.scene.surfaceByHand = true;
        series.scene.surface->p0 = {320, 315}, series.scene.surface->found = true;
        const ld::VideoResult r = ld::analyzeImages({dir_.filePath("one.png"), dir_.filePath("one.png"), dir_.filePath("one.png")}, series);
        QVERIFY(r.ok && !r.tracks.empty() && r.tracks[0].points.size() == 3);
        for (const auto& p : r.tracks[0].points) QCOMPARE(p.drop.a.baseline.p0.y, 315.0);
        // playing: every frame on the line set by hand
        QVERIFY(good(again, "open example") && good(again, "wait 120"));
        qputenv("LIBREDROP_SLOW_FRAMES", "150");   // a picture still being measured when the line is set
        const auto normal = qScopeGuard([] { qunsetenv("LIBREDROP_SLOW_FRAMES"); });
        QVERIFY(good(again, "play"));
        QTest::qWait(60);
        QVERIFY(good(again, "baseline 10 300 500 300"));
        auto* view = again.findChild<FrameView*>();
        auto* label = again.findChild<QLabel*>("frameTime");
        QVERIFY(view && label);
        const QString old = label->text();   // the picture shown when the line was set stays until the next one is measured
        QVERIFY(good(again, "play"));
        int seen = 0;
        QElapsedTimer t;
        t.start();
        while (seen < 20 && t.elapsed() < 60000) {
            QTest::qWait(50);
            if (label->text() != old && view->scene() && ++seen) QCOMPARE(view->scene()->surface.p0.y + std::tan(view->scene()->surface.angle) * (255 - view->scene()->surface.p0.x), 300.0);
        }
        QVERIFY(seen >= 20);
        QVERIFY(good(again, "stop") && good(again, "baseline auto"));
        drive(again, "stop");
    }
    // A picture stored turned, with an EXIF orientation: shown and measured turned. The baseline set by hand is kept in
    // the picture as shown; one kept by an earlier version (in the picture as stored) is turned when it is opened.
    void aTurnedPicture() {
        qputenv("LIBREDROP_REMOTE", "tp-" + QByteArray::number(QCoreApplication::applicationPid()));
        KnownDrop d;
        d.left = 60, d.right = 80, d.tilt = 2, d.width = 480, d.height = 360, d.x0 = 230.3, d.baseY = 270.4, d.half = 80;
        const QString path = dir_.filePath("turned.jpg");
        QVERIFY(writeOriented(path, draw(d), 6));   // a quarter turn: stored 360 x 480
        QVERIFY(writeOriented(dir_.filePath("upright.jpg"), draw(d), 1));
        const QString key = "baselineFor/" + QString::fromLatin1(QCryptographicHash::hash(QFileInfo(path).absoluteFilePath().toUtf8(), QCryptographicHash::Md5).toHex());
        // as an earlier version kept it: (20, 300) and (460, 305) as shown are (300, 459) and (305, 19) as stored
        QSettings().setValue(key, "300.00 459.00 305.00 19.00");
        MainWindow w;
        w.show();
        const auto drive = [&](const QString& line) {
            QStringList a = line.split(' ');
            const QString c = a.takeFirst();
            return w.remote()->handle({{"cmd", c}, {"args", QJsonArray::fromStringList(a)}, {"cwd", dir_.path()}});
        };
        auto* view = w.findChild<FrameView*>();
        QVERIFY(view);
        const auto near = [](QPointF p, QPointF q) { return std::abs(p.x() - q.x()) < 0.01 && std::abs(p.y() - q.y()) < 0.01; };
        QVERIFY(drive("open turned.jpg")["ok"].toBool() && drive("wait 60")["ok"].toBool());
        QVERIFY(drive("baseline")["by_hand"].toBool());
        QVERIFY2(near(view->baselineA(), {20, 300}) && near(view->baselineB(), {460, 305}), qPrintable(QStringLiteral("%1 %2 %3 %4").arg(view->baselineA().x()).arg(view->baselineA().y()).arg(view->baselineB().x()).arg(view->baselineB().y())));
        QVERIFY(drive("baseline auto")["ok"].toBool() && drive("wait 60")["ok"].toBool());
        const QJsonObject found = drive("baseline");
        QVERIFY2(found["found"].toBool() && std::abs(found["tilt_deg"].toDouble() - 2) < 0.3, qPrintable(QJsonDocument(found).toJson()));
        QVERIFY(drive("baseline 20 270 460 285")["ok"].toBool() && drive("wait 60")["ok"].toBool());
        QCOMPARE(QSettings().value(key).toString(), QStringLiteral("20.00 270.00 460.00 285.00 shown"));
        QVERIFY(drive("open upright.jpg")["ok"].toBool() && drive("wait 60")["ok"].toBool());
        QVERIFY(drive("open turned.jpg")["ok"].toBool() && drive("wait 60")["ok"].toBool());
        QVERIFY(near(view->baselineA(), {20, 270}) && near(view->baselineB(), {460, 285}));
    }
    // A picture turned a quarter by its EXIF tag: the calibration is the one of the camera's frame as stored (1920
    // wide), not of the frame as shown (1280 wide); and the scale is kept for 1920 wide frames.
    void aTurnedPictureCalibration() {
        qputenv("LIBREDROP_REMOTE", "tc-" + QByteArray::number(QCoreApplication::applicationPid()));
        QSettings().remove("scaleFor/1920");
        QSettings().remove("scaleFor/1280");
        ld::GrayImage shown(1280, 1920, 200);
        for (int y = 1400; y < 1920; ++y)
            for (int x = 0; x < 1280; ++x) shown.at(x, y) = 30;
        QVERIFY(writeOriented(dir_.filePath("tall.jpg"), shown, 6));   // stored 1920 x 1280, shown 1280 x 1920
        QCOMPARE(QImageReader(dir_.filePath("tall.jpg")).size(), QSize(1920, 1280));
        MainWindow w;
        w.show();
        const auto drive = [&](const QString& line) {
            QStringList a = line.split(' ');
            const QString c = a.takeFirst();
            return w.remote()->handle({{"cmd", c}, {"args", QJsonArray::fromStringList(a)}, {"cwd", dir_.path()}});
        };
        QVERIFY(drive("scale needle 0")["ok"].toBool());
        QVERIFY(drive("open tall.jpg")["ok"].toBool());
        drive("wait 60");
        const QJsonObject sc = drive("scale");
        QVERIFY2(std::abs(sc["scale_px_per_mm"].toDouble() - 94.23) < 1e-9, qPrintable(QJsonDocument(sc).toJson()));
        QVERIFY(!QSettings().contains("scaleFor/1280"));
    }
    // A drop cut off at the top is not the needle: the scale is not taken from it.
    void aCutDropIsNoNeedle() {
        KnownDrop d;
        d.left = d.right = 80, d.bond = 0.53, d.baseY = 62.4, d.stage = 0;
        QVERIFY(!std::isfinite(needleWidthPx(draw(d), 240)));
        d.baseY = 330.4, d.needle = 24, d.climb = 6;
        QVERIFY(std::abs(needleWidthPx(draw(d), 240) - 24) < 1);
    }
    void theSimulatorRecords() {
        MainWindow w;
        w.show();
        w.useSimulator();
        w.openMeasure();
        QPushButton* record = top("record");
        QVERIFY(record);
        QTRY_VERIFY_WITH_TIMEOUT(record->isEnabled(), 10000);
        QTest::qWait(500);
        QVERIFY2(record->window()->height() <= 800 && record->window()->minimumSizeHint().height() <= 800,   // a screen of 864 with title and task bar
                 qPrintable(QString::number(record->window()->height())));
        record->click();
        QTRY_VERIFY_WITH_TIMEOUT(!menu(w)->isEnabled(), 5000);
        menu(w)->choose(InstrumentMenu::filesKey());   // refused while recording
        QVERIFY(menu(w)->simulator());
        QTRY_VERIFY_WITH_TIMEOUT(record->isEnabled(), 10000);
        QTest::qWait(1000);
        record->click();
        QTRY_VERIFY_WITH_TIMEOUT(menu(w)->isEnabled(), 20000);
        QDirIterator it(dir_.path(), {"*.mkv"}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(it.hasNext());
        menu(w)->choose(InstrumentMenu::filesKey());
        QVERIFY(!top("record"));   // the live view closed, its camera stopped
        w.close();
    }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"

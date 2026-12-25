// The window with the instrument menu: a camera found is selected but never started, files only measures nothing, the
// simulator records, and the choice is locked while it does.
#include "gui/instrumentmenu.h"
#include "core/recorder.h"
#include "gui/mainwindow.h"

#include <QCoreApplication>
#include <QBuffer>
#include <QDirIterator>
#include <QLabel>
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
    static InstrumentMenu* menu(MainWindow& w) { return static_cast<InstrumentMenu*>(w.findChild<QComboBox*>("instrumentMenu")); }
    static QPushButton* top(const char* name) {
        for (QWidget* t : QApplication::topLevelWidgets())
            if (auto* b = t->findChild<QPushButton*>(QLatin1String(name)); b && b->window()->isVisible()) return b;
        return nullptr;
    }

private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName("LibreDropTest");
        QCoreApplication::setApplicationName("test_window");
        QSettings().clear();
        QSettings().setValue("users/sign_in", false);
        qputenv("LIBREDROP_DATA_ROOT", dir_.path().toUtf8());
        qputenv("LIBREDROP_NO_THERMO", "1");
        qputenv("LIBREDROP_FFMPEG_CAMERA", "lavfi:testsrc2");   // a camera that is always there (listed, never opened here)
    }
    void aCameraIsSelectedNotStarted() {
        QSettings().remove("measure/camera");
        MainWindow w;
        w.show();
        QCOMPARE(menu(w)->itemText(0), QString("Files only"));
        QVERIFY(menu(w)->filesOnly());
        QVERIFY(!w.findChild<QPushButton*>("measure")->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(menu(w)->findData("ffmpeg:lavfi:testsrc2") > 0, 10000);   // listed: not used before, not selected
        QVERIFY(menu(w)->filesOnly());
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
        QCOMPARE(shown(380, 0), QString("The drop will not reach the sample: raise the sample by about 2 mm."));
        QVERIFY2(shown(170, 0).startsWith("Live"), "near enough");
        QCOMPARE(shown(170, 5), QString("The needle is tilted by 5°: straighten it."));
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

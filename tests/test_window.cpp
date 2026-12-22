// The window with the instrument menu: a camera found is selected but never started, files only measures nothing, the
// simulator records, and the choice is locked while it does.
#include "gui/instrumentmenu.h"
#include "gui/mainwindow.h"

#include <QCoreApplication>
#include <QDirIterator>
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
    void theSimulatorRecords() {
        MainWindow w;
        w.show();
        w.useSimulator();
        w.openMeasure();
        QPushButton* record = top("record");
        QVERIFY(record);
        QTRY_VERIFY_WITH_TIMEOUT(record->isEnabled(), 10000);
        QTest::qWait(500);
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

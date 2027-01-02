// The command-line program: numbers with a decimal comma; a number that can't be read is an error naming the option
// (exit code 2), checked before anything is done; pictures with an EXIF orientation turned; the report's notes on a
// table (rows left out, no drops).
#include <QFile>
#include <QImage>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "exif.h"
#include "known.h"

class TestCli : public QObject {
    Q_OBJECT
    QTemporaryDir dir_;
    struct Run {
        int code = -1;
        QString text;
    };
    Run cli(const QStringList& args) {
        QProcess p;
        p.setProcessChannelMode(QProcess::MergedChannels);
        p.setWorkingDirectory(dir_.path());
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("QT_LOGGING_RULES"), QStringLiteral("qt.*=false"));   // Qt's own notes (fonts on macOS) are not the program's text
        p.setProcessEnvironment(env);
        p.start(QStringLiteral(CLI_PROGRAM), args);
        if (!p.waitForFinished(120000)) return {-1, QStringLiteral("(still running after 2 min)")};
        return {p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1, QString::fromUtf8(p.readAll()).remove(QLatin1Char('\r'))};   // (Windows line ends)
    }
    bool write(const QString& name, const QByteArray& data) {
        QFile f(dir_.filePath(name));
        return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
    }

private slots:
    void initTestCase() {
        QVERIFY(dir_.isValid());
        QCOMPARE(cli({"synth", "--theta", "60.5", "--radius", "120", "-o", "point.png"}).code, 0);
    }

    void decimalComma() {
        const Run a = cli({"synth", "--theta", "60,5", "--radius", "120,0", "-o", "comma.png"});
        QVERIFY2(a.code == 0, qPrintable(a.text));
        QCOMPARE(QImage(dir_.filePath("comma.png")), QImage(dir_.filePath("point.png")));
        const Run c = cli({"analyze", "point.png", "--scale", "94,2", "--density", "997,0", "--tension", "72,8"});
        const Run d = cli({"analyze", "point.png", "--scale", "94.2", "--density", "997", "--tension", "72.8"});
        QVERIFY2(c.text.contains("contact angle"), qPrintable(c.text));
        QCOMPARE(c.code, d.code);
        QCOMPARE(c.text, d.text);
    }

    // every numeric option: unreadable, not a whole number where one is needed, or missing its value
    void unreadableNumbers_data() {
        QTest::addColumn<QStringList>("args");
        QTest::addColumn<QString>("option");
        const QStringList bad{"abc"};
        struct Cmd {
            QStringList head;
            QStringList options;
        };
        const std::vector<Cmd> cmds{
            {{"analyze", "point.png"}, {"--scale", "--density", "--tension"}},
            {{"scene", "point.png"}, {"--scale", "--density", "--tension"}},
            {{"video", "point.png"}, {"--scale", "--step", "--start", "--end", "--fps", "--at", "--evaporation", "--drops"}},
            {{"report", "table.csv"}, {"--at", "--drops", "--evaporation"}},
            {{"synth", "-o", "bad.png"}, {"--theta", "--bond", "--radius", "--tilt", "--needle", "--needle-tilt", "--needle-aside",
                                          "--needle-bend", "--needle-droplet"}},
            {{"record", "out.mkv", "--camera", "sim:none.mkv"}, {"--size", "--fps", "--exposure", "--volume", "--seconds"}},
            {{"simulate", "glass", "-o", "out.mkv"}, {"--seconds", "--fps", "--seed"}},
            {{"compact", "none.mkv", "out.mkv"}, {"--quality", "--step", "--rows"}},
            {{"pendant", "point.png"}, {"--scale", "--density", "--needle", "--bottom", "--from", "--to", "--every"}},
        };
        for (const Cmd& c : cmds)
            for (const QString& o : c.options) {
                const QString v = o == "--size" ? "640xA" : o == "--rows" ? "10,x" : o == "--drops" ? "2,x" : o == "--at" ? "1,x" : "abc";
                QTest::newRow(qPrintable(c.head[0] + " " + o)) << (c.head + QStringList{o, v}) << o;
            }
        QTest::newRow("not finite") << QStringList{"analyze", "point.png", "--scale", "inf"} << "--scale";
        QTest::newRow("value missing") << QStringList{"analyze", "point.png", "--scale"} << "--scale";
        QTest::newRow("another option as value") << QStringList{"synth", "--theta", "--bond", "0.1", "-o", "bad.png"} << "--theta";
        QTest::newRow("step not whole") << QStringList{"video", "point.png", "--step", "2,5"} << "--step";
        QTest::newRow("drop 0") << QStringList{"report", "table.csv", "--drops", "0"} << "--drops";
        QTest::newRow("exposure not whole") << QStringList{"record", "out.mkv", "--camera", "sim:none.mkv", "--exposure", "3,9"} << "--exposure";
    }
    void unreadableNumbers() {
        QFETCH(QStringList, args);
        QFETCH(QString, option);
        const Run r = cli(args);
        QVERIFY2(r.code == 2 && r.text.startsWith(option + ":"), qPrintable(QString::number(r.code) + " " + r.text));
        QVERIFY(!QFile::exists(dir_.filePath("out.mkv")) && !QFile::exists(dir_.filePath("bad.png")));
        if (QString(QTest::currentDataTag()) == "seed too big")   // the message names the whole range
            QVERIFY2(r.text.contains("from 0 to 4294967295"), qPrintable(r.text));
    }

    // numbers out of range, given twice, or lists with an empty entry: exit 2 naming the option, before any file is written
    void refusedNumbers_data() {
        QTest::addColumn<QStringList>("args");
        QTest::addColumn<QString>("option");
        QTest::newRow("huge step") << QStringList{"compact", "none.mkv", "out.mkv", "--rows", "0,100", "--step", "268435456"} << "--step";
        QTest::newRow("step 0") << QStringList{"video", "point.png", "--step", "0"} << "--step";
        QTest::newRow("quality 0") << QStringList{"compact", "none.mkv", "out.mkv", "--rows", "0,100", "--quality", "0"} << "--quality";
        QTest::newRow("fps 0") << QStringList{"simulate", "glass", "--fps", "0", "-o", "out.mkv"} << "--fps";
        QTest::newRow("fps negative") << QStringList{"video", "point.png", "--fps", "-5"} << "--fps";
        QTest::newRow("seconds negative") << QStringList{"simulate", "glass", "--seconds", "-1", "-o", "out.mkv"} << "--seconds";
        QTest::newRow("seconds 0") << QStringList{"record", "out.mkv", "--camera", "sim:none.mkv", "--seconds", "0"} << "--seconds";
        QTest::newRow("start negative") << QStringList{"video", "point.png", "--start", "-1"} << "--start";
        QTest::newRow("theta 0") << QStringList{"synth", "--theta", "0", "-o", "bad.png"} << "--theta";
        QTest::newRow("radius 0") << QStringList{"synth", "--radius", "0", "-o", "bad.png"} << "--radius";
        QTest::newRow("seed too big") << QStringList{"simulate", "glass", "--seed", "4294967296", "-o", "out.mkv"} << "--seed";
        QTest::newRow("seed negative") << QStringList{"simulate", "glass", "--seed", "-1", "-o", "out.mkv"} << "--seed";
        QTest::newRow("theta twice") << QStringList{"synth", "--theta", "90", "--theta", "rubbish", "-o", "bad.png"} << "--theta";
        QTest::newRow("scale twice") << QStringList{"analyze", "point.png", "--scale", "90", "--scale", "91"} << "--scale";
        QTest::newRow("drops twice") << QStringList{"report", "table.csv", "--drops", "1", "--drops", "2"} << "--drops";
        QTest::newRow("drops empty entries") << QStringList{"report", "table.csv", "--drops", ",,"} << "--drops";
        QTest::newRow("drops trailing comma") << QStringList{"report", "table.csv", "--drops", "1,2,"} << "--drops";
        QTest::newRow("drops empty") << QStringList{"report", "table.csv", "--drops", ""} << "--drops";
        QTest::newRow("at empty entry") << QStringList{"report", "table.csv", "--at", "0,5;;10"} << "--at";
        QTest::newRow("at double comma") << QStringList{"report", "table.csv", "--at", "1,,10"} << "--at";
        QTest::newRow("at negative") << QStringList{"report", "table.csv", "--at", "-1"} << "--at";
    }
    void refusedNumbers() {
        QFETCH(QStringList, args);
        QFETCH(QString, option);
        const Run r = cli(args);
        QVERIFY2(r.code == 2 && r.text.startsWith(option + ":"), qPrintable(QString::number(r.code) + " " + r.text));
        QVERIFY(!QFile::exists(dir_.filePath("out.mkv")) && !QFile::exists(dir_.filePath("bad.png")));
    }

    // the seed takes the whole unsigned 32-bit range; a large step reads the first frame and ends
    void seedAndStep() {
        Run r = cli({"simulate", "glass", "--seconds", "0.5", "--fps", "10", "--seed", "4294967295", "-o", "seed.mkv"});
        QVERIFY2(r.code == 0 && QFile::exists(dir_.filePath("seed.mkv")), qPrintable(r.text));
        QVERIFY(QFile(dir_.filePath("seed.json")).open(QIODevice::ReadOnly));
        QFile j(dir_.filePath("seed.json"));
        QVERIFY(j.open(QIODevice::ReadOnly) && j.readAll().contains("seed 4294967295"));
        r = cli({"simulate", "glass", "--seconds", "0.5", "--fps", "10", "--seed", "0", "-o", "seed0.mkv"});
        QVERIFY2(r.code == 0, qPrintable(r.text));
        r = cli({"compact", "seed.mkv", "compact.mkv", "--rows", "0,100", "--step", "100000"});
        QVERIFY2(r.code == 0 && QFile::exists(dir_.filePath("compact.mkv")), qPrintable(r.text));
    }

    void reportNotes() {
        const QByteArray head = "drop,time_s,needle,ok,angle_deg,base_mm,volume_uL\n";
        QVERIFY(write("short.csv", head + "1,0,0,1,60,2,3\n1,0.1\n1,0.2,0\n1,0.3,0,1,59,2,3\n"));
        Run r = cli({"report", "short.csv"});
        QVERIFY2(r.code == 0 && r.text.contains("note: 2 rows with too few cells left out") && r.text.contains("drop 1 "), qPrintable(r.text));
        r = cli({"report", "short.csv", "--drops", "7"});
        QVERIFY2(r.code == 0 && r.text.contains("no drops with the numbers 7"), qPrintable(r.text));
        QVERIFY(write("one-short.csv", head + "1,0,0,1,60,2,3\n1,0.1\n"));
        r = cli({"report", "one-short.csv"});
        QVERIFY2(r.text.contains("note: 1 row with too few cells left out"), qPrintable(r.text));
        QVERIFY(write("empty.csv", head));
        r = cli({"report", "empty.csv", "--plot", "empty.png"});
        QVERIFY2(r.code == 0 && r.text.startsWith("no drops\n") && !r.text.contains("note:"), qPrintable(r.text));
        QVERIFY(write("nodrop.csv", head + "0,0,0,0,,,\n0,0.1,0,0,,,\n"));   // a recording without a measured drop
        r = cli({"report", "nodrop.csv"});
        QVERIFY2(r.code == 0 && r.text.startsWith("no drops\n"), qPrintable(r.text));
    }

    // a drop with different angles at its two sides, stored turned or mirrored with the EXIF tag that undoes it
    void turnedPictures() {
        KnownDrop d;
        d.left = 60, d.right = 80, d.tilt = 2, d.width = 480, d.height = 360, d.x0 = 230.3, d.baseY = 270.4, d.half = 80;
        const ld::GrayImage shown = draw(d);
        const QRegularExpression yl(QStringLiteral("tangent\\s+left\\s+([-\\d.]+)\\S*\\s+right\\s+([-\\d.]+)")),
            tilt(QStringLiteral("baseline tilt ([-\\d.]+)"));
        double l0 = 0, r0 = 0, t0 = 0;
        for (int o : {1, 3, 6, 7}) {
            const QString name = QStringLiteral("turned%1.jpg").arg(o);
            QVERIFY(writeOriented(dir_.filePath(name), shown, o));
            const Run r = cli({"analyze", name});
            const auto m = yl.match(r.text), t = tilt.match(r.text);
            QVERIFY2(r.code == 0 && m.hasMatch() && t.hasMatch(), qPrintable(r.text));
            const double l = m.captured(1).toDouble(), rt = m.captured(2).toDouble(), tl = t.captured(1).toDouble();
            if (o == 1) l0 = l, r0 = rt, t0 = tl;
            QVERIFY2(l0 < 70 && r0 > 70 && std::abs(l - l0) < 1 && std::abs(rt - r0) < 1 && std::abs(tl - t0) < 0.2, qPrintable(r.text));
        }
    }
};

QTEST_GUILESS_MAIN(TestCli)
#include "test_cli.moc"

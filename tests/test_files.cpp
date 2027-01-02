// Reading and writing files: synthetic videos (Matroska and AVI built byte by byte, a rotated MP4 from ffmpeg),
// pictures, the video table in other encodings, line ends and separators, the project folder and the usage log.
#include <limits>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>
#include <random>

#include "core/mjpeg.h"
#include "core/project.h"
#include "core/report.h"
#include "core/usage.h"
#include "core/video.h"
#include "exif.h"
#include "known.h"

using namespace ld;

namespace {

// ---- Matroska, by hand ----
QByteArray ebmlId(quint32 v) {
    QByteArray b;
    for (int s = 24; s >= 0; s -= 8)
        if (v >> s || !b.isEmpty()) b.append(char((v >> s) & 0xFF));
    return b;
}
QByteArray size8(quint64 n) {   // 8-byte EBML size
    QByteArray b(8, 0);
    for (int i = 7; i >= 0; --i, n >>= 8) b[i] = char(n & 0xFF);
    b[0] = char(uchar(b[0]) | 0x01);
    return b;
}
const QByteArray kUnknown = QByteArray::fromHex("01FFFFFFFFFFFFFF");
QByteArray el(quint32 id, const QByteArray& payload) { return ebmlId(id) + size8(quint64(payload.size())) + payload; }
QByteArray uel(quint32 id, quint64 v) {
    QByteArray b;
    do {
        b.prepend(char(v & 0xFF));
        v >>= 8;
    } while (v);
    return el(id, b);
}
QByteArray simpleBlock(int rel, const QByteArray& jpeg) {
    QByteArray h;
    h.append(char(0x81)).append(char((rel >> 8) & 0xFF)).append(char(rel & 0xFF)).append(char(0x80));
    return el(0xA3, h + jpeg);
}
QByteArray mkvHead(int w, int h, const QByteArray& info, quint64 track = 1) {
    QByteArray f = el(0x1A45DFA3, el(0x4282, "matroska") + uel(0x4287, 4) + uel(0x4285, 2));
    f += ebmlId(0x18538067) + kUnknown;
    if (!info.isNull()) f += el(0x1549A966, info);
    f += el(0x1654AE6B, el(0xAE, uel(0xD7, track) + uel(0x83, 1) + el(0x86, "V_MJPEG") + el(0xE0, uel(0xB0, quint64(w)) + uel(0xBA, quint64(h)))));
    return f;
}

// ---- AVI, by hand ----
QByteArray le32(quint32 v) {
    QByteArray b(4, 0);
    for (int i = 0; i < 4; ++i) b[i] = char((v >> (8 * i)) & 0xFF);
    return b;
}
QByteArray chunk(const char* fcc, const QByteArray& d) {
    QByteArray c = QByteArray(fcc, 4) + le32(quint32(d.size())) + d;
    if (d.size() & 1) c.append('\0');
    return c;
}
QByteArray list(const char* type, const QByteArray& content) {
    return QByteArray("LIST") + le32(quint32(content.size() + 4)) + QByteArray(type, 4) + content;
}
QByteArray avi(int w, int h, quint32 scale, quint32 rate, const std::vector<QByteArray>& frames) {
    QByteArray avih(56, 0);
    avih.replace(0, 4, le32(quint32(1e6 * scale / rate)));
    QByteArray strh(56, 0);
    strh.replace(0, 4, "vids").replace(4, 4, "MJPG").replace(20, 4, le32(scale)).replace(24, 4, le32(rate));
    QByteArray strf(40, 0);
    strf.replace(0, 4, le32(40)).replace(4, 4, le32(quint32(w))).replace(8, 4, le32(quint32(h))).replace(16, 4, "MJPG");
    QByteArray movi;
    for (const QByteArray& f : frames) movi += chunk("00dc", f);
    const QByteArray content = QByteArray("AVI ") + list("hdrl", chunk("avih", avih) + list("strl", chunk("strh", strh) + chunk("strf", strf))) +
                               list("movi", movi);
    return QByteArray("RIFF") + le32(quint32(content.size())) + content;
}

GrayImage pattern(int w, int h, int seed) {   // a dark block in the top left quarter, some noise
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> n(-20, 20);
    GrayImage im(w, h, 200);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) im.at(x, y) = (x < w / 2 && y < h / 2 ? 30 : 200) + n(rng);
    return im;
}

bool write(const QString& path, const QByteArray& data) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

// a video result as the analysis gives it: one drop, 5 frames; Young–Laplace failed in frames 1 and 3 (tangent only)
VideoResult fiveFrames() {
    VideoResult r;
    r.ok = true;
    DropTrack t;
    t.id = 1;
    for (int i = 0; i < 5; ++i) {
        TrackPoint p;
        p.frame = i, p.t = 1.0 + 0.1 * i;
        p.drop.xc = 123.4;
        DropAnalysis& a = p.drop.a;
        a.ok = true;
        a.baseWidthPx = 80 - i, a.heightPx = 30 - i, a.bond = 0.1;
        const bool yl = i % 2 == 0;
        AngleResult y, tg;
        y.method = QStringLiteral("young-laplace"), tg.method = QStringLiteral("tangent");
        y.ok = yl, y.left = 60 - i, y.right = 61 - i, y.rmsPx = 0.3;
        tg.ok = true, tg.left = 59.5 - i, tg.right = 60.5 - i;
        a.methods = {y, tg};
        a.volumePx3 = yl ? 50000 - 1000 * i : 0;   // (not fitted: 0)
        a.angleUncertainty = 1.2;
        t.points.push_back(p);
    }
    r.tracks.push_back(t);
    return r;
}

bool same(double a, double b, double tol) { return (std::isnan(a) && std::isnan(b)) || std::abs(a - b) <= tol; }

}  // namespace

class TestFiles : public QObject {
    Q_OBJECT
private slots:
    // Matroska without TimecodeScale: the default (1 ms per tick) applies
    void matroskaDefaultTimecodeScale() {
        QTemporaryDir dir;
        const QString path = dir.filePath("noscale.mkv");
        const QByteArray j = encodeJpeg(pattern(64, 32, 1), 90);
        QByteArray f = mkvHead(64, 32, el(0x4D80, "hand"));
        f += el(0x1F43B675, uel(0xE7, 0) + simpleBlock(0, j) + simpleBlock(100, j) + simpleBlock(200, j));
        QVERIFY(write(path, f));
        MjpegReader r;
        QString err;
        QVERIFY2(r.open(path, &err), qPrintable(err));
        QCOMPARE(r.frames(), 3);
        QVERIFY2(std::abs(r.times()[2] - 0.2) < 1e-9, qPrintable(QString::number(r.times()[2])));
    }

    // a recording stopped by a crash or power cut: what reached the disk is read, a half-written frame is left out
    void matroskaInterrupted() {
        QTemporaryDir dir;
        const QString path = dir.filePath("rec.mkv"), copy = dir.filePath("crashed.mkv");
        std::vector<QByteArray> jpegs;
        {
            MjpegWriter w;
            QVERIFY(w.open(path, 160, 120));
            for (int i = 0; i < 45; ++i) {
                jpegs.push_back(encodeJpeg(pattern(160, 120, i), 95));
                QVERIFY(w.add(jpegs.back(), 0.1 * i));   // a new cluster after 3 s
            }
            QVERIFY(QFile::copy(path, copy));   // what is on the disk now
        }
        MjpegReader r;
        QString err;
        QVERIFY2(r.open(copy, &err), qPrintable(err));
        QVERIFY2(r.frames() >= 30, qPrintable(QString::number(r.frames())));   // the first cluster at least
        for (int i = 0; i < r.frames(); ++i) {
            QCOMPARE(r.jpeg(i), jpegs[std::size_t(i)]);
            QVERIFY(std::abs(r.times()[std::size_t(i)] - 0.1 * i) < 2e-4);
        }
    }

    // the same, written by LibreDrop 0.3.5 (segment and cluster sizes 0 until the end), cut in the middle of a frame
    void matroskaInterruptedOld() {
        QTemporaryDir dir;
        const QString path = dir.filePath("rec.mkv");
        std::vector<QByteArray> jpegs;
        QByteArray f = el(0x1A45DFA3, el(0x4282, "matroska")) + ebmlId(0x18538067) + size8(0);
        f += el(0x1549A966, uel(0x2AD7B1, 100000));
        f += el(0x1654AE6B, el(0xAE, uel(0xD7, 1) + uel(0x83, 1) + el(0x86, "V_MJPEG") + el(0xE0, uel(0xB0, 64) + uel(0xBA, 32))));
        QByteArray blocks;
        for (int i = 0; i < 4; ++i) {
            jpegs.push_back(encodeJpeg(pattern(64, 32, i), 90));
            blocks += simpleBlock(i * 1000, jpegs.back());
        }
        f += ebmlId(0x1F43B675) + size8(0) + uel(0xE7, 0) + blocks;
        f.chop(jpegs.back().size() / 2);   // the last frame half written
        QVERIFY(write(path, f));
        MjpegReader r;
        QString err;
        QVERIFY2(r.open(path, &err), qPrintable(err));
        QCOMPARE(r.frames(), 3);
        for (int i = 0; i < 3; ++i) QCOMPARE(r.jpeg(i), jpegs[std::size_t(i)]);
        QVERIFY(std::abs(r.times()[2] - 0.2) < 1e-9);
    }

    // a finished LibreDrop recording reads as before
    void matroskaFinished() {
        QTemporaryDir dir;
        const QString path = dir.filePath("rec.mkv");
        MjpegWriter w;
        QVERIFY(w.open(path, 64, 32));
        for (int i = 0; i < 40; ++i) QVERIFY(w.add(encodeJpeg(pattern(64, 32, i), 90), 0.1 * i));
        QVERIFY(w.finish());
        MjpegReader r;
        QVERIFY(r.open(path));
        QCOMPARE(r.frames(), 40);
        QVERIFY(std::abs(r.times()[39] - 3.9) < 2e-4);
        QProcess p;   // and ffmpeg reads it, too
        p.start(ffmpegProgram(), {"-v", "error", "-i", path, "-f", "null", "-"});
        if (p.waitForFinished(30000) && p.exitStatus() == QProcess::NormalExit) QCOMPARE(p.exitCode(), 0);
    }

    // a step so large that step times the batch size does not fit in an int: the first frame, then the end (no wrap, no loop)
    void hugeStep() {
        QTemporaryDir dir;
        const QString path = dir.filePath("rec.mkv");
        MjpegWriter w;
        QVERIFY(w.open(path, 64, 32));
        for (int i = 0; i < 20; ++i) QVERIFY(w.add(encodeJpeg(pattern(64, 32, i), 90), 0.1 * i));
        QVERIFY(w.finish());
        const VideoInfo info = probeVideo(path);
        QVERIFY2(info.error.isEmpty(), qPrintable(info.error));
        for (int step : {268435456, std::numeric_limits<int>::max(), 7}) {
            std::vector<int> seen;
            QString err;
            QVERIFY(readFrames(path, info, step, 2, 19, [&](int i, const GrayImage&) {
                seen.push_back(i);
                return seen.size() < 100;
            }, &err));
            const std::vector<int> want = step == 7 ? std::vector<int>{2, 9, 16} : std::vector<int>{2};
            QVERIFY(seen == want);
        }
    }

    // AVI: a zero-length frame chunk is a dropped frame, it still takes its time
    void aviDroppedFrames() {
        QTemporaryDir dir;
        const QString path = dir.filePath("drop.avi");
        const QByteArray a = encodeJpeg(pattern(64, 32, 1), 90), b = encodeJpeg(pattern(64, 32, 2), 80) + QByteArray(1, '\0');   // odd length
        QVERIFY(write(path, avi(64, 32, 1, 10, {a, {}, b, a})));
        MjpegReader r;
        QString err;
        QVERIFY2(r.open(path, &err), qPrintable(err));
        QCOMPARE(r.frames(), 3);
        QCOMPARE(r.width(), 64);
        QCOMPARE(r.jpeg(1), b);
        QCOMPARE(r.jpeg(2), a);
        QVERIFY2(std::abs(r.times()[1] - 0.2) < 1e-9 && std::abs(r.times()[2] - 0.3) < 1e-9,
                 qPrintable(QStringLiteral("%1 %2").arg(r.times()[1]).arg(r.times()[2])));
    }

    // Motion-JPEG frames without Huffman tables (many cameras leave them out): decoded with the standard tables
    // codex review 01-02
    void aviOtherChunkIds() {   // "ABdc" is not stream 0: no dropped frame
        QTemporaryDir dir;
        const QString path = dir.filePath("ab.avi");
        const QByteArray a = encodeJpeg(pattern(64, 32, 1), 90);
        QByteArray f = avi(64, 32, 1, 10, {a, a});
        const QByteArray ab = chunk("ABdc", {});
        const qsizetype at = f.lastIndexOf("00dc");   // before the second frame
        f.insert(at, ab);
        f.replace(4, 4, le32(quint32(f.size() - 8)));
        const qsizetype movi = f.indexOf("movi") - 8;   // the LIST size of movi grows too
        QByteArray sz = f.mid(movi + 4, 4);
        const quint32 old = quint32(uchar(sz[0])) | quint32(uchar(sz[1])) << 8 | quint32(uchar(sz[2])) << 16 | quint32(uchar(sz[3])) << 24;
        f.replace(movi + 4, 4, le32(old + quint32(ab.size())));
        QVERIFY(write(path, f));
        MjpegReader r;
        QString err;
        QVERIFY2(r.open(path, &err), qPrintable(err));
        QCOMPARE(r.frames(), 2);
        QVERIFY2(std::abs(r.times()[1] - 0.1) < 1e-9, qPrintable(QString::number(r.times()[1])));
    }
    void aviDeepNesting() {   // lists inside lists, far deeper than any recording: refused, no crash
        QTemporaryDir dir;
        const QString path = dir.filePath("deep.avi");
        QByteArray inner;
        for (int i = 0; i < 20000; ++i) inner = list("junk", inner);
        QVERIFY(write(path, QByteArray("RIFF") + le32(quint32(inner.size() + 4)) + "AVI " + inner));
        MjpegReader r;
        QString err;
        QVERIFY(!r.open(path, &err));
    }
    void matroskaBadBlockHeader() {   // a last block whose track byte is 0: left out, no read past the header
        QTemporaryDir dir;
        const QString path = dir.filePath("bad.mkv");
        const QByteArray j = encodeJpeg(pattern(64, 32, 1), 90);
        QByteArray f = mkvHead(64, 32, QByteArray());
        f += el(0x1F43B675, uel(0xE7, 0) + simpleBlock(0, j) + simpleBlock(100, j) + el(0xA3, QByteArray("\x00\x00\x00\x00\x00", 5)));
        QVERIFY(write(path, f));
        MjpegReader r;
        QString err;
        QVERIFY2(r.open(path, &err), qPrintable(err));
        QCOMPARE(r.frames(), 2);
    }
    // Matroska files the reader leaves to ffmpeg: frames laced several to a block, a video track numbered above 127.
    // With ffmpeg they are read by it; without it the error says plainly that the frames cannot be read.
    void matroskaLacedOrHighTrack() {
        QTemporaryDir dir;
        const QByteArray j = encodeJpeg(pattern(64, 32, 1), 90);
        QByteArray laced = mkvHead(64, 32, QByteArray());
        QByteArray lh;   // track 1, time 0, fixed-size lacing (flags 0x84), two frames of the same size
        lh.append(char(0x81)).append(char(0)).append(char(0)).append(char(0x84)).append(char(1));
        laced += el(0x1F43B675, uel(0xE7, 0) + el(0xA3, lh + j + j) + simpleBlock(100, j));
        QByteArray high = mkvHead(64, 32, QByteArray(), 200);
        const auto block200 = [&](int rel) {   // track 200: a two-byte track number
            QByteArray h("\x40\xC8", 2);
            h.append(char(rel >> 8)).append(char(rel & 0xFF)).append(char(0x80));
            return el(0xA3, h + j);
        };
        high += el(0x1F43B675, uel(0xE7, 0) + block200(0) + block200(100) + block200(200));
        QProcess probe;
        probe.start(ffmpegProgram(), {QStringLiteral("-version")});
        const bool ffmpeg = probe.waitForFinished(10000) && probe.exitCode() == 0;
        for (const auto& [name, data] : {std::pair{"laced.mkv", laced}, std::pair{"track200.mkv", high}}) {
            const QString path = dir.filePath(name);
            QVERIFY(write(path, data));
            MjpegReader r;
            QString err;
            QVERIFY(!r.open(path, &err));
            QVERIFY2(r.needsFfmpeg(), qPrintable(err));
            {
                qputenv("LIBREDROP_FFMPEG", dir.filePath("none/ffmpeg").toUtf8());
                const auto back = qScopeGuard([] { qunsetenv("LIBREDROP_FFMPEG"); });
                const VideoInfo none = probeVideo(path);
                QVERIFY(none.times.empty());
                QVERIFY2(none.error.contains("cannot be read") && none.error.contains("ffmpeg"), qPrintable(none.error));
                const VideoResult vr = analyzeVideo(path, VideoOptions{});
                QVERIFY(!vr.ok && vr.tracks.empty() && vr.error == none.error);
            }
            if (!ffmpeg) continue;
            const VideoInfo info = probeVideo(path);
            QVERIFY2(info.error.isEmpty(), qPrintable(info.error));
            QVERIFY(!info.native && info.w == 64 && info.h == 32 && info.times.size() >= 2);
            GrayImage g;
            QVERIFY2(readFrameAt(path, info, 0, &g, &err), qPrintable(err));
            QVERIFY(g.w == 64 && g.h == 32 && g.at(5, 5) < 100 && g.at(50, 25) > 150);
        }
        if (!ffmpeg) QSKIP("ffmpeg not installed: read through ffmpeg not checked");
    }
    void tableShortRowAndLeadingTab() {
        SeriesSet b;
        QString err;
        // a row one cell short, ok the last column: not read past it
        QVERIFY2(readTracksCsv(textOf("drop;time_s;needle;angle_deg;base_mm;volume_uL;ok\n1;0;0;60;2;3\n1;0,1;0;61;2;3;1\n"), &b, &err), qPrintable(err));
        QCOMPARE(int(b.drops.size()), 1);
        QCOMPARE(b.skippedRows, 0);
        SeriesSet cut;   // rows two or more cells short: left out and counted (the report says so)
        QVERIFY2(readTracksCsv(textOf("drop,time_s,needle,ok,angle_deg,base_mm,volume_uL\n1,0,0,1,60,2,3\n1,0.1\n2,0.2,0\n1,0.3,0,1,59,2,3\n"), &cut, &err), qPrintable(err));
        QCOMPARE(cut.skippedRows, 2);
        QVERIFY(cut.drops.size() == 1 && cut.drops[0].t.size() == 2);
        // a tab table with an empty first column: cells stay in place
        SeriesSet c;
        QVERIFY2(readTracksCsv(textOf("\tdrop\ttime_s\tneedle\tok\tangle_deg\tbase_mm\tvolume_uL\n\t1\t0\t0\t1\t60\t2\t3\n"), &c, &err), qPrintable(err));
        QCOMPARE(int(c.drops.size()), 1);
        QVERIFY(!c.drops.empty() && std::abs(c.drops[0].angle[0] - 60) < 1e-9);
    }
    void latin1AtTheEnd() {   // a Latin-1 byte as the very last byte, no newline: kept
        QCOMPARE(textOf(QByteArray("a\xE9")), QStringLiteral("a\u00E9"));
        QCOMPARE(textOf(QByteArray("caf\xC3\xA9")), QStringLiteral("caf\u00E9"));   // UTF-8 stays UTF-8
    }
    void asciiWithZerosLater() {   // zero bytes far into an ASCII table do not make it UTF-16
        QByteArray t = "drop,time_s,needle,ok,angle_deg,base_mm,volume_uL,message\n1,0,0,1,60,2,3,";
        if (t.size() & 1) t += 'x';
        for (int i = 0; i < 1500; ++i) t += QByteArray("A\0", 2);
        t += "\n";
        QVERIFY(textOf(t).startsWith(QStringLiteral("drop,time_s")));
    }

    void jpegWithoutHuffmanTables() {
        const QByteArray full = encodeJpeg(pattern(64, 32, 3), 90);
        QByteArray bare;
        for (int i = 0; i < full.size();) {   // drop every DHT segment (FF C4 len)
            if (uchar(full[i]) == 0xFF && i + 3 < full.size() && uchar(full[i + 1]) == 0xC4) {
                i += 2 + (uchar(full[i + 2]) << 8 | uchar(full[i + 3]));
                continue;
            }
            if (uchar(full[i]) == 0xFF && i + 1 < full.size() && uchar(full[i + 1]) == 0xDA) {
                bare += full.mid(i);
                break;
            }
            bare += full[i++];
        }
        QVERIFY(bare.size() < full.size());
        QImage a, b;
        QVERIFY(a.loadFromData(full, "JPG"));
        QVERIFY2(b.loadFromData(bare, "JPG"), "frame without Huffman tables not decoded");
        QCOMPARE(b.convertToFormat(QImage::Format_Grayscale8), a.convertToFormat(QImage::Format_Grayscale8));
    }

    // a video with a rotation (phones, some cameras): the frames as shown, and their size matches
    void rotatedVideo() {
        QProcess probe;
        probe.start(ffmpegProgram(), {QStringLiteral("-version")});
        if (!probe.waitForFinished(10000) || probe.exitCode() != 0) QSKIP("ffmpeg not installed");
        QTemporaryDir dir;
        const QString src = dir.filePath("src.mkv"), rot = dir.filePath("rot.mp4"), plain = dir.filePath("plain.mp4");
        MjpegWriter w;
        QVERIFY(w.open(src, 96, 48));
        for (int i = 0; i < 3; ++i) QVERIFY(w.add(encodeJpeg(pattern(96, 48, i), 95), 0.1 * i));
        QVERIFY(w.finish());
        QProcess p;
        p.start(ffmpegProgram(), {"-v", "error", "-y", "-display_rotation", "90", "-i", src, "-c", "copy", rot});
        QVERIFY(p.waitForFinished(30000));
        if (p.exitCode() != 0) QSKIP("this ffmpeg cannot set a rotation");
        p.start(ffmpegProgram(), {"-v", "error", "-y", "-i", src, "-c", "copy", plain});
        QVERIFY(p.waitForFinished(30000) && p.exitCode() == 0);
        const VideoInfo pi = probeVideo(plain);   // no rotation: as before
        QVERIFY2(pi.error.isEmpty(), qPrintable(pi.error));
        QCOMPARE(pi.w, 96);
        QCOMPARE(pi.h, 48);
        QVERIFY(pi.times.size() >= 2);   // (ffmpeg's MP4 copy may leave out the last frame, which has no duration)
        const VideoInfo info = probeVideo(rot);
        QVERIFY2(info.error.isEmpty(), qPrintable(info.error));
        QCOMPARE(info.w, 48);
        QCOMPARE(info.h, 96);
        GrayImage im;
        QString err;
        QVERIFY2(readFrameAt(rot, info, 1, &im, &err), qPrintable(err));
        QCOMPARE(im.w, 48);
        // the dark quarter is one block of 24 x 48 px (misread rows would scatter it)
        int dark = 0, x0 = im.w, x1 = -1, y0 = im.h, y1 = -1;
        for (int y = 0; y < im.h; ++y)
            for (int x = 0; x < im.w; ++x)
                if (im.at(x, y) < 115) ++dark, x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
        QVERIFY2(std::abs(dark - 24 * 48) < 60, qPrintable(QString::number(dark)));
        QVERIFY2(std::abs((x1 - x0 + 1) * (y1 - y0 + 1) - 24 * 48) < 120,
                 qPrintable(QStringLiteral("%1..%2 x %3..%4").arg(x0).arg(x1).arg(y0).arg(y1)));
        int n = 0;   // readFrames gives the same
        QVERIFY(readFrames(rot, info, 1, 0, int(info.times.size()) - 1, [&](int, const GrayImage& g) { n += g.w == 48 && g.h == 96; return true; }, &err));
        QCOMPARE(n, int(info.times.size()));
    }

    // pictures of different sizes in one list: refused, not measured with the first one's surface
    void picturesOfDifferentSizes() {
        QTemporaryDir dir;
        SynthDrop d;
        const QString a = dir.filePath("a.png"), b = dir.filePath("b.png");
        QVERIFY(toQImage(renderDrop(d)).save(a));
        d.width = 800, d.height = 600, d.centerX = 400, d.baselineY = 420;
        QVERIFY(toQImage(renderDrop(d)).save(b));
        VideoOptions o;
        o.minPoints = 1, o.minDuration = 0;
        const VideoResult r = analyzeImages({a, b}, o);
        QVERIFY(!r.ok);
        QVERIFY2(r.error.contains(QStringLiteral("size")), qPrintable(r.error));
    }

    // Pictures with an EXIF orientation, all eight (four mirrored): used turned as the tag says. A drawn drop with
    // different angles at its two sides and a tilted surface, so that a wrong turn or mirror is seen. JPEG (also with
    // an XMP segment before the EXIF one), PNG (eXIf chunk) and WebP (EXIF chunk).
    void picturesTurnedByExif_data() {
        QTest::addColumn<QByteArray>("format");
        for (const char* f : {"jpg", "jpg-xmp", "png", "webp"}) QTest::newRow(f) << QByteArray(f);
    }
    void picturesTurnedByExif() {
        QFETCH(QByteArray, format);
        if (format == "webp" && !QImageWriter::supportedImageFormats().contains("webp")) QSKIP("no WebP writer in this Qt");
        const QString ext = QString::fromLatin1(format.left(format.indexOf('-') < 0 ? format.size() : format.indexOf('-')));
        QTemporaryDir dir;
        KnownDrop d;
        d.left = 60, d.right = 80, d.tilt = 2, d.width = 480, d.height = 360, d.x0 = 230.3, d.baseY = 270.4, d.half = 80;
        const GrayImage shown = draw(d);
        VideoOptions o;
        o.minPoints = 1, o.minDuration = 0;
        double left0 = 0, right0 = 0, tilt0 = 0;
        for (int orient = 1; orient <= 8; ++orient) {
            const QString path = dir.filePath(QStringLiteral("o%1.%2").arg(orient).arg(ext));
            QVERIFY(writeOriented(path, shown, orient, format));
            QCOMPARE(pictureOrientation(path), orient);
            QCOMPARE(pictureSize(path), QSize(shown.w, shown.h));
            QCOMPARE(QImageReader(path).size(), orient >= 5 ? QSize(shown.h, shown.w) : QSize(shown.w, shown.h));   // (stored)
            const GrayImage g = fromQImage(readPicture(path));
            QCOMPARE(g.w, shown.w);
            QCOMPARE(g.h, shown.h);
            double diff = 0;
            for (std::size_t i = 0; i < g.px.size(); ++i) diff += std::abs(g.px[i] - shown.px[i]);
            QVERIFY2(diff / double(g.px.size()) < 3, qPrintable(QStringLiteral("orientation %1: mean difference %2").arg(orient).arg(diff / double(g.px.size()))));
            const VideoResult r = analyzeImages({path}, o);
            QVERIFY2(r.ok && !r.tracks.empty(), qPrintable(r.error));
            const AngleResult* m = r.tracks[0].points[0].drop.a.method(QStringLiteral("tangent"));   // (each side its own)
            QVERIFY(m && m->ok);
            const double tilt = r.surface.angle * 180 / M_PI;
            qInfo() << "orientation" << orient << "left" << m->left << "right" << m->right << "tilt" << tilt;
            if (orient == 1) {
                left0 = m->left, right0 = m->right, tilt0 = tilt;
                QVERIFY(left0 < 70 && right0 > 70 && tilt0 > 1);
            }
            QVERIFY(std::abs(m->left - left0) < 1 && std::abs(m->right - right0) < 1 && std::abs(tilt - tilt0) < 0.2);
        }
        QCOMPARE(pictureOrientation(dir.filePath("none.jpg")), 1);   // (no file)
    }
    // the orientation tag of a WebP file is read (EXIF chunk), also where this Qt has no WebP writer to test the pixels
    void webpOrientationTag() {
        QTemporaryDir dir;
        const QByteArray oneByOne("RIFF\x1A\x00\x00\x00WEBPVP8L\x0D\x00\x00\x00\x2F\x00\x00\x00\x10\x07\x10\x11\x11\x88\x88\xFE\x07\x00", 34);
        for (int orient = 1; orient <= 8; ++orient) {
            const QString path = dir.filePath(QStringLiteral("o%1.webp").arg(orient));
            const QByteArray data = webpWithExif(oneByOne, orient, 1, 1);
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(data) == data.size());
            f.close();
            QCOMPARE(pictureOrientation(path), orient);
        }
    }
    // the video table: save, read back: the same series (volume not fitted stays "none", not 0)
    void tableRoundTrip() {
        const VideoResult r = fiveFrames();
        const Units u{10};
        const SeriesSet a = seriesOf(r, u);
        SeriesSet b;
        QString err;
        QVERIFY2(readTracksCsv(tracksCsv(r, u), &b, &err), qPrintable(err));
        QCOMPARE(b.lenUnit, QStringLiteral("mm"));
        QCOMPARE(b.volUnit, QStringLiteral("uL"));
        QCOMPARE(int(b.drops.size()), 1);
        const DropSeries &x = a.drops[0], &y = b.drops[0];
        QCOMPARE(y.id, 1);
        QVERIFY(same(x.x, y.x, 1e-3));
        QCOMPARE(y.t.size(), x.t.size());
        for (std::size_t i = 0; i < x.t.size(); ++i) {
            QVERIFY(same(x.t[i], y.t[i], 1e-4));
            QVERIFY(same(x.angle[i], y.angle[i], 0.005));
            QVERIFY(same(x.base[i], y.base[i], 1e-4));
            QVERIFY2(same(x.volume[i], y.volume[i], 1e-5), qPrintable(QStringLiteral("frame %1: %2 vs %3").arg(i).arg(x.volume[i]).arg(y.volume[i])));
            QVERIFY(same(x.left[i], y.left[i], 0.005));
            QVERIFY(same(x.right[i], y.right[i], 0.005));
            QVERIFY(same(x.height[i], y.height[i], 1e-4));
            QCOMPARE(y.needle[i], x.needle[i]);
        }
    }

    // the table after a spreadsheet or another system has saved it again
    void tableLayouts_data() {
        QTest::addColumn<QByteArray>("bytes");
        const QString t = tracksCsv(fiveFrames(), Units{10});
        QString crlf = t, cr = t;
        crlf.replace(QLatin1Char('\n'), QStringLiteral("\r\n"));
        cr.replace(QLatin1Char('\n'), QLatin1Char('\r'));
        auto utf16 = [](const QString& s, bool big, bool bom) {
            QByteArray b;
            if (bom) b = big ? QByteArray("\xFE\xFF", 2) : QByteArray("\xFF\xFE", 2);
            for (QChar c : s) {
                const char hi = char(c.unicode() >> 8), lo = char(c.unicode() & 0xFF);
                b.append(big ? hi : lo).append(big ? lo : hi);
            }
            return b;
        };
        // semicolons and decimal commas, as saved by a spreadsheet in a comma-decimal language
        QStringList semi;
        for (const QString& line : t.split(QLatin1Char('\n'))) {
            QStringList f = line.split(QLatin1Char(','));
            for (QString& c : f) {
                if (c.contains(QLatin1Char(';'))) c = QLatin1Char('"') + c + QLatin1Char('"');
                bool isNum = false;
                c.toDouble(&isNum);
                if (isNum) c.replace(QLatin1Char('.'), QLatin1Char(','));
            }
            semi << f.join(QLatin1Char(';'));
        }
        QStringList tab;
        for (const QString& line : t.split(QLatin1Char('\n'))) tab << QString(line).replace(QLatin1Char(','), QLatin1Char('\t'));
        QTest::newRow("as written") << t.toUtf8();
        QTest::newRow("UTF-8 BOM") << QByteArray("\xEF\xBB\xBF") + t.toUtf8();
        QTest::newRow("CRLF") << crlf.toUtf8();
        QTest::newRow("CR") << cr.toUtf8();
        QTest::newRow("blank lines at the end") << (t + QStringLiteral("\n\n\r\n")).toUtf8();
        QTest::newRow("UTF-16 LE BOM") << utf16(t, false, true);
        QTest::newRow("UTF-16 BE BOM") << utf16(t, true, true);
        QTest::newRow("UTF-16 LE") << utf16(t, false, false);
        QTest::newRow("UTF-16 BE") << utf16(t, true, false);
        QTest::newRow("UTF-16 LE BOM, tabs, CRLF") << utf16(tab.join(QStringLiteral("\r\n")), false, true);
        QTest::newRow("semicolons, decimal comma") << semi.join(QStringLiteral("\r\n")).toLatin1();
    }
    void tableLayouts() {
        QFETCH(QByteArray, bytes);
        const SeriesSet a = seriesOf(fiveFrames(), Units{10});
        SeriesSet b;
        QString err;
        QVERIFY2(readTracksCsv(textOf(bytes), &b, &err), qPrintable(err));
        QCOMPARE(int(b.drops.size()), 1);
        const DropSeries &x = a.drops[0], &y = b.drops[0];
        QCOMPARE(y.t.size(), x.t.size());
        for (std::size_t i = 0; i < x.t.size(); ++i) {
            QVERIFY(same(x.t[i], y.t[i], 1e-4));
            QVERIFY2(same(x.angle[i], y.angle[i], 0.005), qPrintable(QString::number(y.angle[i])));
            QVERIFY(same(x.base[i], y.base[i], 1e-4));
            QVERIFY(same(x.left[i], y.left[i], 0.005));
        }
        QVERIFY(same(x.x, y.x, 1e-3));
    }
    // not a table of ours: refused with the reason
    void tableRefused() {
        SeriesSet b;
        QString err;
        QVERIFY(!readTracksCsv(textOf(QByteArray()), &b, &err));
        QVERIFY(!readTracksCsv(textOf("time,angle\n0,50\n"), &b, &err));
        QVERIFY(err.contains(QStringLiteral("columns")));
    }

    // Latin-1 text (not UTF-8) is read as Latin-1
    void latin1Text() {
        QCOMPARE(textOf(QByteArray("25 \xB0" "C, 2 \xB5L")), QStringLiteral("25 °C, 2 µL"));
        QCOMPARE(textOf(QByteArray("25 °C")), QStringLiteral("25 °C"));
    }

    // the project folder: everything saved comes back, also names with letters outside ASCII and missing numbers
    void projectRoundTrip() {
        QTemporaryDir tmp;
        Project p;
        QString err;
        QVERIFY2(Project::create(tmp.filePath("p"), QStringLiteral("Filme, µ-Tests"), &p, &err), qPrintable(err));
        Sample s;
        s.name = QStringLiteral("Glas \"A\", gewaschen"), s.material = QStringLiteral("Kalk-Natron-Glas"), s.batch = QStringLiteral("B-1");
        s.side = QStringLiteral("vorne"), s.direction = QStringLiteral("MD"), s.treatment = QStringLiteral("60 °C, 1 h");
        s.notes = QStringLiteral("zwei Zeilen\nzweite"), s.control = true;
        p.samples.push_back(s);
        p.samples.push_back({QStringLiteral("nur Name")});
        Recording r;
        r.file = QStringLiteral("recordings/Wasser å.mkv"), r.sample = s.name, r.liquid = QStringLiteral("water");
        r.date = QStringLiteral("2026-11-25"), r.volumeUl = 2.5, r.notes = QStringLiteral("Tropfen 1; 2");
        r.excluded = {2, 5}, r.glassReference = true, r.started = QStringLiteral("2026-11-25T10:10:00");
        r.temperature = 22.25, r.humidity = 33.5;
        p.recordings.push_back(r);
        Recording r2;
        r2.file = QStringLiteral("x.avi");
        p.recordings.push_back(r2);
        p.liquids.push_back({QStringLiteral("diiodomethane (eigene)"), 3325, 50.8, kNaN, 50.8, 0.0, 21.5, QStringLiteral("gemessen")});
        p.evaporation = {{"water", "2026-11-25", 0.018, "x.avi", 22.0, kNaN}, {"water", "2026-11-26", kNaN, "entered", kNaN, 40.0}};
        p.calibrations = {{1920, 94.23, 0.47, "2026-11-24", "sphere"}, {640, 31.4, kNaN, "2026-11-24", "needle"}};
        QVERIFY(p.save(&err));
        Project q;
        QVERIFY2(Project::load(p.dir, &q, &err), qPrintable(err));
        QCOMPARE(q.name, p.name);
        QCOMPARE(q.samples.size(), p.samples.size());
        for (std::size_t i = 0; i < p.samples.size(); ++i) {
            const Sample &x = p.samples[i], &y = q.samples[i];
            QCOMPARE(y.name, x.name);
            QCOMPARE(y.material, x.material);
            QCOMPARE(y.batch, x.batch);
            QCOMPARE(y.side, x.side);
            QCOMPARE(y.direction, x.direction);
            QCOMPARE(y.treatment, x.treatment);
            QCOMPARE(y.notes, x.notes);
            QCOMPARE(y.control, x.control);
        }
        QCOMPARE(q.recordings.size(), p.recordings.size());
        for (std::size_t i = 0; i < p.recordings.size(); ++i) {
            const Recording &x = p.recordings[i], &y = q.recordings[i];
            QCOMPARE(y.file, x.file);
            QCOMPARE(y.sample, x.sample);
            QCOMPARE(y.liquid, x.liquid);
            QCOMPARE(y.date, x.date);
            QVERIFY(same(y.volumeUl, x.volumeUl, 0));
            QCOMPARE(y.notes, x.notes);
            QCOMPARE(y.excluded, x.excluded);
            QCOMPARE(y.glassReference, x.glassReference);
            QCOMPARE(y.started, x.started);
            QVERIFY(same(y.temperature, x.temperature, 0));
            QVERIFY(same(y.humidity, x.humidity, 0));
        }
        QCOMPARE(q.liquids.size(), p.liquids.size());
        for (std::size_t i = 0; i < p.liquids.size(); ++i) {
            const LiquidData &x = p.liquids[i], &y = q.liquids[i];
            QCOMPARE(y.name, x.name);
            QVERIFY(same(y.density, x.density, 0) && same(y.tension, x.tension, 0) && same(y.viscosity, x.viscosity, 0));
            QVERIFY(same(y.dispersive, x.dispersive, 0) && same(y.polar, x.polar, 0) && same(y.temperature, x.temperature, 0));
            QCOMPARE(y.source, x.source);
        }
        QCOMPARE(q.evaporation.size(), p.evaporation.size());
        for (std::size_t i = 0; i < p.evaporation.size(); ++i) {
            const EvaporationRef &x = p.evaporation[i], &y = q.evaporation[i];
            QCOMPARE(y.liquid, x.liquid);
            QCOMPARE(y.date, x.date);
            QCOMPARE(y.recording, x.recording);
            QVERIFY(same(y.rate, x.rate, 0) && same(y.temperature, x.temperature, 0) && same(y.humidity, x.humidity, 0));
        }
        QCOMPARE(q.calibrations.size(), p.calibrations.size());
        for (std::size_t i = 0; i < p.calibrations.size(); ++i) {
            const Calibration &x = p.calibrations[i], &y = q.calibrations[i];
            QCOMPARE(y.frameWidth, x.frameWidth);
            QVERIFY(same(y.pxPerMm, x.pxPerMm, 0) && same(y.needleMm, x.needleMm, 0));
            QCOMPARE(y.date, x.date);
            QCOMPARE(y.method, x.method);
        }
        QVERIFY(q.save(&err));   // saved again: the same file
        QFile a(p.dir + "/project.json");
        QVERIFY(a.open(QIODevice::ReadOnly));
        const QByteArray once = a.readAll();
        a.close();
        QVERIFY(p.save(&err));
        QVERIFY(a.open(QIODevice::ReadOnly));
        QCOMPARE(a.readAll(), once);
    }

    // conditions.csv with Windows line ends and a missing humidity
    void conditionsLineEnds() {
        QTemporaryDir tmp;
        Project p;
        QString err;
        QVERIFY(Project::create(tmp.filePath("c"), {}, &p, &err));
        QVERIFY(write(p.dir + "/conditions.csv", "time,sensor,temperature_c,humidity_pct\r\n2026-11-25T10:00:00,TEMPer,22.50,\r\n\r\n"));
        double t = 0, h = 0;
        QVERIFY(p.conditionsAt(QStringLiteral("2026-11-25T10:01:00"), &t, &h));
        QCOMPARE(t, 22.5);
        QVERIFY(std::isnan(h));
    }

    // usage log saved again by a spreadsheet (UTF-8 with BOM, CRLF): the rows are kept, also at the next update
    void usageLogWithBom() {
        QTemporaryDir d;
        UsageRow r;
        r.start = QDateTime(QDate(2026, 12, 14), QTime(9, 0, 0));
        r.end = r.start.addSecs(600);
        r.user = QStringLiteral("Guest");
        r.log = QStringLiteral("a.jsonl");
        QDir().mkpath(usage::logsDir(d.path()));
        QByteArray csv = usage::toCsv({r});
        csv.replace("\n", "\r\n");
        QVERIFY(write(usage::csvFile(d.path()), QByteArray("\xEF\xBB\xBF") + csv));
        QCOMPARE(usage::read(d.path()).size(), 1);
        UsageRow r2 = r;
        r2.log = QStringLiteral("b.jsonl");
        QVERIFY(usage::upsert(d.path(), r2));
        QCOMPARE(usage::read(d.path()).size(), 2);
    }
    void usageLogSemicolons() {   // saved again by a spreadsheet: ';', Windows-1252, dates with a space; read, and the next row added
        QTemporaryDir tmp;
        QDir().mkpath(ld::usage::logsDir(tmp.path()));
        QFile f(ld::usage::csvFile(tmp.path()));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("start;end;user;folder;group;errors;ended;log\r\n"
                "2027-01-02 09:00;2027-01-02 10:00;G\xf6ran;goran;\"lab; a\";0;signed out;a.jsonl\r\n");
        f.close();
        bool readable = false;
        QVector<ld::UsageRow> r = ld::usage::read(tmp.path(), &readable);
        QVERIFY(readable);
        QCOMPARE(int(r.size()), 1);
        QCOMPARE(r[0].user, QStringLiteral("G\u00f6ran"));
        QCOMPARE(r[0].group, QStringLiteral("lab; a"));
        QCOMPARE(r[0].start, QDateTime(QDate(2027, 1, 2), QTime(9, 0)));
        ld::UsageRow b = r[0];
        b.log = "b.jsonl";
        QVERIFY(ld::usage::upsert(tmp.path(), b));
        QCOMPARE(int(ld::usage::read(tmp.path()).size()), 2);
    }
    void usageLogUnreadableKept() {   // a log that can't be read is never overwritten
        QTemporaryDir tmp;
        QDir().mkpath(ld::usage::logsDir(tmp.path()));
        const QList<QByteArray> bad = {"Date;Who\n02/01/2027;X\n",
                                       "start,end,user,folder,log\n02/01/2027 09:00,,X,x,a.jsonl\n"};
        for (const QByteArray& b : bad) {
            QFile f(ld::usage::csvFile(tmp.path()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(b);
            f.close();
            ld::UsageRow n;
            n.start = n.end = QDateTime(QDate(2027, 1, 3), QTime(8, 0));
            n.log = "n.jsonl";
            QString e;
            QVERIFY(!ld::usage::upsert(tmp.path(), n, &e));
            QVERIFY(e.contains("kept as it is"));
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(f.readAll(), b);
            f.close();
            bool readable = true;
            ld::usage::read(tmp.path(), &readable);
            QVERIFY(!readable);
        }
    }
    void usageLogKeptWhenUnsure() {   // review: open quote, short or shifted row, a column added, a name twice: kept as it is
        QTemporaryDir tmp;
        QDir().mkpath(ld::usage::logsDir(tmp.path()));
        const QList<QByteArray> bad = {"start,user,log\n2027-01-02 09:00,\"Alice,a.jsonl\n2027-01-02 10:00,Bob,b.jsonl\n",
                                       "start;user;log\n2027-01-02 09:00;Alice\n",
                                       "start;user;log\n2027-01-02 09:00;Alice;Smith;a.jsonl\n",
                                       "start;log;invoice\n2027-01-02 09:00;a.jsonl;4711\n",
                                       "start;log;log\n2027-01-02 09:00;a.jsonl;b\n"};
        for (const QByteArray& b : bad) {
            QFile f(ld::usage::csvFile(tmp.path()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(b);
            f.close();
            ld::UsageRow n;
            n.start = n.end = QDateTime(QDate(2027, 1, 3), QTime(8, 0));
            n.log = "n.jsonl";
            QVERIFY2(!ld::usage::upsert(tmp.path(), n), b.constData());
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(f.readAll(), b);
            f.close();
        }
        // Windows-1252 punctuation; a ';' header whose names are not split by commas
        QFile f(ld::usage::csvFile(tmp.path()));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("start;user;log\n2027-01-02 09:00;O\x92" "Brien \x80" ";a.jsonl\n");
        f.close();
        const QVector<ld::UsageRow> r = ld::usage::read(tmp.path());
        QCOMPARE(int(r.size()), 1);
        QCOMPARE(r[0].user, QStringLiteral("O\u2019Brien \u20ac"));
    }
    void usageLogReviewTwo() {   // review: BOM with ';', a lone quote, a bad date keeps no rows, Windows-1252 beside U+FFFD text
        QTemporaryDir tmp;
        QDir().mkpath(ld::usage::logsDir(tmp.path()));
        QFile f(ld::usage::csvFile(tmp.path()));
        auto put = [&](const QByteArray& b) { QVERIFY(f.open(QIODevice::WriteOnly)); f.write(b); f.close(); };
        put("\xEF\xBB\xBFstart;user;log\r\n2027-01-02 09:00;Alice;a.jsonl\r\n");
        bool readable = false;
        QCOMPARE(int(ld::usage::read(tmp.path(), &readable).size()), 1);
        QVERIFY(readable);
        for (const QByteArray& b : {QByteArray("\""), QByteArray("\"\n")}) {
            put(b);
            ld::UsageRow n;
            n.start = n.end = QDateTime(QDate(2027, 1, 3), QTime(8, 0));
            n.log = "n.jsonl";
            QVERIFY(!ld::usage::upsert(tmp.path(), n));
        }
        put("start,end,log\n2027-01-02T09:00:00,,a.jsonl\n02/01/2027 09:00,,b.jsonl\n");
        QVERIFY(ld::usage::read(tmp.path(), &readable).isEmpty());
        QVERIFY(!readable);
        put("start;user;log\n2027-01-02 09:00;M\xFC" "ller \xEF\xBF\xBD;a.jsonl\n");
        QCOMPARE(ld::usage::read(tmp.path()).value(0).user, QStringLiteral("M\u00fcller \u00ef\u00bf\u00bd"));
    }
    void usageLogQuoteInsideACell() {   // review: a quote inside an unquoted cell is a character, not the start of a quoted cell
        QTemporaryDir tmp;
        QDir().mkpath(ld::usage::logsDir(tmp.path()));
        QFile f(ld::usage::csvFile(tmp.path()));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("start,user,log\n2027-01-02 09:00,Al\"ice,a.jsonl\n2027-01-02 10:00,Bo\"b,b.jsonl\n");
        f.close();
        const QVector<ld::UsageRow> r = ld::usage::read(tmp.path());
        QCOMPARE(int(r.size()), 2);
        QCOMPARE(r[0].user, QStringLiteral("Al\"ice"));
        QCOMPARE(r[1].log, QStringLiteral("b.jsonl"));
    }
    void usageLogEndUnreadableKept() {   // review: an end time that can't be read keeps the file as it is
        QTemporaryDir tmp;
        QDir().mkpath(ld::usage::logsDir(tmp.path()));
        QFile f(ld::usage::csvFile(tmp.path()));
        const QByteArray b = "start,end,log\n2027-01-02 09:00,02/01/2027 10:00,a.jsonl\n";
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(b);
        f.close();
        ld::UsageRow n;
        n.start = n.end = QDateTime(QDate(2027, 1, 3), QTime(8, 0));
        n.log = "n.jsonl";
        QVERIFY(!ld::usage::upsert(tmp.path(), n));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), b);
    }
};

QTEST_MAIN(TestFiles)
#include "test_files.moc"

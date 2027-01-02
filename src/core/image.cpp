#include "image.h"

#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QTransform>
#include <algorithm>
#include <cmath>

#include "younglaplace.h"

namespace ld {

double percentile(const GrayImage& im, double q) {
    std::vector<int> hist(256, 0);
    for (float v : im.px) ++hist[std::size_t(std::clamp(int(v), 0, 255))];
    const double target = q * double(im.px.size());
    double acc = 0;
    for (int i = 0; i < 256; ++i) {
        acc += hist[std::size_t(i)];
        if (acc >= target) return i + 0.5;
    }
    return 255;
}

GrayImage crop(const GrayImage& im, int x0, int y0, int w, int h) {
    x0 = std::clamp(x0, 0, im.w), y0 = std::clamp(y0, 0, im.h);
    w = std::clamp(w, 0, im.w - x0), h = std::clamp(h, 0, im.h - y0);
    GrayImage out(w, h);
    for (int y = 0; y < h; ++y)
        std::copy_n(im.px.begin() + long(std::size_t(y0 + y) * im.w + x0), w, out.px.begin() + long(std::size_t(y) * w));
    return out;
}

GrayImage gaussianBlur(const GrayImage& im, double sigma) {
    if (sigma <= 0.05 || im.empty()) return im;
    const int r = int(std::ceil(3 * sigma));
    std::vector<double> k(std::size_t(2 * r + 1));
    double sum = 0;
    for (int i = -r; i <= r; ++i) sum += k[std::size_t(i + r)] = std::exp(-0.5 * i * i / (sigma * sigma));
    for (double& v : k) v /= sum;
    GrayImage tmp(im.w, im.h), out(im.w, im.h);
    for (int y = 0; y < im.h; ++y)
        for (int x = 0; x < im.w; ++x) {
            double s = 0;
            for (int i = -r; i <= r; ++i) s += k[std::size_t(i + r)] * im.at(std::clamp(x + i, 0, im.w - 1), y);
            tmp.at(x, y) = float(s);
        }
    for (int y = 0; y < im.h; ++y)
        for (int x = 0; x < im.w; ++x) {
            double s = 0;
            for (int i = -r; i <= r; ++i) s += k[std::size_t(i + r)] * tmp.at(x, std::clamp(y + i, 0, im.h - 1));
            out.at(x, y) = float(s);
        }
    return out;
}

GrayImage fromQImage(const QImage& src) {
    if (src.format() == QImage::Format_Grayscale8) {
        GrayImage g(src.width(), src.height());
        for (int y = 0; y < src.height(); ++y) {
            const uchar* line = src.constScanLine(y);
            for (int x = 0; x < src.width(); ++x) g.at(x, y) = line[x];
        }
        return g;
    }
    const QImage im = src.convertToFormat(QImage::Format_RGB32);
    GrayImage g(im.width(), im.height());
    for (int y = 0; y < im.height(); ++y) {
        const auto* line = reinterpret_cast<const QRgb*>(im.constScanLine(y));
        for (int x = 0; x < im.width(); ++x)
            g.at(x, y) = float(0.299 * qRed(line[x]) + 0.587 * qGreen(line[x]) + 0.114 * qBlue(line[x]));
    }
    return g;
}

QImage toQImage(const GrayImage& g) {
    QImage im(g.w, g.h, QImage::Format_Grayscale8);
    for (int y = 0; y < g.h; ++y) {
        uchar* line = im.scanLine(y);
        for (int x = 0; x < g.w; ++x) line[x] = uchar(std::clamp(std::lround(g.at(x, y)), 0L, 255L));
    }
    return im;
}

namespace {
// The orientation tag (0x0112) in the first directory of a TIFF-structured EXIF block; 1 if it isn't there.
int tiffOrientation(const QByteArray& t) {
    if (t.size() < 8) return 1;
    const bool le = t.startsWith(QByteArray("II*\0", 4));   // little-endian, else big-endian
    if (!le && !t.startsWith(QByteArray("MM\0*", 4))) return 1;
    auto u16 = [&](qint64 i) -> unsigned {
        const auto* b = reinterpret_cast<const unsigned char*>(t.constData()) + i;
        return le ? b[0] | b[1] << 8 : b[0] << 8 | b[1];
    };
    auto u32 = [&](qint64 i) -> quint32 { return le ? u16(i) | quint32(u16(i + 2)) << 16 : quint32(u16(i)) << 16 | u16(i + 2); };
    const qint64 ifd = u32(4);
    if (ifd < 8 || ifd + 2 > t.size()) return 1;
    const unsigned n = u16(ifd);
    for (unsigned k = 0; k < n; ++k) {
        const qint64 e = ifd + 2 + 12 * qint64(k);
        if (e + 12 > t.size()) break;
        if (u16(e) == 0x0112 && u16(e + 2) == 3 && u32(e + 4) >= 1) {
            const unsigned o = u16(e + 8);
            return o >= 1 && o <= 8 ? int(o) : 1;
        }
    }
    return 1;
}
int exifBlockOrientation(const QByteArray& b) {   // with or without the "Exif\0\0" prefix
    return tiffOrientation(b.startsWith(QByteArray("Exif\0\0", 6)) ? b.mid(6) : b);
}

// JPEG: every APP1 segment before the image data, the first one holding EXIF counts (XMP may come first).
int jpegOrientation(QFile& f) {
    qint64 pos = 2;
    while (true) {
        f.seek(pos);
        QByteArray m = f.read(4);
        if (m.size() < 4 || uchar(m[0]) != 0xFF) return 1;
        const uchar kind = uchar(m[1]);
        if (kind == 0xFF) { ++pos; continue; }   // fill byte
        if (kind == 0xDA || kind == 0xD9) return 1;   // image data or the end: no EXIF before it
        if (kind == 0x01 || (kind >= 0xD0 && kind <= 0xD7)) { pos += 2; continue; }   // markers without a length
        const int len = uchar(m[2]) << 8 | uchar(m[3]);
        if (len < 2) return 1;
        if (kind == 0xE1) {
            const QByteArray seg = f.read(len - 2);
            if (seg.startsWith(QByteArray("Exif\0\0", 6))) return tiffOrientation(seg.mid(6));
        }
        pos += 2 + len;
    }
}

// PNG: the eXIf chunk (before or after the image data).
int pngOrientation(QFile& f) {
    qint64 pos = 8;
    while (true) {
        f.seek(pos);
        const QByteArray h = f.read(8);
        if (h.size() < 8) return 1;
        const quint32 len = quint32(uchar(h[0])) << 24 | uchar(h[1]) << 16 | uchar(h[2]) << 8 | uchar(h[3]);
        const QByteArray type = h.mid(4, 4);
        if (type == "eXIf") return len <= 1u << 24 ? exifBlockOrientation(f.read(len)) : 1;
        if (type == "IEND") return 1;
        pos += 12 + qint64(len);
    }
}

// WebP: the EXIF chunk of the RIFF file.
int webpOrientation(QFile& f) {
    qint64 pos = 12;
    while (true) {
        f.seek(pos);
        const QByteArray h = f.read(8);
        if (h.size() < 8) return 1;
        const quint32 len = uchar(h[4]) | uchar(h[5]) << 8 | uchar(h[6]) << 16 | quint32(uchar(h[7])) << 24;
        if (h.left(4) == "EXIF") return len <= 1u << 24 ? exifBlockOrientation(f.read(len)) : 1;
        pos += 8 + qint64(len) + (len & 1);
    }
}

// The orientation read here for JPEG, PNG and WebP (Qt reads only the first APP1 of a JPEG, and none in PNG or WebP);
// 0: another format, left to Qt (TIFF: its own orientation tag).
int ownOrientation(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return 0;
    const QByteArray head = f.read(12);
    if (head.startsWith("\xFF\xD8")) return jpegOrientation(f);
    if (head.startsWith("\x89PNG\r\n\x1A\n")) return pngOrientation(f);
    if (head.startsWith("RIFF") && head.mid(8, 4) == "WEBP") return webpOrientation(f);
    return 0;
}
}  // namespace

QImage readPicture(const QString& path) {
    QImageReader r(path);
    const int o = ownOrientation(path);
    r.setAutoTransform(o == 0);   // (JPEG, PNG, WebP: turned here, as the tag read above says)
    QImage im = r.read();
    if (im.isNull() || o <= 1) return im;
    const bool quarter = o >= 5;
    if (quarter) im = im.transformed(QTransform().rotate(90));   // a quarter turn clockwise (6), then mirrored for 5, 7, 8
    switch (o) {
    case 2: case 5: return im.mirrored(true, false);
    case 3: case 8: return im.mirrored(true, true);
    case 4: case 7: return im.mirrored(false, true);
    default: return im;
    }
}

int pictureOrientation(const QString& path) {
    if (const int o = ownOrientation(path); o > 0) return o;
    if (QImageReader::imageFormat(path).isEmpty()) return 1;
    switch (QImageReader(path).transformation()) {   // Qt's names for the eight EXIF orientations
    case QImageIOHandler::TransformationMirror: return 2;
    case QImageIOHandler::TransformationRotate180: return 3;
    case QImageIOHandler::TransformationFlip: return 4;
    case QImageIOHandler::TransformationFlipAndRotate90: return 5;
    case QImageIOHandler::TransformationRotate90: return 6;
    case QImageIOHandler::TransformationMirrorAndRotate90: return 7;
    case QImageIOHandler::TransformationRotate270: return 8;
    default: return 1;
    }
}

QSize pictureSize(const QString& path) {
    const QSize s = QImageReader(path).size();
    return pictureOrientation(path) >= 5 ? s.transposed() : s;
}

QPointF storedToShown(QPointF p, int o, QSize raw) {
    const double x = p.x(), y = p.y(), W1 = raw.width() - 1, H1 = raw.height() - 1;   // (pixel centres at integers)
    switch (o) {
    case 2: return {W1 - x, y};        // mirrored left to right
    case 3: return {W1 - x, H1 - y};   // half a turn
    case 4: return {x, H1 - y};        // mirrored top to bottom
    case 5: return {y, x};             // mirrored along the diagonal from the top left
    case 6: return {H1 - y, x};        // a quarter turn clockwise
    case 7: return {H1 - y, W1 - x};   // mirrored along the other diagonal
    case 8: return {y, W1 - x};        // a quarter turn anticlockwise
    default: return p;
    }
}

void synthGeometry(const SynthDrop& d, double* heightPx, double* baseHalfWidthPx, double* volumePx3) {
    const Profile p = sessile(d.bond, d.thetaDeg * M_PI / 180);
    const double b = d.apexRadiusPx;
    if (heightPx) *heightPx = p.Z.back() * b;
    if (baseHalfWidthPx) *baseHalfWidthPx = p.X.back() * b;
    if (volumePx3) *volumePx3 = p.V.back() * b * b * b;
}

GrayImage renderDrop(const SynthDrop& d) {
    const Profile p = sessile(d.bond, d.thetaDeg * M_PI / 180, 0.001);
    const double b = d.apexRadiusPx, H = p.Z.back() * b;
    const double t = d.tiltDeg * M_PI / 180, ct = std::cos(t), st = std::sin(t);
    const double cn = std::cos(d.needleTiltDeg * M_PI / 180), sn = std::sin(d.needleTiltDeg * M_PI / 180);
    constexpr int ss = 4;                                   // 4×4 supersampling
    GrayImage im(d.width, d.height);
    for (int y = 0; y < d.height; ++y)
        for (int x = 0; x < d.width; ++x) {
            int darkN = 0;
            for (int j = 0; j < ss; ++j)
                for (int i = 0; i < ss; ++i) {
                    const double dx = x - 0.5 + (i + 0.5) / ss - d.centerX, dy = y - 0.5 + (j + 0.5) / ss - d.baselineY;
                    const double u = dx * ct + dy * st;          // along the baseline
                    const double v = dx * st - dy * ct;          // height above the baseline
                    bool dark = v < 0;                           // substrate
                    if (!dark && v <= H) {
                        double xr;
                        if (p.atDepth((H - v) / b, &xr) && std::abs(u) <= xr * b) dark = true;
                    }
                    if (!dark && d.needle) {
                        const double up = v - H - d.needleGapPx, side = u - d.needleOffsetPx;   // from the lowest point
                        const double along = up * cn + side * sn - d.needleDropletPx, off = side * cn - up * sn - d.needleBendPx * along * along / 9e4;
                        dark = (std::abs(off) <= d.needleWidthPx / 2 && along >= 0) || std::hypot(side, up - d.needleDropletPx) < d.needleDropletPx;
                    }
                    darkN += dark;
                }
            const double f = double(darkN) / (ss * ss);
            im.at(x, y) = float(d.background + f * (d.dark - d.background));
        }
    GrayImage out = gaussianBlur(im, d.blurPx);
    if (d.noise > 0) {                                      // portable noise (std distributions differ per library)
        std::uint32_t s = d.seed * 2654435761u + 12345u;
        auto uni = [&s] {
            s = s * 1664525u + 1013904223u;
            return (s + 0.5) / 4294967296.0;
        };
        for (float& v : out.px) v = float(v + d.noise * std::sqrt(-2 * std::log(uni())) * std::cos(2 * M_PI * uni()));
    }
    return out;
}

}  // namespace ld

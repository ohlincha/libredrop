// Pictures with an EXIF orientation, written by the tests: the picture as it is meant to be seen is stored turned
// or mirrored the way the tag (1 to 8, numbered as in the EXIF standard) undoes, as cameras and phones store them.
#pragma once
#include <algorithm>
#include <cmath>
#include <QBuffer>
#include <QFile>
#include <QImage>
#include <QImageWriter>

#include "core/image.h"

// The picture as stored for orientation o, from the picture as shown.
inline ld::GrayImage storedFor(const ld::GrayImage& shown, int o) {
    const bool quarter = o >= 5;
    const int W = quarter ? shown.h : shown.w, H = quarter ? shown.w : shown.h;
    ld::GrayImage raw(W, H);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            const QPointF p = ld::storedToShown(QPointF(x, y), o, QSize(W, H));
            raw.at(x, y) = shown.at(int(std::lround(p.x())), int(std::lround(p.y())));
        }
    return raw;
}

// The EXIF block (TIFF structure) holding only the orientation tag (0x0112).
inline QByteArray exifTiff(int o) {
    QByteArray tiff("MM\x00\x2A\x00\x00\x00\x08", 8);   // big-endian, first IFD at 8
    tiff += QByteArray("\x00\x01", 2);                  // one entry: orientation, SHORT, 1 value
    tiff += QByteArray("\x01\x12\x00\x03\x00\x00\x00\x01", 8) + char(0) + char(o) + QByteArray(2, 0);
    tiff += QByteArray(4, 0);                           // no next IFD
    return tiff;
}

inline QByteArray jpegSegment(char kind, const QByteArray& payload) {
    const int len = int(payload.size()) + 2;
    return QByteArray(1, char(0xFF)) + kind + char(len >> 8) + char(len & 0xFF) + payload;
}

inline quint32 crc32Of(const QByteArray& d) {   // as PNG chunks have it
    quint32 c = 0xFFFFFFFFu;
    for (char ch : d) {
        c ^= uchar(ch);
        for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    }
    return c ^ 0xFFFFFFFFu;
}

inline QByteArray exifLe32(quint32 v) {
    QByteArray r(4, 0);
    for (int i = 0; i < 4; ++i) r[i] = char(v >> (8 * i));
    return r;
}
inline QByteArray exifBe32(quint32 v) {
    QByteArray r = exifLe32(v);
    std::reverse(r.begin(), r.end());
    return r;
}

// A WebP file turned into the extended format (VP8X) with an EXIF chunk holding the orientation tag.
inline QByteArray webpWithExif(QByteArray data, int o, int w, int h) {
    if (data.mid(12, 4) == "VP8X") data[20] = char(data[20] | 0x08);   // EXIF flag
    else {
        QByteArray x("VP8X", 4);
        x += exifLe32(10) + char(0x08) + QByteArray(3, 0);
        x += exifLe32(quint32(w - 1)).left(3) + exifLe32(quint32(h - 1)).left(3);
        data.insert(12, x);
    }
    const QByteArray exif = exifTiff(o);
    data += QByteArray("EXIF", 4) + exifLe32(quint32(exif.size())) + exif + (exif.size() % 2 ? QByteArray(1, 0) : QByteArray());
    data.replace(4, 4, exifLe32(quint32(data.size() - 8)));
    return data;
}

// The stored picture with the orientation tag, in one of the formats that carry EXIF:
//   "jpg"      a JPEG with an APP1 segment holding only the tag, right after SOI
//   "jpg-xmp"  the same with an XMP APP1 segment before the EXIF one
//   "png"      a PNG with an eXIf chunk after IHDR
//   "webp"     a lossless WebP (extended format) with an EXIF chunk; false if Qt cannot write WebP
inline bool writeOriented(const QString& path, const ld::GrayImage& shown, int o, const QByteArray& format = "jpg") {
    const QImage raw = ld::toQImage(storedFor(shown, o));
    const bool jpeg = format.startsWith("jpg");
    QBuffer b;
    b.open(QIODevice::WriteOnly);
    QImageWriter w(&b, jpeg ? QByteArray("jpeg") : format);   // (one type for MSVC)
    w.setQuality(jpeg ? 95 : 100);   // (WebP 100: lossless)
    if (!w.write(raw)) return false;
    QByteArray data = b.data();
    if (jpeg) {
        QByteArray app1 = jpegSegment(char(0xE1), QByteArray("Exif\0\0", 6) + exifTiff(o));
        if (format == "jpg-xmp")
            app1.prepend(jpegSegment(char(0xE1), QByteArray("http://ns.adobe.com/xap/1.0/\0", 29) + "<x:xmpmeta xmlns:x=\"adobe:ns:meta/\"/>"));
        data.insert(2, app1);
    } else if (format == "png") {
        const QByteArray body = QByteArray("eXIf") + exifTiff(o);
        data.insert(8 + 25, exifBe32(quint32(body.size() - 4)) + body + exifBe32(crc32Of(body)));   // after the signature and IHDR
    } else if (format == "webp") {
        data = webpWithExif(data, o, raw.width(), raw.height());
    } else {
        return false;
    }
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

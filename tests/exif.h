// Pictures with an EXIF orientation, written by the tests: the picture as it is meant to be seen is stored turned
// or mirrored the way the tag (1 to 8, numbered as in the EXIF standard) undoes, as cameras and phones store them.
#pragma once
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

// A JPEG of the stored picture with an APP1 segment holding only the orientation tag (0x0112), right after SOI.
inline bool writeOriented(const QString& path, const ld::GrayImage& shown, int o) {
    QBuffer b;
    b.open(QIODevice::WriteOnly);
    QImageWriter w(&b, "jpeg");
    w.setQuality(95);
    if (!w.write(ld::toQImage(storedFor(shown, o)))) return false;
    QByteArray jpeg = b.data();
    QByteArray tiff("MM\x00\x2A\x00\x00\x00\x08", 8);   // big-endian, first IFD at 8
    tiff += QByteArray("\x00\x01", 2);                  // one entry: orientation, SHORT, 1 value
    tiff += QByteArray("\x01\x12\x00\x03\x00\x00\x00\x01", 8) + char(0) + char(o) + QByteArray(2, 0);
    tiff += QByteArray(4, 0);                           // no next IFD
    const QByteArray payload = QByteArray("Exif\0\0", 6) + tiff;
    const int len = int(payload.size()) + 2;
    const QByteArray app1 = QByteArray("\xFF\xE1", 2) + char(len >> 8) + char(len & 0xFF) + payload;
    jpeg.insert(2, app1);
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(jpeg) == jpeg.size();
}

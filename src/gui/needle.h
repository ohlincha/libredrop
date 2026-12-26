#pragma once
// Scale from the needle: its outer diameter is a setting (measured once with a micrometer; the lab's needle:
// 0.4745 mm), and LibreDrop measures the needle's width in pixels itself, in the live image and in every recording
// it opens: px/mm = width / diameter. 0 mm: not used (the scale is entered by hand).
#include <QSettings>
#include <algorithm>
#include <cmath>
#include <vector>

#include "core/image.h"
#include "core/pendant.h"
#include "core/video.h"

inline double needleDiameterMm() { return QSettings().value(QStringLiteral("needleMm"), 0.4745).toDouble(); }
inline void setNeedleDiameterMm(double mm) { QSettings().setValue(QStringLiteral("needleMm"), mm); }

// The needle's width in px in one frame (NaN if no needle comes down from the top edge). bottom: rows below are
// left out (the surface and the drop on it), or -1 for the whole frame.
inline double needleWidthPx(const ld::GrayImage& g, int bottom = -1) {
    if (g.empty()) return std::nan("");
    const int h = bottom > 20 && bottom < g.h ? bottom : g.h;
    const ld::PendantResult r = ld::analyzePendant(ld::crop(g, 0, 0, g.w, h), {});
    if (h > 17 && r.needleWidthPx > 2) {   // a drop cut off at the top gets wider from the first row on, fastest there; a needle does not
        const double T = 0.5 * (ld::percentile(g, 0.02) + ld::percentile(g, 0.98));
        auto dark = [&](int y) { int n = 0; for (int x = 0; x < g.w; ++x) n += g.at(x, y) < T; return double(n); };
        const double first = dark(8) - dark(0), then = dark(16) - dark(8);
        if (first > 2.5 && first >= then - 1) return std::nan("");
    }
    return r.needleWidthPx > 2 ? r.needleWidthPx : std::nan("");
}

// The needle's width in a recording: the median over frames spread over it (NaN if not found in most of them).
inline double needleWidthInVideo(const QString& path, const ld::VideoInfo& info, int samples = 7) {
    const int n = int(info.times.size());
    if (n == 0) return std::nan("");
    std::vector<double> w;
    for (int k = 0; k < samples; ++k) {
        ld::GrayImage g;
        QString err;
        if (!ld::readFrameAt(path, info, std::min(n - 1, k * n / samples), &g, &err)) continue;
        const double px = needleWidthPx(g, g.h / 2);   // the upper half: the needle, not the drop on the sample
        if (std::isfinite(px)) w.push_back(px);
    }
    if (int(w.size()) * 2 < samples) return std::nan("");
    std::nth_element(w.begin(), w.begin() + long(w.size() / 2), w.end());
    return w[w.size() / 2];
}

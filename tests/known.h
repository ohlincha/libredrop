// Pictures of drops calculated from the Young-Laplace equation, with everything known: angle at each side, volume,
// base width; with a needle, liquid climbing it, tilt, mirror image, blur, noise, uneven light, a cut at the frame's edge.
#pragma once
#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

#include "core/image.h"
#include "core/younglaplace.h"
#include "noise.h"

struct KnownDrop {
    double left = 90, right = 90;            // contact angles, degrees
    double bond = 0.1, half = 100;           // Bond number at the apex; the widest half width, px
    int width = 640, height = 480;
    double x0 = 320.3, baseY = 380.4;        // the middle of the base
    double tilt = 0;                         // degrees, positive: right side lower
    double needle = 0, climb = 0;            // needle in the drop: its width, how high the liquid climbs it (px)
    bool freeNeedle = false;                 // the needle hangs above the drop instead
    bool mirror = false;                     // light surface with the drop's mirror image
    double strength = 1, shade = 0, line = 0;   // of the mirror image (part of the drop's contrast); light lost on the surface (part); a line along the surface's edge (grey levels)
    double dust = 0, dustX = 0;              // a dark grain beside the drop: radius, where (px from the middle of the base)
    double stage = 12;                       // rows of dark stage at the bottom of the picture
    double blur = 1, noise = 1, uneven = 0;  // px, grey levels, light lost at one side (part)
    double stageTilt = 0;                    // of the dark stage below a reflecting surface, degrees
    double spot = 0, spotV = 0;              // the light seen through the middle of a clear drop: radius, how far above the widest row (parts of the half width)
    double fall = 0;                         // light lost from the top of the picture to its bottom (part)
    unsigned seed = 1;
    // calculated by draw():
    double volume = 0, base = 0, high = 0;   // px³, px, px
};

inline ld::GrayImage draw(KnownDrop& d) {
    using namespace ld;
    struct Side { std::vector<double> w, top; double foot; } side[2];   // half width at each 1/4 px above the surface; top at each px beside the axis
    double h = 0;
    d.volume = d.base = 0;
    for (int s = 0; s < 2; ++s) {            // (both halves have one height)
        const Profile pr = sessile(d.bond, (s ? d.right : d.left) * M_PI / 180, 0.001);
        const double k = s ? h / pr.Z.back() : d.half / *std::max_element(pr.X.begin(), pr.X.end());
        if (!s) h = pr.Z.back() * k;
        Side& o = side[s];
        o.foot = pr.X.back() * k, o.w.assign(std::size_t(h * 4) + 2, 0);
        for (std::size_t i = 0; i < o.w.size(); ++i) {
            double x = 0;
            pr.atDepth(std::clamp((h - double(i) / 4) / k, 0.0, pr.Z.back()), &x);
            o.w[i] = x * k;
        }
        for (std::size_t i = 0; i < pr.X.size() && pr.phi[i] < M_PI / 2; ++i)
            while (double(o.top.size()) <= pr.X[i] * k) o.top.push_back(h - pr.Z[i] * k);
        d.volume += 0.5 * pr.V.back() * k * k * k, d.base += o.foot;
    }
    d.high = h;
    const double shift = 0.5 * (side[0].foot - side[1].foot);   // the apex, beside the middle of the base
    const double ca = std::cos(d.tilt * M_PI / 180), sa = std::sin(d.tilt * M_PI / 180);
    auto inDrop = [&](double u, double v) {
        if (v < 0) return false;
        const double x = std::abs(u - shift);
        const Side& o = side[u > shift];
        if (v < h) {
            const double f = v * 4;
            const std::size_t i = std::size_t(f);
            if (i + 1 < o.w.size() && x < o.w[i] + (f - double(i)) * (o.w[i + 1] - o.w[i])) return true;
        }
        if (d.needle > 0 && !d.freeNeedle && d.climb > 0 && x >= d.needle / 2 && std::size_t(x) + 1 < o.top.size()) {
            const double t = o.top[std::size_t(x)];
            return v > t - 1 && v < t + d.climb * std::exp(-(x - d.needle / 2) / (0.7 * d.climb));
        }
        return false;
    };
    GrayImage im(d.width, d.height);
    const double nx = d.x0 + shift * ca + h * sa, st = std::tan(d.stageTilt * M_PI / 180);
    double widest = 0;                       // height of the widest row
    for (std::size_t i = 0, w = 0; i < side[0].w.size(); ++i)
        if (side[0].w[i] > side[0].w[w]) w = i, widest = double(i) / 4;
    for (int y = 0; y < d.height; ++y)
        for (int x = 0; x < d.width; ++x) {
            double dark = 0;
            for (int j = 0; j < 9; ++j) {
                const double px = x + (j % 3 - 1) / 3.0 - d.x0, py = y + (j / 3 - 1) / 3.0 - d.baseY;
                const double u = px * ca + py * sa, v = px * sa - py * ca;
                const bool staged = y > d.height - d.stage + (x - d.width / 2) * st;
                const bool below = v < 0 && d.mirror && !staged, grain = d.dust > 0 && std::hypot(u - d.dustX, std::abs(v) - d.dust) < d.dust;
                bool in = v < 0 ? (!d.mirror || staged) : grain || inDrop(u, v);
                if (d.spot > 0 && std::hypot(u - shift, v - widest - d.spotV * d.half) < d.spot * d.half) in = false;
                if (d.needle > 0 && std::abs(px + d.x0 - nx) < d.needle / 2)   // (upright)
                    in |= d.freeNeedle ? v > h + 30 : v > 0.6 * h;
                if (below && !in) dark += grain || inDrop(u, -v) ? 1 - (1 - d.strength) * (1 - d.shade) : d.shade;
                else dark += in;
                if (d.line != 0 && !in && std::abs(v) < 1.5) dark = std::clamp(dark - d.line / 190, dark > 0.5 ? dark - 0.5 : 0.0, dark + 1);
            }
            im.at(x, y) = float(210 - 190 * dark / 9.0);
        }
    im = gaussianBlur(im, d.blur);
    std::mt19937 rng(d.seed * 31u + 5u);
    Normal n(0, d.noise);
    for (int y = 0; y < d.height; ++y)
        for (int x = 0; x < d.width; ++x) im.at(x, y) = float(std::clamp(im.at(x, y) * (1 - d.uneven * x / d.width) * (1 - d.fall * y / d.height) + n(rng), 0.0, 255.0));
    return im;
}

struct KnownPendant {
    double beta = -0.3, b = 100, neck = 0.8; // apex radius px; the tip where the outline has narrowed to this part of its widest
    double beyond = 0;                       // > 1: below the waist instead, where it is this much wider than the waist
    double blur = 1, noise = 1.5, straight = 90;   // straight: length of the needle in the picture
    double gap = 0;                          // > 0: a dark sample this far below the drop
    unsigned seed = 7;
    double needle = 0, tipY = 0, apexY = 0, volume = 0;   // calculated
};

inline ld::GrayImage draw(KnownPendant& d) {
    using namespace ld;
    const Profile pr = integrate(d.beta, M_PI - 1e-4, 0.001, 12);
    std::size_t m = 0, t;
    while (m + 1 < pr.X.size() && pr.phi[m] < M_PI / 2) ++m;
    t = m;
    if (d.beyond > 1) {
        while (t + 1 < pr.X.size() && pr.X[t + 1] <= pr.X[t]) ++t;
        const double waist = pr.X[t];
        while (t + 1 < pr.X.size() && pr.X[t] < d.beyond * waist && pr.phi[t] > 0.2) ++t;
    } else {
        while (t + 1 < pr.X.size() && pr.X[t] > d.neck * pr.X[m] && pr.X[t + 1] <= pr.X[t]) ++t;
    }
    const double z = pr.Z[t], r = pr.X[t] * d.b;
    const int w = int(2.6 * std::max(pr.X[m], pr.X[t]) * d.b) + 60, h = int(z * d.b + d.straight) + 50 + int(d.gap);
    const double x0 = w / 2.0 + 0.3;
    d.apexY = h - 40.4 - d.gap, d.tipY = d.apexY - z * d.b, d.needle = 2 * r, d.volume = pr.V[t] * std::pow(d.b, 3);
    GrayImage im(w, h);
    for (int y = 0; y < h; ++y) {
        double half[4];
        for (int j = 0; j < 4; ++j) {
            const double py = y - 0.375 + 0.25 * j, q = (d.apexY - py) / d.b;
            double x = 0;
            half[j] = py < d.tipY ? r : q >= 0 && pr.atDepth(q, &x) ? x * d.b : 0;
        }
        for (int x = 0; x < w; ++x) {
            double dark = d.gap > 0 && y >= d.apexY + d.gap;
            for (double e : half) dark += std::clamp(e - std::abs(x - x0) + 0.5, 0.0, 1.0) / 4;
            im.at(x, y) = float(220 - 195 * dark);
        }
    }
    im = gaussianBlur(im, d.blur);
    std::mt19937 rng(d.seed * 31u + 5u);
    Normal n(0, d.noise);
    for (float& g : im.px) g = float(g + n(rng));
    return im;
}

// A drop in the air, falling: an ellipsoid.
struct KnownFree {
    double a = 80, b = 80;                   // half width, half height, px
    double x0 = 320.3, y0 = 230.4;
    double sample = 0;                       // rows of dark sample at the bottom of the picture
    double needle = 0;                       // width of the needle above it
    double blur = 1, noise = 1.5;
    unsigned seed = 9;
};

inline ld::GrayImage draw(const KnownFree& d) {
    ld::GrayImage im(640, 480);
    for (int y = 0; y < im.h; ++y)
        for (int x = 0; x < im.w; ++x) {
            double dark = 0;
            for (int j = 0; j < 9; ++j) {
                const double u = x + (j % 3 - 1) / 3.0 - d.x0, v = y + (j / 3 - 1) / 3.0 - d.y0;
                dark += std::hypot(u / d.a, v / d.b) < 1 || y >= im.h - d.sample || (std::abs(u) < d.needle / 2 && v < -d.b - 25);
            }
            im.at(x, y) = float(210 - 190 * dark / 9);
        }
    im = ld::gaussianBlur(im, d.blur);
    std::mt19937 rng(d.seed * 31u + 5u);
    Normal n(0, d.noise);
    for (float& g : im.px) g = float(g + n(rng));
    return im;
}

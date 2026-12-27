#include "mirror.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>

#include "scene.h"

namespace ld {
namespace {

constexpr double kDeg = 180 / M_PI;

// means over f x f pixels
GrayImage shrink(const GrayImage& im, int f) {
    if (f <= 1) return im;
    GrayImage o(im.w / f, im.h / f);
    for (int y = 0; y < o.h; ++y)
        for (int x = 0; x < o.w; ++x) {
            double s = 0;
            for (int j = 0; j < f; ++j)
                for (int i = 0; i < f; ++i) s += im.at(x * f + i, y * f + j);
            o.at(x, y) = float(s / (f * f));
        }
    return o;
}

struct Fold {
    const GrayImage& im;                 // shrunk
    std::vector<char> skip;              // columns with a needle
    double x0, x1, top;                  // the drop's columns with a margin; its top
    double bottom;                       // the last row that shows anything of the surface

    struct Score { double misfit = 1, slope = 0, hidden = 0; };   // (0: the same picture; about 1: nothing alike; hidden: the part of it for what the end hides)
    // how unlike the two sides of the line through (xc, y) are
    Score at(double y, double angle) const {
        const double xc = 0.5 * (x0 + x1), ca = std::cos(angle), sa = std::sin(angle), high = y - top;
        const double half = 0.5 * (x1 - x0), lean = std::abs(sa - stage * ca) * half;
        const double D = std::min({1.12 * high + 3, (bottom - y - lean) / std::max(0.1, ca + stage * sa), y - std::abs(sa) * half - 1});   // (along the fold, down to a tilted stage)
        if (high < 4 || D < std::max(4.0, 0.25 * high)) return {};
        const double du = std::max(1.0, 2 * half / 90), dv = std::max(1.0, D / 70);
        double n = 0, a = 0, b = 0, aa = 0, bb = 0, ab = 0;
        for (double v = std::max(1.0, 3.0 / scale); v <= D; v += dv)
            for (double u = -half; u <= half; u += du) {
                const double px = xc + u * ca, py = y + u * sa, ax = px + v * sa, ay = py - v * ca, bx = px - v * sa, by = py + v * ca;
                if (ax < 0 || bx < 0 || ax > im.w - 1.001 || bx > im.w - 1.001 || ay < 0 || by < 0 || ay > im.h - 1.001 || by > im.h - 1.001) continue;
                if (skip[std::size_t(ax)]) continue;
                const double p = value(ax, ay), q = value(bx, by);
                ++n, a += p, b += q, aa += p * p, bb += q * q, ab += p * q;
            }
        if (n < 100) return {};
        const double va = aa - a * a / n, vb = bb - b * b / n, c = ab - a * b / n;
        if (va / n < 100 || c <= 0) return {};
        const double slope = c / va;
        if (slope < 0.05 || slope * std::sqrt(va / n) < 2.5) return {};   // (no more than noise below the line)
        // What is left between the halves, against the drop's own contrast (a light mirror image is noisy, not wrong), a little
        // of what is left against the lower half's, and a little for what the picture's end hides.
        const double left = 1 - c * c / (va * vb);
        if (left > 0.5) return {};
        const double hidden = 0.05 * std::max(0.0, 1 - D / high);
        return {left * vb / va + 0.02 * left + hidden, slope, hidden};
    }
    double stage = 0;                    // slope of the stage's edge
    double scale = 1;                    // pixels of the picture per pixel here
    double value(double x, double y) const {
        const int i = int(x), j = int(y);
        const double f = x - i, g = y - j;
        return (1 - g) * ((1 - f) * im.at(i, j) + f * im.at(i + 1, j)) + g * ((1 - f) * im.at(i, j + 1) + f * im.at(i + 1, j + 1));
    }
};

}  // namespace

MirrorLine findMirrorLine(const GrayImage& full, double T, const Baseline* before) {
    MirrorLine out;
    // what is dark right across at the bottom (the stage) shows no mirror image
    int bottom = full.h;
    for (int y = full.h - 1; y > 0; --y) {
        int n = 0;
        for (int x = 0; x < full.w; ++x) n += full.at(x, y) < T;
        if (n < 0.85 * full.w) break;
        bottom = y;
    }
    if (bottom < full.h) bottom -= 3;   // (its blurred edge)
    // a tilted stage: along its edge
    double lean = 0;
    std::vector<int> end(std::size_t(full.w), bottom);   // of what is looked at, in each column
    if (const Baseline stage = darkEdge(full, T); stage.found && !stage.oneSide && std::abs(std::tan(stage.angle)) * full.w > 4) {
        lean = std::tan(stage.angle), bottom = 0;
        for (int x = 0; x < full.w; ++x) end[std::size_t(x)] = std::clamp(int(stage.p0.y + lean * (x - stage.p0.x)) - 3, 0, full.h), bottom = std::max(bottom, end[std::size_t(x)]);
    }
    if (bottom < 30) return out;
    GrayImage up = full;
    for (int x = 0; x < full.w; ++x)
        for (int y = end[std::size_t(x)]; y < full.h; ++y) up.at(x, y) = float(T + 1);
    std::vector<char> needle(std::size_t(full.w), 0);
    for (int x = 0; x < full.w; ++x)
        if (full.at(x, 0) < T)
            for (int k = std::max(0, x - 4); k <= std::min(full.w - 1, x + 4); ++k) needle[std::size_t(k)] = 1;
    std::vector<int> lab;
    std::vector<Blob> blobs;
    std::map<int, int> size;
    const Blob* drop = nullptr;
    auto look = [&] {   // the drop: the largest dark thing beside the needle's columns
        blobs = labelDark(up, T, &lab);
        size.clear(), drop = nullptr;
        for (int y = 0; y < bottom; ++y)
            for (int x = 0; x < full.w; ++x)
                if (const int id = lab[std::size_t(y) * full.w + x]; id && !needle[std::size_t(x)]) ++size[id];
        for (const Blob& b : blobs)
            if (size.count(b.id) && (!drop || size[b.id] > size[drop->id])) drop = &b;
        return drop && size[drop->id] >= 150;
    };
    if (!look()) return out;
    if (drop->x0 == 0 || drop->x1 == full.w - 1) {   // joined to the picture's edge by a thin dark line along the surface? without it
        for (int x = 0; x < full.w; ++x)
            for (int y = 0, from = -1; y <= bottom; ++y) {
                const bool dark = y < bottom && up.at(x, y) < T;
                if (dark && from < 0) from = y;
                if (dark || from < 0) continue;
                if (y - from < 10) for (int k = from; k < y; ++k) up.at(x, k) = float(T + 1);
                from = -1;
            }
        if (!look()) return out;
    }
    int l = full.w, r = -1, top = full.h, last = 0;
    for (int y = drop->y0; y <= drop->y1; ++y)
        for (int x = drop->x0; x <= drop->x1; ++x)
            if (lab[std::size_t(y) * full.w + x] == drop->id && !needle[std::size_t(x)])
                l = std::min(l, x), r = std::max(r, x), top = std::min(top, y), last = std::max(last, y);
    if (top < 6 && 1.0 * std::count(needle.begin(), needle.end(), 1) > 0.5 * (r - l)) return out;   // (cut off at the top: half of it is missing)
    if (r - l < 15 || last - top < 6 || l <= 0 || r >= full.w - 1) return out;

    if (lean != 0) bottom = end[std::size_t((l + r) / 2)];   // (from here on: below the drop)
    const double w = r - l + 1;
    const int f = std::max(1, int(std::min(w / 60, (last - top) / 25.0)));
    const GrayImage small = shrink(full, f), soft = f > 1 ? full : gaussianBlur(full, 1.0);
    auto fold = [&](const GrayImage& g, int k) {
        Fold o{g, std::vector<char>(std::size_t(g.w) + 2, 0), std::max(1.0, (l - 0.35 * w) / k), std::min(g.w - 2.0, (r + 0.35 * w) / k), double(top) / k, double(bottom) / k};
        if (lean != 0)   // (the stage's depth below the middle of what is folded, which the picture's side can move)
            o.bottom = double(end[std::size_t(std::clamp(int(std::lround(0.5 * (o.x0 + o.x1) * k)), 0, full.w - 1))]) / k;
        for (int x = 0; x < full.w; ++x)
            if (needle[std::size_t(x)]) o.skip[std::size_t(x / k)] = 1;
        o.scale = k, o.stage = lean;
        return o;
    };
    const Fold coarse = fold(small, f), fine = fold(f > 1 ? full : soft, 1);
    // every line, level or tilted up to 5 degrees
    double y0 = top + 5, y1 = std::min(bottom - 5.0, last + 6.0);
    int t0 = -5, t1 = 5;
    if (before) {
        const double y = before->p0.y + std::tan(before->angle) * (0.5 * (fine.x0 + fine.x1) - before->p0.x), t = before->angle * kDeg;
        y0 = std::max(y0, y - 3 * f - 1), y1 = std::min(y1, y + 3 * f + 1);
        t0 = std::max(-5, int(std::floor(t))), t1 = std::min(5, int(std::ceil(t)));
    }
    struct Try { double y, angle, misfit; };
    std::vector<Try> tries;
    for (double y = y0; y <= y1; y += f) {
        Try best{y, 0, 1};
        for (int t = t0; t <= t1; ++t)
            if (const double m = coarse.at(y / f, t / kDeg).misfit; m < best.misfit) best = {y, t / kDeg, m};
        tries.push_back(best);
    }
    // each place where the halves are more alike than beside it, to a fraction of a pixel
    std::vector<Try> places;
    for (std::size_t i = 0; i < tries.size(); ++i) {
        const Try& t = tries[i];
        if (t.misfit > 0.2 || (i && tries[i - 1].misfit < t.misfit) || (i + 1 < tries.size() && tries[i + 1].misfit <= t.misfit)) continue;
        places.push_back(t);
    }
    std::sort(places.begin(), places.end(), [](const Try& a, const Try& b) { return a.misfit < b.misfit; });
    if (places.empty()) return out;
    if (places.size() > 4) places.resize(4);
    for (Try& best : places) {
        best.misfit = fine.at(best.y, best.angle).misfit;
        for (double dy = std::max(1.0, f / 2.0), da = 0.5 / kDeg; dy > 0.04; dy /= 2, da /= 2)
            for (bool moved = true; moved;) {
                moved = false;
                for (const auto& [p, q] : {std::pair{dy, 0.0}, {-dy, 0.0}, {0.0, da}, {0.0, -da}}) {
                    if (std::abs(best.angle + q) > 6 / kDeg) continue;
                    if (const double m = fine.at(best.y + p, best.angle + q).misfit; m < best.misfit - 1e-7) best = {best.y + p, best.angle + q, m}, moved = true;
                }
            }
    }
    const Try best = *std::min_element(places.begin(), places.end(), [](const Try& a, const Try& b) { return a.misfit < b.misfit; });
    if (best.misfit > 0.1) return out;
    // beside the mirror image the surface shows the backlight: light at both sides (a dark sample is not)
    for (int side : {0, 1}) {
        int light = 0, n = 0;
        const double x0 = side ? r + 0.08 * w + 3 : l - 0.34 * w - 3, deep = std::min(0.5 * (best.y - top), bottom - best.y - 2);
        for (double x = x0; x < x0 + 0.26 * w; x += 2)
            for (double v = 4; v <= std::max(8.0, deep); v += 1) {
                const double y = best.y + v + std::tan(best.angle) * (x - 0.5 * (fine.x0 + fine.x1));
                if (x < 1 || x > full.w - 2 || y < 1 || y > full.h - 2 || (lean != 0 && y >= end[std::size_t(x)])) continue;
                ++n, light += fine.value(x, y) >= T;
            }
        if (n > 20 && light < 0.7 * n) return out;
    }
    out.found = true, out.angle = best.angle, out.misfit = best.misfit - fine.at(best.y, best.angle).hidden;   // (hidden: for the choice between lines only)
    out.p0 = {0.5 * (fine.x0 + fine.x1), best.y};
    out.width = w;
    out.strength = fine.at(best.y, best.angle).slope;
    std::vector<double> steps;   // (columns well inside the drop)
    for (double x = l + 0.25 * w; x < l + 0.75 * w; ++x) {
        const double y = best.y + std::tan(best.angle) * (x - out.p0.x);
        if (y < 12 || y > full.h - 13 || needle[std::size_t(x)]) continue;
        double d = 0;
        for (int k = 5; k < 10; ++k) d += (fine.value(x, y + k) - fine.value(x, y - k)) / 5;
        steps.push_back(d);
    }
    if (steps.size() > 8) {
        std::nth_element(steps.begin(), steps.begin() + long(steps.size() / 4), steps.end());   // (in three quarters of them)
        out.step = steps[steps.size() / 4];
    }
    // the surface's edge beside the drop, the same way at both sides: a change of brightness, or a line
    double edge[2][2];
    for (int s = 0; s < 2; ++s) {
        double m[3] = {0, 0, 0};
        int n = 0;
        const double sa = std::tan(best.angle), x0 = s ? r + 0.08 * w + 3 : l - 0.34 * w - 3;
        for (double x = x0; x < x0 + 0.26 * w; ++x) {
            const double y = best.y + sa * (x - out.p0.x);
            if (x < 1 || x > full.w - 2 || y < 9 || y > full.h - 10) continue;
            ++n;
            for (int k = 0; k < 4; ++k) m[0] += fine.value(x, y - 4 - k) / 4, m[2] += fine.value(x, y + 4 + k) / 4;
            for (int k = -1; k < 2; ++k) m[1] += fine.value(x, y + k) / 3;
        }
        edge[s][0] = n > 5 ? (m[2] - m[0]) / n : 0, edge[s][1] = n > 5 ? (m[1] - 0.5 * (m[0] + m[2])) / n : 0;
    }
    for (int k = 0; k < 2; ++k)
        if (edge[0][k] * edge[1][k] > 0) out.beside = std::max(out.beside, std::min(std::abs(edge[0][k]), std::abs(edge[1][k])));
    const double enough = 1.5 * best.misfit + 0.004;
    for (double d = 0.5; d <= 6; d += 0.5) {   // near it
        if (fine.at(best.y + d, best.angle).misfit < enough) out.high = std::max(out.high, d);
        if (fine.at(best.y - d, best.angle).misfit < enough) out.low = std::min(out.low, -d);
    }
    std::copy(tries.begin(), tries.end(), std::back_inserter(places));   // and anywhere else
    for (const Try& t : places)
        if (const double d = t.y - best.y; std::abs(d) > 6 && t.misfit < enough && fine.at(t.y, t.angle).misfit < enough) out.low = std::min(out.low, d), out.high = std::max(out.high, d);
    return out;
}

}  // namespace ld

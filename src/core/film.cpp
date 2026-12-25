#include "film.h"

#include <Eigen/Dense>
#include <QtGlobal>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ld {

namespace {

constexpr double kDeg = 180.0 / M_PI;

double sample(const GrayImage& im, double x, double y) {
    x = std::clamp(x, 0.0, im.w - 1.001);
    y = std::clamp(y, 0.0, im.h - 1.001);
    const int x0 = int(x), y0 = int(y);
    const double fx = x - x0, fy = y - y0;
    return (1 - fx) * (1 - fy) * im.at(x0, y0) + fx * (1 - fy) * im.at(x0 + 1, y0) +
           (1 - fx) * fy * im.at(x0, y0 + 1) + fx * fy * im.at(x0 + 1, y0 + 1);
}

double median(std::vector<double> v) {
    if (v.empty()) return kNaN;
    std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
    return v[v.size() / 2];
}

struct Arc {
    double xc = 0, yc = 0, r = 0, rms = 1e9;
    bool ok = false;
};

Arc circleThrough(const std::vector<Pt>& P) {
    Arc c;
    if (P.size() < 8) return c;
    double mx = 0, my = 0;
    for (const Pt& p : P) mx += p.x, my += p.y;
    mx /= double(P.size()), my /= double(P.size());
    Eigen::Matrix3d A = Eigen::Matrix3d::Zero();
    Eigen::Vector3d b = Eigen::Vector3d::Zero();
    for (const Pt& p : P) {
        const Eigen::Vector3d v(p.x - mx, p.y - my, 1);
        A += v * v.transpose();
        b -= v * (v[0] * v[0] + v[1] * v[1]);
    }
    const Eigen::Vector3d s = A.ldlt().solve(b);
    c.xc = mx - s[0] / 2, c.yc = my - s[1] / 2;
    c.r = std::sqrt(std::max(0.0, s[0] * s[0] / 4 + s[1] * s[1] / 4 - s[2]));
    double ss = 0;
    for (const Pt& p : P) ss += std::pow(std::hypot(p.x - c.xc, p.y - c.yc) - c.r, 2);
    c.rms = std::sqrt(ss / double(P.size()));
    c.ok = std::isfinite(c.r) && c.r > 5;
    return c;
}

// Crests of the upper edges: bright above, dark below, highest within ±12 columns, on an unbroken stretch of edge.
std::vector<Pt> crests(const GrayImage& im, double T) {
    struct Curve {
        int x0;
        std::vector<int> y;
    };
    std::vector<Curve> open, done;
    for (int x = 1; x < im.w - 1; ++x) {
        std::vector<Curve> next;
        int bright = 0;
        for (int y = 0; y < im.h - 4; ++y) {
            if (im.at(x, y) >= T) {
                ++bright;
                continue;
            }
            if (bright >= 8 && im.at(x, y + 3) < T) {
                bool joined = false;
                for (Curve& c : open)
                    if (!c.y.empty() && std::abs(c.y.back() - y) <= 2) {
                        next.push_back(std::move(c));
                        next.back().y.push_back(y);
                        c.y.clear();
                        joined = true;
                        break;
                    }
                if (!joined) next.push_back({x, {y}});
            }
            bright = 0;
        }
        for (Curve& c : open)
            if (c.y.size() >= 13) done.push_back(std::move(c));
        open.swap(next);
    }
    for (Curve& c : open)
        if (c.y.size() >= 13) done.push_back(std::move(c));
    std::vector<Pt> out;
    for (const Curve& c : done) {
        const int n = int(c.y.size());
        for (int i = 3; i < n - 3; ++i) {
            const int lo = std::max(0, i - 12), hi = std::min(n - 1, i + 12);
            const int m = *std::min_element(c.y.begin() + lo, c.y.begin() + hi + 1);
            if (c.y[std::size_t(i)] != m) continue;
            int j = i;   // the middle of the flat top
            while (j + 1 < n && c.y[std::size_t(j + 1)] == m) ++j;
            if (i > 0 && j < n - 1) out.push_back({c.x0 + 0.5 * (i + j), double(m)});
            i = j + 1;
        }
    }
    return out;
}

// The upper part of the outline, row by row from the apex, until one side jumps (the sample) on each side.
std::vector<Pt> fallFrom(const GrayImage& im, double T, Pt apex, bool* bothSides) {
    std::vector<Pt> P;
    double e[2] = {apex.x, apex.x};
    bool on[2] = {true, true};
    int rows[2] = {0, 0};
    for (int k = 1; int(apex.y) + k < im.h && (on[0] || on[1]); ++k) {
        const int y = int(apex.y) + k;
        for (int s = 0; s < 2; ++s) {
            if (!on[s]) continue;
            const int dir = s ? 1 : -1;
            int x = int(std::lround(e[s]));
            const double hw = std::max(1.0, std::abs(e[s] - apex.x));
            const double slope = std::max(0.0, (hw * hw - double(k) * k) / (2.0 * k * hw));   // of a circle
            const int limit = k < 4 ? 60 : int(4 + 2 * slope);
            int moved = 0;
            if (im.at(x, y) < T) {
                while (x + dir > 0 && x + dir < im.w - 1 && im.at(x + dir, y) < T && moved <= limit) x += dir, ++moved;
            } else {
                while (x != int(apex.x) && im.at(x, y) >= T && moved <= limit) x -= dir, ++moved;
            }
            if (moved > limit || x + dir <= 0 || x + dir >= im.w - 1 || im.at(x, y) >= T) {
                on[s] = false;
                continue;
            }
            const double a = im.at(x, y), b = im.at(x + dir, y);
            e[s] = x + dir * (b > a ? std::clamp((T - a) / (b - a), 0.0, 1.0) : 0.0);
            if (k >= 3) P.push_back({e[s], double(y)});
            ++rows[s];
        }
        if (k > 40 && std::min(rows[0], rows[1]) < k / 3) break;
    }
    *bothSides = std::min(rows[0], rows[1]) >= 10;
    // the shorter side sets how much of the other is used (a side that runs on along the sample is not the drop)
    const double yEnd = apex.y + 0.9 * std::min(rows[0], rows[1]);
    P.erase(std::remove_if(P.begin(), P.end(), [yEnd](Pt p) { return p.y > yEnd; }), P.end());
    return P;
}

struct Side {   // outline in polar form about the arc's centre: r(φ), φ from the apex outwards
    std::vector<double> phi, r;
    double phiEnd = 0, rEnd = 0, sigma = 1.5, hidden = 0;
    double phiHidden = 0, rHidden = 0;
    std::vector<double> phiOn, rOn;   // the outline followed in front of the sample
};

// Least-squares parabola of r over φ in [a, b], evaluated by the caller.
bool parabola(const std::vector<double>& phi, const std::vector<double>& r, double a, double b, Eigen::Vector3d* c) {
    Eigen::Matrix3d A = Eigen::Matrix3d::Zero();
    Eigen::Vector3d v = Eigen::Vector3d::Zero();
    int n = 0;
    for (std::size_t i = 0; i < phi.size(); ++i) {
        if (phi[i] < a || phi[i] > b) continue;
        const double t = phi[i] - b;
        const Eigen::Vector3d q(1, t, t * t);
        A += q * q.transpose(), v += q * r[i];
        ++n;
    }
    if (n < 10) return false;
    *c = A.ldlt().solve(v);
    return c->allFinite();
}

}  // namespace

Baseline FilmDrop::baseline() const {
    Baseline b;
    b.p0 = {0.5 * (left.x + right.x), 0.5 * (left.y + right.y)};
    b.angle = std::atan2(right.y - left.y, right.x - left.x);
    b.found = true;
    return b;
}

namespace {

double endOfDark(const GrayImage& im, const Pt X[2], double height, double background);
bool filmSeen(const GrayImage& im, const Pt X[2], double T, double depth);

std::vector<FilmDrop> findRoundDrops(const GrayImage& im, double minWidthPx) {
    std::vector<FilmDrop> out;
    const bool debug = qEnvironmentVariableIsSet("LIBREDROP_DEBUG");
    const double dark0 = percentile(im, 0.02), T0 = 0.5 * (dark0 + percentile(im, 0.98));
    for (const Pt& apex : crests(im, T0)) {
        bool both = false;
        std::vector<Pt> P = fallFrom(im, T0, apex, &both);
        if (!both) continue;
        Arc c = circleThrough(P);
        if (!c.ok || 2 * c.r < minWidthPx || c.r > im.w / 3.0 || c.rms > std::max(0.8, 0.025 * c.r)) continue;
        // the arc on both sides of its top, far enough round to be a drop
        double pl = 0, pr = 0;
        for (const Pt& p : P) {
            const double f = std::atan2(p.x - c.xc, c.yc - p.y) * kDeg;
            pl = std::min(pl, f), pr = std::max(pr, f);
        }
        if (std::min(-pl, pr) < 38) continue;
        if (std::any_of(out.begin(), out.end(), [&](const FilmDrop& f) { return std::hypot(f.xc - c.xc, f.yc - c.yc) < f.radius; })) continue;

        FilmDrop f;
        f.xc = c.xc, f.yc = c.yc, f.radius = c.r;
        // this drop's own grey levels
        std::vector<double> bg, dk;
        for (double a = -70; a <= 70; a += 2) {
            const double s = std::sin(a / kDeg), k = std::cos(a / kDeg);
            for (double o = 12; o <= 24; o += 4) bg.push_back(sample(im, c.xc + (c.r + o) * s, c.yc - (c.r + o) * k));
            for (double o = 0.06; o <= 0.12; o += 0.03) dk.push_back(sample(im, c.xc + c.r * (1 - o) * s, c.yc - c.r * (1 - o) * k));
        }
        f.background = median(bg), f.dark = median(dk);
        if (f.background - f.dark < 40) continue;
        const double T = 0.5 * (f.background + f.dark), step = 1.0 / c.r;

        auto at = [&](int s, double phi, double r) { return Pt{c.xc + (s ? 1 : -1) * r * std::sin(phi), c.yc - r * std::cos(phi)}; };
        auto level = [&](int s, double phi, double r) {
            const Pt p = at(s, phi, r);
            return sample(im, p.x, p.y);
        };
        Side side[2];
        for (int s = 0; s < 2; ++s) {
            Side& o = side[s];
            int miss = 0;
            for (double phi = 0; phi < 170 / kDeg; phi += step) {
                double pred = c.r, W = std::max(4.0, 0.06 * c.r);
                Eigen::Vector3d q;
                const double last = o.phi.empty() ? 0 : o.phi.back();
                if (phi > 30 / kDeg && parabola(o.phi, o.r, last - 30 / kDeg, last, &q)) {
                    const double t = phi - last;
                    pred = q[0] + q[1] * t + q[2] * t * t, W = 2.5 + 0.008 * c.r;
                }
                // the dark → bright crossing nearest to the prediction, going outwards
                double best = kNaN, prev = level(s, phi, pred - W);
                for (double r = pred - W + 0.5; r <= pred + W; r += 0.5) {
                    const double v = level(s, phi, r);
                    if (prev < T && v >= T) {
                        const double x = r - 0.5 + 0.5 * (T - prev) / (v - prev);
                        if (!std::isfinite(best) || std::abs(x - pred) < std::abs(best - pred)) best = x;
                    }
                    prev = v;
                }
                if (!std::isfinite(best)) {
                    if (++miss >= 4) break;
                    continue;
                }
                miss = 0;
                o.phi.push_back(phi), o.r.push_back(best);
            }
            if (o.phi.size() < 30) break;
            // the last points round the corner towards the sample: cut back to where they leave the arc before it
            for (int pass = 0; pass < 2; ++pass) {
                const double e = o.phi.back(), skip = std::min(10.0, 0.12 * c.r) * step;
                Eigen::Vector3d q;
                if (!parabola(o.phi, o.r, e - skip - 35 / kDeg, e - skip, &q)) break;
                std::size_t n = o.phi.size();
                while (n > 0) {
                    const double t = o.phi[n - 1] - (e - skip);
                    if (t <= 0 || std::abs(q[0] + q[1] * t + q[2] * t * t - o.r[n - 1]) < 0.7) break;
                    --n;
                }
                if (n == o.phi.size()) break;
                o.phi.resize(n), o.r.resize(n);
            }
            const double e = o.phi.back();
            o.phiEnd = e, o.rEnd = o.r.back();
            Eigen::Vector3d q;
            if (!parabola(o.phi, o.r, e - 35 / kDeg, e, &q)) continue;
            auto arcR = [&](double phi) {
                const double t = phi - e;
                return q[0] + q[1] * t + q[2] * t * t;
            };
            // the sample's edge beside the drop: a line through the first dark pixel of the columns outside
            const Pt end = at(s, e, o.rEnd);
            std::vector<Pt> edge;
            const int d0 = e > 115 / kDeg ? 10 : 5;   // (under an overhanging drop blur fills the wedge)
            for (int d = d0; d <= d0 + 19; ++d) {
                const int x = int(std::lround(end.x)) + (s ? d : -d);
                if (x < 0 || x >= im.w) break;
                int y = int(end.y) - 6 - d;
                if (y < 1 || im.at(x, y) < T) continue;
                const int yMax = std::min(im.h - 1, int(end.y) + 10 + d);
                while (y <= yMax && im.at(x, y) >= T) ++y;
                if (y > yMax) continue;
                const double a = im.at(x, y - 1), b = im.at(x, y);
                edge.push_back({double(x), y - 1 + (a - T) / (a - b)});
            }
            if (edge.size() >= 8) {
                std::vector<double> sl, ic;
                for (std::size_t i = 0; i < edge.size(); ++i)
                    for (std::size_t j = i + 4; j < edge.size(); ++j) sl.push_back((edge[j].y - edge[i].y) / (edge[j].x - edge[i].x));
                const double b = median(sl);
                for (const Pt& p : edge) ic.push_back(p.y - b * p.x);
                const double a = median(ic);
                std::vector<double> dev;
                for (const Pt& p : edge) dev.push_back(std::abs(p.y - a - b * p.x));
                double hit = kNaN;
                for (double phi = e - 6 * step; phi <= e + (6 + 0.12 * c.r) * step; phi += 0.25 * step) {
                    const Pt p = at(s, phi, arcR(phi));
                    if (p.y >= a + b * p.x) {
                        hit = phi;
                        break;
                    }
                }
                if (std::isfinite(hit)) {
                    o.sigma = 1.0 + 0.25 * std::abs(hit - e) * c.r + median(dev);
                    o.phiEnd = hit, o.rEnd = arcR(hit);
                    while (!o.phi.empty() && o.phi.back() > hit - 2 * step) o.phi.pop_back(), o.r.pop_back();
                } else {
                    o.sigma = 2.5;
                }
            } else {
                o.sigma = 2.5;   // no sample beside the drop: the end of the arc
            }
            // does the drop's outline go on in front of the sample? darker inside than outside, on the arc
            {
                std::vector<double> ph = o.phi, rr = o.r;
                int weak = 0;
                double good = o.phiEnd;
                double rGood = o.rEnd;
                for (double phi = o.phiEnd + 4 * step; phi < 165 / kDeg; phi += step) {
                    if (!parabola(ph, rr, ph.back() - 30 / kDeg, ph.back(), &q)) break;
                    const double t = phi - ph.back(), pred = q[0] + q[1] * t + q[2] * t * t;
                    double bestD = 0, bestR = pred;
                    for (double r = pred - 3; r <= pred + 3; r += 0.5) {
                        double in = 0, ex = 0;
                        for (int k = -1; k <= 1; ++k)
                            for (double w = 1.5; w <= 4.5; w += 1) in += level(s, phi + 1.5 * k * step, r - w), ex += level(s, phi + 1.5 * k * step, r + w);
                        const double d = (ex - in) / 12;
                        if (d > bestD) bestD = d, bestR = r;
                    }
                    // An edge, not the slow change of the film's own light towards the drop (its shadow, the lamp's glow): most of the
                    // step lies within a few pixels.
                    bool edge = bestD > 0.045 * f.background && std::abs(bestR - pred) < 2.6;
                    if (edge) {
                        double in = 0, ex = 0;
                        for (int k = -1; k <= 1; ++k)
                            for (double w = 7; w <= 10; w += 1) in += level(s, phi + 1.5 * k * step, bestR - w), ex += level(s, phi + 1.5 * k * step, bestR + w);
                        edge = bestD > 0.55 * (ex - in) / 12;
                        if (debug && qEnvironmentVariableIsSet("LIBREDROP_STEPS")) qDebug("step %d %.1f: %.1f of %.1f", s, phi * kDeg, bestD, (ex - in) / 12);
                    }
                    if (edge) {
                        weak = 0, good = phi, rGood = bestR;
                        ph.push_back(phi), rr.push_back(bestR);
                        o.phiOn.push_back(phi), o.rOn.push_back(bestR);
                    } else if (++weak > 4) {
                        break;
                    }
                }
                o.hidden = (good - o.phiEnd) * c.r;
                if (o.hidden > 5) o.sigma = std::hypot(o.sigma, o.hidden / 3);
                o.phiHidden = good, o.rHidden = rGood;
            }
        }
        if (side[0].phi.size() < 30 || side[1].phi.size() < 30) continue;
        // the film's rear edge crosses the drop above its contact points and the outline can be followed below it, on
        // both sides: it ends at the contact points. (Followed on one side only: they cannot be placed.)
        // (A thin film's mirror image on glass also goes on for some pixels; below a film that is seen further down there is none.)
        double onward = std::max(12.0, 0.1 * c.r);
        {
            int film = 0, all = 0;
            for (int s = 0; s < 2; ++s) {
                const Pt e = at(s, side[s].phiEnd, side[s].rEnd);
                for (double o = 10; o <= 22; o += 3)
                    for (double d = 4; d <= 2 * onward; d += 2) ++all, film += sample(im, e.x + (s ? o : -o), e.y + d) < T;
            }
            if (film > 0.95 * all) onward = std::max(5.0, 0.04 * c.r);
        }
        bool lost = false;
        // How far down is the drop's own dark seen in front of the film? That is where the contact points are. (The followed
        // outline alone does not end there: below an overhanging drop it goes on along the line on which the drop stands.)
        {
            const Pt X[2] = {at(0, side[0].phiEnd, side[0].rEnd), at(1, side[1].phiEnd, side[1].rEnd)};
            const double b = (X[1].y - X[0].y) / std::max(1.0, X[1].x - X[0].x);
            auto line = [&](double x) { return X[0].y + b * (x - X[0].x); };
            Side cut[2];
            double depth = 0;
            Pt Y[2] = {X[0], X[1]};
            bool ok = X[1].x - X[0].x > 10;
            // The outline of a drop that does not overhang ends where it stands. Followed further down than the dark in the
            // drop's middle, that dark is not the drop's end: the middle of the lens shows the lit film.
            double followed = 1e9, meanFollowed = 0, steepest = 0;
            for (int s = 0; s < 2; ++s) {
                const Pt p = at(s, side[s].phiHidden, side[s].rHidden);
                followed = std::min(followed, p.y - line(p.x)), meanFollowed += 0.5 * std::max(0.0, p.y - line(p.x)), steepest = std::max(steepest, side[s].phiHidden * kDeg);
            }
            bool told = true;
            for (int pass = 0; pass < 3 && ok; ++pass) {
                depth = endOfDark(im, Y, 0.5 * (X[0].y + X[1].y) - (c.yc - c.r), f.background);
                if (pass == 0) told = std::isfinite(depth);
                if (debug && pass == 0) qDebug("round drop: dark ends %.1f, outline followed %.1f below the edge, to %.0f°", depth, followed, steepest);
                if (pass == 0 && steepest < 95 && followed > std::max(4.0, 0.04 * c.r) + std::max(0.0, std::isfinite(depth) ? depth : 0.0)) {
                    depth = 0, ok = false, onward = 0;
                    break;
                }
                ok = depth > 1.5 && (pass > 0 || (filmSeen(im, X, T, depth) && (depth < 5 || std::min(side[0].hidden, side[1].hidden) > 0.5 * depth)));   // (the outline goes on there, too)
                if (!ok && pass == 0) depth = 0;
                for (int s = 0; s < 2 && ok; ++s) {
                    cut[s] = side[s];
                    Side& o = cut[s];
                    for (std::size_t i = 0; i < o.phiOn.size() && o.phiOn[i] <= o.phiHidden; ++i) {
                        const Pt p = at(s, o.phiOn[i], o.rOn[i]);
                        if (p.y > line(p.x) + depth - 2.5) break;   // (the blur of the corner)
                        o.phi.push_back(o.phiOn[i]), o.r.push_back(o.rOn[i]);
                    }
                    Eigen::Vector3d q;
                    const double e = o.phi.back();
                    ok = parabola(o.phi, o.r, e - 35 / kDeg, e, &q);
                    double phi = e, r = o.r.back();
                    Pt p = at(s, phi, r);
                    while (ok && p.y < line(p.x) + depth) {
                        phi += 0.25 * step;
                        const double t = phi - e;
                        r = q[0] + q[1] * t + q[2] * t * t, p = at(s, phi, r);
                        ok = phi < 176 / kDeg && t * c.r < 12 + 0.2 * c.r;
                    }
                    o.phiEnd = phi, o.rEnd = r, o.sigma = 1.5;
                    Y[s] = {p.x, line(p.x)};
                }
                ok &= Y[1].x - Y[0].x > 8;
            }
            // Only the outline tells how far down an overhanging drop goes, and it may have been followed past the end or not
            // up to it: the angle is known no better than the two choices, the film's edge and there, lie apart.
            if (steepest < 95 && onward == 0) f.unsure = 2 / (c.r * std::max(0.35, std::sin(steepest / kDeg))) * kDeg;   // (the blur of the corners)
            else if (!told && steepest > 85) {
                const double most = std::max(side[0].phiHidden, side[1].phiHidden);
                if (meanFollowed > 0 && filmSeen(im, X, T, meanFollowed)) f.unsure = std::max(1.0, meanFollowed) / (c.r * std::max(0.35, std::sin(most))) * kDeg;
            }
            if (ok) side[0] = cut[0], side[1] = cut[1], f.below = depth;
            else if (depth > 2) f.hidden = true;   // lower, but not known where
            if (debug) qDebug("round drop: dark ends %.1f below the edge, used %d", depth, int(ok));
        }
        if (f.below > 0 || f.hidden) {
            // told above
        } else if (std::min(side[0].hidden, side[1].hidden) > onward) {
            for (Side& o : side) {
                for (std::size_t i = 0; i < o.phiOn.size() && o.phiOn[i] <= o.phiHidden; ++i) o.phi.push_back(o.phiOn[i]), o.r.push_back(o.rOn[i]);
                o.phiEnd = o.phiHidden, o.rEnd = o.rHidden, o.sigma = 3;
            }
            f.inFront = true;
        } else {
            lost = std::max(side[0].hidden, side[1].hidden) > 2 * onward;
        }
        f.left = at(0, side[0].phiEnd, side[0].rEnd), f.right = at(1, side[1].phiEnd, side[1].rEnd);
        f.phiL = side[0].phiEnd * kDeg, f.phiR = side[1].phiEnd * kDeg;
        f.sigmaL = side[0].sigma, f.sigmaR = side[1].sigma;
        f.hiddenL = side[0].hidden, f.hiddenR = side[1].hidden;
        if (std::min(f.phiL, f.phiR) < 35 || f.right.x - f.left.x < 0.5 * minWidthPx) continue;
        if (f.left.x < 4 || f.right.x > im.w - 5 || c.xc - c.r < 2 || c.xc + c.r > im.w - 3) {
            // cut off by the picture's side: not to be measured (unless only the round part of a flat drop's circle is)
            if (f.left.x < 4 || f.right.x > im.w - 5 || std::min(f.phiL, f.phiR) > 85) continue;
        }
        for (std::size_t i = side[0].phi.size(); i-- > 1;) f.outline.push_back(at(0, side[0].phi[i], side[0].r[i]));
        for (std::size_t i = 0; i < side[1].phi.size(); ++i) f.outline.push_back(at(1, side[1].phi[i], side[1].r[i]));

        // the bright middle: light through the drop, enclosed by its dark rim. How far below the line between the
        // contact points does it reach (columns in the middle half; its lower end in each column)?
        {
            const double b = std::tan(f.baseline().angle);
            std::vector<double> low;
            int cols = 0;
            for (double x = c.xc - 0.35 * c.r; x <= c.xc + 0.35 * c.r; x += std::max(1.0, 0.02 * c.r), ++cols) {
                const int xi = std::clamp(int(x), 0, im.w - 1);
                const double yb = f.left.y + b * (xi - f.left.x);
                int y = int(c.yc - 0.85 * c.r), run = 0, start = -1;
                for (; y < std::min(im.h - 1.0, yb + 1.2 * c.r); ++y) {
                    if (im.at(xi, y) >= T) {
                        if (++run == 4) start = y - 3;
                    } else {
                        if (start >= 0) break;
                        run = 0;
                    }
                }
                if (start >= 0 && start < yb + 0.02 * c.r) low.push_back(y - yb);   // does not begin below the line, as the mirror image's does
            }
            f.window = int(low.size()) > cols / 2;
            if (f.window) f.windowBelow = median(low);
        }
        // light seen below that line: the contact points are at least that much lower
        if (f.windowBelow > 0) f.sigmaL = std::hypot(f.sigmaL, f.windowBelow), f.sigmaR = std::hypot(f.sigmaR, f.windowBelow);
        if (f.windowBelow > 2) f.unsure = std::max(f.unsure, f.windowBelow / (c.r * std::max(0.35, std::sin(0.5 * (f.phiL + f.phiR) / kDeg))) * kDeg);
        const double height = 0.5 * (f.left.y + f.right.y) - (c.yc - c.r);
        f.hidden = f.hidden || lost || f.windowBelow > 0.075 * height;
        if (debug)
            qDebug("film drop: centre (%.1f, %.1f) R %.1f rms %.2f, bg %.0f dark %.0f, contacts (%.1f, %.1f) %.1f° ±%.1f and (%.1f, %.1f) %.1f° ±%.1f, "
                   "window %d below %.1f, goes on %.1f (to %.1f°) / %.1f (to %.1f°)",
                   c.xc, c.yc, c.r, c.rms, f.background, f.dark, f.left.x, f.left.y, f.phiL, f.sigmaL, f.right.x, f.right.y, f.phiR, f.sigmaR,
                   f.window, f.windowBelow, f.hiddenL, side[0].phiHidden * kDeg, f.hiddenR, side[1].phiHidden * kDeg);
        out.push_back(std::move(f));
    }
    return out;
}

// What is seen of the drop below the edge that crosses its outline.
// The camera looks level or slightly down on the film. The film's upper edge in the picture is its rear edge, behind
// the drop; the drop itself ends lower, in front of it, where its dark meets the film again.
// 1. The outline above the edge is clearly the drop's: its shape is continued below the edge.
// 2. In every few columns: how far down is the drop's dark seen, compared with the film beside it at the same height?
//    Many columns together give the line on which the drop stands (bent down in the middle when seen from above).
// 3. The outline is followed in front of the film to that line, along the continued shape: there are the contact points.
struct Front {
    enum State {
        AtEdge,    // nothing of the drop below the edge: it stands on the edge
        Lower,     // it stands lower, contact points found
        Between,   // somewhere between the edge and a lower limit (contact: the middle, sigma: half the range)
        Hidden,    // lower, but not known where
        NoTelling  // the film is as dark as the drop
    } state = NoTelling;
    Pt contact[2];
    std::vector<Pt> more[2];   // the outline in front of the film
    double sigma[2] = {2, 2};
    double depth = 0;          // of the contact line below the edge (px)
    double contrast = 0;       // of the film beside the drop with the drop
    double seen[2] = {0, 0};   // part of the outline in front of the film that was seen
    double range = 0;          // degrees between the two limits
    double offset = 0;         // of the outline seen in front of the film (px)
};

// The drop's shape in polar form about the arc's centre; signed angle, both sides together. The fourth-order term is
// what gravity does to a circle; it is held small while little of the outline is known. In front of the film the
// outline is seen a little beside its place (a bright rim, the blur): one offset for all points there.
struct Shape {
    using M = Eigen::Matrix<double, 5, 5>;
    using V = Eigen::Matrix<double, 5, 1>;
    double xc, yc, r0;
    M A = M::Zero();
    V v = V::Zero(), q = V::Zero();
    explicit Shape(const Arc& c) : xc(c.xc), yc(c.yc), r0(c.r) { A(3, 3) = 4 / std::pow(0.03 * r0, 2), A(4, 4) = 10; }
    void add(Pt p, bool front = false) {
        const double f = std::atan2(p.x - xc, yc - p.y), f2 = f * f;
        const V u = (V() << 1, f, f2, f2 * f2, front ? 1 : 0).finished();
        A += u * u.transpose(), v += (std::hypot(p.x - xc, p.y - yc) - r0) * u;
    }
    void solve() { q = A.ldlt().solve(v); }
    double r(double f) const { return r0 + q[0] + f * (q[1] + f * (q[2] + f * f * q[3])); }
    double offset() const { return q[4]; }
    Pt at(double f, double o = 0) const { return {xc + (r(f) + o) * std::sin(f), yc - (r(f) + o) * std::cos(f)}; }
};

Front lookInFront(const GrayImage& im, const Arc& c, const std::vector<Pt> half[2], const Pt X[2], double dark, double background) {
    Front out;
    out.contact[0] = X[0], out.contact[1] = X[1];
    const double T = 0.5 * (background + dark), base = X[1].x - X[0].x;
    if (base < 10) return out;
    const double b = (X[1].y - X[0].y) / base, step = 1.0 / c.r;
    auto line = [&](double x) { return X[0].y + b * (x - X[0].x); };
    Shape shape(c);
    for (int s = 0; s < 2; ++s)
        for (const Pt& p : half[s])
            if (p.y < line(p.x) - 7) shape.add(p);
    shape.solve();
    if (!shape.q.allFinite()) return out;
    const double height = line(c.xc) - (c.yc - c.r);
    const int far = int(std::min({4 * height + 12, 0.16 * im.h, im.h - 3 - std::max(X[0].y, X[1].y)}));
    if (far < 8) return out;
    // where the continued outline is at each depth below the edge
    std::vector<double> xAt[2];
    auto continued = [&] {
        for (int s = 0; s < 2; ++s) {
            const int dir = s ? 1 : -1;
            xAt[s].assign(std::size_t(far + 1), X[s].x);
            double f = std::atan2(X[s].x - c.xc, c.yc - X[s].y);
            for (int d = 0; d <= far; ++d) {
                Pt p = shape.at(f);
                while (p.y < line(p.x) + d && std::abs(f) < 1.5) f += dir * step, p = shape.at(f);
                xAt[s][std::size_t(d)] = p.x;
            }
        }
    };
    continued();
    // the film beside the drop at each depth; the depth at which the film ends
    std::vector<double> side[2];
    int end = far;
    auto beside = [&] {
        end = far;
        for (int s = 0; s < 2; ++s) {
            const int dir = s ? 1 : -1;
            side[s].assign(std::size_t(far + 1), kNaN);
            for (int d = 0; d <= far; ++d) {
                std::vector<double> g;
                for (int o = 9; o <= 45; o += 2) {
                    const double x = xAt[s][std::size_t(d)] + dir * o;
                    if (x < 2 || x > im.w - 3) break;
                    g.push_back(sample(im, x, line(x) + d));
                }
                if (g.size() >= 6) side[s][std::size_t(d)] = median(g);
            }
        }
        for (int s = 0; s < 2; ++s) {   // the film ends beside the drop on this side: only the other one tells
            bool bright = true, film = true;
            for (int d = 7; d <= std::min(far, 20); ++d) bright &= side[s][std::size_t(d)] > T, film &= side[1 - s][std::size_t(d)] <= T;
            if (bright && film) side[s].assign(std::size_t(far + 1), kNaN);
        }
        for (int d = 0; d <= far; ++d) {
            double &l = side[0][std::size_t(d)], &r = side[1][std::size_t(d)];
            if (!std::isfinite(l)) l = r;
            if (!std::isfinite(r)) r = l;
            if (d > 6 && (!std::isfinite(l) || std::max(l, r) > T)) {
                end = d;
                break;
            }
        }
    };
    beside();
    if (end < 8) return out;
    // the drop's own dark there
    const int width = std::clamp(int(base / 24), 4, 10);
    auto column = [&](double x, int from) {   // grey below the edge, over `width` columns
        std::vector<double> g(std::size_t(end), kNaN);
        for (int d = std::max(0, from); d < end; ++d) {
            double sum = 0;
            for (int k = 0; k < width; ++k) sum += sample(im, x + k - 0.5 * (width - 1), line(x) + d + b * (k - 0.5 * (width - 1)));
            g[std::size_t(d)] = sum / width;
        }
        for (int d = end - 1; d > std::max(0, from); --d) g[std::size_t(d)] = 0.5 * (g[std::size_t(d)] + g[std::size_t(d - 1)]);   // (half a row lower)
        return g;
    };
    std::vector<std::pair<double, std::vector<double>>> middle;
    for (double x = X[0].x + 0.08 * base; x <= X[1].x - 0.08 * base; x += std::max(double(width), base / 24)) middle.push_back({x, column(x, 0)});
    std::vector<double> lows;
    for (const auto& [x, g] : middle) lows.push_back(*std::min_element(g.begin() + 1, g.end()));
    const double ink = std::min(median(lows), dark + 0.06 * background);
    std::vector<double> film;
    for (int d = 6; d < std::min(end, 30); ++d) film.push_back(0.5 * (side[0][std::size_t(d)] + side[1][std::size_t(d)]));
    out.contrast = median(film) - ink;
    // the film's own unevenness: means over a few pixels each way, against their median
    std::vector<double> uneven;
    for (int s = 0; s < 2; ++s) {
        std::vector<double> m;
        for (int o = 10; o <= 60; o += 5) {
            double sum = 0;
            int n = 0;
            for (int d = 5; d < std::min(end, 13); ++d)
                for (int k = 0; k < 5; ++k) {
                    const double x = xAt[s][std::size_t(d)] + (s ? 1 : -1) * (o + k);
                    if (x > 1 && x < im.w - 2) sum += sample(im, x, line(x) + d), ++n;
                }
            if (n > 20) m.push_back(sum / n);
        }
        const double mid = median(m);
        for (double v : m) uneven.push_back(std::abs(v - mid));
    }
    if (!(out.contrast > std::max({2.5, 0.018 * background, 3 * median(uneven)}))) return out;
    // how far down the dark goes in a column: 0 not at all, `end` as far as the film is seen
    auto bottomOf = [&](double x, const std::vector<double>& g, int from) {
        const double t = std::clamp((x - X[0].x) / base, 0.0, 1.0);
        auto part = [&](int d) {   // 0: as dark as the drop, 1: like the film
            const double f = (1 - t) * side[0][std::size_t(d)] + t * side[1][std::size_t(d)];
            return (g[std::size_t(d)] - ink) / std::max(0.6 * out.contrast, f - ink);
        };
        double bottom = 0;
        int light = 0, darkRows = 0;
        bool lit = false;   // light through the drop
        for (int d = std::max(1, from); d < end; ++d) {
            const double p = part(d);
            if (g[std::size_t(d)] > T) lit = true, light = 0;
            if (p < 0.5) {
                if (++darkRows >= 2) light = 0, lit = false;
                bottom = d;
                if (d + 1 < end) {
                    const double n = part(d + 1);
                    if (n >= 0.5) bottom = d + (0.5 - p) / (n - p);
                }
            } else {
                darkRows = 0;
                if (g[std::size_t(d)] <= T && ++light >= (lit ? 8 : 5)) return std::max(0.0, bottom - 0.5);
            }
        }
        return bottom > end - 4 ? double(end) : std::max(0.0, bottom - 0.5);
    };
    std::vector<double> first;
    for (const auto& [x, g] : middle) first.push_back(bottomOf(x, g, 0));
    double guess = median(first);
    // A drop is a lens: its middle may show the lit film and look like the film beside it. Its rim is dark all the way down.
    auto rim = [&](int s) {
        const int dir = s ? 1 : -1;
        double off = 0;
        int good = 0;
        for (int d = 2, weak = 0; d < end - 1 && weak < 5; ++d) {
            double most = 0, at = off;
            for (double o = off - 1.5; o <= off + 1.51; o += 0.5) {
                double step = 0;
                for (int k = -1; k <= 1; ++k)
                    for (int w = 2; w <= 5; ++w) {
                        const double x = xAt[s][std::size_t(d)] + dir * o, y = line(x) + d + k;
                        step += (sample(im, x + dir * w, y) - sample(im, x - dir * w, y)) / 12;
                    }
                if (step > most) most = step, at = o;
            }
            if (most > std::max(2.5, 0.35 * out.contrast)) weak = 0, good = d, off = at;
            else ++weak;
        }
        return good;
    };
    const double rims = std::min(rim(0), rim(1));
    const bool lens = rims > std::max(6.0, guess + 4);
    if (lens) guess = rims;
    out.depth = guess;
    if (guess < 3.5) {
        out.state = Front::AtEdge;
        return out;
    }
    auto between = [&](double limit) {   // the contact line lies anywhere from the edge down to `limit`
        const std::size_t d = std::size_t(std::clamp(int(std::ceil(limit)), 0, far));
        double most = 0;
        for (int s = 0; s < 2; ++s) {
            const double x = xAt[s][d], f0 = std::atan2(X[s].x - c.xc, c.yc - X[s].y), f1 = std::atan2(x - c.xc, c.yc - line(x) - double(d));
            most = std::max(most, std::abs(f1 - f0) * kDeg);
            out.contact[s] = shape.at(0.5 * (f0 + f1));
            out.sigma[s] = 0.5 * std::abs(f1 - f0) * c.r;
        }
        out.range = most;
        out.state = most < 5 ? Front::Between : Front::Hidden;
        return out;
    };
    if (guess > end - 1) return between(end);
    // The line on which the drop stands: straight, or an ellipse's front half when seen from above.
    double coef[3] = {guess, 0, 0}, mid = 0.5 * (X[0].x + X[1].x), hw = 0.5 * base, scatter = 0;
    auto stand = [&](double x) {
        const double u = (x - mid) / hw;
        return coef[0] + coef[1] * u + coef[2] * std::sqrt(std::max(0.0, 1 - u * u));
    };
    bool more[2] = {false, false};
    Pt meet[2] = {X[0], X[1]};
    for (int pass = 0; pass < 3; ++pass) {
        // contact points: the shape down to that line
        for (int s = 0; s < 2; ++s) {
            const int dir = s ? 1 : -1;
            double f = std::atan2(X[s].x - c.xc, c.yc - X[s].y) - dir * 3 * step;
            Pt p = shape.at(f);
            while (p.y < line(p.x) + stand(p.x) && std::abs(f) < 1.5) f += 0.25 * dir * step, p = shape.at(f);
            meet[s] = p;
        }
        if (pass == 2) break;
        mid = 0.5 * (meet[0].x + meet[1].x), hw = std::max(5.0, 0.5 * (meet[1].x - meet[0].x));
        continued();
        // all columns in which the drop is at least some pixels high in front of the film
        std::vector<Pt> B;
        for (double x = meet[0].x + 0.04 * hw; x <= meet[1].x - 0.04 * hw; x += width) {
            int from = 0;
            for (int s = 0; s < 2; ++s)
                while (from < end && (s ? x > xAt[s][std::size_t(from)] : x < xAt[s][std::size_t(from)])) ++from;
            if (from > 0) from += 3;
            if (lens) from = std::max(from, int(0.8 * guess) - 2);   // (below the light in its middle)
            if (from > stand(x) - (lens ? 1 : 4)) continue;
            const double y = bottomOf(x, column(x, from), from);
            if (y > 0.5 && y < end - 1) B.push_back({(x - mid) / hw, y});
        }
        if (B.size() < 6) return between(std::min(double(end), guess + 2));
        Eigen::Vector3d q(guess, 0, 0);
        for (int bent = 1; bent >= 0; --bent) {
            std::vector<double> w(B.size(), 1.0);
            for (int it = 0; it < 8; ++it) {
                Eigen::Matrix3d A = Eigen::Matrix3d::Zero();
                Eigen::Vector3d v = Eigen::Vector3d::Zero();
                A(2, 2) = bent ? 0.5 : 1e12;
                for (std::size_t i = 0; i < B.size(); ++i) {
                    const Eigen::Vector3d u(1, B[i].x, std::sqrt(std::max(0.0, 1 - B[i].x * B[i].x)));
                    A += w[i] * u * u.transpose(), v += w[i] * B[i].y * u;
                }
                q = A.ldlt().solve(v);
                std::vector<double> e;
                for (const Pt& p : B) e.push_back(std::abs(q[0] + q[1] * p.x + q[2] * std::sqrt(std::max(0.0, 1 - p.x * p.x)) - p.y));
                scatter = median(e);
                for (std::size_t i = 0; i < B.size(); ++i) w[i] = 1 / (1 + std::pow(e[i] / std::max(0.7, 2 * scatter), 2));
            }
            if (q[2] > 0) break;   // (never bent upwards)
        }
        if (!q.allFinite() || scatter > 2.5 + 0.05 * guess) return between(std::min(double(end), guess + 2));
        for (int k = 0; k < 3; ++k) coef[k] = q[k];
        // the outline in front of the film, down to that line
        shape = Shape(c);
        for (int s = 0; s < 2; ++s)
            for (const Pt& p : half[s])
                if (p.y < line(p.x) - 7) shape.add(p);
        shape.solve();
        std::vector<double> at[2];
        for (int s = 0; s < 2; ++s) {
            const int dir = s ? 1 : -1;
            out.more[s].clear();
            int tried = 0, hits = 0;
            std::vector<double> seenAt;
            double f = std::atan2(X[s].x - c.xc, c.yc - X[s].y), lastHit = f;
            for (int n = 0; n < 2000 && std::abs(f) < 1.5; ++n, f += dir * step) {
                const Pt p = shape.at(f);
                const double depth = p.y - line(p.x), left = stand(p.x) - depth;
                if (left < 3) break;
                if (depth < 1) continue;
                // from the drop's dark outwards: where the grey is half that of the film beside it at the same height
                const double reach = std::min(6.0, 3 + 0.05 * std::abs(f - lastHit) * c.r);
                double bestR = kNaN, before = kNaN, grey[40];
                const int M = std::min(40, int(4 * reach) + 10);
                for (int m = 0; m < M; ++m) {
                    grey[m] = 0;
                    for (int k = -2; k <= 2; ++k) {
                        const Pt i = shape.at(f + k * step, -reach - 1 + 0.5 * m);
                        grey[m] += sample(im, i.x, i.y) / 5;
                    }
                }
                for (int m = 0; m < M - 5; ++m) {
                    const double o = -reach - 1 + 0.5 * m;
                    auto filmAt = [&](double r) {
                        const Pt i = shape.at(f, r);
                        const double d = std::clamp(i.y - line(i.x), 0.0, far - 1.001);
                        return side[s][std::size_t(d)] + (d - int(d)) * (side[s][std::size_t(d) + 1] - side[s][std::size_t(d)]);
                    };
                    double level = filmAt(o);
                    if (grey[m + 5] > filmAt(o + 2.5) + 0.3 * out.contrast) level = std::max(level, grey[m + 5]);   // a bright rim between the drop and the film
                    const double part = (grey[m] - ink) / std::max(0.6 * out.contrast, level - ink);
                    if (before < 0.5 && part >= 0.5) {
                        const double at = o - 0.5 + 0.5 * (0.5 - before) / (part - before);
                        if (std::abs(at) < reach && (!std::isfinite(bestR) || std::abs(at) < std::abs(bestR))) bestR = at;
                    }
                    before = part;
                }
                ++tried;
                if (!std::isfinite(bestR)) continue;
                ++hits, lastHit = f;
                seenAt.push_back(f);
                shape.add(shape.at(f, bestR), true);
                if (hits % 3 == 0) shape.solve();
            }
            shape.solve();
            at[s] = seenAt;
            out.seen[s] = tried > 0 ? double(hits) / tried : 1;
            more[s] = tried < 5 || out.seen[s] > 0.6;
        }
        for (int s = 0; s < 2; ++s)   // (on the shape they agree with, without the offset)
            for (double f : at[s]) out.more[s].push_back(shape.at(f));
        out.offset = shape.offset();
    }
    if (!more[0] || !more[1]) return between(guess + 2);
    for (int s = 0; s < 2; ++s)   // the followed outline ran away from the drop
        if (std::abs(meet[s].x - X[s].x) > std::max(0.3 * base, 8 * guess)) return between(guess + 2);
    out.state = Front::Lower;
    for (int s = 0; s < 2; ++s) out.contact[s] = meet[s], out.sigma[s] = 1.5 + scatter;
    return out;
}

// How far below the line between the contact points the drop's own dark goes: down to where, column by column, the grey
// rises to that of the film in front of it. NaN: it does not (the film is as dark as the drop, and
// thicker than some pixels).
double endOfDark(const GrayImage& im, const Pt X[2], double height, double background) {
    const double base = X[1].x - X[0].x, b = (X[1].y - X[0].y) / base, least = std::max(2.5, 0.018 * background);
    const int far = std::clamp(int(0.6 * height) + 6, 10, 40);
    std::vector<double> ends;
    int columns = 0;
    for (double t = 0.15; t <= 0.851; t += 0.03) {
        const double x = X[0].x + t * base, y = X[0].y + b * (x - X[0].x);
        if (y + far > im.h - 3) continue;
        ++columns;
        std::vector<double> g;
        for (int d = -3; d <= far; ++d) {
            double sum = 0;
            for (int k = -3; k <= 3; ++k) sum += sample(im, x + k, y + d + b * k);
            g.push_back(sum / 7);
        }
        // a lens: light seen through the drop's middle ends above its dark foot
        std::size_t first = 0;
        while (first < g.size() && g[first] > 0.45 * background) ++first;
        double ink = first < g.size() ? g[first] : 0;
        for (std::size_t i = first + 1; i + 1 < g.size(); ++i) {
            if (g[i] < ink + least) {
                ink = std::min(ink, g[i]);
                continue;
            }
            const double film = *std::max_element(g.begin() + long(i), g.begin() + long(std::min(g.size(), i + 8)));
            const double light = 0.5 * (ink + background);   // brighter: no film, but the light below a thin one; there the drop ends, too
            if (film > ink + 1.6 * least && (film < light || i < 12)) {
                std::size_t k = i;
                while (k + 1 < g.size() && g[k] < 0.5 * (ink + film)) ++k;
                ends.push_back(double(k) - 3);
            }
            break;
        }
    }
    return columns > 8 && ends.size() > 0.6 * columns ? std::max(0.0, median(ends)) : kNaN;
}

// The film beside the points X is seen down to `depth` below them (below a thin film on glass there are light and the mirror image).
bool filmSeen(const GrayImage& im, const Pt X[2], double T, double depth) {
    int film = 0, all = 0;
    for (int s = 0; s < 2; ++s)
        for (double o = 10; o <= 22; o += 3)
            for (double d = 3; d <= depth + 8; d += 2) ++all, film += sample(im, X[s].x + (s ? o : -o), X[s].y + d) < T;
    return film > 0.95 * all;
}

// Flat drops (about 12 to 70 degrees). Their outline is one height per column, so it is followed column by column:
// 1. From a crest outwards along the bright-to-dark edge, as far as it stays on one circular arc.
// 2. Where the film's rear edge crosses the drop, the outline goes on in front of the film: the drop is darker than
//    the film, often with a thin bright rim between them. It is followed along the arc to its end, the contact point.
// 3. What the arc ends with tells a drop from a bump of the film: a corner with the film's edge, or the outline
//    going on in front of the film. A bump runs out smoothly.
std::vector<FilmDrop> findFlatDrops(const GrayImage& im, double minWidthPx, std::vector<FilmDrop>* doubtful) {
    std::vector<FilmDrop> out;
    const bool debug = qEnvironmentVariableIsSet("LIBREDROP_DEBUG");
    const double dark0 = percentile(im, 0.02), T0 = 0.5 * (dark0 + percentile(im, 0.98));
    std::vector<Pt> tops = crests(im, T0);
    std::sort(tops.begin(), tops.end(), [](Pt a, Pt b) { return a.y < b.y; });
    std::vector<double> E(std::size_t(im.w), kNaN);
    int xa = 0, xb = -1;
    // the edge near y in column x (bright above, dark below); NaN: none within reach
    auto edgeAt = [&](int x, double y, double reach, double T) {
        double best = kNaN;
        for (int k = std::max(1, int(y - reach)); k <= std::min(im.h - 1.0, y + reach + 1); ++k) {
            const double a = im.at(x, k - 1), b = im.at(x, k);
            if (a >= T && b < T) {
                const double e = k - 1 + (a - T) / (a - b);
                if (!std::isfinite(best) || std::abs(e - y) < std::abs(best - y)) best = e;
            }
        }
        return std::isfinite(best) && std::abs(best - y) <= reach ? best : kNaN;
    };
    auto follow = [&](Pt apex, double T) {
        std::fill(E.begin(), E.end(), kNaN);
        const int x0 = int(apex.x);
        E[std::size_t(x0)] = edgeAt(x0, apex.y, 3, T);
        xa = xb = x0;
        if (!std::isfinite(E[std::size_t(x0)])) return false;
        for (int dir : {-1, 1}) {
            double y = E[std::size_t(x0)], slope = 0;
            int miss = 0;
            for (int x = x0 + dir; x > 0 && x < im.w - 1; x += dir) {
                const double e = edgeAt(x, y + slope, 2.5 + 0.5 * std::abs(slope), T);
                if (!std::isfinite(e)) {
                    if (++miss > 3) break;
                    y += slope;
                    continue;
                }
                miss = 0;
                E[std::size_t(x)] = e;
                slope = std::clamp(0.8 * slope + 0.2 * (e - y), -2.5, 2.5), y = e;
                (dir < 0 ? xa : xb) = x;
            }
        }
        return true;
    };
    auto arcOver = [&](int a, int b) {
        std::vector<Pt> P;
        for (int x = std::max(a, xa); x <= std::min(b, xb); ++x)
            if (std::isfinite(E[std::size_t(x)])) P.push_back({double(x), E[std::size_t(x)]});
        return circleThrough(P);
    };
    auto off = [&](const Arc& c, int x) {   // of the edge from the arc, along its normal (positive: outside)
        const double y = E[std::size_t(std::clamp(x, 0, im.w - 1))];
        return std::isfinite(y) ? std::hypot(x - c.xc, y - c.yc) - c.r : kNaN;
    };
    auto grow = [&](Pt apex, int* L, int* R, Arc* arc) {
        const int w0 = std::max(12, int(0.3 * minWidthPx));
        int a = int(apex.x) - w0, b = int(apex.x) + w0;
        if (a < xa || b > xb) return false;
        Arc c = arcOver(a, b);
        auto good = [&](const Arc& q, int p, int r) {
            if (!q.ok || q.yc < apex.y || q.rms > 0.5 + 0.003 * (r - p)) return false;
            for (int e : {p, r}) {   // the ends themselves
                std::vector<double> d;
                for (int k = 0; k < 7; ++k) d.push_back(off(q, e == p ? p + k : r - k));
                double m = 0;
                int n = 0;
                for (double v : d)
                    if (std::isfinite(v)) m += v, ++n;
                if (n < 3 || std::abs(m / n) > 0.8 + 0.004 * (r - p)) return false;
            }
            return true;
        };
        // (over so few columns a flat top may seem straight: the first test is only of the scatter)
        if (!c.ok || c.rms > 0.7) return false;
        bool more = true;
        while (more) {
            more = false;
            for (int s = 0; s < 2; ++s) {
                const int step = std::max(3, (b - a) / 16);
                for (int d : {step, 3}) {
                    const int p = s ? a : std::max(xa, a - d), r = s ? std::min(xb, b + d) : b;
                    if (p == a && r == b) continue;
                    const Arc q = arcOver(p, r);
                    if (r - p < 4 * w0 ? (!q.ok || q.rms > 0.7) : !good(q, p, r)) continue;
                    a = p, b = r, c = q, more = true;
                    break;
                }
            }
        }
        *L = a, *R = b, *arc = c;
        return good(c, a, b);
    };
    for (const Pt& apex : tops) {
        if (std::any_of(out.begin(), out.end(), [&](const FilmDrop& f) { return apex.x > f.left.x - 5 && apex.x < f.right.x + 5 && apex.y > f.yc - f.radius - 5; })) continue;
        if (!follow(apex, T0)) continue;
        int L = 0, R = 0;
        Arc c;
        if (!grow(apex, &L, &R, &c) || R - L < minWidthPx) continue;
        // this drop's own grey levels
        FilmDrop f;
        std::vector<double> bg, dk;
        for (int x = L; x <= R; x += 4) {
            const double nx = (x - c.xc) / c.r, ny = -std::sqrt(std::max(0.0, 1 - nx * nx));
            for (double o = 12; o <= 24; o += 4) bg.push_back(sample(im, x + o * nx, c.yc + (c.r + o) * ny));
            for (double o = 5; o <= 9; o += 2) dk.push_back(sample(im, x - o * nx, c.yc + (c.r - o) * ny));
        }
        f.background = median(bg), f.dark = median(dk);
        if (f.background - f.dark < 40) continue;
        const double T = 0.5 * (f.background + f.dark);
        const Pt top{std::clamp(c.xc, L + 0.2 * (R - L), R - 0.2 * (R - L)), 0};
        if (!follow({top.x, c.yc - std::sqrt(std::max(0.0, c.r * c.r - (top.x - c.xc) * (top.x - c.xc)))}, T)) continue;
        if (!grow({std::floor(top.x), c.yc - c.r}, &L, &R, &c) || R - L < minWidthPx) continue;
        if (c.xc < L + 0.15 * (R - L) || c.xc > R - 0.15 * (R - L)) continue;   // a slope, not a cap
        if (L < 6 || R > im.w - 7) continue;   // cut off by the picture's side
        // how far it stands up from the ends of its bright-to-dark edge: the film's own roughness is lower
        const double rises = std::min(E[std::size_t(L)], E[std::size_t(R)]) - (c.yc - c.r);
        if (R - L < std::max(minWidthPx, 0.03 * im.w) || !(rises > std::max(7.0, 0.01 * im.h)) || c.rms > 0.08 * rises) continue;

        const double step = 1.0 / c.r;   // one pixel along the arc
        auto at = [&](int s, double phi, double r) { return Pt{c.xc + (s ? 1 : -1) * r * std::sin(phi), c.yc - r * std::cos(phi)}; };
        double thetaEnd[2], kink[2];
        std::vector<Pt> half[2];
        Pt contact[2];
        double sigma[2];
        bool fine = true;
        bool overhangs = false;
        for (int s = 0; s < 2 && fine; ++s) {
            const int dir = s ? 1 : -1, end = s ? R : L;
            std::vector<double> ph, rr;   // polar angle (outwards on this side), radius
            for (int x = s ? L : R; x != end + dir; x += dir) {
                const double y = E[std::size_t(x)];
                if (!std::isfinite(y)) continue;
                ph.push_back(std::atan2(dir * (x - c.xc), c.yc - y)), rr.push_back(std::hypot(x - c.xc, y - c.yc));
            }
            if (ph.size() < 20) {
                fine = false;
                break;
            }
            const double span = 0.4 * (ph.back() - ph.front());
            Eigen::Vector3d q;
            // the last points round the corner towards the film: cut back to where they leave the arc before it
            for (int pass = 0; pass < 3; ++pass) {
                const double e = ph.back(), skip = std::max(6.0, 0.05 * (R - L)) * step;
                if (!parabola(ph, rr, e - skip - span, e - skip, &q)) break;
                std::size_t n = ph.size();
                while (n > 20) {
                    const double t = ph[n - 1] - (e - skip);
                    if (t <= 0 || std::abs(q[0] + q[1] * t + q[2] * t * t - rr[n - 1]) < 0.7) break;
                    --n;
                }
                if (n == ph.size()) break;
                ph.resize(n), rr.resize(n);
            }
            const double e = ph.back();
            if (!parabola(ph, rr, e - span, e, &q)) {
                fine = false;
                break;
            }
            auto arcR = [&](double phi) {
                const double t = phi - e;
                return q[0] + q[1] * t + q[2] * t * t;
            };
            const double last = e, lastR = rr.back();
            // the film's edge beside the drop
            const Pt p0 = at(s, last, lastR);
            const double slope = std::tan(last);   // of the arc at its end: falls outwards
            std::vector<Pt> edge;
            {
                const int d0 = 6;
                for (int d = d0; d <= d0 + 21; ++d) {
                    const int x = int(std::lround(p0.x)) + dir * d;
                    if (x < 0 || x >= im.w) break;
                    int y = std::max(1, int(p0.y - 0.5 * d - 10));
                    if (im.at(x, y) < T) continue;
                    const int yMax = std::min(im.h - 1, int(p0.y + d * slope + 12));
                    while (y <= yMax && im.at(x, y) >= T) ++y;
                    if (y > yMax) continue;
                    const double a = im.at(x, y - 1), b = im.at(x, y);
                    edge.push_back({double(d), y - 1 + (a - T) / (a - b)});
                }
            }
            kink[s] = kNaN, sigma[s] = 6;
            bool met = false;
            double phiC = last, rC = lastR;
            if (edge.size() >= 8) {
                std::vector<double> sl, ic;
                for (std::size_t i = 0; i < edge.size(); ++i)
                    for (std::size_t j = i + 5; j < edge.size(); ++j) sl.push_back((edge[j].y - edge[i].y) / (edge[j].x - edge[i].x));
                const double b = median(sl);
                for (const Pt& p : edge) ic.push_back(p.y - b * p.x);
                const double a = median(ic);
                kink[s] = (std::atan(slope) - std::atan(b)) * kDeg;
                if (a > p0.y - 6)   // the arc meets the film's edge
                    for (double phi = e - 0.06 * (R - L) * step; phi <= e + (8 + 0.06 * (R - L)) * step; phi += 0.25 * step) {
                        const Pt p = at(s, phi, arcR(phi));
                        if (p.y < a + b * dir * (p.x - p0.x)) continue;
                        phiC = phi, rC = arcR(phi);
                        sigma[s] = 1.5 + 0.3 * std::abs(phi - last) * c.r;
                        met = true;
                        break;
                    }
                // It ends steeply, high above the film: the widest place of an overhanging drop, not a contact point.
                if (!met && a > p0.y + 5 && last * kDeg > 60) overhangs = true;
            }
            contact[s] = at(s, phiC, rC);
            thetaEnd[s] = phiC * kDeg;
            for (std::size_t i = 0; i < ph.size() && ph[i] < phiC - 2 * step; ++i)
                if (ph[i] <= e || std::abs(rr[i] - arcR(ph[i])) < 2) half[s].push_back(at(s, ph[i], rr[i]));
        }
        if (!fine || overhangs) continue;
        const Pt edge[2] = {contact[0], contact[1]};
        // does it stand there, or lower, in front of that edge?
        const Front front = lookInFront(im, c, half, contact, f.dark, f.background);
        if (front.state == Front::Lower || front.state == Front::Between)
            for (int s = 0; s < 2; ++s) {
                contact[s] = front.contact[s], sigma[s] = front.sigma[s];
                thetaEnd[s] = std::abs(std::atan2(contact[s].x - c.xc, c.yc - contact[s].y)) * kDeg;
                // (beside the edge that crosses it the blur bends the outline outwards)
                const Pt a = edge[0], b = edge[1];
                half[s].erase(std::remove_if(half[s].begin(), half[s].end(), [&](Pt p) { return p.y > a.y + (b.y - a.y) * (p.x - a.x) / (b.x - a.x) - 6; }), half[s].end());
                half[s].insert(half[s].end(), front.more[s].begin(), front.more[s].end());
            }
        if (front.state == Front::NoTelling || front.state == Front::AtEdge) {
            // It stands on the edge as far as can be told. Its dark may still go on a little below: then it may stand down there,
            // and the angle's uncertainty takes in that choice.
            const double d = endOfDark(im, edge, 0.5 * (edge[0].y + edge[1].y) - (c.yc - c.r), f.background);
            f.sameDark = front.state == Front::NoTelling && !std::isfinite(d);
            if (d > 1.5)
                for (int s = 0; s < 2; ++s) {
                    const double lower = std::acos(std::clamp((c.yc - contact[s].y - d) / c.r, -1.0, 1.0)) * kDeg;
                    f.doubt += 0.5 * std::abs(lower - thetaEnd[s]);
                }
            if (debug) qDebug("flat drop: its dark ends %.1f px below the line", d);
        }
        f.left = contact[0], f.right = contact[1];
        f.hidden = front.state == Front::Hidden;
        f.lower = front.state == Front::Lower, f.between = front.state == Front::Between, f.atEdge = front.state == Front::AtEdge;
        const double base = std::hypot(f.right.x - f.left.x, f.right.y - f.left.y), tilt = f.baseline().angle * kDeg;
        const double theta = 0.5 * (thetaEnd[0] + thetaEnd[1]);
        // a corner on each side: the outline goes on in front of the film, or it meets the film's edge at an angle
        int corners = 0;
        for (int s = 0; s < 2; ++s) corners += front.state == Front::Lower || kink[s] > std::max(8.0, 0.5 * theta);
        if (debug)
            qDebug("flat drop: centre (%.1f, %.1f) R %.1f rms %.2f columns %d..%d, bg %.0f dark %.0f, edge (%.1f, %.1f) (%.1f, %.1f), contacts (%.1f, %.1f) %.1f° and (%.1f, %.1f) %.1f°, "
                   "tilt %.1f°, rises %.1f, kink %.0f / %.0f°, corners %d, front: state %d depth %.1f contrast %.1f seen %.2f / %.2f range %.1f offset %.1f",
                   c.xc, c.yc, c.r, c.rms, L, R, f.background, f.dark, edge[0].x, edge[0].y, edge[1].x, edge[1].y, f.left.x, f.left.y, thetaEnd[0], f.right.x, f.right.y, thetaEnd[1], tilt, rises,
                   kink[0], kink[1], corners, int(front.state), front.depth, front.contrast, front.seen[0], front.seen[1], front.range, front.offset);
        f.flat = true;
        if (base < minWidthPx || theta < 10 || theta > 80 || corners < 2) {
            if (doubtful && rises > 0.015 * im.h && base > minWidthPx) doubtful->push_back(f);
            continue;
        }
        f.xc = c.xc, f.yc = c.yc, f.radius = c.r;
        f.phiL = thetaEnd[0], f.phiR = thetaEnd[1];
        f.sigmaL = sigma[0], f.sigmaR = sigma[1];
        f.hiddenL = f.hiddenR = front.depth;
        for (auto it = half[0].rbegin(); it != half[0].rend(); ++it)
            if (it->x < c.xc) f.outline.push_back(*it);
        for (const Pt& p : half[1])
            if (p.x >= c.xc) f.outline.push_back(p);
        out.push_back(std::move(f));
    }
    return out;
}

}  // namespace

std::vector<FilmDrop> findFilmDrops(const GrayImage& im, double minWidthPx, std::vector<FilmDrop>* doubtful) {
    std::vector<FilmDrop> out = findRoundDrops(im, minWidthPx);
    for (FilmDrop& f : findFlatDrops(im, minWidthPx, doubtful)) {
        // found both ways: up to about 75 degrees the flat drop's contact points are the better ones
        auto same = [&](const FilmDrop& o) { return !o.flat && o.xc > f.left.x && o.xc < f.right.x; };
        for (FilmDrop& o : out)
            if (same(o) && std::max(o.phiL, o.phiR) < 78) o.sameDark = f.sameDark, o.doubt = f.doubt;
        for (FilmDrop& o : out)
            if (same(o) && f.between) o.sigmaL = std::max(o.sigmaL, 2 * f.sigmaL), o.sigmaR = std::max(o.sigmaR, 2 * f.sigmaR);
        out.erase(std::remove_if(out.begin(), out.end(), [&](const FilmDrop& o) {
                      return same(o) && std::max({o.phiL, o.phiR, f.phiL, f.phiR}) < 78 && (f.lower || f.hidden || (f.atEdge && std::min(o.hiddenL, o.hiddenR) > 5));
                  }), out.end());
        if (std::none_of(out.begin(), out.end(), same)) out.push_back(std::move(f));
    }
    std::sort(out.begin(), out.end(), [](const FilmDrop& a, const FilmDrop& b) { return a.xc < b.xc; });
    if (qEnvironmentVariableIsSet("LIBREDROP_OUTLINE_DUMP"))   // debugging: contact points, then the outline
        if (FILE* d = std::fopen(qPrintable(qEnvironmentVariable("LIBREDROP_OUTLINE_DUMP")), "w")) {
            for (const FilmDrop& f : out) {
                std::fprintf(d, "drop %.1f %.1f %.1f %.1f\n", f.left.x, f.left.y, f.right.x, f.right.y);
                for (const Pt& p : f.outline) std::fprintf(d, "%.1f %.1f\n", p.x, p.y);
            }
            std::fclose(d);
        }
    return out;
}

namespace {
// How far below the line through X the rim of a drop (circle of radius R, contact angle theta) is seen darker than the film
// beside it, on both sides: its middle may be as light as the film.
double rimBelow(const GrayImage& im, const Pt X[2], double R, double theta, double least) {
    double both = 1e9;
    for (int s = 0; s < 2; ++s) {
        const double dir = s ? 1 : -1, xc = X[s].x - dir * R * std::sin(theta), yc = X[s].y + R * std::cos(theta);
        int good = 0;
        double off = 0;
        for (int d = 2, weak = 0; d < 0.6 * R && weak < 5; ++d) {
            const double y = X[s].y + d, v = R * R - (y - yc) * (y - yc);
            if (v <= 0 || y > im.h - 4) break;
            const double x = xc + dir * std::sqrt(v);
            double most = 0, at = off;
            for (double o = off - 1.5; o <= off + 1.51; o += 0.5) {
                double step = 0;
                for (int k = -1; k <= 1; ++k)
                    for (int w = 2; w <= 5; ++w) step += (sample(im, x + dir * (o + w), y + k) - sample(im, x + dir * (o - w), y + k)) / 12;
                if (step > most) most = step, at = o;
            }
            if (most > least) weak = 0, good = d, off = at;
            else ++weak;
        }
        both = std::min(both, double(good));
    }
    return both;
}
}  // namespace

void lookBelow(const GrayImage& im, DropAnalysis* a) {
    if (!a->ok || a->baseline.reflection || !(a->apexRadiusPx > 0)) return;
    const AngleResult* m = nullptr;
    for (const char* n : {"young-laplace", "tangent", "circle"})
        if (const AngleResult* r = a->method(QString::fromLatin1(n)); !m && r && r->ok) m = r;
    if (!m) return;
    const Pt X[2] = {a->baseline.toImage(m->contactL), a->baseline.toImage(m->contactR)};
    if (!(X[1].x - X[0].x > 10)) return;
    double d = endOfDark(im, X, a->heightPx, a->background);
    const double sn = std::max(0.2, std::sin(m->mean() / kDeg)), R = std::max(0.5 * a->baseWidthPx / sn, a->apexRadiusPx);
    const double rim = m->mean() < 95 ? rimBelow(im, X, 0.5 * a->baseWidthPx / sn, m->mean() / kDeg, 0.03 * a->background) : 0;
    if (rim > 6 && !(d > rim)) d = rim;
    if (!(d > 1.5) || !filmSeen(im, X, a->threshold, d)) return;
    const double change = std::acos(std::clamp(std::cos(m->mean() / kDeg) - d / R, -1.0, 1.0)) * kDeg - m->mean();
    if (change > 8)
        a->checks.push_back({Check::Error, QStringLiteral("hidden"),
                             QStringLiteral("The contact points are hidden: the film's rear edge crosses the drop above them (the drop is "
                                            "seen below that line, too). Set the baseline by hand: drag its two ends to the points "
                                            "where the drop meets the film, or lower the camera to the height of the film.")});
    else
        a->angleUncertainty = std::hypot(std::isfinite(a->angleUncertainty) ? a->angleUncertainty : 0.0, 0.5 * change);
}

void takeDoubt(const FilmDrop& f, DropAnalysis* a) {
    if (!a->ok || f.hidden) return;
    if (f.unsure > 0) a->angleUncertainty = std::hypot(std::isfinite(a->angleUncertainty) ? a->angleUncertainty : 0.0, f.unsure);
    if (f.doubt > 0) a->angleUncertainty = std::hypot(std::isfinite(a->angleUncertainty) ? a->angleUncertainty : 0.0, f.doubt);
    if (f.sameDark && !a->hasCheck(QStringLiteral("dark-film"))) a->checks.push_back({Check::Info, QStringLiteral("dark-film"),
                         QStringLiteral("The film is as dark as the drop: if the film's rear edge is seen behind the drop, the angle reads too low.")});
}

DropAnalysis measureFilmDrop(const GrayImage& im, const FilmDrop& f, const DropOptions& opt) {
    DropOptions o = opt;
    o.baseline = f.baseline();
    o.outline = f.outline;
    o.dark = f.dark, o.background = f.background;
    o.sigmaL = f.sigmaL, o.sigmaR = f.sigmaR;
    // blur fills the wedge between a drop and the film: leave out more of the outline than on a flat, clean edge
    o.minHeightPx = std::max(opt.minHeightPx, std::min(6.0, 0.08 * f.radius));
    DropAnalysis a = analyzeDrop(im, o);
    takeDoubt(f, &a);
    bool unclear = false;
    if ((f.below > 0 || f.lower) && a.ok && a.apexRadiusPx > 0) {   // the corner is seen dark against dark: blur moves it along the outline
        const AngleResult* yl = a.method(QStringLiteral("young-laplace"));
        unclear = f.below > 0 && (!yl || !yl->ok || !std::isfinite(a.angleUncertainty));
        if (std::isfinite(a.edgeWidthPx)) a.angleUncertainty = std::hypot(a.angleUncertainty, (f.below > 0 ? 0.3 : 0.2) * a.edgeWidthPx / a.apexRadiusPx * kDeg);
    }
    if (unclear)
        a.checks.push_back({opt.baselineByHand ? Check::Warning : Check::Error, QStringLiteral("hidden"),
                            QStringLiteral("The contact points are not seen clearly enough: they lie in front of the film, below its rear edge. Set the "
                                           "baseline by hand: drag its two ends to the points where the drop meets the film, or lower the camera to "
                                           "the height of the film.")});
    if (f.hidden)
        a.checks.push_back({opt.baselineByHand ? Check::Warning : Check::Error, QStringLiteral("hidden"),
                            f.flat || f.windowBelow <= 0 ? QStringLiteral("The contact points are hidden: the film's rear edge crosses the drop above them (the drop is "
                                                    "seen below that line, too). Set the baseline by hand: drag its two ends to the points "
                                                    "where the drop meets the film, or lower the camera to the height of the film.") :
                            QStringLiteral("The contact points are hidden: the film's edge crosses the drop above them (light through "
                                           "the drop is seen below that line). Set the baseline by hand: drag its two ends to the points "
                                           "where the drop meets the film, or lower the camera to the height of the film.")});
    return a;
}

}  // namespace ld

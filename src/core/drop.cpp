#include "drop.h"

#include <Eigen/Dense>
#include <algorithm>
#include <cmath>
#include <functional>
#include <numeric>

#include "film.h"
#include "landing.h"
#include "mirror.h"
#include "pendant.h"
#include "report.h"
#include "scene.h"
#include "younglaplace.h"

namespace ld {

namespace {

constexpr double kDeg = 180.0 / M_PI;

double bilinear(const GrayImage& im, double x, double y) {
    x = std::clamp(x, 0.0, im.w - 1.001);
    y = std::clamp(y, 0.0, im.h - 1.001);
    const int x0 = int(x), y0 = int(y);
    const double fx = x - x0, fy = y - y0;
    return (1 - fx) * (1 - fy) * im.at(x0, y0) + fx * (1 - fy) * im.at(x0 + 1, y0) +
           (1 - fx) * fy * im.at(x0, y0 + 1) + fx * fy * im.at(x0 + 1, y0 + 1);
}

// Line through points (least squares y = a + b x), refitted without points more than 2 px off.
bool fitLine(const std::vector<Pt>& pts, double* a, double* b, double* rms) {
    std::vector<Pt> use = pts;
    for (int pass = 0; pass < 3; ++pass) {
        if (use.size() < 6) return false;
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (const Pt& p : use) sx += p.x, sy += p.y, sxx += p.x * p.x, sxy += p.x * p.y;
        const double n = double(use.size()), det = n * sxx - sx * sx;
        if (std::abs(det) < 1e-9) return false;
        *b = (n * sxy - sx * sy) / det;
        *a = (sy - *b * sx) / n;
        double ss = 0;
        for (const Pt& p : use) ss += std::pow(p.y - *a - *b * p.x, 2);
        *rms = std::sqrt(ss / n);
        std::vector<Pt> keep;
        for (const Pt& p : pts)
            if (std::abs(p.y - *a - *b * p.x) < std::max(2.0, 3 * *rms)) keep.push_back(p);
        if (keep.size() == use.size()) break;
        use = keep;
    }
    return true;
}

// Substrate edge in the outer columns: first bright→dark crossing from the top that stays dark below.
Baseline findBaseline(const GrayImage& im, double T) {
    Baseline bl;
    std::vector<Pt> pts;
    const int run = std::max(6, im.h / 40);
    auto column = [&](int x) {
        for (int y = 1; y < im.h - run; ++y) {
            if (im.at(x, y - 1) >= T && im.at(x, y) < T) {
                bool solid = true;
                for (int k = 1; k <= run && solid; ++k) solid = im.at(x, y + k) < T;
                if (!solid) continue;
                const double a = im.at(x, y - 1), c = im.at(x, y);
                pts.push_back({double(x), y - 1 + (a - T) / (a - c)});
                return;
            }
        }
    };
    for (int x = int(0.02 * im.w); x < int(0.12 * im.w); ++x) column(x);
    const std::size_t nLeft = pts.size();
    for (int x = int(0.88 * im.w); x < int(0.98 * im.w); ++x) column(x);
    // a drop (or anything else) in these columns lies above the substrate: keep the lowest edges of each side
    auto lowest = [](std::vector<Pt> side) {
        if (side.size() < 6) return std::vector<Pt>{};
        std::vector<double> ys;
        for (const Pt& p : side) ys.push_back(p.y);
        std::sort(ys.begin(), ys.end());
        const double ref = ys[std::size_t(0.9 * double(ys.size() - 1))];
        std::vector<Pt> keep;
        for (const Pt& p : side)
            if (std::abs(p.y - ref) < 5.0) keep.push_back(p);
        return keep;
    };
    const std::vector<Pt> L = lowest({pts.begin(), pts.begin() + long(nLeft)});
    const std::vector<Pt> R = lowest({pts.begin() + long(nLeft), pts.end()});
    // each side on its own must look like a substrate edge: straight and nearly level
    auto sideOk = [](const std::vector<Pt>& side, double* a, double* b, double most = 5) {
        double rms;
        return side.size() >= 6 && fitLine(side, a, b, &rms) && rms < 1.0 && std::abs(*b) < std::tan(most * M_PI / 180);
    };
    double la = 0, lb = 0, ra = 0, rb = 0;
    const bool lOk = sideOk(L, &la, &lb), rOk = sideOk(R, &ra, &rb);
    double a, b, rms;
    // (tilted further than a side alone is believed: both sides lie on one line)
    double sa, sb;
    std::vector<Pt> line = L;
    line.insert(line.end(), R.begin(), R.end());
    const bool tilted = !(lOk && rOk) && sideOk(L, &sa, &sb, 11) && sideOk(R, &sa, &sb, 11) && fitLine(line, &a, &b, &rms) && rms < 0.5;
    if (tilted) {
    } else if (lOk && rOk) {
        std::vector<Pt> both = L;
        both.insert(both.end(), R.begin(), R.end());
        if (!fitLine(both, &a, &b, &rms)) return bl;
        // both sides on one line (a tilted stage is fine; a step between them is not)
        if (rms > 1.5) return bl;
    } else if (lOk || rOk) {
        a = lOk ? la : ra, b = lOk ? lb : rb, rms = 0;
        bl.oneSide = true;
    } else {
        return bl;
    }
    bl.p0 = {im.w / 2.0, a + b * im.w / 2.0};
    bl.angle = std::atan(b);
    bl.rmsPx = rms;
    bl.found = true;
    return bl;
}

// Baseline through the reflection contact points of the largest dark blob that is not the substrate or stage.
// Near 90 degrees the waist between a drop and its mirror image is shallow: blur fills it, and a lighter mirror image
// moves it. Two things tell the surface better, where they are seen: the step from the drop's dark to the lighter image,
// the same in most columns; or a silhouette that is the same upwards and downwards, about its middle row.
// How far (px) the surface lies below the line through pl and pr; NaN: neither is seen.
double mirrorPlane(const GrayImage& im, const std::vector<int>& lab, int id, int y0, int y1, Pt pl, Pt pr) {
    const double b = (pr.y - pl.y) / (pr.x - pl.x), base = pr.x - pl.x, ym = 0.5 * (pl.y + pr.y);
    const int reach = int(0.25 * std::max(y1 - y0, 20));
    std::vector<double> steps;
    int columns = 0;
    for (double t = 0.15; t <= 0.851; t += 0.02) {
        const double x = pl.x + t * base, y = pl.y + b * (x - pl.x);
        ++columns;
        if (y - reach < 6 || y + reach > im.h - 7) continue;
        auto mean = [&](double d) {   // (three rows, five columns)
            double m = 0;
            for (int i = -1; i <= 1; ++i)
                for (int k = -2; k <= 2; ++k) m += bilinear(im, x + k, y + d + i) / 15;
            return m;
        };
        double most = 0, at = 0;
        for (int d = -reach; d <= reach; ++d)
            if (const double g = mean(d + 3.0) - mean(d - 3.0); g > most) most = g, at = d;
        const double above = mean(at - 6), below = mean(at + 6);
        if (below - above < 14) continue;
        double d = at - 6;   // where it is half way
        while (d < at + 6 && mean(d) < 0.5 * (above + below)) d += 0.25;
        steps.push_back(d);
    }
    auto middle = [](std::vector<double> v) {
        std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
        return v[v.size() / 2];
    };
    if (steps.size() > 0.8 * columns) {
        const double m = middle(steps);
        std::vector<double> dev;
        for (double d : steps) dev.push_back(std::abs(d - m));
        if (middle(dev) < 0.8) return m;
    }
    auto width = [&](int y) {
        int n = 0;
        for (int x = 0; x < im.w; ++x) n += lab[std::size_t(y) * im.w + x] == id;
        return n;
    };
    const double mid = 0.5 * (y0 + y1);
    const int half = (y1 - y0) / 2;
    if (half < 15 || std::abs(b) > 0.02) return kNaN;
    for (double part = 0.2; part <= 0.91; part += 0.1) {
        const int d = int(part * half);
        if (std::abs(width(int(std::floor(mid)) - d) - width(int(std::ceil(mid)) + d)) > 2) return kNaN;
    }
    return mid - ym;
}

Baseline findReflectionBaseline(const GrayImage& im, double T) {
    Baseline bl;
    std::vector<int> lab;
    const std::vector<Blob> blobs = labelDark(im, T, &lab);
    const Blob* best = nullptr;
    for (const Blob& c : blobs) {
        if (c.y1 >= im.h - 1 || (c.x0 == 0 && c.x1 == im.w - 1) || c.n < 50) continue;
        if (!best || c.n > best->n) best = &c;
    }
    Pt pl, pr;
    if (!best || !reflectionContacts(im, lab, *best, T, &pl, &pr)) return bl;
    if (!(pr.x > pl.x + 10)) return bl;
    const double b = (pr.y - pl.y) / (pr.x - pl.x);
    if (std::abs(b) > std::tan(5 * M_PI / 180)) return bl;
    bl.p0 = {0.5 * (pl.x + pr.x), 0.5 * (pl.y + pr.y)};
    bl.angle = std::atan(b);
    if (const double d = mirrorPlane(im, lab, best->id, best->y0, best->y1, pl, pr); std::abs(d) > 0.7) bl.p0.y += d;
    else bl.faint = std::isnan(d);
    bl.found = true;
    bl.reflection = true;
    return bl;
}

// Levenberg–Marquardt with a forward-difference Jacobian.
Eigen::VectorXd levenbergMarquardt(const std::function<Eigen::VectorXd(const Eigen::VectorXd&)>& f,
                                   Eigen::VectorXd p, const Eigen::VectorXd& step, int maxIt = 60) {
    Eigen::VectorXd r = f(p);
    double cost = r.squaredNorm(), lambda = 1e-3;
    for (int it = 0; it < maxIt; ++it) {
        Eigen::MatrixXd J(r.size(), p.size());
        for (int k = 0; k < p.size(); ++k) {
            Eigen::VectorXd q = p;
            q[k] += step[k];
            J.col(k) = (f(q) - r) / step[k];
        }
        const Eigen::MatrixXd JtJ = J.transpose() * J;
        const Eigen::VectorXd g = J.transpose() * r;
        bool improved = false;
        for (int tries = 0; tries < 8 && !improved; ++tries) {
            Eigen::MatrixXd A = JtJ;
            A.diagonal() += lambda * JtJ.diagonal().cwiseMax(1e-12);
            const Eigen::VectorXd dp = A.ldlt().solve(-g);
            const Eigen::VectorXd pn = p + dp;
            const Eigen::VectorXd rn = f(pn);
            if (rn.squaredNorm() < cost) {
                const double rel = (cost - rn.squaredNorm()) / std::max(cost, 1e-30);
                p = pn, r = rn, cost = rn.squaredNorm();
                lambda = std::max(lambda / 4, 1e-9);
                improved = true;
                if (rel < 1e-10) return p;
            } else {
                lambda *= 8;
            }
        }
        if (!improved) break;
    }
    return p;
}

struct Circle {
    double uc = 0, vc = 0, R = 0, rms = 0;
    bool ok = false;
};

Circle fitCircle(const std::vector<Pt>& P) {
    Circle c;
    if (P.size() < 5) return c;
    Eigen::MatrixXd A(P.size(), 3);
    Eigen::VectorXd b(P.size());
    for (std::size_t i = 0; i < P.size(); ++i) {
        A(Eigen::Index(i), 0) = P[i].x, A(Eigen::Index(i), 1) = P[i].y, A(Eigen::Index(i), 2) = 1;
        b[Eigen::Index(i)] = -(P[i].x * P[i].x + P[i].y * P[i].y);
    }
    const Eigen::Vector3d s = A.colPivHouseholderQr().solve(b);
    Eigen::VectorXd p(3);
    p << -s[0] / 2, -s[1] / 2, 0;
    p[2] = std::sqrt(std::max(1e-9, p[0] * p[0] + p[1] * p[1] - s[2]));
    auto res = [&P](const Eigen::VectorXd& q) {
        Eigen::VectorXd r(P.size());
        for (std::size_t i = 0; i < P.size(); ++i) r[Eigen::Index(i)] = std::hypot(P[i].x - q[0], P[i].y - q[1]) - q[2];
        return r;
    };
    p = levenbergMarquardt(res, p, Eigen::Vector3d::Constant(1e-4 * std::max(1.0, p[2])), 30);
    c.uc = p[0], c.vc = p[1], c.R = p[2];
    c.rms = std::sqrt(res(p).squaredNorm() / double(P.size()));
    c.ok = std::isfinite(c.R) && c.R > 0;
    return c;
}

// Angle of the drop surface at a contact point from a tangent vector (tu, tv) pointing up along the surface.
double leftAngle(double tu, double tv) { return std::atan2(tv, tu) * kDeg; }
double rightAngle(double tu, double tv) { return std::atan2(tv, -tu) * kDeg; }

AngleResult circleMethod(const Circle& c) {
    AngleResult r;
    r.method = QStringLiteral("circle");
    if (!c.ok || std::abs(c.vc) >= c.R) {
        r.note = QStringLiteral("the circle does not cross the baseline");
        return r;
    }
    const double th = std::acos(std::clamp(-c.vc / c.R, -1.0, 1.0)) * kDeg;
    const double half = std::sqrt(c.R * c.R - c.vc * c.vc);
    r.left = r.right = th;
    r.contactL = {c.uc - half, 0};
    r.contactR = {c.uc + half, 0};
    r.rmsPx = c.rms;
    r.ok = true;
    return r;
}

// Direct least-squares ellipse (Fitzgibbon; Halíř–Flusser formulation) on normalised coordinates.
AngleResult ellipseMethod(const std::vector<Pt>& P) {
    AngleResult r;
    r.method = QStringLiteral("ellipse");
    if (P.size() < 8) return r;
    double mu = 0, mv = 0;
    for (const Pt& p : P) mu += p.x, mv += p.y;
    mu /= double(P.size()), mv /= double(P.size());
    double sc = 0;
    for (const Pt& p : P) sc = std::max({sc, std::abs(p.x - mu), std::abs(p.y - mv)});
    const Eigen::Index n = Eigen::Index(P.size());
    Eigen::MatrixXd D1(n, 3), D2(n, 3);
    for (Eigen::Index i = 0; i < n; ++i) {
        const double x = (P[std::size_t(i)].x - mu) / sc, y = (P[std::size_t(i)].y - mv) / sc;
        D1.row(i) << x * x, x * y, y * y;
        D2.row(i) << x, y, 1;
    }
    const Eigen::Matrix3d S1 = D1.transpose() * D1, S2 = D1.transpose() * D2, S3 = D2.transpose() * D2;
    const Eigen::Matrix3d T = -S3.inverse() * S2.transpose();
    Eigen::Matrix3d M = S1 + S2 * T;
    Eigen::Matrix3d C1inv;
    C1inv << 0, 0, 0.5, 0, -1, 0, 0.5, 0, 0;
    M = C1inv * M;
    Eigen::EigenSolver<Eigen::Matrix3d> es(M);
    Eigen::Vector3d a1;
    bool found = false;
    for (int k = 0; k < 3; ++k) {
        const Eigen::Vector3d v = es.eigenvectors().col(k).real();
        if (4 * v[0] * v[2] - v[1] * v[1] > 0) {
            a1 = v;
            found = true;
        }
    }
    if (!found) {
        r.note = QStringLiteral("no ellipse fits the outline");
        return r;
    }
    const Eigen::Vector3d a2 = T * a1;
    // conic in normalised coordinates: A x² + B xy + C y² + D x + E y + F = 0
    const double A = a1[0], B = a1[1], C = a1[2], D = a2[0], E = a2[1], F = a2[2];
    auto conic = [&](double u, double v) {
        const double x = (u - mu) / sc, y = (v - mv) / sc;
        return A * x * x + B * x * y + C * y * y + D * x + E * y + F;
    };
    auto grad = [&](double u, double v) {   // gradient in (u, v)
        const double x = (u - mu) / sc, y = (v - mv) / sc;
        return Pt{(2 * A * x + B * y + D) / sc, (B * x + 2 * C * y + E) / sc};
    };
    // intersections with v = 0
    const double y0 = -mv / sc;
    const double qa = A, qb = B * y0 + D, qc = C * y0 * y0 + E * y0 + F;
    const double disc = qb * qb - 4 * qa * qc;
    if (disc <= 0 || std::abs(qa) < 1e-15) {
        r.note = QStringLiteral("the ellipse does not cross the baseline");
        return r;
    }
    double x1 = (-qb - std::sqrt(disc)) / (2 * qa), x2 = (-qb + std::sqrt(disc)) / (2 * qa);
    if (x1 > x2) std::swap(x1, x2);
    const double uL = mu + sc * x1, uR = mu + sc * x2;
    auto angleAt = [&](double u, bool left) {
        const Pt g = grad(u, 0);
        double tu = -g.y, tv = g.x;              // tangent ⟂ gradient, pointing up
        if (tv < 0) tu = -tu, tv = -tv;
        return left ? leftAngle(tu, tv) : rightAngle(tu, tv);
    };
    r.left = angleAt(uL, true);
    r.right = angleAt(uR, false);
    r.contactL = {uL, 0};
    r.contactR = {uR, 0};
    double ss = 0;                               // Sampson distance
    for (const Pt& p : P) {
        const Pt g = grad(p.x, p.y);
        ss += std::pow(conic(p.x, p.y), 2) / std::max(1e-30, g.x * g.x + g.y * g.y);
    }
    r.rmsPx = std::sqrt(ss / double(P.size()));
    r.ok = true;
    return r;
}

// Quadratic fitted to the outline near each contact point, in a frame along the surface there (from a first
// guess: the Young–Laplace or circle result), so it is equally well conditioned at 5° and 170°. Two passes:
// the second uses the first pass's angle and contact point. Left and right are fitted separately.
AngleResult tangentMethod(const std::vector<Pt>& P, const AngleResult& guess, double height, double vmin) {
    AngleResult r;
    r.method = QStringLiteral("tangent");
    if (!guess.ok) return r;
    const double halfBase = 0.5 * (guess.contactR.x - guess.contactL.x);
    // long enough to rise well above the substrate (flat drops), at most half the drop
    const double thGuess = 0.5 * (guess.left + guess.right) / kDeg;
    const double zone = std::min(std::max(std::clamp(0.15 * (height + halfBase), 8.0, 60.0),
                                          (vmin + 8.0) / std::max(0.05, std::sin(thGuess))),
                                 0.6 * std::max(halfBase, height / 3.73));   // (above 150° the base says little about the size)
    double rss = 0;
    int nAll = 0;
    for (int side = 0; side < 2; ++side) {
        const double sgn = side == 0 ? 1 : -1;          // the right side is mirrored onto the left
        double th = (side == 0 ? guess.left : guess.right) / kDeg;
        double cu = sgn * (side == 0 ? guess.contactL.x : guess.contactR.x);
        for (int pass = 0; pass < 2; ++pass) {
            const double tu = std::cos(th), tv = std::sin(th), nu = -tv, nv = tu;
            std::vector<double> S, W;
            for (const Pt& p : P) {
                const double u = sgn * p.x - cu, v = p.y;
                if (v > vmin + 1.0 && std::hypot(u, v) < zone && u < halfBase) {
                    S.push_back(u * tu + v * tv);
                    W.push_back(u * nu + v * nv);
                }
            }
            if (S.size() < 6) {
                r.note = QStringLiteral("too few outline points near the contact points");
                return r;
            }
            Eigen::MatrixXd A(S.size(), 3);
            Eigen::VectorXd b(S.size());
            for (std::size_t i = 0; i < S.size(); ++i) {
                A.row(Eigen::Index(i)) << 1, S[i], S[i] * S[i];
                b[Eigen::Index(i)] = W[i];
            }
            const Eigen::Vector3d c = A.colPivHouseholderQr().solve(b);
            // where the fitted curve meets the baseline: v(s) = s·sinθ + w(s)·cosθ = 0, the root nearest s = 0
            const double qa = c[2] * tu, qb = tv + c[1] * tu, qc = c[0] * tu;
            double s0;
            if (std::abs(qa) < 1e-12) {
                s0 = -qc / qb;
            } else {
                const double disc = qb * qb - 4 * qa * qc;
                if (disc < 0) {
                    r.note = QStringLiteral("the side fit does not reach the baseline");
                    return r;
                }
                const double q1 = (-qb - std::sqrt(disc)) / (2 * qa), q2 = (-qb + std::sqrt(disc)) / (2 * qa);
                s0 = std::abs(q1) < std::abs(q2) ? q1 : q2;
            }
            const double w0 = c[0] + c[1] * s0 + c[2] * s0 * s0;
            cu += s0 * tu + w0 * nu;
            th += std::atan(c[1] + 2 * c[2] * s0);
            if (pass == 1) {
                rss += (A * c - b).squaredNorm();
                nAll += int(S.size());
            }
        }
        if (side == 0) {
            r.left = th * kDeg;
            r.contactL = {cu, 0};
        } else {
            r.right = th * kDeg;
            r.contactR = {-cu, 0};
        }
    }
    r.rmsPx = std::sqrt(rss / std::max(1, nAll));
    r.ok = std::isfinite(r.left) && std::isfinite(r.right);
    return r;
}

// Signed distance from (x, z) to the profile polyline (dimensionless): negative inside the drop. A signed
// residual keeps the least-squares problem smooth where points cross the curve.
double profileDistance(const Profile& pr, double x, double z) {
    double best = 1e300, sign = 1;
    // No point of the path is nearer than the distance here less the way to it along the path: whatever cannot come
    // nearer than the nearest of some points along it is passed over (same result, some 20 times faster).
    const std::size_t n = pr.X.size();
    const double ds = n > 3 ? pr.S[3] - pr.S[2] : 0;   // (no step is longer)
    double bound = 1e300;
    for (std::size_t i = 0; i < n; i += 16) bound = std::min(bound, (x - pr.X[i]) * (x - pr.X[i]) + (z - pr.Z[i]) * (z - pr.Z[i]));
    bound = std::sqrt(bound);
    for (std::size_t i = 1; i < n; ++i) {
        const double ax = pr.X[i - 1], az = pr.Z[i - 1], bx = pr.X[i] - ax, bz = pr.Z[i] - az;
        const double L = bx * bx + bz * bz;
        const double t = L > 0 ? std::clamp(((x - ax) * bx + (z - az) * bz) / L, 0.0, 1.0) : 0.0;
        const double d = std::pow(x - ax - t * bx, 2) + std::pow(z - az - t * bz, 2);
        if (d < best) {
            best = d;
            sign = bx * (z - az) - bz * (x - ax) > 0 ? -1 : 1;   // left of the path from the apex = inside
        }
        if (const double spare = std::sqrt(d) - bound; ds > 0 && spare > 4 * ds) i += std::size_t(spare / ds) - 2;
    }
    return sign * std::sqrt(best);
}

struct YLFit {
    AngleResult r;
    double b = 0, bond = 0, volume = 0, top = 0;   // top: the apex above the baseline
    double stretched = 0;    // the angle a fit with a negative Bond number would give differs by this much (degrees)
    std::vector<Pt> curve;   // the fitted profile, baseline frame, left contact → apex → right contact
};

YLFit youngLaplaceMethod(const std::vector<Pt>& Pall, const Circle& c, double bondPerPx2, bool round = false) {
    YLFit out;
    out.r.method = QStringLiteral("young-laplace");
    if (!c.ok) return out;
    std::vector<Pt> P;                           // at most 400 points, evenly spread
    const std::size_t stride = std::max<std::size_t>(1, Pall.size() / 400);
    for (std::size_t i = 0; i < Pall.size(); i += stride) P.push_back(Pall[i]);
    const bool fixed = bondPerPx2 > 0 || round;
    auto bondOf = [&](const Eigen::VectorXd& q) { return round ? 0.0 : fixed ? bondPerPx2 * q[2] * q[2] : q[3]; };
    auto res = [&](const Eigen::VectorXd& q) {
        const double u0 = q[0], H = q[1], b = std::max(1.0, q[2]);
        const Profile pr = integrate(bondOf(q), M_PI - 1e-3, 0.01);
        Eigen::VectorXd r(P.size());
        for (std::size_t i = 0; i < P.size(); ++i)
            r[Eigen::Index(i)] = b * profileDistance(pr, std::abs(P[i].x - u0) / b, (H - P[i].y) / b);
        return r;
    };
    Eigen::VectorXd p(fixed ? 3 : 4);
    p[0] = c.uc, p[1] = c.vc + c.R, p[2] = c.R;
    if (!fixed) p[3] = 0.05;
    Eigen::VectorXd step = Eigen::VectorXd::Constant(p.size(), 1e-3 * c.R);
    if (!fixed) step[3] = 1e-3;
    p = levenbergMarquardt(res, p, step, 60);
    const double b = p[2], H = p[1], bond = bondOf(p);
    const Profile pr = integrate(bond, M_PI - 1e-4, 0.002);
    double x, ph, v;
    if (bond < 0) {   // gravity does not stretch a drop that stands on a surface
        Circle from = c;
        from.uc = p[0], from.vc = H - b, from.R = b;
        const double rms = std::sqrt(res(p).squaredNorm() / double(P.size()));
        YLFit sphere = youngLaplaceMethod(Pall, from, 0, true);
        if (sphere.r.ok && sphere.r.rmsPx < 5 + 2 * rms) {
            if (pr.atDepth(H / b, &x, &ph, &v)) sphere.stretched = std::abs(sphere.r.left - ph * kDeg);
            return sphere;
        }
    }
    if (!pr.atDepth(H / b, &x, &ph, &v)) {
        out.r.note = QStringLiteral("the fitted shape does not reach the baseline");
        return out;
    }
    out.r.left = out.r.right = ph * kDeg;
    out.r.contactL = {p[0] - x * b, 0};
    out.r.contactR = {p[0] + x * b, 0};
    out.r.rmsPx = std::sqrt(res(p).squaredNorm() / double(P.size()));
    out.r.ok = b > 0 && std::isfinite(ph);
    out.b = b;
    out.bond = bond, out.top = H;
    out.volume = v * b * b * b;
    std::vector<Pt> half;
    for (std::size_t i = 0; i < pr.Z.size() && pr.Z[i] <= H / b; i += 4) half.push_back({pr.X[i] * b, H - pr.Z[i] * b});
    half.push_back({x * b, 0});
    for (auto it = half.rbegin(); it != half.rend(); ++it) out.curve.push_back({p[0] - it->x, it->y});
    for (const Pt& q : half) out.curve.push_back({p[0] + q.x, q.y});
    return out;
}

void addCheck(DropAnalysis& a, Check::Level l, const QString& id, const QString& msg) { a.checks.push_back({l, id, msg}); }

}  // namespace

Pt Baseline::toUv(Pt p) const {
    const double c = std::cos(angle), s = std::sin(angle), dx = p.x - p0.x, dy = p.y - p0.y;
    return {dx * c + dy * s, dx * s - dy * c};
}

Pt Baseline::toImage(Pt q) const {
    const double c = std::cos(angle), s = std::sin(angle);
    return {p0.x + q.x * c + q.y * s, p0.y + q.x * s - q.y * c};
}

const AngleResult* DropAnalysis::method(const QString& name) const {
    for (const AngleResult& m : methods)
        if (m.method == name) return &m;
    return nullptr;
}

bool DropAnalysis::hasCheck(const QString& id) const {
    return std::any_of(checks.begin(), checks.end(), [&id](const Check& c) { return c.id == id; });
}

namespace {

// How much the mean angle changes when each contact point moves along the outline by its uncertainty: the outline's
// direction turns with its curvature there, and the mean takes half of each side (the baseline's tilt cancels).
constexpr const char* kMirror = "Surface not certain: drop and mirror image look like one outline. Set baseline by hand. Keep the dark edge of the stage out of the picture.";
constexpr double kUBase = 0.42, kUFloor = 0.32;   // (degrees)

double baselineUncertainty(const DropAnalysis& a, double sigmaL, double sigmaR) {
    const std::vector<Pt>& c = a.fitted;
    if (c.size() < 20 || !(a.apexRadiusPx > 0)) {   // no Young-Laplace profile: the circle through the outline
        const AngleResult* ci = a.method(QStringLiteral("circle"));
        if (!ci || !ci->ok || !(a.baseWidthPx > 0)) return kNaN;
        const double sn = std::max(0.2, std::sin(ci->mean() / kDeg)), R = 0.5 * a.baseWidthPx / sn;
        return std::hypot(0.5 * std::hypot(sigmaL, sigmaR) / (R * sn) * kDeg, 3.0);
    }
    const double L = std::max(6.0, 0.15 * a.apexRadiusPx);
    auto turn = [&](bool left) {   // curvature (1/px) over the last stretch L of the fitted outline
        const std::size_t n = c.size();
        auto p = [&](std::size_t i) { return left ? c[i] : c[n - 1 - i]; };
        std::vector<double> s{0}, dir;
        std::size_t i = 1;
        for (; i < n && s.back() < L; ++i) {
            const Pt q = p(i), o = p(i - 1);
            const double d = std::hypot(q.x - o.x, q.y - o.y);
            if (d < 1e-9) { s.push_back(s.back()), dir.push_back(dir.empty() ? 0 : dir.back()); continue; }
            s.push_back(s.back() + d), dir.push_back(std::atan2(q.y - o.y, q.x - o.x));
        }
        if (dir.size() < 3 || s.back() <= 0) return 1 / a.apexRadiusPx;
        const std::size_t k = dir.size() - 1;
        const double ds = 0.5 * (s[k] + s[k + 1]) - 0.5 * (s[0] + s[1]);
        return ds > 0 ? std::abs(std::remainder(dir[k] - dir[0], 2 * M_PI)) / ds : 1 / a.apexRadiusPx;
    };
    const double sine = std::abs(std::sin(0.5 * (a.methods[0].left + a.methods[0].right) / kDeg));
    // (near 0 and 180° the outline runs along the surface: a small step up is a long way along it, and turns further)
    const double sl = sine > 0.2 ? sine : std::min(0.2, std::sqrt(sine * sine + 0.25 * (sigmaL + sigmaR) * turn(true)));
    // (sigma: how far the contact point may lie along a steep outline; on a flat one the height decides)
    return 0.5 * std::hypot(turn(true) * sigmaL / sl, turn(false) * sigmaR / sl) * kDeg;
}

// What the baseline does to the angle, how far the methods and the two sides lie apart, and blur against the drop's size:
// factors set on drawn drops of known angle (tests/test_uncertainty.cpp), so that the true angle lies within +- in about
// 68 % of the pictures. A flat, clean picture still leaves some tenths of a degree.
double angleUncertaintyOf(const DropAnalysis& a, double baseline) {
    if (!std::isfinite(baseline)) return kNaN;
    const AngleResult *yl = a.method(QStringLiteral("young-laplace")), *tg = a.method(QStringLiteral("tangent"));
    const bool both = yl && yl->ok && tg && tg->ok;
    const AngleResult* ci = a.method(QStringLiteral("circle"));
    const double methods = both ? std::abs(yl->mean() - tg->mean())
                           : yl && yl->ok && ci && ci->ok && yl->mean() < 70 ? 2 * std::abs(yl->mean() - ci->mean()) : 0;
    const double sides = tg && tg->ok ? 0.5 * std::abs(tg->left - tg->right) : 0;
    const double blur = std::isfinite(a.edgeWidthPx) && a.apexRadiusPx > 0 ? a.edgeWidthPx / a.apexRadiusPx * kDeg : 0;
    // a low drop only a few times as high as its edge is wide: the blur rounds its corners off
    const double theta = yl && yl->ok ? yl->mean() : kNaN;
    const double low = theta < 60 && a.heightPx > 0 && std::isfinite(a.edgeWidthPx)
                           ? 0.35 * theta * std::min(1.0, (60 - theta) / 20) * std::max(0.0, a.edgeWidthPx / a.heightPx - 0.15) : 0;
    auto sq = [](double v) { return v * v; };
    return std::sqrt(sq(low) + sq(kUBase * baseline) + sq(0.25 * methods) + sq(0.21 * sides) + sq(0.008 * blur) + sq(kUFloor));
}

// The picture without the needle, when that hangs free above the drop (and its run in the top row): dark from the top row
// down to a gap above another dark thing on the surface.
GrayImage withoutNeedle(const GrayImage& im, double T, const std::vector<int>& lab, const std::vector<Blob>& blobs, const Baseline& bl, int* nl, int* nr) {
    auto id = [&](int x, int y) { return lab[std::size_t(y) * im.w + x]; };
    auto baseY = [&](double x) { return bl.p0.y + std::tan(bl.angle) * (x - bl.p0.x); };
    std::vector<char> free(blobs.size() + 1, 0);
    for (const Blob& b : blobs) free[std::size_t(b.id)] = b.y0 == 0 && b.n > 20 && b.y1 < std::min(baseY(b.x0), baseY(b.x1)) - 6;
    // what is left on the surface: a drop's width, at least
    int left = 0, most = 0;
    for (int x = 0; x < im.w; ++x) {
        int n = 0;
        for (int y = std::max(0, int(baseY(x)) - 8); y < std::min(im.h, int(baseY(x)) - 1); ++y) n += im.at(x, y) < T && !free[std::size_t(id(x, y))];
        left = n >= 2 ? left + 1 : 0, most = std::max(most, left);
    }
    if (most < 20) return {};
    int widest = 0;
    for (int x = 0, l = 0; x < im.w; ++x) {
        if (!free[std::size_t(id(x, 0))]) { l = x + 1; continue; }
        if (x - l + 1 > widest) widest = x - l + 1, *nl = l, *nr = x;
    }
    if (*nl < 0) return {};
    GrayImage out = im;
    const float bright = float(percentile(im, 0.98));
    for (int y = 0; y < im.h; ++y)
        for (int x = 0; x < im.w; ++x)
            if (free[std::size_t(id(x, y))]) out.at(x, y) = bright;
    return out;
}

Baseline chooseBaseline(const GrayImage& im, double T, const DropOptions& opt);

DropAnalysis measure(const GrayImage& im, const DropOptions& opt) {
    DropAnalysis a;
    if (im.w < 50 || im.h < 50) {
        a.error = QStringLiteral("image too small");
        return a;
    }
    a.dark = opt.dark >= 0 ? opt.dark : percentile(im, 0.02);
    a.background = opt.background >= 0 ? opt.background : percentile(im, 0.98);
    a.threshold = 0.5 * (a.dark + a.background);
    if (a.background < 60) {
        a.error = QStringLiteral("image too dark");
        addCheck(a, Check::Error, QStringLiteral("backlight"),
                 QStringLiteral("Image too dark (background %1 of 255). Turn the backlight on or raise the exposure.")
                     .arg(a.background, 0, 'f', 0));
        return a;
    }
    if (a.background - a.dark < 60)
        addCheck(a, Check::Warning, QStringLiteral("contrast"),
                 QStringLiteral("Low contrast (%1 levels). Check backlight and exposure.")
                     .arg(a.background - a.dark, 0, 'f', 0));
    const double T = a.threshold;

    a.baseline = opt.baseline ? *opt.baseline : chooseBaseline(im, T, opt);
    if (!a.baseline.found) {
        a.error = QStringLiteral("baseline not found");
        addCheck(a, Check::Error, QStringLiteral("baseline"),
                 QStringLiteral("Surface not found. Show the surface on both sides of the drop. Set baseline by hand."));
        return a;
    }
    const Baseline& bl = a.baseline;
    const bool traced = !opt.outline.empty();   // the outline is known: only the fits are to be made
    if (traced) a.outline = opt.outline;
    auto baseY = [&](double x) { return bl.p0.y + std::tan(bl.angle) * (x - bl.p0.x); };

    if (!traced) {
    // A needle that hangs free above the drop is no part of it, wherever it hangs and however it leans.
    int needleL = -1, needleR = -1;   // its run in the top row
    std::vector<int> lab;
    const std::vector<Blob> blobs = labelDark(im, T, &lab);
    const GrayImage without = withoutNeedle(im, T, lab, blobs, bl, &needleL, &needleR);
    bool freeNeedle = needleL >= 0;
    const GrayImage& g = freeNeedle ? without : im;
    auto isDark = [&](int x, int y) { return g.at(x, y) < T && y < baseY(x) - 1.0; };   // above the substrate
    // drop columns: dark pixels above the baseline
    std::vector<int> count(std::size_t(im.w), 0);
    for (int x = 0; x < im.w; ++x)
        for (int y = 0; y < std::min(im.h, int(baseY(x)) - 1); ++y) count[std::size_t(x)] += g.at(x, y) < T;
    const int xMax = int(std::max_element(count.begin(), count.end()) - count.begin());
    if (count[std::size_t(xMax)] < 3) {
        a.error = QStringLiteral("no drop");
        addCheck(a, Check::Error, QStringLiteral("nodrop"), QStringLiteral("No drop on the baseline."));
        return a;
    }
    int x0 = xMax, x1 = xMax;
    while (x0 > 0 && count[std::size_t(x0 - 1)] >= 2) --x0;
    while (x1 < im.w - 1 && count[std::size_t(x1 + 1)] >= 2) ++x1;
    if (x0 == 0 || x1 == im.w - 1) {
        // a dark line along the surface (the sample's edge, a scratch) can join the drop's columns to the edge:
        // count again without the last 3 px above the surface; only if the drop still reaches the edge is it cut off
        std::vector<int> strict(std::size_t(im.w), 0);
        for (int x = 0; x < im.w; ++x)
            for (int y = 0; y < std::min(im.h, int(baseY(x)) - 3); ++y) strict[std::size_t(x)] += g.at(x, y) < T;
        int s0 = xMax, s1 = xMax;
        while (s0 > 0 && strict[std::size_t(s0 - 1)] >= 2) --s0;
        while (s1 < im.w - 1 && strict[std::size_t(s1 + 1)] >= 2) ++s1;
        if (s0 > 0 && s1 < im.w - 1) {   // the drop ends inside: keep the loose ends only where they are the drop's tips
            if (x0 == 0) x0 = std::max(0, s0 - 3);
            if (x1 == im.w - 1) x1 = std::min(im.w - 1, s1 + 3);
        }
    }
    const int xc = (x0 + x1) / 2;
    // The drop itself cut off at the top? From the first row on it gets wider, fastest at the top; a needle does not, and
    // liquid climbing one gets wider faster and faster.
    auto topRun = [&](int s, int y) {
        int l = s, r = s;
        while (l > 0 && g.at(l - 1, y) < T) --l;
        while (r < im.w - 1 && g.at(r + 1, y) < T) ++r;
        return double(r - l + 1);
    };
    const int top = g.at(xc, 0) < T ? xc : g.at(xMax, 0) < T ? xMax : -1;
    bool cutTop = false;
    if (top >= 0 && baseY(top) > 20 && g.at(top, 8) < T && g.at(top, 16) < T) {
        const double w0 = topRun(top, 0), first = topRun(top, 8) - w0, then = topRun(top, 16) - w0 - first;
        cutTop = (first > 2.5 && first >= then - 1) ||
                 (w0 > 0.85 * (x1 - x0 + 1) && std::abs(topRun(top, int(baseY(top) / 2)) - w0) > 4);   // (cut near its widest row; a wide needle stays as wide)
    }
    if (cutTop)   // (the sides below give the angle all the same)
        addCheck(a, Check::Warning, QStringLiteral("top"),
                 QStringLiteral("Top of the drop cut off by the image edge; height and volume are calculated from the sides. Move the camera or use a smaller drop."));
    if (x0 == 0 || x1 == im.w - 1)
        addCheck(a, Check::Error, QStringLiteral("border"),
                 QStringLiteral("Cut off by the image edge. Move the sample or use a smaller drop."));

    // needle: a dark run at the top of the image above the drop, or (leaning) one that the drop is joined to; what else is
    // dark at the top has been taken away as free
    a.needle = freeNeedle;
    if (!cutTop) {
        int s = top;
        if (s < 0) {
            const int id = lab[std::size_t(std::max(0, int(baseY(xMax)) - 3)) * im.w + xMax], reach = int(0.2 * baseY(xc));
            for (int x = std::max(1, x0 - reach); id && x < std::min(im.w - 1, x1 + reach) && s < 0; ++x)
                if (lab[std::size_t(x)] == id) s = x;
        }
        if (s >= 0) {
            needleL = needleR = s;
            while (needleL > 0 && g.at(needleL - 1, 0) < T) --needleL;
            while (needleR < im.w - 1 && g.at(needleR + 1, 0) < T) ++needleR;
            a.needle = true, freeNeedle = false;
        }
    }
    if (a.needle) a.needleWidthPx = needleR - needleL + 1;
    // rows: left and right ends of the dark run through the drop centre
    struct Row {
        double y, l, r;
    };
    std::vector<Row> rows;
    const int yBottom = std::min(im.h - 1, int(std::floor(std::max(baseY(x0), baseY(x1)))));
    int col = xc;
    bool started = false;
    for (int y = yBottom; y >= 0; --y) {
        if (!isDark(col, y)) {
            // near the apex (or below the baseline on the high side of a tilted one) look for the run nearby
            int found = -1;
            for (int d = 1; d <= (x1 - x0) / 2 && found < 0; ++d) {
                if (col - d >= 0 && isDark(col - d, y)) found = col - d;
                else if (col + d < im.w && isDark(col + d, y)) found = col + d;
            }
            if (found < 0) {
                if (started) break;
                continue;
            }
            col = found;
        }
        started = true;
        int l = col, r = col;
        while (l > 0 && isDark(l - 1, y)) --l;
        while (r < im.w - 1 && isDark(r + 1, y)) ++r;
        // light passing through the drop leaves bright patches inside it: the outline is the outermost dark
        // pixel of the drop's columns in this row, not the end of the run through the centre
        for (int x = std::max(1, x0 - 1); x < l; ++x)
            if (isDark(x, y)) {
                l = x;
                break;
            }
        for (int x = std::min(im.w - 2, x1 + 1); x > r; --x)
            if (isDark(x, y)) {
                r = x;
                break;
            }
        if (l == 0 || r == im.w - 1) continue;
        // a side is an edge only where the run ends at background (not where it meets the substrate)
        const double al = g.at(l - 1, y), cl = g.at(l, y), ar = g.at(r + 1, y), cr = g.at(r, y);
        Row row{double(y), al >= T ? l - 1 + (al - T) / (al - cl) : kNaN, ar >= T ? r + (cr - T) / (cr - ar) : kNaN};
        rows.push_back(row);
        col = (l + r) / 2;
    }
    if (a.needle && !freeNeedle) {   // touching: the needle's centre column is dark all the way down to the substrate
        const int nx = (needleL + needleR) / 2;
        a.needleTouches = true;
        for (int y = 0; y < std::min(im.h, int(baseY(nx)) - 1) && a.needleTouches; ++y) a.needleTouches = g.at(nx, y) < T;
        const int id = lab[std::size_t(std::max(0, int(baseY(xMax)) - 3)) * im.w + xMax];
        a.needleTouches |= id && lab[std::size_t(nx)] == id;   // (it leans or is bent)
    }
    double neck = -1, half = 0, neckX = 0, lean = 0, wide = 0;   // where the needle leaves the drop (row, middle), and how it goes on below that
    auto onNeedle = [&](double x, double y) { return neck >= 0 && y < wide && std::abs(x - neckX - lean * (y - neck)) < half; };
    if (a.needleTouches && !rows.empty()) {   // leave out the needle: runs as narrow as it, above the widest row
        std::size_t widest = 0;
        for (std::size_t i = 0; i < rows.size(); ++i)
            if (std::isfinite(rows[i].l) && std::isfinite(rows[i].r) &&
                (!std::isfinite(rows[widest].l) || !std::isfinite(rows[widest].r) || rows[i].r - rows[i].l > rows[widest].r - rows[widest].l))
                widest = i;
        for (std::size_t i = widest; i < rows.size(); ++i)
            if (rows[i].r - rows[i].l < 1.6 * a.needleWidthPx) {
                std::size_t n = i;
                while (n < rows.size() && !(rows[n].r - rows[n].l < 1.15 * a.needleWidthPx + 2)) ++n;
                if (n < rows.size()) {
                    auto middle = [&](std::size_t k) { return 0.5 * (rows[k].l + rows[k].r); };
                    const std::size_t from = std::min(n + 4, rows.size() - 1), far = std::min(n + 44, rows.size() - 1);
                    if (far > from + 9 && std::isfinite(middle(from)) && std::isfinite(middle(far))) lean = (middle(from) - middle(far)) / (rows[from].y - rows[far].y);
                    wide = rows[widest].y, neck = rows[n].y, half = 0.5 * a.needleWidthPx + 3, neckX = middle(from) + lean * (neck - rows[from].y);
                }
                rows.resize(i);
                break;
            }
    }
    for (const Row& r : rows) {
        if (std::isfinite(r.l) && !onNeedle(r.l, r.y)) a.outline.push_back({r.l, r.y});
        if (std::isfinite(r.r) && !onNeedle(r.r, r.y)) a.outline.push_back({r.r, r.y});
    }
    // columns: top edge of the drop (from above, below the needle)
    std::vector<Pt> beside;   // (close to the needle: liquid may climb it there)
    for (int x = x0; x <= x1; ++x) {
        if (a.needle && !freeNeedle && neck < 0 && x >= needleL - 3 && x <= needleR + 3) continue;
        for (int y = 1; y < std::min(im.h, int(baseY(x)) - 1); ++y)
            if (g.at(x, y - 1) >= T && g.at(x, y) < T) {
                const double yy = y - 1 + (g.at(x, y - 1) - T) / (g.at(x, y - 1) - g.at(x, y));
                if (yy < baseY(x) - 1.5 && yy > neck && !onNeedle(x, yy))
                    (neck >= 0 && std::abs(x - neckX - lean * (yy - neck)) < 0.8 * a.needleWidthPx ? beside : a.outline).push_back({double(x), yy});
                break;
            }
    }
    if (!beside.empty()) {   // left out where they stand above the circle through the rest
        std::vector<Pt> rest;
        for (const Pt& p : a.outline) if (const Pt q = bl.toUv(p); q.y > opt.minHeightPx) rest.push_back(q);
        const Circle c = rest.size() >= 20 ? fitCircle(rest) : Circle{};
        double above = 0;
        for (const Pt& p : beside) {
            const Pt q = bl.toUv(p);
            above += (std::hypot(q.x - c.uc, q.y - c.vc) - c.R) / double(beside.size());
        }
        if (!c.ok || c.rms > 5 || above < 1) a.outline.insert(a.outline.end(), beside.begin(), beside.end());
    }

    }

    // baseline frame
    std::vector<Pt> P;
    double vmax = 0;
    for (const Pt& p : a.outline) {
        const Pt q = bl.toUv(p);
        vmax = std::max(vmax, q.y);
        if (q.y > opt.minHeightPx) P.push_back(q);
    }
    a.heightPx = vmax;
    if (P.size() < 20 || vmax < 4) {
        a.error = QStringLiteral("drop outline too small");
        addCheck(a, Check::Error, QStringLiteral("small"),
                 QStringLiteral("Too small or too flat (height %1 px).").arg(vmax, 0, 'f', 1));
        return a;
    }
    std::sort(P.begin(), P.end(), [](Pt p, Pt q) { return std::atan2(p.y, p.x) < std::atan2(q.y, q.x); });

    const Circle circle = fitCircle(P);
    const AngleResult circ = circleMethod(circle);
    const AngleResult ell = ellipseMethod(P);
    double bondPerPx2 = 0;
    if (opt.pxPerMm > 0 && opt.densityDiff > 0 && opt.surfaceTension > 0) {
        const double m = 1e-3 / opt.pxPerMm;     // metres per pixel
        bondPerPx2 = opt.densityDiff * 9.81 * m * m / (opt.surfaceTension * 1e-3);
    }
    const YLFit yl = youngLaplaceMethod(P, circle, bondPerPx2);
    if (const bool cut = a.hasCheck(QStringLiteral("top")); (a.needleTouches || cut) && (yl.r.ok || circ.ok)) {   // (the top is not seen)
        const double top = yl.r.ok ? yl.top : circle.vc + circle.R;
        if (cut || top < vmax + 0.8 * a.needleWidthPx + 2) vmax = a.heightPx = top;   // (no more than the needle can hide)
    }
    const AngleResult tang = tangentMethod(P, yl.r.ok ? yl.r : circ, vmax, opt.minHeightPx);

    AngleResult hw;
    hw.method = QStringLiteral("height-width");
    // base: from the Young–Laplace fit (the whole outline, so steadier from frame to frame), else the tangents
    const AngleResult& base = yl.r.ok ? yl.r : tang.ok ? tang : circ;
    if (base.ok) {
        const double D = base.contactR.x - base.contactL.x;
        a.baseWidthPx = D;
        if (D > 0) {
            hw.left = hw.right = 2 * std::atan(2 * vmax / D) * kDeg;
            hw.contactL = base.contactL;
            hw.contactR = base.contactR;
            hw.ok = true;
        }
    }
    a.methods = {yl.r, tang, circ, ell, hw};
    for (const Pt& q : yl.curve) a.fitted.push_back(bl.toImage(q));
    a.apexRadiusPx = yl.r.ok ? yl.b : circle.R;
    a.bond = yl.bond;
    a.volumePx3 = yl.volume;
    a.ok = yl.r.ok || tang.ok || circ.ok;

    // edge width (10–90 %) along the circle's normals, on the upper half of the outline
    if (circle.ok) {
        std::vector<double> widths;
        const double lo = a.dark + 0.1 * (a.background - a.dark), hi = a.dark + 0.9 * (a.background - a.dark);
        for (std::size_t i = 0; i < P.size(); i += std::max<std::size_t>(1, P.size() / 40)) {
            if (P[i].y < 0.3 * vmax) continue;
            const double nu = P[i].x - circle.uc, nv = P[i].y - circle.vc, L = std::hypot(nu, nv);
            double tLo = kNaN, tHi = kNaN, prev = kNaN;
            for (double t = -8; t <= 8; t += 0.1) {
                const Pt q = bl.toImage({P[i].x + t * nu / L, P[i].y + t * nv / L});
                const double v = bilinear(im, q.x, q.y);
                if (std::isfinite(prev)) {
                    if (prev < lo && v >= lo && !std::isfinite(tLo)) tLo = t;
                    if (prev < hi && v >= hi) tHi = t;
                }
                prev = v;
            }
            if (std::isfinite(tLo) && std::isfinite(tHi) && tHi > tLo) widths.push_back(tHi - tLo);
        }
        if (!widths.empty()) {
            std::nth_element(widths.begin(), widths.begin() + long(widths.size() / 2), widths.end());
            a.edgeWidthPx = widths[widths.size() / 2];
        }
    }

    if (base.ok) {   // the surface beside the drop, against the drop
        const Pt X[2] = {bl.toImage(base.contactL), bl.toImage(base.contactR)};
        std::vector<double> g;
        for (int s = 0; s < 2; ++s)
            for (double o = 10; o <= 30; o += 4)
                for (double d = 5; d <= 11; d += 2)
                    if (const double v = bilinear(im, X[s].x + (s ? o : -o), X[s].y + d); std::isfinite(v)) g.push_back(v);
        if (g.size() > 20) {
            std::nth_element(g.begin(), g.begin() + long(g.size() / 2), g.end());
            a.surfaceDark = g[g.size() / 2] < a.dark + 0.08 * (a.background - a.dark);
        }
    }

    // checks
    if (bl.oneSide)
        addCheck(a, Check::Warning, QStringLiteral("baseline-side"),
                 QStringLiteral("Surface visible on one side only. Centre the drop."));
    // the outline ends at something dark that goes up to the picture's top: a contact point is behind it
    for (int side : {-1, 1}) {
        const Pt end = *std::max_element(a.outline.begin(), a.outline.end(), [&](Pt p, Pt q) { return side * p.x < side * q.x; });
        const int x = int(std::lround(end.x)) + 3 * side, below = std::min(im.h, int(end.y) - 1);
        bool hidden = x >= 0 && x < im.w && below > 20;
        for (int y = 0; y < below && hidden; ++y) hidden = im.at(x, y) < T;
        if (hidden)
            addCheck(a, Check::Error, QStringLiteral("hidden"),
                     QStringLiteral("Contact point hidden by something dark beside the drop. Move it out of the picture."));
    }
    const double tiltDeg = bl.angle * kDeg;
    if (std::abs(tiltDeg) > 0.5)
        addCheck(a, Check::Warning, QStringLiteral("tilt"),
                 QStringLiteral("Baseline tilted by %1°. Level the stage, the camera or the film.")
                     .arg(std::abs(tiltDeg), 0, 'f', 1));
    if (bl.rmsPx > 1.0)
        addCheck(a, Check::Warning, QStringLiteral("flat"),
                 QStringLiteral("Surface not straight (%1 px scatter). Tape the sample flat on a glass slide.")
                     .arg(bl.rmsPx, 0, 'f', 1));
    if (a.needle && a.needleTouches && opt.staticMeasurement)
        addCheck(a, Check::Warning, QStringLiteral("needle"),
                 QStringLiteral("Needle in the drop. Withdraw it for a static angle."));
    if (a.edgeWidthPx > 3.0)
        addCheck(a, Check::Warning, QStringLiteral("focus"),
                 QStringLiteral("Out of focus (edge %1 px wide).").arg(a.edgeWidthPx, 0, 'f', 1));
    if (a.baseWidthPx > 0 && a.baseWidthPx < 150)
        addCheck(a, Check::Warning, QStringLiteral("resolution"),
                 QStringLiteral("Small in the image (%1 px wide). Zoom in or use a larger drop.")
                     .arg(a.baseWidthPx, 0, 'f', 0));
    if (tang.ok && std::abs(tang.left - tang.right) > 3)
        addCheck(a, Check::Warning, QStringLiteral("asymmetry"),
                 QStringLiteral("Left and right angles differ by %1°: tilt, uneven surface or pinned contact line.")
                     .arg(std::abs(tang.left - tang.right), 0, 'f', 1));
    if (circ.ok && yl.r.ok && std::abs(circ.left - yl.r.left) > 2)
        addCheck(a, Check::Info, QStringLiteral("gravity"),
                 QStringLiteral("Flattened by gravity (circle and Young–Laplace differ by %1°). Use the Young–Laplace angle.")
                     .arg(std::abs(circ.left - yl.r.left), 0, 'f', 1));
    if (yl.r.ok && yl.r.left < 10)
        addCheck(a, Check::Info, QStringLiteral("lowangle"),
                 QStringLiteral("Angle below 10°. Use the height–width angle."));
    a.angleUncertainty = angleUncertaintyOf(a, baselineUncertainty(a, opt.sigmaL, opt.sigmaR));
    // Taller than a drop on a surface can be: liquid pulled up by the needle (the shape without gravity gives the angle well),
    // or, without a needle in it, a baseline in the wrong place.
    if (yl.r.ok && yl.stretched > 3 && a.needleTouches) {
        a.angleUncertainty = std::hypot(a.angleUncertainty, 0.2 * yl.stretched);
    } else if (yl.r.ok && yl.stretched > 3) {
        a.angleUncertainty = std::hypot(a.angleUncertainty, yl.stretched);
        const bool refuse = a.baseline.reflection && !opt.baselineByHand && (!opt.baseline || opt.baseline->mirror);   // (its waist can be taken wrongly; an uneven drop on a film can look so, too)
        addCheck(a, refuse ? Check::Error : Check::Warning, QStringLiteral("stretched"),
                 refuse ? QStringLiteral("Outline taller than a drop's on a surface: the baseline is in the wrong place. Set baseline by hand.")
                        : QStringLiteral("Outline taller than a drop's on a surface. Check the baseline; set it by hand if it is not at the contact points."));
    }
    if (const AngleResult& fit = yl.r.ok ? yl.r : circ; fit.ok && a.apexRadiusPx > 0 && fit.rmsPx > std::max(1.0, 0.01 * a.apexRadiusPx))   // the fit misses its outline
        a.angleUncertainty = std::hypot(a.angleUncertainty, 2 * fit.rmsPx / a.apexRadiusPx * kDeg);
    // A faint baseline near 90 degrees; above 97 only where the outline is as smooth at the contact points as at the widest row of a hanging drop
    const AngleResult *fyl = a.method(QStringLiteral("young-laplace")), *ftg = a.method(QStringLiteral("tangent"));
    if (a.baseline.faint && fyl && fyl->ok && fyl->mean() > 80
        && (fyl->mean() < 97 || (fyl->mean() < 106 && ftg && ftg->ok && std::abs(ftg->mean() - 90) < 3))) {
        a.angleUncertainty = std::hypot(a.angleUncertainty, 3.5);
        addCheck(a, opt.baseline && std::abs(fyl->mean() - 90) < 4 ? Check::Error : Check::Warning, QStringLiteral("mirror"), QString::fromUtf8(kMirror));
    }
    const AngleResult* ylf = a.method(QStringLiteral("young-laplace"));
    if (const AngleResult* yl = ylf && ylf->ok ? ylf : a.method(QStringLiteral("circle")); a.baseline.unseen && yl && yl->ok && yl->mean() > 80 && yl->mean() < 106) {   // (no corner at the contact points either)
        a.angleUncertainty = std::hypot(a.angleUncertainty, 3.0);
        addCheck(a, Check::Warning, QStringLiteral("nosurface"), QStringLiteral("No surface seen. A hanging or falling drop has no contact angle."));
    }
    if (!a.baseline.others.empty()) {   // the angle that the other lines would give
        const AngleResult* own = a.method(QStringLiteral("young-laplace"));
        double most = 0;
        for (double d : a.baseline.others) {
            DropOptions o = opt;
            o.baseline = a.baseline;
            o.baseline->others.clear(), o.baseline->p0.y += d;
            const DropAnalysis other = std::abs(d) < 0.5 ? DropAnalysis{} : measure(im, o);
            const AngleResult* r = other.method(QStringLiteral("young-laplace"));
            if (own && own->ok && r && r->ok) most = std::max(most, std::abs(r->mean() - own->mean()));
        }
        a.angleUncertainty = std::hypot(a.angleUncertainty, 0.5 * most);
        if (most > 3) addCheck(a, most > 10 ? Check::Error : Check::Warning, QStringLiteral("mirror"), QString::fromUtf8(kMirror));
    }
    return a;
}

// The surface of a picture: a dark sample's edge at both sides, or the line about which drop and mirror image are alike.
// What is dark at both sides can also be the stage below a reflecting sample.
Baseline chooseBaseline(const GrayImage& im, double T, const DropOptions& opt) {
    const Baseline edge = findBaseline(im, T);
    const MirrorLine m = findMirrorLine(im, T);
    const bool both = edge.found && !edge.oneSide;
    auto without = [&] {
        const Baseline waist = both ? Baseline{} : findReflectionBaseline(im, T);
        return waist.found ? waist : edge;
    };
    if (!m.found || (edge.found && m.misfit > 0.01)) return without();   // (an edge is seen: only a plain mirror image speaks against it)
    Baseline line;
    line.faintly = m.misfit > 0.01;
    line.p0 = m.p0, line.angle = m.angle, line.found = line.reflection = line.mirror = true;
    line.unseen = !m.seen() && m.strength > 0.85;   // (uneven light or a bright spot weakens a twin that is there)
    if (!m.sure()) line.others = {m.low, m.high};
    if (!edge.found) return line;
    const double gap = edge.p0.y + std::tan(edge.angle) * (m.p0.x - edge.p0.x) - m.p0.y;
    bool apart = false;   // light between the two, below the drop
    for (int y = int(m.p0.y + 0.5 * gap); y < std::min(im.h, int(m.p0.y + gap) - 2) && !apart; ++y) {   // (right across: the middle of a clear drop is light, too)
        apart = true;
        for (int x = std::max(0, int(m.p0.x - 0.5 * m.width)); x < std::min<double>(im.w, m.p0.x + 0.5 * m.width) && apart; ++x) {
            const int yx = int(std::lround(y + std::tan(edge.angle) * (x - m.p0.x)));
            apart = yx > 0 && yx < im.h && im.at(x, yx) >= T;
        }
    }
    if (gap < 3 || (!apart && gap < 12)) return without();
    // Only the symmetry speaks for the line. A round drop on a dark sample is nearly symmetrical, too, about its widest row:
    // it stands on the sample, and its outline is a drop's down to there.
    DropOptions o = opt;
    o.baseline = edge;
    const DropAnalysis onEdge = measure(im, o);
    o.baseline = line;
    const DropAnalysis onLine = measure(im, o);
    auto misfit = [](const DropAnalysis& a) {
        const AngleResult* f = a.method(QStringLiteral("young-laplace"));
        return a.ok && f && f->ok && !a.hasCheck(QStringLiteral("stretched")) ? f->rmsPx : 99.0;
    };
    // A straight needle is its own mirror image about any row: such a line lies far above the drop, a few needle widths or more,
    // and the drop fits well on the edge.
    const bool inNeedle = gap > 3 * m.width && misfit(onEdge) < std::max(1.0, 0.01 * m.width);   // (a photograph's outline fits to some tenths of a pixel)
    if (apart && !inNeedle && (line.unseen || misfit(onLine) < 99)) return line;   // (light right across below it: it does not stand on the edge)
    if (apart || m.seen()) return misfit(onLine) > 1.5 * misfit(onEdge) + 0.3 ? edge : line;   // (nothing floats; what hangs from a needle has no such twin below its middle)
    const double e = misfit(onEdge), l = misfit(onLine);
    if (l > (onEdge.needleTouches ? 0.3 : 0.5) * e) {   // (a needle pulls the drop out of shape)
        Baseline b = edge;
        if (!onEdge.needleTouches && l < 0.8 * e && e > 0.25) b.others = {-gap};
        return b;
    }
    if (e < std::max(1.0, 0.01 * m.width)) line.others.push_back(gap);   // (else no drop has the outline down to the stage)
    return line;
}

constexpr const char* kByHand = "Set baseline by hand.";

// Is this a drop's angle at all? What fails here is not reported (Error), or only pointed out when the user has set
// the baseline.
void judge(const GrayImage& im, DropAnalysis& a, const DropOptions& opt) {
    if (!a.ok) return;
    const Check::Level level = opt.baselineByHand ? Check::Warning : Check::Error;
    const AngleResult* yl = a.method(QStringLiteral("young-laplace"));
    const AngleResult* tg = a.method(QStringLiteral("tangent"));
    const AngleResult* ci = a.method(QStringLiteral("circle"));
    const AngleResult* main = yl && yl->ok ? yl : tg && tg->ok ? tg : ci && ci->ok ? ci : nullptr;
    if (!main) return;
    // (no drop is higher than twice its radius; an outline that is has something else in it)
    const double size = std::max(std::min(a.heightPx, a.apexRadiusPx > 0 ? 2 * a.apexRadiusPx : a.heightPx), 0.5 * a.baseWidthPx);
    if (main->rmsPx > std::max(2.5, 0.03 * size))
        addCheck(a, level, QStringLiteral("shape"),
                 QStringLiteral("Outline is not drop-shaped (%1 px from the fit). %2")
                     .arg(main->rmsPx, 0, 'f', 1).arg(QLatin1String(kByHand)));
    if (yl && yl->ok && tg && tg->ok && std::abs(yl->mean() - tg->mean()) > 15)
        addCheck(a, level, QStringLiteral("methods"),
                 QStringLiteral("Methods disagree (Young–Laplace %1°, tangent %2°). %3")
                     .arg(yl->mean(), 0, 'f', 0).arg(tg->mean(), 0, 'f', 0).arg(QLatin1String(kByHand)));
    // The baseline at the drop's widest place, while the outline below it goes on inwards to a waist and only then
    // widens again (the mirror image, or the sample): the contact points are at the waist.
    if (!a.baseline.reflection && main->mean() > 60 && main->mean() < 105) {   // (a mirror image gave its own waist)
        const double T = a.threshold, R = std::max(10.0, a.apexRadiusPx);
        double in[2] = {0, 0}, back[2] = {0, 0};
        for (int s = 0; s < 2; ++s) {
            const Pt c0 = a.baseline.toImage(s ? main->contactR : main->contactL);
            const int dir = s ? 1 : -1;
            int x = int(std::lround(c0.x));
            const int x00 = x;
            double most = 0;
            bool ended = false;
            for (int y = int(c0.y) + 2; y < std::min(im.h - 1.0, c0.y + 1.2 * R) && !ended; ++y) {
                int moved = 0;
                if (x < 1 || x >= im.w - 1) break;
                if (im.at(x, y) < T) while (x + dir > 0 && x + dir < im.w - 1 && im.at(x + dir, y) < T && moved < 6) x += dir, ++moved;
                else while (im.at(x, y) >= T && x - dir > 0 && x - dir < im.w - 1 && moved < 6) x -= dir, ++moved;
                const double inward = -dir * (x - x00);
                if (inward < -4) break;
                most = std::max(most, inward);
                in[s] = most;
                if (moved >= 6 || inward < most - 0.02 * R - 1) back[s] = 1, ended = true;   // a kink: the waist
            }
        }
        if (std::min(in[0], in[1]) > std::max(3.0, 0.03 * R) && back[0] > 0 && back[1] > 0)
            addCheck(a, level, QStringLiteral("waist"),
                     QStringLiteral("Baseline too high: the contact points are lower. %1").arg(QLatin1String(kByHand)));
    }
}

}  // namespace

bool plainDrop(const DropAnalysis& a);

namespace {

DropAnalysis analyzeOne(const GrayImage& im, const DropOptions& opt, bool* film) {
    DropAnalysis a = measure(im, opt);
    judge(im, a, opt);
    if (a.baseline.mirror && !a.baseline.faintly && usable(a)) return a;   // drop and mirror image, plainly
    if (opt.baseline || !opt.outline.empty() || im.w < 50 || im.h < 50 || a.background < 60) return a;
    // Not a drop on a flat surface seen at both sides of the picture? Then the drop itself, on its own baseline.
    const std::vector<FilmDrop> films = findFilmDrops(im);
    *film = !films.empty();
    if (films.empty()) {
        if (lowHump(a))
            addCheck(a, Check::Error, QStringLiteral("bump"),
                     (a.needleTouches ? QStringLiteral("Needle in the drop, contact points unclear. Withdraw the needle. %1")
                                      : QStringLiteral("Drop not found: only a low bump. %1"))
                         .arg(QLatin1String(kByHand)));
        lookBelow(im, &a);
        return a;
    }
    // the one below the needle, else the largest
    const SetupView v = films.size() > 1 ? lookAtSetup(im) : SetupView{};
    auto rank = [&](const FilmDrop& d) {
        const double w = d.flat ? d.right.x - d.left.x : 2 * d.radius, x = d.flat ? 0.5 * (d.left.x + d.right.x) : d.xc;
        return std::pair<bool, double>(v.needle && std::abs(v.x - x) < 0.5 * w + v.width, w);
    };
    const FilmDrop& f = *std::max_element(films.begin(), films.end(), [&](const FilmDrop& p, const FilmDrop& q) { return rank(p) < rank(q); });
    if (!keepFlat(im, a, 0, f)) return measureFilmDrop(im, f, opt);
    if (f.unsure > 0 || ((f.sameDark || f.doubt > 0) && lookAtSetup(im).sheet)) takeDoubt(f, &a);
    else lookBelow(im, &a);
    return a;
}

}  // namespace

Baseline darkEdge(const GrayImage& im, double T) { return findBaseline(im, T); }

Baseline findSurface(const GrayImage& im, double threshold, const DropOptions& opt) {
    DropOptions o = opt;
    o.baseline.reset();
    return chooseBaseline(im, threshold, o);
}

DropAnalysis analyzeDrop(const GrayImage& im, const DropOptions& opt) {
    bool film = false;
    DropAnalysis a = analyzeOne(im, opt, &film);
    if (opt.baseline || !opt.outline.empty() || im.w < 50 || im.h < 50 || a.background < 60 || ((film || (a.baseline.mirror && !lookAtSetup(im).sheet)) && usable(a)) || plainDrop(a)) return a;
    // No drop, or none that can be measured? The picture as a whole has the last word, so that every way of looking at it
    // gives the same answer.
    const SetupView v = lookAtSetup(im);
    if (!v.needle || !v.sample) return a;
    SceneOptions so;
    so.drop = opt;
    const Scene s = analyzeScene(im, so);
    if (s.noDrop || !s.doubt.isEmpty()) {
        DropAnalysis none;
        none.dark = a.dark, none.background = a.background, none.threshold = a.threshold;
        none.noDrop = s.noDrop;
        none.error = s.noDrop ? QString::fromLatin1(kNoDrop) : s.doubt;
        return none;
    }
    return a;
}

// A drop's shape down to a surface that is seen, straight, on both sides, where the methods find the same corner. (On a film
// lighter than the drop that line may be its rear edge, with the contact points in front of it.)
bool plainDrop(const DropAnalysis& a) {
    const AngleResult *yl = a.method(QStringLiteral("young-laplace")), *tg = a.method(QStringLiteral("tangent"));
    const AngleResult* corner = tg && tg->ok ? tg : a.method(QStringLiteral("circle"));   // (few points beside a needle: the circle)
    if (!corner || !corner->ok) return false;
    return usable(a) && !a.baseline.reflection && a.baseline.found && !a.baseline.oneSide && a.baseline.rmsPx < 0.4 && a.surfaceDark && a.heightPx > 4.5 && yl && yl->ok &&
           yl->rmsPx < 0.35 && std::abs(yl->mean() - corner->mean()) < 0.07 * yl->mean() + 2.5;
}

bool lowHump(const DropAnalysis& a) {
    if (qEnvironmentVariableIsSet("LIBREDROP_DEBUG")) qDebug("low hump? one side %d, mirror %d, rms %.2f", a.baseline.oneSide, a.baseline.reflection, a.baseline.rmsPx);
    if (!a.ok || !(a.baseWidthPx > 0)) return false;
    const AngleResult* best = nullptr;
    for (const AngleResult& m : a.methods)
        if (m.ok && std::isfinite(m.rmsPx) && m.method != QLatin1String("tangent") && (!best || m.rmsPx < best->rmsPx)) best = &m;
    // The contact points far beside the outline: the fitted shape is not the one that is seen.
    bool beside = a.outline.empty();
    if (!beside) {
        const auto [from, to] = std::minmax_element(a.outline.begin(), a.outline.end(), [](Pt p, Pt q) { return p.x < q.x; });
        beside = a.baseWidthPx > 1.25 * (to->x - from->x);
    }
    if (2 * std::atan(2 * a.heightPx / a.baseWidthPx) > 35 * M_PI / 180)   // high: only where nothing fits (a film and its mirror image taken for one thing)
        return a.baseline.reflection && beside && best && best->rmsPx > std::max(1.2, 0.03 * a.heightPx);
    if (!a.baseline.reflection) {
        // Too low for its corners to be looked at (findFlatDrops): on a surface that is straight on both sides, an outline
        // that is a cap's down to the surface is a drop's.
        const double theta = 2 * std::atan(2 * a.heightPx / a.baseWidthPx) * 180 / M_PI;
        const AngleResult* c = a.method(QStringLiteral("circle"));
        if (plainDrop(a)) return false;   // (so is one that fits a drop's shape down to the surface; a needle in it may hide the rest)
        return !((a.heightPx < 9 || theta < 11) && a.baseline.found && !a.baseline.oneSide && a.baseline.rmsPx < 0.4 && a.heightPx > 4.5 && c && c->ok &&
                 c->rmsPx < 0.35 && std::abs(c->mean() - theta) < 0.15 * theta);
    }
    // With its mirror image, a drop's edge has no surface beside it that could show a corner. Then its outline must be a cap's:
    // smooth to a small part of its height, and meeting its mirror image where it ends, not far beside. The upper edge of a
    // short, wavy film over its mirror image is neither.
    return beside || !best || !(best->rmsPx < std::max(0.5, 0.05 * (a.heightPx - 5)));
}

bool keepFlat(const GrayImage& im, const DropAnalysis& a, double x0, const FilmDrop& f) {
    if (!a.ok || std::any_of(a.checks.begin(), a.checks.end(), [](const Check& c) { return c.level == Check::Error; })) return false;
    const AngleResult* m = nullptr;
    for (const char* n : {"young-laplace", "tangent", "circle"})
        if (!m && a.method(QString::fromLatin1(n))->ok) m = a.method(QString::fromLatin1(n));
    if (!m) return false;
    const Pt l = a.baseline.toImage(m->contactL), r = a.baseline.toImage(m->contactR);
    if (f.xc < l.x + x0 || f.xc > r.x + x0) return false;   // another thing than this drop
    if (a.baseline.reflection && r.x - l.x < (f.flat ? 1.1 * (f.right.x - f.left.x) : 2.15 * f.radius)) {   // the drop and its mirror image stand free (no film beside them): the corners are exact
        int beside = 0;
        for (int side = 0; side < 2; ++side) {
            const Pt c = side ? r : l;
            const int x = int(c.x + x0 + (side ? 0.25 : -0.25) * (f.flat ? 0.5 * (f.right.x - f.left.x) : f.radius));
            if (x < 0 || x >= im.w) continue;
            bool dark = false;
            for (int y = std::max(0, int(c.y - 0.3 * f.radius)); y <= std::min(im.h - 1.0, c.y + 0.3 * f.radius); ++y) dark |= im.at(x, y) < a.threshold;
            beside += dark;
        }
        if (beside < 2) return true;
    }
    if (f.hidden) return false;
    if (f.flat && !a.method(QStringLiteral("young-laplace"))->ok) return false;
    if (f.flat) {   // (its circle is much wider than the drop; a film's edge behind it is only some pixels higher)
        const double along = 4 + 0.04 * (f.right.x - f.left.x);
        return std::abs(l.y - f.left.y) < 2.5 && std::abs(r.y - f.right.y) < 2.5 && std::abs(l.x + x0 - f.left.x) < along && std::abs(r.x + x0 - f.right.x) < along;
    }
    // the same contact points; under an overhanging drop each pixel counts, and the film's edge beside the drop does not
    // give them well enough
    const double far = f.below > 0 || f.inFront ? 1.5 : m->mean() < 118 ? std::max(6.0, 0.08 * f.radius) : 2.0;
    // a straight edge on both sides of the picture passes through both points: that is the surface (near 180° the blur
    // hides where along it the drop begins)
    const double hl = a.baseline.toUv({f.left.x - x0, f.left.y}).y, hr = a.baseline.toUv({f.right.x - x0, f.right.y}).y;
    if (a.baseline.rmsPx > 0 && std::abs(hl) < far && std::abs(hr) < far) return true;
    // (there the blur also closes the narrow wedge between the drop and the surface: the round drop then seems to end some
    // pixels above a surface that is seen, straight, on both sides)
    if (qEnvironmentVariableIsSet("LIBREDROP_DEBUG")) qDebug("flat or film: %.1f, %.2f %.2f px above, below %.1f, in front %d, rms %.2f, one side %d, mirror %d", m->mean(), hl, hr, f.below, f.inFront, a.baseline.rmsPx, a.baseline.oneSide, a.baseline.reflection);
    if (m->mean() > 150 && (a.baseline.reflection || a.baseline.rmsPx > 0) && a.baseline.rmsPx < 0.4 && !a.baseline.oneSide && !(f.below > 0) && std::min(hl, hr) > -1 &&
        std::max(hl, hr) < 3 + a.edgeWidthPx)
        return true;
    return std::hypot(l.x + x0 - f.left.x, l.y - f.left.y) < far && std::hypot(r.x + x0 - f.right.x, r.y - f.right.y) < far;
}


PendantResult analyzePendant(const GrayImage& im, const PendantOptions& opt) {
    PendantResult out;
    if (im.w < 20 || im.h < 20) {
        out.error = QStringLiteral("image too small");
        return out;
    }
    const double bg = opt.background >= 0 ? opt.background : percentile(im, 0.9);
    const double dk = opt.dark >= 0 ? opt.dark : percentile(im, 0.01);
    const double T = 0.5 * (bg + dk);
    if (bg - dk < 30) {
        out.error = QStringLiteral("too little contrast");
        return out;
    }
    std::vector<int> lab;
    const std::vector<Blob> blobs = labelDark(im, T, &lab);
    const Blob* nb = nullptr;   // needle and drop: the largest dark region touching the top edge
    for (const Blob& b : blobs)
        if (b.y0 == 0 && (!nb || b.n > nb->n)) nb = &b;
    if (!nb || nb->y1 - nb->y0 < 20) {
        out.error = QStringLiteral("no needle with a hanging drop from the top of the image");
        return out;
    }
    const int id = nb->id;
    auto in = [&](int x, int y) { return x >= 0 && y >= 0 && x < im.w && y < im.h && lab[std::size_t(y) * im.w + x] == id; };
    // edges per row (sub-pixel: where the grey level crosses T)
    const int rows = nb->y1 - nb->y0 + 1;
    std::vector<double> xl(rows, kNaN), xr(rows, kNaN);
    for (int y = nb->y0; y <= nb->y1; ++y) {
        int a = -1, b = -1;
        for (int x = nb->x0; x <= nb->x1; ++x)
            if (in(x, y)) {
                if (a < 0) a = x;
                b = x;
            }
        if (a < 1 || b >= im.w - 1) continue;
        const double v0 = im.at(a - 1, y), v1 = im.at(a, y), w0 = im.at(b, y), w1 = im.at(b + 1, y);
        xl[std::size_t(y - nb->y0)] = a - 1 + std::clamp((v0 - T) / std::max(1e-6, v0 - v1), 0.0, 1.0);
        xr[std::size_t(y - nb->y0)] = b + std::clamp((T - w0) / std::max(1e-6, w1 - w0), 0.0, 1.0);
    }
    // the needle: the width of the top rows; its tip: the first row from which the outline is wider for good
    std::vector<double> top;
    for (int i = 0; i < std::max(5, rows / 8); ++i)
        if (std::isfinite(xl[std::size_t(i)])) top.push_back(xr[std::size_t(i)] - xl[std::size_t(i)]);
    if (top.size() < 3) {
        out.error = QStringLiteral("needle not found");
        return out;
    }
    std::sort(top.begin(), top.end());
    const double nw = top[top.size() / 2];
    out.needleWidthPx = nw;   // (kept even if the drop below can't be used: it calibrates the scale)
    if (nb->y1 >= im.h - 2) {
        out.error = QStringLiteral("the drop reaches the bottom of the image (or touches the surface)");
        return out;
    }
    int tip = -1;
    for (int i = 0; i + 3 < rows && tip < 0; ++i) {
        bool wider = true;
        for (int k = 0; k < 4 && wider; ++k)
            wider = std::isfinite(xl[std::size_t(i + k)]) && xr[std::size_t(i + k)] - xl[std::size_t(i + k)] > nw + std::max(1.5, 0.04 * nw);
        if (wider) tip = i;
    }
    // Pinned at a blunt needle's edge, a heavy drop is narrower than the needle first: then the tip is where that begins. (Not
    // a needle that narrows: a straight stretch below a wider part, or a cone.)
    if (tip > 0 && rows >= 40) {
        auto width = [&](int i) { return xr[std::size_t(i)] - xl[std::size_t(i)]; };
        int from = tip, least = tip, flat = 0;
        for (int i = 0; i + 3 < tip && from == tip; ++i) {
            bool narrower = true;
            for (int k = 0; k < 4 && narrower; ++k) narrower = width(i + k) < nw - std::max(1.5, 0.015 * nw);
            if (narrower) from = i;
        }
        for (int i = from; i < tip; ++i) if (width(i) < width(least)) least = i;
        for (int i = from; i < tip; ++i) flat += width(i) < width(least) + 1;
        if (from < tip && flat < 2 / std::sqrt(nw - width(least)) * (tip - from) && least < from + 0.85 * (tip - from) && std::abs(width(0) - width(std::min(from, rows / 8))) < std::max(1.5, 0.015 * nw)) {
            tip = from;
        }
        // back to where the outline leaves the needle's width
        if (std::abs(width(0) - width(std::min(tip, rows / 8))) < std::max(1.5, 0.015 * nw))
            while (tip > rows / 8 && std::abs(width(tip - 1) - nw) > 0.7) --tip;
    }
    if (tip < 0 || rows - tip < 15) {
        out.error = QStringLiteral("no drop below the needle (or the drop is too small)");
        return out;
    }
    out.needleTipY = nb->y0 + tip;
    const double dropH = nb->y1 + 1 - out.needleTipY;
    // edge points: rows (sides) and, near the apex where the outline is flat, columns (bottom)
    std::vector<Pt> P;
    double maxHalf = 0, axis = 0;
    int nAxis = 0;
    for (int i = tip + 2; i < rows; ++i) {
        if (!std::isfinite(xl[std::size_t(i)])) continue;
        const double y = nb->y0 + i;
        axis += 0.5 * (xl[std::size_t(i)] + xr[std::size_t(i)]), ++nAxis;
        maxHalf = std::max(maxHalf, 0.5 * (xr[std::size_t(i)] - xl[std::size_t(i)]));
        if (y > nb->y1 - 0.15 * dropH) continue;
        P.push_back({xl[std::size_t(i)], y});
        P.push_back({xr[std::size_t(i)], y});
    }
    axis /= std::max(1, nAxis);
    double apex = nb->y1;
    for (int x = nb->x0; x <= nb->x1; ++x) {
        int yb = -1;
        for (int y = nb->y1; y >= out.needleTipY && yb < 0; --y)
            if (in(x, y)) yb = y;
        if (yb < 0 || yb < nb->y1 - 0.35 * dropH || yb + 1 >= im.h) continue;
        const double a = im.at(x, yb), c = im.at(x, yb + 1);
        const double ye = yb + std::clamp((T - a) / std::max(1e-6, c - a), 0.0, 1.0);
        P.push_back({double(x), ye});
        apex = std::max(apex, ye);
    }
    if (P.size() < 30) {
        out.error = QStringLiteral("too few edge points");
        return out;
    }
    out.edge = P;
    // fit: axis x0, apex y, apex radius b, β < 0
    const double sMax = 2.5 * (dropH + 2 * maxHalf) / std::max(1.0, maxHalf);
    // the profile only up to the needle tip (beyond it the solution widens again: not part of the drop)
    auto upTo = [](Profile pr, double zMax) {
        std::size_t n = 0;
        while (n < pr.Z.size() && pr.Z[n] <= zMax) ++n;
        for (auto* v : {&pr.S, &pr.X, &pr.Z, &pr.phi, &pr.V}) v->resize(std::max<std::size_t>(n, 2));
        return pr;
    };
    auto betaOf = [](double q) { return -std::clamp(std::abs(q), 1e-4, 5.0); };
    auto res = [&](const Eigen::VectorXd& q) {
        const double b = std::max(1.0, q[2]);
        const Profile pr = upTo(integrate(betaOf(q[3]), M_PI - 1e-3, 0.01, sMax * maxHalf / b), (q[1] - out.needleTipY) / b + 0.05);
        Eigen::VectorXd r(P.size());
        for (std::size_t i = 0; i < P.size(); ++i)
            r[Eigen::Index(i)] = b * profileDistance(pr, std::abs(P[i].x - q[0]) / b, (q[1] - P[i].y) / b);
        return r;
    };
    Eigen::VectorXd best;
    double bestCost = 1e300;
    for (double b0 : {0.8, 1.0})
        for (double beta0 : {0.15, 0.35, 0.6}) {
            Eigen::VectorXd p(4);
            p << axis, apex, b0 * maxHalf, beta0;
            Eigen::Vector4d step(1e-3 * maxHalf, 1e-3 * maxHalf, 1e-3 * maxHalf, 1e-4);
            p = levenbergMarquardt(res, p, step, 80);
            const double c = res(p).squaredNorm();
            if (c < bestCost) bestCost = c, best = p;
        }
    const double b = best[2], beta = betaOf(best[3]);
    out.axisX = best[0], out.apexY = best[1], out.apexRadiusPx = b, out.bond = beta;
    out.rmsPx = std::sqrt(bestCost / double(P.size()));
    const Profile pr = upTo(integrate(beta, M_PI - 1e-4, 0.002, sMax * maxHalf / b), (out.apexY - out.needleTipY) / b + 0.05);
    double xt = 0, vt = 0;
    const double zt = (out.apexY - out.needleTipY) / b;
    if (pr.atDepth(zt, &xt, nullptr, &vt)) {
        out.volumePx3 = vt * b * b * b;
        std::vector<Pt> half;
        for (std::size_t i = 0; i < pr.Z.size() && pr.Z[i] <= zt; i += 4) half.push_back({pr.X[i] * b, out.apexY - pr.Z[i] * b});
        half.push_back({xt * b, out.needleTipY});
        for (auto it = half.rbegin(); it != half.rend(); ++it) out.fitted.push_back({out.axisX - it->x, it->y});
        for (const Pt& q : half) out.fitted.push_back({out.axisX + q.x, q.y});
    }
    auto check = [&](Check::Level l, const char* cid, const QString& m) { out.checks.push_back({l, QString::fromLatin1(cid), m}); };
    if (opt.needleMm > 0) {
        out.scaleFromNeedle = nw / opt.needleMm;
        if (opt.pxPerMm > 0 && std::abs(out.scaleFromNeedle / opt.pxPerMm - 1) > 0.03)
            check(Check::Warning, "scale",
                  QStringLiteral("Needle is %1 mm at this scale, not %2 mm. Check the scale (the needle gives %3 px/mm).")
                      .arg(nw / opt.pxPerMm, 0, 'f', 3).arg(opt.needleMm, 0, 'f', 3).arg(out.scaleFromNeedle, 0, 'f', 1));
    }
    if (out.rmsPx > 1.0)
        check(Check::Warning, "fit", QStringLiteral("Poor Young–Laplace fit (%1 px rms).").arg(out.rmsPx, 0, 'f', 2));
    if (opt.pxPerMm > 0 && opt.densityDiff > 0) {
        const double bm = b / opt.pxPerMm * 1e-3;
        out.gamma = opt.densityDiff * 9.81 * bm * bm / -beta * 1e3;
        if (std::isfinite(out.volumePx3)) {
            out.volumeUl = out.volumePx3 / std::pow(opt.pxPerMm, 3);
            const double D = nw / opt.pxPerMm * 1e-3;
            out.worthington = opt.densityDiff * 9.81 * out.volumeUl * 1e-9 / (M_PI * out.gamma * 1e-3 * D);
            if (out.worthington < 0.2)
                check(Check::Warning, "worthington",
                      QStringLiteral("Drop nearly spherical (Worthington number %1), surface tension uncertain. Use a larger drop.").arg(out.worthington, 0, 'f', 2));
        }
    } else {
        check(Check::Info, "units", QStringLiteral("Enter scale and density difference for the surface tension."));
    }
    out.ok = std::isfinite(b) && b > 0 && std::isfinite(beta) && out.rmsPx < 3;
    if (!out.ok) out.error = QStringLiteral("the outline could not be fitted (%1 px rms)").arg(out.rmsPx, 0, 'f', 1);
    return out;
}

}  // namespace ld

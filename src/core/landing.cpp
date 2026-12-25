#include "landing.h"
#include "drop.h"

#include <QStringList>
#include <QtGlobal>
#include <algorithm>
#include <cmath>

namespace ld {

namespace {

struct View {                       // what one frame shows
    std::vector<int> needle;        // per column: last row of the needle and what hangs on it (-1: none)
    int area = 0;                   // of that region
    int tipX = -1, tipY = -1;
    double top = 0;                 // column where it comes in
    bool other = false;             // something else comes in from above as well
    bool seen = false;              // a needle
    bool merged = false;            // it reaches down into the sample
    bool blocked = false;           // something wide comes in from above (a hand)
    double light = 1;               // the background's grey against the first frame's (automatic exposure, a lamp)
};

struct Levels {
    double dark = 0, background = 0, T = 0;
    double range() const { return background - dark; }
};

Levels levelsOf(const SmallFrame& f) {
    std::vector<unsigned char> all = f.px, up(f.px.begin(), f.px.begin() + long(f.px.size() / 2));
    std::nth_element(all.begin(), all.begin() + long(all.size() / 50), all.end());
    std::nth_element(up.begin(), up.begin() + long(up.size() / 2), up.end());
    Levels l;
    l.dark = all[all.size() / 50], l.background = up[up.size() / 2];
    l.T = 0.5 * (l.dark + l.background);
    return l;
}

// `floor`: rows where the sample begins, per column; the region is merged when it touches them (empty: when it reaches
// the bottom or both sides).
// `from`: the column where the needle comes in, when it is known (something else that comes in from above is not it).
View look(const SmallFrame& f, double T, double from = -1) {
    View v;
    v.needle.assign(std::size_t(f.w), -1);
    int top = 0, t0 = 0, t1 = f.w - 1;
    if (from >= 0) {
        double best = 0.06 * f.w;
        int b0 = 0, b1 = -1;
        for (int x = 0; x < f.w; ++x) {
            if (f.at(x, 0) >= T) continue;
            const int a = x;
            while (x < f.w && f.at(x, 0) < T) ++x;
            const double d = std::max({0.0, a - from, from - (x - 1)});
            if (d < best) best = d, b0 = a, b1 = x - 1;
        }
        t0 = b0, t1 = b1;
    }
    std::vector<char> mark(f.px.size(), 0);
    std::vector<int> stack;
    for (int x = t0; x <= t1; ++x)
        if (f.at(x, 0) < T) ++top, stack.push_back(x), mark[std::size_t(x)] = 1, v.top += x;
    if (top > 0) v.top /= top;
    for (int x = 0; x < f.w; ++x) v.other |= f.at(x, 0) < T && (x < t0 || x > t1);
    v.blocked = top > f.w / 4;
    if (stack.empty() || v.blocked) return v;
    int x0 = f.w, x1 = -1;
    bool attached = false;
    while (!stack.empty()) {
        const int i = stack.back(), x = i % f.w, y = i / f.w;
        stack.pop_back();
        ++v.area;
        x0 = std::min(x0, x), x1 = std::max(x1, x);
        if (y > v.needle[std::size_t(x)]) v.needle[std::size_t(x)] = y;
        if (y > v.tipY) v.tipY = y, v.tipX = x;
        auto go = [&](int xx, int yy) {
            if (xx < 0 || yy < 0 || xx >= f.w || yy >= f.h) return;
            const std::size_t j = std::size_t(yy) * f.w + xx;
            if (!mark[j] && f.px[j] < T) mark[j] = 1, stack.push_back(int(j));
        };
        go(x - 1, y), go(x + 1, y), go(x, y - 1), go(x, y + 1);
        // a drop's neck may be so thin or bright that the drop below it looks loose: it still hangs there
        if (stack.empty() && !attached) {
            attached = true;
            const int reach = std::min(f.h - 1, v.tipY + 2 + int(0.02 * f.h));
            int y1 = v.tipY + 1;
            while (y1 <= reach && f.at(v.tipX, y1) >= T) ++y1;
            if (v.tipY < 2 || y1 > reach) continue;
            std::vector<int> blob{y1 * f.w + v.tipX};
            std::vector<char> m = mark;
            m[std::size_t(blob[0])] = 1;
            int a = v.tipX, b = a, low = y1;
            for (std::size_t q = 0; q < blob.size(); ++q) {
                const int bx = blob[q] % f.w, by = blob[q] / f.w;
                a = std::min(a, bx), b = std::max(b, bx), low = std::max(low, by);
                if (b - a > 0.2 * f.w || low >= f.h - 2) break;
                for (const auto& [xx, yy] : {std::pair{bx - 1, by}, {bx + 1, by}, {bx, by - 1}, {bx, by + 1}}) {
                    if (xx < 0 || yy < 0 || xx >= f.w || yy >= f.h) continue;
                    const std::size_t j = std::size_t(yy) * f.w + xx;
                    if (!m[j] && f.px[j] < T) m[j] = 1, blob.push_back(int(j));
                }
            }
            if (b - a <= 0.2 * f.w && low < f.h - 2 && low - y1 > 0.5 * (b - a)) stack.push_back(blob[0]), mark[std::size_t(blob[0])] = 1;
        }
    }
    v.merged = v.tipY >= f.h - 2 || x1 - x0 > 0.4 * f.w;
    v.seen = v.tipY > 0.05 * f.h;
    if (v.merged) {   // where the needle comes in
        v.tipX = int(v.top);
        std::fill(v.needle.begin(), v.needle.end(), -1);
        for (int x = t0; x <= t1; ++x)   // the needle's own columns, down to the sample
            if (f.at(x, 0) < T) v.needle[std::size_t(x)] = 0;
    }
    return v;
}

struct Ground {                     // the sample before the landing
    const SmallFrame* f = nullptr;
    const View* v = nullptr;
    std::vector<int> top;           // first dark row below the needle; h: none
};

std::vector<int> tops(const SmallFrame& f, const View& v, double T) {
    std::vector<int> t(std::size_t(f.w), f.h);
    for (int x = 0; x < f.w; ++x)
        for (int y = v.needle[std::size_t(x)] + 1; y < f.h; ++y)
            if (f.at(x, y) < T) {
                t[std::size_t(x)] = y;
                break;
            }
    return t;
}

struct Added {
    double area = 0, peak = 0;
    int x0 = 0, x1 = -1;            // columns
    int width() const { return x1 - x0 + 1; }
};

// Dark matter standing on the sample that was not there: the stretch of columns nearest to `x` (within `reach`).
// `gap`: it need not stand on what is dark. The blurred rim of what hangs on the needle, the next drop's, is then left out.
Added added(const Ground& g, const SmallFrame& f, const View& v, const Levels& L, double x, double reach, bool gap = false) {
    std::vector<double> e(std::size_t(f.w), 0.0);
    const double th = std::max(0.6, 2.0 / f.k);
    for (int c = 0; c < f.w; ++c) {
        const int needle0 = g.v->needle[std::size_t(c)], needle = v.merged ? -1 : v.needle[std::size_t(c)];
        const int needle1 = gap && needle >= 0 ? needle + std::max(4, int(0.025 * f.h)) : needle;
        int miss = 0;
        for (int y = std::min(g.top[std::size_t(c)], f.h - 1); y > needle1 && y >= 0; --y) {
            const double before = (y <= needle0 ? L.background : g.f->at(c, y) / g.v->light) * v.light;
            const double a = (before - f.at(c, y)) / (L.range() * v.light);
            if (y < g.top[std::size_t(c)] - 1 && a < 0.2) {
                if (++miss > 1 && (!gap || e[std::size_t(c)] >= th)) break;
                continue;
            }
            e[std::size_t(c)] += std::clamp(a, 0.0, 1.0);
        }
    }
    Added best;
    double bestScore = 0;
    for (int c = 0; c < f.w;) {
        if (e[std::size_t(c)] < th) {
            ++c;
            continue;
        }
        Added a;
        a.x0 = c;
        for (; c < f.w && (e[std::size_t(c)] >= th || (c + 1 < f.w && e[std::size_t(c + 1)] >= th)); ++c)
            a.area += e[std::size_t(c)], a.peak = std::max(a.peak, e[std::size_t(c)]), a.x1 = c;
        const double dist = std::max({0.0, a.x0 - x, x - a.x1});
        if (dist > reach) continue;
        if (a.area > bestScore) best = a, bestScore = a.area;
    }
    return best;
}

// On clear glass the first dark row lies below the drop (the slide's lower edge): next to nothing of the drop stands on that.
bool floats(const Ground& g, const SmallFrame& f, const View& v, const Levels& L, double x, double reach) {
    if (v.merged || v.blocked) return false;
    const Added above = added(g, f, v, L, x, reach, true);
    return above.width() > 20 && above.width() > 2.5 * added(g, f, v, L, x, reach).width();
}

// The sample away from columns x0…x1 is not where it was, or something new is in the picture.
const bool debugMoved = qEnvironmentVariableIsSet("MDBG");
bool moved(const Ground& g, const SmallFrame& f, const View& v, const Levels& L, double x0, double x1) {
    if (v.blocked) return true;
    const std::vector<int> now = tops(f, v, L.T);
    const double tol = std::max(1.5, 5.0 / f.k);
    int n = 0, off = 0;
    double fresh = 0;
    for (int c = 0; c < f.w; ++c) {
        if (c >= x0 && c <= x1) continue;
        if (v.needle[std::size_t(c)] >= 0 || g.v->needle[std::size_t(c)] >= 0) continue;
        const int a = g.top[std::size_t(c)], b = now[std::size_t(c)];
        ++n;
        if (std::abs(a - b) > tol) ++off, fresh += std::abs(a - b);
    }
    if (debugMoved) qDebug("  %.3f s: %d of %d columns off, by %.0f", f.t, off, n, fresh);
    return n > 0 && (off > 0.35 * n || (off > 0.08 * n && fresh > 0.012 * f.w * f.h));
}

bool straight(const Ground& g) {
    const int w = int(g.top.size());
    std::vector<std::pair<int, int>> p;
    for (int c = 0; c < w; ++c)
        if (g.top[std::size_t(c)] < g.f->h) p.push_back({c, g.top[std::size_t(c)]});
    if (int(p.size()) < 0.95 * w) return false;
    std::vector<double> s, o;
    const std::size_t n = p.size(), half = n / 2;
    for (std::size_t i = 0; i < half; ++i) s.push_back(double(p[i + half].second - p[i].second) / (p[i + half].first - p[i].first));
    std::nth_element(s.begin(), s.begin() + long(s.size() / 2), s.end());
    const double b = s[s.size() / 2];
    for (auto [x, y] : p) o.push_back(y - b * x);
    std::vector<double> q = o;
    std::nth_element(q.begin(), q.begin() + long(n / 2), q.end());
    const double a = q[n / 2], tol = std::max(1.1, 3.0 / g.f->k);
    return std::count_if(o.begin(), o.end(), [&](double y) { return std::abs(y - a) <= tol; }) >= long(0.93 * double(n));
}

double medianOf(std::vector<double> v) {
    std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
    return v[v.size() / 2];
}

}  // namespace

SmallFrame smallFrame(const GrayImage& im, double t) {
    SmallFrame s;
    s.t = t;
    s.k = std::max(1, int(std::lround(im.w / 480.0)));
    s.w = im.w / s.k, s.h = im.h / s.k;
    s.px.resize(std::size_t(s.w) * s.h);
    for (int y = 0; y < s.h; ++y)
        for (int x = 0; x < s.w; ++x) {
            float a = 0;
            for (int j = 0; j < s.k; ++j)
                for (int i = 0; i < s.k; ++i) a += im.at(x * s.k + i, y * s.k + j);
            s.px[std::size_t(y) * s.w + x] = static_cast<unsigned char>(std::clamp(a / float(s.k * s.k) + 0.5f, 0.0f, 255.0f));
        }
    return s;
}

Landing findLanding(const std::vector<SmallFrame>& F) {
    Landing r;
    const int n = int(F.size());
    if (n < 5) return r;
    const bool debug = qEnvironmentVariableIsSet("LIBREDROP_DEBUG");
    const Levels L = levelsOf(F[0]);
    if (L.range() < 25) return r;
    std::vector<View> V;
    int needles = 0;
    std::vector<double> in;
    for (const SmallFrame& f : F) {
        V.push_back(look(f, L.T));
        const double light = levelsOf(f).background / L.background;
        if (std::abs(light - 1) > 0.05) V.back().light = light;
        needles += V.back().seen;
        if (V.back().seen && !V.back().blocked) in.push_back(V.back().top);
    }
    if (needles < 3) in.clear();
    if (!in.empty()) {   // a hand beside the needle is not the needle
        const double usual = medianOf(in);
        double top = usual;   // (followed: it may be swung aside)
        for (int i = 0; i < n; ++i) {
            View& v = V[std::size_t(i)];
            if (v.top > 0 && (v.blocked || std::abs(v.top - top) > 0.01 * F[0].w)) v = look(F[std::size_t(i)], L.T, top);
            top = v.seen && !v.blocked ? v.top : usual;
        }
    }
    auto ground = [&](int i) {
        Ground g{&F[std::size_t(i)], &V[std::size_t(i)], {}};
        g.top = tops(F[std::size_t(i)], V[std::size_t(i)], L.T);
        return g;
    };
    const SmallFrame& f0 = F[0];
    const double w = f0.w, k = f0.k;
    {
        int i = 0;
        while (i < n - 1 && (V[std::size_t(i)].merged || V[std::size_t(i)].blocked)) ++i;
        r.flat = straight(ground(i));
    }
    if (needles < 3) return r;
    r.kind = Landing::NoDrop;

    std::vector<Landing> found;
    const double dt = (F.back().t - F.front().t) / (n - 1);
    auto at = [&](int j) -> const View& { return V[std::size_t(j)]; };
    int tipX = -1, bare = 0;   // bare: from this frame on the film is as the last drop left it
    int touch = -1;            // a drop on the needle touched the film before, and let go of it for a moment
    for (int i = 1; i < n; ++i) {
        const View &v = at(i), &p = at(i - 1);
        if (p.seen && !p.merged) tipX = p.tipX;
        if (tipX < 0 || i <= bare || v.blocked || p.merged || p.blocked) continue;
        int ref = std::max(bare, i - 5);
        while (ref < i - 1 && (at(ref).merged || at(ref).blocked)) ++ref;
        Ground g = ground(ref);
        Added a = added(g, F[std::size_t(i)], v, L, tipX, 0.04 * w);
        const bool shifted = moved(g, F[std::size_t(i)], v, L, a.x0 - 0.5 * a.width(), a.x1 + 0.5 * a.width());
        if (shifted && !v.merged) continue;
        if (shifted) ref = i - 1, g = ground(ref), a = added(g, F[std::size_t(i)], v, L, tipX, 0.04 * w);
        // what hung on the needle shortly before
        int most = 0, least = p.area;
        for (int j = std::max(bare, i - 10); j < i; ++j)
            if (at(j).seen && !at(j).merged) most = std::max(most, at(j).area);
        if (v.seen && !v.merged) least = std::min(least, v.area);
        const bool lands = a.peak >= std::max(1.2, 6.0 / k) && a.width() >= std::max(6.0, 24.0 / k) &&
                           (found.empty() || most == 0 || most - (v.merged ? 0 : least) > 60);   // (a wet film may still swell)
        if (!v.merged && !lands) {
            // the drop left the needle and nothing is seen of it?
            if (p.seen && v.seen && v.area < 0.6 * p.area && p.area - v.area > 60) {
                bool later = false;
                for (int j = i; j < std::min(n, i + 6) && !later; ++j)
                    later = at(j).merged || added(g, F[std::size_t(j)], at(j), L, tipX, 0.04 * w).peak >= std::max(1.2, 6.0 / k);
                if (!later) {
                    Landing l;
                    l.kind = Landing::NotSeen, l.tLanded = l.tFree = l.tEnd = F[std::size_t(i)].t, l.first = l.last = i, l.frame = dt;
                    found.push_back(l);
                }
            }
            continue;
        }
        // off the needle
        int fr = i;
        while (fr < n && at(fr).merged && !at(fr).blocked) ++fr;
        if (fr < n && fr > i && at(fr).seen && at(fr).area > 0.85 * p.area &&
            added(g, F[std::size_t(fr)], at(fr), L, tipX, 0.04 * w).area < 0.15 * p.area) {   // as large as before: not delivered
            if (debug) qDebug("landing: touched at %.3f s, back on the needle at %.3f s", F[std::size_t(i)].t, F[std::size_t(fr)].t);
            if (touch < 0) touch = i;
            i = fr;
            continue;
        }
        Landing l;
        l.frame = l.sigma = dt;
        l.first = i;
        if (touch >= 0) {   // the same touch, seen with short gaps between?
            int gap = 0, widest = 0;
            for (int j = touch; j < i; ++j) gap = at(j).merged ? 0 : gap + 1, widest = std::max(widest, gap);
            if (widest * dt <= 0.25 && touch >= bare) l.first = touch;
            touch = -1;
        }
        if (fr < n && fr - l.first > 2) {   // it may hang so close above the film that the gap is blurred: touched when the bridge is dark
            // (just before it leaves, the neck is thin and blurred, too; a gap that is dark only now and then, as the drop
            // swings, is still a gap)
            auto dark = [&](int j) { return look(F[std::size_t(j)], L.dark + 0.25 * L.range(), at(j).top).merged; };
            int j = fr - 1;
            while (j > l.first && !dark(j)) --j;
            if (j == l.first && !dark(j)) j = fr - 1;
            else
                while (j > l.first && dark(j - 1)) --j;
            l.first = j;
        }
        l.tLanded = F[std::size_t(l.first)].t;
        int left = i;   // when it fell: the frame in which it is off the needle
        while (left > std::max(bare, i - 8) && at(left - 1).area < 0.6 * most) --left;
        l.tFree = fr >= n ? NAN : fr > i ? F[std::size_t(fr)].t : F[std::size_t(left)].t;
        double hanging = most;
        if (fr < n && at(fr).seen && !at(fr).merged) hanging = std::max(0, most - at(fr).area);
        // The wetted film may bend or lift as a whole, at once. Then the film before says nothing any more; if no hump is left
        // a moment later, the film as it is then takes its place.
        int settled = -1;
        for (int j = i + 1; j < std::min(n - 1, fr + 3) && settled < 0; ++j) {
            const double pad = std::max(8.0, 0.5 * (a.x1 - a.x0));
            auto off = [&](int m) { return !at(m).blocked && !at(m).other && moved(g, F[std::size_t(m)], at(m), L, a.x0 - pad, a.x1 + pad); };
            if (!off(j) || !off(j + 1)) continue;
            const int last = std::min(n - 1, fr + 15);
            if (last < fr + 5 || at(last).merged || at(last).blocked || at(last).other) break;
            const std::vector<int> before = g.top, now = tops(F[std::size_t(last)], at(last), L.T);
            const double c = 0.5 * (a.x0 + a.x1), half = std::max(0.5 * a.width(), 0.6 * std::sqrt(hanging));
            std::vector<double> beside;
            for (int q = std::max(0, int(c - 5 * half)); q <= std::min<int>(f0.w - 1, int(c + 5 * half)); ++q)
                if (std::abs(q - c) > 2 * half) beside.push_back(before[std::size_t(q)] - now[std::size_t(q)]);
            if (beside.size() < 10) break;
            const double lift = medianOf(beside);
            double hump = 0;
            for (int q = std::max(0, int(c - 2 * half)); q <= std::min<int>(f0.w - 1, int(c + 2 * half)); ++q)
                hump += std::max(0.0, before[std::size_t(q)] - now[std::size_t(q)] - lift);
            if (debug) qDebug("landing: the film moved at once, by %.1f px; hump left %.0f", lift * k, hump * k * k);
            if (hump < 0.35 * hanging) settled = last;
            break;
        }
        if (settled >= 0) g = ground(settled);
        // follow it
        std::vector<Added> A;
        double x0 = a.x0, x1 = a.x1, y0 = a.x0, y1 = a.x1, size = 0.4 * hanging;
        int stop = n, g0 = -1, low = 0;
        bool hand = false, side = false;
        // clear glass: seen in each of the first frames in which the drop is off the needle, else it is a film that took it up
        bool glass = fr + 4 < n;
        for (int j = fr + 1; j <= fr + 4 && glass; ++j) glass = floats(g, F[std::size_t(j)], at(j), L, 0.5 * (x0 + x1), 0.5 * (x1 - x0) + 3);
        for (int j = i; j < n; ++j) {
            const View& u = at(j);
            const double pad = std::max(8.0, 0.5 * (x1 - x0));
            if (g0 < 0 && j > settled && moved(g, F[std::size_t(j)], u, L, x0 - pad, x1 + pad) &&
                (j + 1 >= n || moved(g, F[std::size_t(j + 1)], at(j + 1), L, x0 - pad, x1 + pad))) {
                stop = j, hand = true;
                break;
            }
            if (g0 >= 0 && (u.merged || u.blocked)) {   // the next drop, or a hand
                stop = j;
                break;
            }
            if (j > fr + 5 && u.merged && j + 2 < n && at(j + 1).merged && at(j + 2).merged) {   // the next drop joins this one, which is still there
                stop = j, l.joined = true;
                break;
            }
            const Added b = added(g, F[std::size_t(j)], u, L, 0.5 * (y0 + y1), 0.5 * (y1 - y0) + 3, glass && !u.merged);
            if (g0 >= 0 && b.area > A[std::size_t(g0 - i)].area + 0.35 * size) {
                stop = j;
                break;
            }
            A.push_back(b);
            if (b.width() > 5) {
                y0 = b.x0, y1 = b.x1, x0 = std::min(x0, y0), x1 = std::max(x1, y1);
                if (g0 < 0) side = y0 <= 1 || y1 >= w - 2;
            }
            if (j < fr) continue;
            // little left, or only a film that is thicker than before
            size = std::max(size, b.area);
            const bool little = b.area < 0.25 * size || (b.peak < 0.06 * b.width() && b.area < 0.35 * hanging);
            low = little ? low + 1 : 0;
            if (low == 3 && g0 < 0) g0 = j - 2;
        }
        auto area = [&](int j) { return A[std::size_t(j - i)].area; };
        l.last = stop - 1, l.tEnd = F[std::size_t(stop - 1)].t;
        l.x0 = x0 * k, l.x1 = (x1 + 1) * k;
        l.kind = hand ? Landing::Moved : Landing::Stayed;
        if (debug) {
            qDebug("landing: touch %.3f s, free %.3f s, hanging %.0f, columns %.0f-%.0f, size %.0f, low from %.3f s, followed to %.3f s%s", l.tLanded, l.tFree,
                   hanging * k * k, l.x0, l.x1, size * k * k, g0 >= 0 ? F[std::size_t(g0)].t : -1.0, l.tEnd, hand ? " (moved)" : "");
            for (int j = i; j < std::min(stop, std::max(i, fr) + 12); ++j)
                qDebug("  %.3f s area %.0f peak %.1f width %.0f needle %d%s", F[std::size_t(j)].t, area(j) * k * k, A[std::size_t(j - i)].peak * k,
                       A[std::size_t(j - i)].width() * k, int(at(j).area * k * k), at(j).merged ? " merged" : "");
        }
        if (g0 >= 0) {
            // What is left in the end: a moment later; or, as long as it still becomes less, later in steps of a quarter of
            // the time that has passed (a film that dries slowly is not a drop that soaks in).
            int until = std::min(stop, g0 + 40);
            auto left = [&](int e) {
                std::vector<double> after;
                for (int j = std::max(std::min(g0 + 3, stop - 1), e - 37); j < e; ++j) after.push_back(area(j));
                return medianOf(after);
            };
            double rest = left(until);
            while (until < stop) {
                const int next = std::min(stop, until + std::max(20, (until - fr) / 4));
                const double r1 = left(next);
                if (r1 > rest - 0.03 * size) break;
                until = next, rest = r1;
            }
            auto below = [&](double part) {   // first frame from which on no more than this is left
                int j = until;
                while (j > fr && area(j - 1) <= rest + part * size) --j;
                return std::min(j, stop - 1);
            };
            const int gone = below(0.04), early = below(0.2);
            l.last = std::max(l.first, gone - 1), l.tEnd = F[std::size_t(gone)].t;
            l.sigma = std::hypot(dt, 0.5 * (F[std::size_t(gone)].t - F[std::size_t(early)].t));
            l.kind = side ? Landing::RanOut : Landing::SoakedIn;
            bare = std::max(gone, g0);
        }
        found.push_back(l);
        if (g0 < 0) break;
        i = bare;
        tipX = -1;
    }
    // a drop that left the needle unseen counts only when it is all there is
    const auto seen = std::find_if(found.begin(), found.end(), [](const Landing& l) { return l.landed(); });
    if (found.empty()) return r;
    const bool flat = r.flat;
    if (seen == found.end()) found.resize(1);
    else found.erase(std::remove_if(found.begin(), found.end(), [](const Landing& l) { return !l.landed(); }), found.end());
    r = found.front();
    r.flat = flat;
    r.later.assign(found.begin() + 1, found.end());
    for (Landing& l : r.later) l.flat = flat;
    return r;
}

SetupView lookAtSetup(const GrayImage& im) {
    SetupView r;
    if (im.w < 100 || im.h < 100) return r;
    const SmallFrame f = smallFrame(im, 0);
    const Levels L = levelsOf(f);
    if (L.range() < 25) return r;
    const View v = look(f, L.T);
    if (!v.seen || v.merged || v.blocked) return r;
    const double k = f.k;
    // the needle row by row, to parts of a pixel: its width (upper rows) and its axis down to where something hangs on it
    std::vector<double> wide, mid;
    const int x0 = v.tipX;
    int c0 = x0, left = 0;
    for (int x = 0; x < f.w; ++x)   // where it comes in: the dark columns of the first row nearest to its tip
        if (f.at(x, 0) < L.T && (!left++ || std::abs(x - x0) < std::abs(c0 - x0))) c0 = x;
    for (int y = 0; y <= v.tipY; ++y) {
        int a = c0, b = c0;
        if (f.at(c0, y) >= L.T) {   // (tilted: follow it sideways)
            int d = 1;
            for (; d < 4; ++d) {
                if (c0 + d < f.w && f.at(c0 + d, y) < L.T) { c0 += d; break; }
                if (c0 - d >= 0 && f.at(c0 - d, y) < L.T) { c0 -= d; break; }
            }
            if (d == 4) break;
            a = b = c0;
        }
        while (a > 0 && f.at(a - 1, y) < L.T) --a;
        while (b < f.w - 1 && f.at(b + 1, y) < L.T) ++b;
        double l = a, q = b;
        if (a > 0) l = a - (L.T - f.at(a, y)) / std::max(1, f.at(a - 1, y) - f.at(a, y));
        if (b < f.w - 1) q = b + (L.T - f.at(b, y)) / std::max(1, f.at(b + 1, y) - f.at(b, y));
        wide.push_back(q - l), mid.push_back(0.5 * (l + q));
        c0 = int(std::lround(mid.back()));
    }
    const int rows = int(wide.size());
    if (rows < 12) return r;
    const double nw = medianOf(std::vector<double>(wide.begin(), wide.begin() + std::max(8, rows / 3)));
    if (nw > 0.12 * f.w) return r;   // not a needle
    int end = 0;   // down to where three rows in a row have another width: the drop, or the round tip
    for (int miss = 0, y = 0; y < rows && miss < 3; ++y)
        if (std::abs(wide[std::size_t(y)] - nw) > std::max(1.0, 0.12 * nw)) ++miss;
        else miss = 0, end = y + 1;
    if (end < 12) return r;
    r.needle = true;
    r.width = nw * k, r.end = end * k, r.tip = (v.tipY + 1) * k;
    {
        std::vector<double> s;
        const int half = end / 2;
        for (int i = 0; i < half; ++i) s.push_back((mid[std::size_t(i + half)] - mid[std::size_t(i)]) / half);
        const double b = medianOf(s);
        r.tilt = std::atan(b) * 180 / M_PI;
        r.x = (mid[std::size_t(end - 1)] + 0.5) * k;
    }
    // the sample below: its upper edge around the needle
    const std::vector<int> top = tops(f, v, L.T);
    const int xc = int(r.x / k), reach = int(0.1 * f.w);
    std::vector<double> near;
    int have = 0, n = 0, light = 0;
    for (int c = std::max(0, xc - reach); c <= std::min(f.w - 1, xc + reach); ++c) {
        ++n;
        const int t = top[std::size_t(c)];
        if (t >= f.h) continue;
        ++have;
        if (std::abs(c - xc) <= std::max(3.0, 0.03 * f.w)) near.push_back(t);
        int y = t;
        while (y < f.h && f.at(c, y) < L.T) ++y;
        light += y < f.h - 2 && y - t < 0.25 * f.h;
    }
    if (n == 0 || have < 0.9 * n || near.size() < 3) return r;
    r.sample = true;
    r.surface = medianOf(near) * k;
    r.sheet = light > 0.6 * n;
    // Does anything stand on it? The edge against a line through its neighbourhood; and how much
    // of the sample below the needle is darker than its surface, against the same beside it (a drop in front of the film, lower than its rear edge).
    std::vector<std::pair<double, double>> flank;
    std::vector<double> in, out[2], grey;
    for (int c = std::max(0, xc - int(0.25 * f.w)); c <= std::min(f.w - 1, xc + int(0.25 * f.w)); ++c)
        for (int y = top[std::size_t(c)] + 2; y < std::min(f.h, top[std::size_t(c)] + 5) && std::abs(c - xc) > 0.12 * f.w; ++y) grey.push_back(f.at(c, y));
    const double surface = grey.empty() ? L.dark : medianOf(grey);
    for (int c = std::max(0, xc - int(0.25 * f.w)); c <= std::min(f.w - 1, xc + int(0.25 * f.w)); ++c) {
        const int t = top[std::size_t(c)];
        if (t >= f.h) continue;
        const int d = std::abs(c - xc);
        if (d > 0.12 * f.w) flank.push_back({double(c), double(t)});
        // rows darker than the film's surface, down to the light below it
        int n = 0;
        for (int y = t + 2; y < std::min<double>(f.h, t + 0.25 * f.h) && f.at(c, y) < L.T; ++y) n += f.at(c, y) < surface - 0.045 * L.range();
        if (d <= 0.05 * f.w) in.push_back(n);
        else if (d > 0.14 * f.w) out[c > xc].push_back(n);
    }
    double rise = 0;
    if (flank.size() >= 20) {
        std::vector<double> s, o;
        for (std::size_t i = 0; i < flank.size() / 2; ++i) {
            const auto &p = flank[i], &q = flank[i + flank.size() / 2];
            s.push_back((q.second - p.second) / (q.first - p.first));
        }
        const double b = medianOf(s);
        for (const auto& p : flank) o.push_back(p.second - b * p.first);
        const double a = medianOf(o);
        rise = a + b * xc - medianOf(near);
    }
    // (darker than on both sides: a film that is thicker, or in its own shadow, towards one side is no drop)
    const double darker = in.size() > 5 && out[0].size() > 5 && out[1].size() > 5 ? medianOf(in) - std::max(medianOf(out[0]), medianOf(out[1])) : 0;
    r.even = rise < 0.035 * f.h && darker < std::max(2.5, 0.012 * f.h);
    if (qEnvironmentVariableIsSet("LIBREDROP_DEBUG"))
        qDebug("setup: needle ends (%.0f, %.0f), hangs to %.0f, %.1f px wide, tilt %.1f°; sample y %.0f, sheet %d, rise %.1f px, darker rows %.0f, even %d", r.x, r.end,
               r.tip, r.width, r.tilt, r.surface, r.sheet, rise * k, darker, r.even);
    return r;
}

QString setupHint(const SetupView& v, double pxPerMm, double volumeUl, double densityDiff, double tension) {
    if (!v.needle || pxPerMm <= 0) return {};
    const double g = 9.81, rho = densityDiff > 0 ? densityDiff : 998, gamma = (tension > 0 ? tension : 72) * 1e-3;
    if (v.sample && v.sheet && v.even && densityDiff >= 0 && tension >= 0) {   // (not even: a drop may lie there already)
        // the largest drop the needle holds (drop weight: about 0.65 of what the surface tension around it would carry)
        const double most = 0.65 * M_PI * (v.width / pxPerMm * 1e-3) * gamma / (rho * g) * 1e9;   // µL
        const double V = volumeUl > 0 ? volumeUl : most;
        // a hanging drop: nearly a sphere, drawn out by its weight as it comes near to falling
        const double d = std::cbrt(6 * std::min(V, most) / M_PI), hangs = d * (1 + 0.2 * std::min(1.0, V / most));
        const double gap = (v.surface - v.end) / pxPerMm;   // mm
        // (a larger one falls onto the sample by itself)
        if (V <= 1.05 * most && gap > std::max(hangs, (v.tip - v.end) / pxPerMm) + 0.3) {
            const double up = std::max(0.5, std::round(2 * (gap - 0.9 * d)) / 2);
            return QStringLiteral("The drop will not reach the sample: raise the sample by about %1 mm.").arg(up);
        }
    }
    if (std::abs(v.tilt) > 3) return QStringLiteral("The needle is tilted by %1°: straighten it.").arg(std::abs(v.tilt), 0, 'f', 0);
    return {};
}

QString SteadyHint::update(const QString& hint, qint64 ms) {
    constexpr qint64 kStands = 1000;
    const auto kind = [](QString s) { s.removeIf([](QChar c) { return c.isDigit() || c == QLatin1Char('.'); }); return s; };
    const QString k = kind(hint);
    if (k != nextKind_) nextKind_ = k, kindSince_ = ms;
    if (hint != next_) next_ = hint, since_ = ms;
    if (ms - (k == kind(shown_) ? since_ : kindSince_) >= kStands) shown_ = hint;
    return shown_;
}

QString Landing::id() const {
    switch (kind) {
    case NoneLeft: return QStringLiteral("no-drop-on-surface");
    case NoDrop: return QStringLiteral("no-drop");
    case SoakedIn: return QStringLiteral("soaked-in");
    case Stayed: return QStringLiteral("stayed");
    case Moved: return QStringLiteral("sample-moved");
    case RanOut: return QStringLiteral("left-the-picture");
    case NotSeen: return QStringLiteral("not-seen");
    default: return {};
    }
}

bool Landing::hung() const { return !(tFree - tLanded < 2.5 * frame); }   // (never off the needle: too)

bool Landing::fasterThanCamera() const { return kind == SoakedIn && frame > 0 && duration() < 3.5 * frame; }

std::vector<const Landing*> Landing::all() const {
    std::vector<const Landing*> v{this};
    for (const Landing& l : later) v.push_back(&l);
    return v;
}

QString Landing::sentence(bool wet) const {
    const int digits = sigma < 0.1 ? 2 : 1;
    const QString d = QString::number(duration(), 'f', digits), at = QString::number(tLanded, 'f', 1);
    const QString sample = QStringLiteral("sample");
    if (kind == NoneLeft) return QString::fromLatin1(kNoDrop);
    if (kind == NoDrop) return QStringLiteral("No drop landed on the sample.");
    if (kind == NotSeen) return QStringLiteral("A drop left the needle at %1 s but was not seen on the sample.").arg(at);
    if (kind == Unknown) return {};
    QString s = QStringLiteral("Landed at %1 s. ").arg(at);
    if (wet) s += QStringLiteral("The %1 was already wet. ").arg(sample);
    if (!std::isfinite(tFree)) return s + QStringLiteral("Touched the %1 and still hung on the needle %2 s later.").arg(sample, QString::number(tEnd - tLanded, 'f', digits));
    if (hung()) s += QStringLiteral("Touched the %1 for %2 s before it left the needle; ").arg(sample, QString::number(tFree - tLanded, 'f', 2));
    auto cap = [&](const char* t) { return hung() ? QString::fromLatin1(t) : QString(QLatin1Char(t[0])).toUpper() + QString::fromLatin1(t + 1); };
    switch (kind) {
    case SoakedIn:
        if (fasterThanCamera()) {   // it was on the needle a frame before, and gone at the latest in the frame that shows no drop
            const double limit = std::ceil((duration() + frame) * 100 - 0.3) / 100;
            s += hung() ? QStringLiteral("soaked in within %1 s.").arg(limit)
                        : QStringLiteral("Soaked in faster than %1 s: the camera (%2 frames/s) cannot show it better.").arg(limit).arg(std::lround(1 / frame));
            return s;
        }
        // (a fall longer than a frame does not belong to the soaking)
        return s + cap("soaked in ") + QStringLiteral("%1 ± %2 s%3.").arg(d, QString::number(sigma, 'f', digits),
                   tLanded > tFree + 0.5 * frame ? QStringLiteral(" after it touched the ") + sample : hung() ? QStringLiteral(" after that") : QStringLiteral(" after it left the needle"));
    case Stayed: return s + cap("still on the ") + (joined ? QStringLiteral("%1 when the next drop joined it, %2 s later.") : QStringLiteral("%1 at the end, %2 s later.")).arg(sample, d);
    case Moved: return s + cap("a hand or the sample moved ") + QStringLiteral("%1 s later, with the drop still on it.").arg(d);
    case RanOut: return s + cap("left the picture ") + QStringLiteral("%1 s later.").arg(d);
    default: return {};
    }
}

QString Landing::text() const {
    if (later.empty()) return sentence();
    QStringList out;
    for (const Landing* l : all()) out << QStringLiteral("Drop %1: ").arg(out.size() + 1) + l->sentence(l != this);
    return out.join(QLatin1Char('\n'));
}

}  // namespace ld

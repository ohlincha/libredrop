#include "report.h"

#include <QPainter>
#include <QPainterPath>
#include <QStringConverter>
#include <QStringList>
#include <algorithm>
#include <cmath>

namespace ld {

bool usable(const DropAnalysis& a) {
    if (!a.ok) return false;
    for (const Check& c : a.checks)
        if (c.level == Check::Error) return false;
    return true;
}

double angleOf(const DropAnalysis& a) {
    if (!usable(a)) return kNaN;
    for (const char* m : {"young-laplace", "tangent", "circle"}) {
        const AngleResult* r = a.method(QString::fromLatin1(m));
        if (r && r->ok) return r->mean();
    }
    return kNaN;
}

namespace {

QString num(double v, int prec = 3) { return std::isfinite(v) ? QString::number(v, 'f', prec) : QString(); }

double median(std::vector<double> v) {
    v.erase(std::remove_if(v.begin(), v.end(), [](double x) { return !std::isfinite(x); }), v.end());
    if (v.empty()) return kNaN;
    std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
    return v[v.size() / 2];
}

// A round tick step (1, 2 or 5 × 10^k) giving about n intervals over the range.
double niceStep(double range, int n) {
    const double raw = range / n, mag = std::pow(10.0, std::floor(std::log10(raw))), f = raw / mag;
    return (f < 1.5 ? 1 : f < 3.5 ? 2 : f < 7.5 ? 5 : 10) * mag;
}

double slope(const std::vector<double>& t, const std::vector<double>& y) {
    double st = 0, sy = 0, stt = 0, sty = 0;
    int n = 0;
    for (std::size_t i = 0; i < t.size(); ++i)
        if (std::isfinite(y[i])) st += t[i], sy += y[i], stt += t[i] * t[i], sty += t[i] * y[i], ++n;
    const double det = n * stt - st * st;
    return n >= 3 && det > 1e-12 ? (n * sty - st * sy) / det : kNaN;
}

}  // namespace

QString tracksCsv(const VideoResult& r, const Units& u, const QList<int>& ids) {
    const QString L = u.lenUnit(), V = u.volUnit();
    QStringList out;
    out << QStringLiteral("drop,frame,time_s,since_contact_s,needle,ok,angle_deg,uncertainty_deg,yl_left,yl_right,tangent_left,tangent_right,"
                          "circle,ellipse_left,ellipse_right,height_width,base_%1,height_%1,volume_%2,bond,fit_rms_px,x_%1,checks,landing,landed_s,left_needle_s,gone_s,gone_uncertainty_s,outcome,message")
               .arg(L, V);
    // Times and outcome, the same in every line of a drop. A drop without a measured angle has one line, as drop 0.
    const std::vector<const Landing*> landed = r.landing.all();
    auto times = [&](std::size_t i) {
        const Landing& l = *landed[i];
        const bool soaked = l.kind == Landing::SoakedIn;
        return QStringList{l.landed() ? QString::number(i + 1) : QString(), l.landed() ? num(l.tLanded, 3) : QString(),
                           l.landed() && std::isfinite(l.tFree) ? num(l.tFree, 3) : QString(), soaked ? num(l.tEnd, 3) : QString(),
                           soaked ? num(l.sigma, 3) : QString(), l.id()}.join(QLatin1Char(','));
    };
    auto owner = [&](const DropTrack& t) {   // the landing this series belongs to
        std::size_t best = 0;
        for (std::size_t i = 1; i < landed.size(); ++i)
            if (!t.points.empty() && t.points.front().frame >= landed[i]->first) best = i;
        return best;
    };
    for (std::size_t i = 0; i < landed.size(); ++i)
        if (!landed[i]->id().isEmpty() && std::none_of(r.tracks.begin(), r.tracks.end(), [&](const DropTrack& t) { return owner(t) == i; }))
            out << QStringLiteral("0") + QString(22, QLatin1Char(',')) + QLatin1Char(',') + times(i) + QLatin1Char(',');
    for (const DropTrack& t : r.tracks)
        for (const TrackPoint& p : t.points) {
            if (!ids.isEmpty() && !ids.contains(t.id)) break;
            const DropAnalysis& a = p.drop.a;
            auto m = [&](const char* name) { return a.method(QString::fromLatin1(name)); };
            auto side = [&](const char* name, bool left) {
                const AngleResult* x = usable(a) ? m(name) : nullptr;   // no number beside an error
                return x && x->ok ? num(left ? x->left : x->right, 2) : QString();
            };
            QStringList checks;
            for (const Check& c : a.checks) checks << c.id;
            QStringList say;   // what is wrong and what to do, as in the window
            for (const Check& c : a.checks) if (c.level != Check::Info) say << c.message;
            const AngleResult* yl = m("young-laplace");
            out << QStringList{QString::number(t.id), QString::number(p.frame), num(p.t, 4), num(p.t - t.tContact(), 4),
                               p.drop.onNeedle ? "1" : "0", usable(a) ? "1" : "0", num(angleOf(a), 2),
                               usable(a) ? num(a.angleUncertainty, 2) : QString(),
                               side("young-laplace", true), side("young-laplace", false), side("tangent", true),
                               side("tangent", false), side("circle", true), side("ellipse", true), side("ellipse", false),
                               side("height-width", true), num(u.len(a.baseWidthPx), 4), num(u.len(a.heightPx), 4),
                               num(u.vol(a.volumePx3), 5), num(a.bond, 4), yl && yl->ok ? num(yl->rmsPx, 2) : QString(),
                               num(u.len(p.drop.xc), 3), checks.join(QLatin1Char(';')), times(owner(t)),
                               say.isEmpty() ? QString() : say.join(QLatin1Char(' ')).replace(QLatin1Char(','), QLatin1Char(';'))}
                       .join(QLatin1Char(','));
        }
    return out.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

int DropSeries::released() const {
    bool seenNeedle = false;
    for (std::size_t i = 0; i < t.size(); ++i) {
        if (needle[i]) seenNeedle = true;
        else if (seenNeedle || i == 0) return int(i);
    }
    return -1;
}

SeriesSet seriesOf(const VideoResult& r, const Units& u) {
    SeriesSet s;
    s.lenUnit = u.lenUnit(), s.volUnit = u.volUnit();
    for (const DropTrack& t : r.tracks) {
        DropSeries d;
        d.id = t.id;
        if (!t.points.empty()) d.x = u.len(t.points.front().drop.xc);
        for (const TrackPoint& p : t.points) {
            const DropAnalysis& a = p.drop.a;
            const bool ok = usable(a);
            d.t.push_back(p.t);
            d.angle.push_back(angleOf(a));
            d.base.push_back(ok ? u.len(a.baseWidthPx) : kNaN);
            d.volume.push_back(ok && a.volumePx3 > 0 ? u.vol(a.volumePx3) : kNaN);
            const AngleResult* tg = a.method(QStringLiteral("tangent"));
            d.left.push_back(ok && tg && tg->ok ? tg->left : kNaN);
            d.right.push_back(ok && tg && tg->ok ? tg->right : kNaN);
            d.height.push_back(ok ? u.len(a.heightPx) : kNaN);
            d.needle.push_back(p.drop.onNeedle);
        }
        s.drops.push_back(std::move(d));
    }
    return s;
}

QString textOf(const QByteArray& b) {
    auto decode = [&](QStringConverter::Encoding e) -> QString {   // (a BOM is skipped)
        QStringDecoder d(e);
        return d.decode(b);   // converted while the decoder lives
    };
    if (b.startsWith("\xEF\xBB\xBF")) return decode(QStringConverter::Utf8);
    if (b.startsWith("\xFF\xFE")) return decode(QStringConverter::Utf16LE);
    if (b.startsWith("\xFE\xFF")) return decode(QStringConverter::Utf16BE);
    // UTF-16 without a BOM: text of mostly ASCII has zero bytes on one side
    qsizetype zeroEven = 0, zeroOdd = 0;
    const qsizetype nl = b.indexOf('\n');   // the header line decides: an ASCII one has no zero byte before its end
    const qsizetype n = std::min<qsizetype>(nl >= 4 ? nl : b.size(), 256) & ~qsizetype(1);
    for (qsizetype i = 0; i < n; i += 2) zeroEven += b[i] == 0, zeroOdd += b[i + 1] == 0;
    if (n >= 4 && zeroOdd > n / 4 && zeroEven <= n / 16) return decode(QStringConverter::Utf16LE);
    if (n >= 4 && zeroEven > n / 4 && zeroOdd <= n / 16) return decode(QStringConverter::Utf16BE);
    const QString s = QString::fromUtf8(b);   // valid UTF-8 comes back byte for byte; anything else (also a cut-off sequence at the end) is Latin-1
    return s.toUtf8() == b ? s : QString::fromLatin1(b);
}

namespace {
// One line of a table: cells split at sep, "quoted" cells may hold it
QStringList cells(const QString& line, QChar sep) {
    QStringList out;
    QString cur;
    bool quoted = false;
    for (qsizetype i = 0; i < line.size(); ++i) {
        const QChar c = line[i];
        if (quoted) {
            if (c == QLatin1Char('"') && i + 1 < line.size() && line[i + 1] == QLatin1Char('"')) cur += c, ++i;
            else if (c == QLatin1Char('"')) quoted = false;
            else cur += c;
        } else if (c == QLatin1Char('"')) quoted = true;
        else if (c == sep) out << cur, cur.clear();
        else cur += c;
    }
    return out << cur;
}
}  // namespace

bool readTracksCsv(const QString& textIn, SeriesSet* out, QString* error) {
    QString text = textIn;
    if (text.startsWith(QChar(0xFEFF))) text.remove(0, 1);
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(QLatin1Char('\r'), QLatin1Char('\n'));   // any line ends
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (lines.isEmpty()) {
        *error = QStringLiteral("empty table");
        return false;
    }
    // as written: commas; saved again by a spreadsheet: semicolons or tabs, then perhaps with decimal commas
    QChar sep = QLatin1Char(',');
    for (QChar c : {QLatin1Char(','), QLatin1Char(';'), QLatin1Char('\t')})
        if (cells(lines[0].trimmed(), c).contains(QStringLiteral("time_s"))) {
            sep = c;
            break;
        }
    const bool decimalComma = sep != QLatin1Char(',');
    auto edge = [&](const QString& line) {   // a tab table keeps its empty first and last cells: only spaces and CR trimmed
        if (sep != QLatin1Char('\t')) return line.trimmed();
        qsizetype a = 0, z = line.size();
        while (a < z && (line[a] == QLatin1Char(' ') || line[a] == QLatin1Char('\r'))) ++a;
        while (z > a && (line[z - 1] == QLatin1Char(' ') || line[z - 1] == QLatin1Char('\r'))) --z;
        return line.mid(a, z - a);
    };
    const QStringList head = cells(edge(lines[0]), sep);
    auto col = [&](const QString& prefix) {
        for (int i = 0; i < head.size(); ++i)
            if (head[i] == prefix || head[i].startsWith(prefix + QLatin1Char('_'))) return i;
        return -1;
    };
    const int cDrop = col("drop"), cT = col("time_s"), cNeedle = col("needle"), cOk = col("ok"), cAngle = col("angle_deg"),
              cBase = col("base"), cVol = col("volume"), cX = col("x");
    if (cDrop < 0 || cT < 0 || cNeedle < 0 || cOk < 0 || cAngle < 0 || cBase < 0 || cVol < 0) {
        *error = QStringLiteral("not a LibreDrop video table (columns drop, time_s, needle, ok, angle_deg, base_*, volume_*)");
        return false;
    }
    SeriesSet s;
    s.lenUnit = head[cBase].section(QLatin1Char('_'), 1);
    s.volUnit = head[cVol].section(QLatin1Char('_'), 1);
    const int cLeft = col("tangent_left"), cRight = col("tangent_right"),
              cHeight = int(head.indexOf(QStringLiteral("height_") + s.lenUnit));   // (not height_width)
    auto val = [&](const QStringList& f, int i) {
        bool ok = false;
        const double v = i >= 0 && i < f.size() ? (decimalComma ? QString(f[i]).replace(QLatin1Char(','), QLatin1Char('.')) : f[i]).trimmed().toDouble(&ok) : kNaN;
        return ok ? v : kNaN;
    };
    for (int li = 1; li < lines.size(); ++li) {
        const QStringList f = cells(edge(lines[li]), sep);   // (empty cells at the end kept)
        if (f.size() < head.size() - 1) {
            ++s.skippedRows;
            continue;
        }
        const int id = f.value(cDrop).toInt();
        if (id < 1) continue;   // (a recording without a measured drop: times and outcome only)
        auto it = std::find_if(s.drops.begin(), s.drops.end(), [&](const DropSeries& d) { return d.id == id; });
        if (it == s.drops.end()) {
            s.drops.push_back({});
            it = s.drops.end() - 1;
            it->id = id;
            it->x = val(f, cX);
        }
        const bool ok = f.value(cOk) == QLatin1String("1");
        it->t.push_back(val(f, cT));
        it->angle.push_back(ok ? val(f, cAngle) : kNaN);
        it->base.push_back(ok ? val(f, cBase) : kNaN);
        const double vol = ok ? val(f, cVol) : kNaN;
        it->volume.push_back(vol > 0 ? vol : kNaN);   // (0: not fitted, as in seriesOf)
        it->left.push_back(ok ? val(f, cLeft) : kNaN);
        it->right.push_back(ok ? val(f, cRight) : kNaN);
        it->height.push_back(ok ? val(f, cHeight) : kNaN);
        it->needle.push_back(f.value(cNeedle) == QLatin1String("1"));
    }
    *out = std::move(s);
    return true;
}

void selectDrops(SeriesSet* s, const QList<int>& ids) {
    if (ids.isEmpty()) return;
    s->drops.erase(std::remove_if(s->drops.begin(), s->drops.end(), [&](const DropSeries& d) { return !ids.contains(d.id); }),
                   s->drops.end());
}

TrackSummary summarize(const DropSeries& d) {
    TrackSummary s;
    s.id = d.id;
    s.points = int(d.t.size());
    if (d.t.empty()) return s;
    s.x = d.x;
    s.tContact = d.tContact();
    s.tEnd = d.t.back();
    for (double a : d.angle) s.failed += !std::isfinite(a);
    const int rel = d.released();
    if (rel < 0) return s;
    s.tRelease = d.t[std::size_t(rel)];
    auto from = [&](const std::vector<double>& v) { return std::vector<double>(v.begin() + rel, v.end()); };
    const std::vector<double> tt = from(d.t), ang = from(d.angle), base = from(d.base), vol = from(d.volume),
                              lft = from(d.left), rgt = from(d.right), hgt = from(d.height);
    // first and last few usable values
    auto edge = [](const std::vector<double>& v, bool first) {
        std::vector<double> got;
        for (std::size_t i = 0; i < v.size() && got.size() < 5; ++i) {
            const double x = v[first ? i : v.size() - 1 - i];
            if (std::isfinite(x)) got.push_back(x);
        }
        return median(got);
    };
    s.angleRelease = edge(ang, true), s.angleEnd = edge(ang, false);
    s.baseRelease = edge(base, true), s.baseEnd = edge(base, false);
    s.volumeRelease = edge(vol, true), s.volumeEnd = edge(vol, false);
    s.leftRelease = edge(lft, true), s.leftEnd = edge(lft, false);
    s.rightRelease = edge(rgt, true), s.rightEnd = edge(rgt, false);
    s.heightRelease = edge(hgt, true), s.heightEnd = edge(hgt, false);
    for (std::size_t i = 0; i + 4 < base.size(); ++i) {   // maximum of the 5-frame running median (one-frame outliers don't count)
        std::vector<double> w;
        for (std::size_t j = i; j < i + 5; ++j)
            if (std::isfinite(base[j])) w.push_back(base[j]);
        if (w.size() >= 3 && !(median(w) <= s.baseMax)) s.baseMax = median(w);
    }
    s.angleRate = slope(tt, ang), s.baseRate = slope(tt, base), s.volumeRate = slope(tt, vol);
    return s;
}

QColor dropColor(int id) {
    static const QColor colors[] = {QColor(0x1f77b4), QColor(0xd62728), QColor(0x2ca02c), QColor(0x9467bd),
                                    QColor(0xff7f0e), QColor(0x8c564b), QColor(0xe377c2), QColor(0x17becf)};
    return colors[std::size_t(std::max(0, id - 1)) % 8];
}

// Value of one series at time t (s since the video's start): the nearest frame, if it is within 1.5 frame steps.
static double valueAt(const DropSeries& d, const std::vector<double>& v, double t) {
    if (d.t.size() < 2) return kNaN;
    const auto it = std::lower_bound(d.t.begin(), d.t.end(), t);
    std::size_t i = std::size_t(it - d.t.begin());
    if (i == d.t.size() || (i > 0 && t - d.t[i - 1] < d.t[i] - t)) --i;
    const std::size_t j = i + 1 < d.t.size() ? i + 1 : i - 1;
    const double step = std::abs(d.t[j] - d.t[i]);
    return std::abs(d.t[i] - t) <= 1.5 * step + 1e-9 ? v[i] : kNaN;
}

PlotGeometry drawSeries(QPainter& p, const QRect& area, const SeriesSet& r, const PlotStyle& st) {
    PlotGeometry g;
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(area, st.background);
    const QString volUnit = r.volUnit == QLatin1String("uL") ? QStringLiteral("µL") : QStringLiteral("px³");
    struct Panel {
        QString title;
        std::vector<double> DropSeries::*v;
        QString unit;
    };
    const Panel panels[] = {
        {QStringLiteral("contact angle (°)"), &DropSeries::angle, QStringLiteral("°")},
        {QStringLiteral("base width (%1)").arg(r.lenUnit), &DropSeries::base, QLatin1Char(' ') + r.lenUnit},
        {QStringLiteral("volume (%1)").arg(volUnit), &DropSeries::volume, QLatin1Char(' ') + volUnit},
    };
    auto t0Of = [&](const DropSeries& d) { return st.sinceContact ? d.tContact() : 0.0; };
    double tMin = 1e300, tMax = -1e300;
    for (const DropSeries& d : r.drops)
        if (!d.t.empty()) tMin = std::min(tMin, d.t.front() - t0Of(d)), tMax = std::max(tMax, d.t.back() - t0Of(d));
    if (st.sinceContact || tMin > tMax) tMin = 0;
    if (std::isfinite(st.tMin)) tMin = st.tMin;
    if (std::isfinite(st.tMax)) tMax = st.tMax;
    if (!(tMax > tMin)) tMax = tMin + 1;
    const double tStep = niceStep(tMax - tMin, std::max(2, area.width() / 180));
    if (!std::isfinite(st.tMax)) tMax = std::ceil(tMax / tStep - 1e-9) * tStep;
    if (!std::isfinite(st.tMin)) tMin = std::floor(tMin / tStep + 1e-9) * tStep;
    g.t0 = tMin, g.t1 = tMax;
    QFont font = p.font();
    font.setPixelSize(st.fontPx);
    p.setFont(font);
    const int lh = st.fontPx + 6;
    const int perRow = std::max(1, (area.width() - 120) / (st.fontPx * 6 + 20));
    const int legendRows = st.legend ? (int(r.drops.size()) + perRow - 1) / perRow : 0;
    const int left = st.fontPx * 5, right = 16, top = 8 + lh * legendRows + lh, gap = lh * 2 + 4, bottom = lh * 2 + 6;
    const int ph = std::max(20, (area.height() - top - bottom - 2 * gap) / 3);
    for (int k = 0; k < 3; ++k) {
        const QRect box(area.left() + left, area.top() + top + k * (ph + gap), area.width() - left - right, ph);
        g.boxes[k] = box;
        std::vector<double> all;   // range: 2nd–98th percentile of all values, padded
        for (const DropSeries& t : r.drops)
            for (double v : t.*panels[k].v)
                if (std::isfinite(v)) all.push_back(v);
        double lo = 0, hi = 1;
        if (!all.empty()) {
            std::sort(all.begin(), all.end());
            lo = all[std::size_t(0.02 * double(all.size() - 1))], hi = all[std::size_t(0.98 * double(all.size() - 1))];
            const double pad = std::max(1e-9, 0.08 * (hi - lo) + (hi == lo ? std::abs(hi) * 0.1 + 1e-6 : 0));
            lo = std::max(0.0, lo - pad), hi += pad;   // angles, widths and volumes are positive
        }
        p.setPen(st.grid.darker(140));
        p.setBrush(Qt::NoBrush);
        p.drawRect(box);
        p.setPen(st.text);
        p.drawText(QRect(box.left(), box.top() - lh, box.width(), lh - 2), Qt::AlignLeft | Qt::AlignVCenter, panels[k].title);
        const double step = niceStep(hi - lo, std::max(2, ph / 50));
        lo = std::floor(lo / step + 1e-9) * step, hi = std::ceil(hi / step - 1e-9) * step;
        for (double v = lo; v <= hi + 0.5 * step; v += step) {   // y ticks
            const int y = box.bottom() - int(std::lround(box.height() * (v - lo) / (hi - lo)));
            p.setPen(st.grid);
            if (v > lo + 0.5 * step && v < hi - 0.5 * step) p.drawLine(box.left() + 1, y, box.right() - 1, y);
            p.setPen(st.text);
            if (box.height() * step / (hi - lo) >= 0.8 * lh || v < lo + 0.5 * step || v > hi - 0.5 * step)   // (low panels: the two ends only)
                p.drawText(QRect(area.left(), y - lh / 2, left - 6, lh), Qt::AlignRight | Qt::AlignVCenter, QString::number(v, 'g', 4));
        }
        for (double t = std::ceil(tMin / tStep - 1e-9) * tStep; t <= tMax + 1e-9 * tStep; t += tStep) {   // x ticks
            const int x = box.left() + int(std::lround(box.width() * (t - tMin) / (tMax - tMin)));
            p.drawText(QRect(x - 40, box.bottom() + 2, 80, lh), Qt::AlignCenter, QString::number(t, 'g', 4));
        }
        auto X = [&](double t) { return box.left() + box.width() * (t - tMin) / (tMax - tMin); };
        auto Y = [&](double v) { return box.bottom() - box.height() * (v - lo) / (hi - lo); };
        p.setClipRect(box.adjusted(1, 1, 0, 0));
        for (const DropSeries& t : r.drops) {
            const std::vector<double>& vals = t.*panels[k].v;
            const QColor c = dropColor(t.id);
            QPainterPath path;
            bool pen = false;
            for (std::size_t i = 0; i < t.t.size(); ++i) {
                const double v = vals[i];
                if (!std::isfinite(v)) {
                    pen = false;
                    continue;
                }
                const QPointF pt(X(t.t[i] - t0Of(t)), Y(v));
                if (pen) path.lineTo(pt);
                else path.moveTo(pt);
                pen = true;
                if (t.needle[i]) {   // on the needle: hollow markers
                    p.setPen(c);
                    p.setBrush(Qt::NoBrush);
                    p.drawEllipse(pt, 2.5, 2.5);
                }
            }
            p.setPen(QPen(c, t.id == st.highlight ? 3.0 : 1.6));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
        }
        if (std::isfinite(st.cursor)) {
            p.setPen(QPen(st.text, 1, Qt::DashLine));
            p.drawLine(QPointF(X(st.cursor), box.top()), QPointF(X(st.cursor), box.bottom()));
        }
        p.setClipping(false);
        if (std::isfinite(st.cursor)) {   // each drop's value at the cursor, in its colour, right of the title (as many as fit)
            struct Piece { QString text; QColor color; };
            std::vector<Piece> pieces;
            for (const DropSeries& t : r.drops) {
                if (st.highlight >= 0 && t.id != st.highlight && r.drops.size() > 1) continue;
                const double v = valueAt(t, t.*panels[k].v, st.cursor + t0Of(t));
                if (!std::isfinite(v)) continue;
                const QString num = (k == 0 ? QString::number(v, 'f', 1) : QString::number(v, 'g', 3)) + panels[k].unit;
                pieces.push_back({QStringLiteral("%1: %2").arg(t.id).arg(num), dropColor(t.id)});
            }
            if (k == 0 && st.legend) pieces.insert(pieces.begin(), {QStringLiteral("at %1 s").arg(st.cursor, 0, 'f', 2), st.text});
            const QFontMetrics fm = p.fontMetrics();
            const int space = box.width() - fm.horizontalAdvance(panels[k].title) - 24, sep = fm.horizontalAdvance(QStringLiteral("   "));
            int w = 0;
            std::size_t n = 0;
            for (; n < pieces.size(); ++n) {
                const int add = fm.horizontalAdvance(pieces[n].text) + (n ? sep : 0);
                if (w + add > space) break;
                w += add;
            }
            int x = box.right() - w;
            for (std::size_t i = 0; i < n; ++i) {
                p.setPen(pieces[i].color);
                p.drawText(QRect(x, box.top() - lh, w, lh - 2), Qt::AlignLeft | Qt::AlignVCenter, pieces[i].text);
                x += fm.horizontalAdvance(pieces[i].text) + sep;
            }
        }
    }
    p.setPen(st.text);
    // axis label in the middle; the marker note (if wanted) at the right
    const QRect row(area.left() + left, area.bottom() - lh, area.width() - left - right, lh);
    p.drawText(row, Qt::AlignCenter, st.sinceContact ? QStringLiteral("time since contact (s)") : QStringLiteral("time (s)"));
    if (st.markerNote) p.drawText(row, Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("○ needle still in the drop"));
    for (std::size_t ti = 0; st.legend && ti < r.drops.size(); ++ti) {
        p.setPen(QPen(dropColor(r.drops[ti].id), 3));
        const int x = area.left() + left + (st.fontPx * 6 + 20) * int(ti % std::size_t(perRow));
        const int y = area.top() + 4 + lh / 2 + lh * int(ti / std::size_t(perRow));
        p.drawLine(x, y, x + 22, y);
        p.setPen(st.text);
        p.drawText(QRect(x + 28, y - lh / 2, st.fontPx * 6, lh), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("drop %1").arg(r.drops[ti].id));
    }
    p.restore();
    return g;
}

QImage plotSeries(const SeriesSet& r, int W, int H) {
    QImage img(W, H, QImage::Format_RGB32);
    img.fill(Qt::white);
    QPainter p(&img);
    drawSeries(p, img.rect(), r, PlotStyle{});
    return img;
}


Soaking soak(const DropSeries& d, const SoakOptions& o) {
    Soaking k;
    const double t0 = d.tContact();
    for (double t : o.times) k.angleAt.push_back(valueAt(d, d.angle, t0 + t));
    if (d.t.size() < 3) return k;
    // Φ(t) = ∫ A d√t from contact; A before the first usable base taken as that base
    const std::size_t n = d.t.size();
    std::vector<double> phi(n, 0.0);
    double lastA = kNaN;
    for (std::size_t i = 0; i < n && !std::isfinite(lastA); ++i)
        if (std::isfinite(d.base[i])) lastA = M_PI * d.base[i] * d.base[i] / 4;
    if (!std::isfinite(lastA)) return k;
    double prevA = lastA;
    for (std::size_t i = 1; i < n; ++i) {
        const double A = std::isfinite(d.base[i]) ? M_PI * d.base[i] * d.base[i] / 4 : prevA;
        phi[i] = phi[i - 1] + 0.5 * (A + prevA) * (std::sqrt(std::max(0.0, d.t[i] - t0)) - std::sqrt(std::max(0.0, d.t[i - 1] - t0)));
        prevA = A;
    }
    const int rel = d.released();
    std::vector<double> x, y;
    for (std::size_t i = std::size_t(std::max(0, rel)); rel >= 0 && i < n; ++i)
        if (std::isfinite(d.volume[i]) && std::isfinite(d.base[i])) {
            x.push_back(phi[i]);
            y.push_back(d.volume[i] + o.evaporation * (d.t[i] - t0));
        }
    k.points = int(x.size());
    if (x.size() >= 8 && x.back() > x.front()) {
        double mx = 0, my = 0;
        for (std::size_t i = 0; i < x.size(); ++i) mx += x[i], my += y[i];
        mx /= double(x.size()), my /= double(x.size());
        double sxx = 0, sxy = 0, syy = 0;
        for (std::size_t i = 0; i < x.size(); ++i)
            sxx += (x[i] - mx) * (x[i] - mx), sxy += (x[i] - mx) * (y[i] - my), syy += (y[i] - my) * (y[i] - my);
        if (sxx > 0) {
            k.sorptivity = -sxy / sxx;
            k.sorptivityR2 = syy > 0 ? sxy * sxy / (sxx * syy) : kNaN;
        }
    }
    // absorbed: the track ends clearly before the recording does, with little volume left
    double vStart = kNaN, vLast = kNaN, tLast = kNaN;
    for (std::size_t i = std::size_t(std::max(0, rel)); rel >= 0 && i < n; ++i)
        if (std::isfinite(d.volume[i])) {
            if (!std::isfinite(vStart)) vStart = d.volume[i];
            vLast = d.volume[i], tLast = d.t[i];
        }
    const double frame = n > 1 ? (d.t.back() - d.t.front()) / double(n - 1) : 0.1;
    if (std::isfinite(o.videoEnd) && std::isfinite(vLast) && d.t.back() < o.videoEnd - 3 * frame && vLast < 0.3 * vStart)
        k.absorbedAfter = tLast - t0;
    if (std::isfinite(o.soakedIn)) k.absorbedAfter = o.soakedIn;   // (the last angles come before the drop is gone)
    return k;
}

SoakOptions soakOptionsOf(SoakOptions o, const VideoResult& r, int id) {
    const std::vector<const Landing*> all = r.landing.all();
    if (id >= 1 && id <= int(all.size()) && all[std::size_t(id - 1)]->kind == Landing::SoakedIn) o.soakedIn = all[std::size_t(id - 1)]->duration();
    return o;
}

}  // namespace ld

#include "gui/remote.h"

#include "gui/comparedialog.h"
#include "gui/frameview.h"
#include "gui/instrumentmenu.h"
#include "gui/library.h"
#include "gui/mainwindow.h"
#include "gui/measurewindow.h"
#include "gui/plotwidget.h"
#include "gui/remoteclient.h"
#include "gui/loginpage.h"
#include "gui/say.h"
#include "gui/usagerecorder.h"
#include "core/usage.h"

#include <QLocalServer>
#include <QtWidgets>
#include <algorithm>
#include <cmath>

namespace {
QString u(const char* t) { return QString::fromUtf8(t); }
QJsonArray list(const QStringList& l) { return QJsonArray::fromStringList(l); }
QJsonObject ok(QJsonObject o = {}) { o[u("ok")] = true; return o; }
QJsonObject no(const QString& why, const QStringList& choices = {}) {
    QJsonObject o{{u("ok"), false}, {u("error"), why}};
    if (!choices.isEmpty()) o[u("choices")] = list(choices);
    return o;
}
QString plain(const QString& t) { return (Qt::mightBeRichText(t) ? QTextDocumentFragment::fromHtml(t).toPlainText() : t).trimmed(); }
void name(QObject* o, const char* commands) { if (o) o->setProperty("commands", u(commands)); }
bool number(QString t, double* v) { bool good = false; *v = t.replace(',', '.').toDouble(&good); return good && std::isfinite(*v); }
int find(const QStringList& n, const QString& what) {   // the whole name first, then the only one that begins so
    int hit = -1;
    for (int i = 0; i < n.size(); ++i) if (!n[i].compare(what, Qt::CaseInsensitive)) return i;
    for (int i = 0; i < n.size(); ++i) if (!what.isEmpty() && n[i].startsWith(what, Qt::CaseInsensitive)) { if (hit >= 0) return -1; hit = i; }
    return hit;
}
QStringList texts(const QComboBox* b) { QStringList n; for (int i = 0; i < b->count(); ++i) n << b->itemText(i); return n; }
// a value into any control, as if typed; what is expected is said when it does not fit. Empty: done
QJsonObject put(const QString& what, QWidget* w, const QString& t) {
    double v = 0;
    if (!w->isEnabled()) return no(what + u(": not possible now"));
    if (auto* d = qobject_cast<QDoubleSpinBox*>(w)) {
        if (!number(t, &v) || v < d->minimum() || v > d->maximum()) return no(u("%1: a number from %2 to %3%4").arg(what).arg(d->minimum()).arg(d->maximum()).arg(d->suffix()));
        d->setValue(v), emit d->editingFinished();
    } else if (auto* s = qobject_cast<QSpinBox*>(w)) {
        if (!number(t, &v) || v != std::floor(v) || v < s->minimum() || v > s->maximum()) return no(u("%1: a whole number from %2 to %3").arg(what).arg(s->minimum()).arg(s->maximum()));
        s->setValue(int(v)), emit s->editingFinished();
    } else if (auto* c = qobject_cast<QCheckBox*>(w)) {
        if (t != u("on") && t != u("off")) return no(what + u(": on or off"), {u("on"), u("off")});
        c->setChecked(t == u("on"));
    } else if (auto* b = qobject_cast<QComboBox*>(w)) {
        const int k = find(texts(b), t);
        if (k < 0 && !b->isEditable()) return no(what + u(": one of the choices"), texts(b));
        if (k < 0) b->setEditText(t); else b->setCurrentIndex(k), emit b->activated(k);
    } else if (auto* e = qobject_cast<QLineEdit*>(w)) e->setText(t), emit e->textEdited(t), emit e->editingFinished();
    return {};
}
QJsonValue value(const QWidget* w) {
    if (auto* d = qobject_cast<const QDoubleSpinBox*>(w)) return d->value();
    if (auto* s = qobject_cast<const QSpinBox*>(w)) return s->value();
    if (auto* c = qobject_cast<const QCheckBox*>(w)) return c->isChecked();
    if (auto* b = qobject_cast<const QComboBox*>(w)) return b->currentText();
    if (auto* e = qobject_cast<const QLineEdit*>(w)) return e->text();
    return {};
}
using Fields = QVector<QPair<QString, QWidget*>>;
QJsonObject fields(const Fields& f, const QStringList& a) {   // [NAME VALUE]; then all of them
    if (!a.isEmpty()) {
        QStringList n;
        for (const auto& x : f) n << x.first;
        const int k = int(n.indexOf(a[0].toLower()));
        if (k < 0 || a.size() < 2) return no(k < 0 ? u("Which setting?") : n[k] + u(": which value?"), n);
        if (const auto e = put(n[k], f[k].second, QStringList(a.mid(1)).join(' ')); !e.isEmpty()) return e;
    }
    QJsonObject o;
    for (const auto& x : f) o[x.first] = value(x.second);
    return ok({{u("settings"), o}});
}
QJsonObject table(const QTreeWidget* t) {   // as shown: the units are in the columns' names
    QStringList head;
    QJsonArray rows;
    for (int c = 0; c < t->columnCount(); ++c) head << t->headerItem()->text(c);
    const std::function<void(const QTreeWidgetItem*)> row = [&](const QTreeWidgetItem* it) {
        QStringList r;
        for (int c = 0; c < head.size(); ++c) r << it->text(c);
        rows << list(r);
        for (int k = 0; k < it->childCount(); ++k) row(it->child(k));
    };
    for (int k = 0; k < t->topLevelItemCount(); ++k) row(t->topLevelItem(k));
    return {{u("columns"), list(head)}, {u("rows"), rows}};
}
// FIELD=VALUE ... into a map; only the fields known. Empty: done
QJsonObject assign(const QStringList& a, const QStringList& known, QMap<QString, QString>* out) {
    QStringList show;
    for (const QString& k : known) show << k + '=';
    if (a.isEmpty()) return no(u("Which field? FIELD=VALUE"), show);
    for (const QString& x : a) {
        const QString k = x.section('=', 0, 0).toLower();
        if (!x.contains('=') || !known.contains(k)) return no(u("Not a field: ") + x, show);
        (*out)[k] = x.section('=', 1).trimmed();
    }
    return {};
}
// a number of the map into v (nothing after the =: not known). Empty: done
QJsonObject take(const QMap<QString, QString>& m, const char* key, double least, double* v) {
    if (!m.contains(u(key))) return {};
    const QString t = m[u(key)];
    if (t.isEmpty()) return *v = ld::kNaN, QJsonObject();
    double x = 0;
    if (!number(t, &x) || x < least) return no(u("%1: a number, %2 or more; nothing: not known").arg(u(key)).arg(least));
    return *v = x, QJsonObject();
}
QJsonValue num(double v) { return std::isfinite(v) ? QJsonValue(v) : QJsonValue(); }
}  // namespace

QString Remote::path(const QString& p) const { return p.isEmpty() ? p : QDir::cleanPath(QDir(cwd_.isEmpty() ? QDir::currentPath() : cwd_).absoluteFilePath(p)); }
void Remote::add(const char* n, const char* args, const char* help, const char* example, Run run) { commands_ << Command{u(n), u(args), u(help), u(example), std::move(run)}; }
QString Remote::running() const {
    if (w_->measure_ && w_->measure_->isRecording()) return u("recording");
    if (w_->watcher_.isRunning() || w_->reanalyse_ || w_->handingOver_) return u("analysis");
    if (w_->compactWatcher_.isRunning()) return u("compact copy");
    if (w_->compare_ && w_->compare_->busy()) return u("comparison");
    return {};
}
QJsonObject Remote::state() const {
    const QWidget* d = QApplication::activeModalWidget();
    QJsonObject o{{u("file"), w_->path_}, {u("instrument"), w_->instrument_->currentText()}, {u("running"), running()}, {u("analysed"), w_->haveResult_},
                  {u("frame"), w_->slider_->value()}, {u("frames"), int(w_->info_.times.size())}, {u("time_s"), w_->path_.isEmpty() ? 0 : w_->frameTime(w_->slider_->value())},
                  {u("playing"), w_->playTimer_->isActive()}, {u("project"), w_->library_->hasProject() ? w_->library_->project().dir : QString()},
                  {u("status"), w_->statusBar()->currentMessage()}, {u("dialog"), d ? d->windowTitle() : QString()}, {u("sign_in_page"), w_->loginShown()}, {u("user"), w_->signedIn_ ? w_->user_.name : QString()},
                  {u("measure_open"), w_->measure_ && w_->measure_->isVisible()}};
    if (w_->measure_ && w_->measure_->isVisible()) o[u("camera_live")] = w_->measure_->isLive(), o[u("camera_status")] = plain(w_->measure_->status_->text());
    return o;
}
QJsonObject Remote::target(QStringList a, const QString& cmd, const QString& end, QString* file) const {
    const bool replace = a.removeAll(u("--replace"));
    const QString f = path(a.join(' '));
    if (QFileInfo(f).suffix().toLower() != end) return no(u("A file name that ends in .") + end, {cmd + u(" FILE.") + end});
    if (QFileInfo(f).isDir()) return no(u("This is a folder: ") + f);
    if (!replace && QFileInfo::exists(f)) return no(u("%1 exists. Replace it?").arg(f), {cmd + ' ' + f + u(" --replace")});
    *file = f;
    return {};
}

Remote::Remote(MainWindow* w) : QObject(w), w_(w) {
    add("help", "[COMMAND | page manual|methods|separators | about]", "All commands; or a page of the Help menu", "help page manual", [this](const QStringList& a) {
        if (a.value(0) == u("about")) return ok({{u("text"), u("LibreDrop %1. Contact angle and drop shape. C. André Ohlin, Umeå University").arg(u(LIBREDROP_VERSION))}});
        if (a.value(0) == u("page")) {
            const QStringList p{u("manual"), u("methods"), u("separators")};
            const int k = find(p, a.value(1));
            if (k < 0) return no(u("Which page?"), p);
            QFile f(k == 1 ? u(":/docs/METHODS.md") : u(":/docs/MANUAL.md"));
            return f.open(QIODevice::ReadOnly) ? ok({{u("text"), QString::fromUtf8(f.readAll())}}) : no(u("The page is missing."));
        }
        QJsonArray all;
        for (const Command& c : commands_) if (a.isEmpty() || c.name == a[0]) all << QJsonObject{{u("command"), c.name}, {u("arguments"), c.args}, {u("help"), c.help}, {u("example"), u("LibreDropCLI --remote ") + c.example}};
        return all.isEmpty() ? no(u("No command ") + a[0], {u("help")}) : ok({{u("commands"), all}});
    });
    add("state", "", "File, frame, project, instrument, what runs, open dialog", "state", [this](const QStringList&) { return ok(state()); });
    add("open", "FILE | example", "Opens a video or image and analyses it", "open drop.mkv", [this](const QStringList& a) {
        if (const QString r = running(); r == u("recording") || r == u("compact copy")) return no(u("Running: ") + r, {u("wait"), u("stop")});
        const QString f = path(a.join(' '));
        if (a == QStringList{u("example")}) w_->openExample();
        else if (QFileInfo(f).isFile()) w_->openFile(f);
        else return no(a.isEmpty() ? u("Which file?") : u("No such file: ") + f, {u("open FILE"), u("open example")});
        return ok(state());
    });
    add("liquid", "[NAME | density KG_M3 | tension MN_M]", "The liquid, its density (kg/m³) and surface tension (mN/m)", "liquid water", [this](const QStringList& a) {
        QJsonObject e;
        if (a.value(0) == u("density") || a.value(0) == u("tension")) e = put(a[0], a[0] == u("density") ? w_->density_ : w_->tension_, a.value(1));
        else if (!a.isEmpty()) e = put(u("liquid"), w_->liquid_, a.join(' '));
        return e.isEmpty() ? ok({{u("liquid"), w_->liquid_->currentText()}, {u("density_kg_m3"), w_->density_->value()}, {u("tension_mN_m"), w_->tension_->value()}, {u("choices"), list(texts(w_->liquid_))}}) : e;
    });
    add("scale", "[PX_PER_MM | needle MM]", "The scale by hand (0: results in px), or the needle's outer diameter that sets it (0: not used)", "scale 94.2", [this](const QStringList& a) {
        QJsonObject e;
        if (!a.isEmpty()) e = a[0] == u("needle") ? put(u("needle (mm)"), w_->needle_, a.value(1)) : put(u("scale"), w_->scale_, a[0]);
        return e.isEmpty() ? ok({{u("scale_px_per_mm"), w_->scale_->value()}, {u("needle_mm"), w_->needle_->value()}, {u("source"), w_->scaleSource_->text()}}) : e;
    });
    add("baseline", "[auto | X0 Y0 X1 Y1]", "Finds the baseline, or sets it by hand through two points (px); analyses again", "baseline 10 400 900 402", [this](const QStringList& a) {
        if (w_->path_.isEmpty()) return no(u("No file is open."), {u("open FILE")});
        double v[4];
        bool good = a.size() == 4;
        for (int k = 0; good && k < 4; ++k) good = number(a[k], &v[k]) && v[k] >= 0 && v[k] <= (k % 2 ? w_->info_.h : w_->info_.w);
        if (good && std::abs(v[2] - v[0]) >= 10) {
            const QPointF p(v[0], v[1]), q(v[2], v[3]);
            { const QSignalBlocker b(w_->baseByHand_); w_->baseByHand_->setChecked(true); }
            w_->view_->editBaselineAt(p, q);
            const bool swap = p.x() > q.x();
            const QPointF l = swap ? q : p, r = swap ? p : q;
            ld::Baseline b = w_->result_.surface;
            b.found = true, b.p0 = {l.x(), l.y()}, b.angle = std::atan2(r.y() - l.y(), r.x() - l.x());
            w_->baselineEdited(b);
        } else if (a.value(0) == u("auto")) w_->baseByHand_->setChecked(false);
        else if (!a.isEmpty()) return no(u("Two points in the image, x 0 to %1, y 0 to %2 px, at least 10 px apart in x").arg(w_->info_.w).arg(w_->info_.h), {u("baseline auto"), u("baseline X0 Y0 X1 Y1")});
        const ld::Baseline& s = w_->result_.surface;
        return ok({{u("by_hand"), w_->baseByHand_->isChecked()}, {u("found"), s.found}, {u("tilt_deg"), s.angle * 180 / M_PI}});
    });
    add("settings", "[every N | angles T,T,T | evaporation UL_S | contacttime on|off]", "Every n-th frame is measured; times after contact (s) for the angles; evaporation rate (µL/s); time axis from contact", "settings angles 0.1,1,10", [this](const QStringList& a) {
        if (a.value(0) == u("angles")) for (const QString& t : QStringList(a.mid(1)).join(',').split(',', Qt::SkipEmptyParts)) if (double v = 0; !number(t, &v) || v < 0) return no(u("angles: times after contact in s, as 0.1,1,10"));
        return fields({{u("every"), w_->step_}, {u("angles"), w_->soakTimes_}, {u("evaporation"), w_->evaporation_}, {u("contacttime"), w_->sinceContact_}}, a);
    });
    add("analyse", "", "Analyses the open file with the settings now", "analyse", [this](const QStringList&) {
        if (w_->path_.isEmpty() || !w_->info_.error.isEmpty()) return no(u("No file is open."), {u("open FILE")});
        if (const QString r = running(); !r.isEmpty()) return no(u("Running: ") + r, {u("wait"), u("stop")});
        w_->analyse();
        return ok(state());
    });
    add("wait", "[SECONDS]", "Until nothing runs, 60 s at most unless given (280 max.)", "wait 120", [this](const QStringList& a) {
        double s = 60;
        if (!a.isEmpty() && (!number(a[0], &s) || s < 0 || s > 280)) return no(u("Seconds: 280 or max."));
        if (waiting_) return no(u("Another command waits."));
        waiting_ = true;
        QElapsedTimer t;
        t.start();
        const QPointer<Remote> self(this);
        while (self && !running().isEmpty() && t.elapsed() < s * 1000) { QEventLoop l; QTimer::singleShot(50, &l, &QEventLoop::quit); l.exec(); }
        if (!self) return no(u("The window was closed."));
        waiting_ = false;
        return running().isEmpty() ? ok(state()) : no(u("Still running after %1 s: %2").arg(s).arg(running()), {u("wait"), u("stop")});
    });
    add("stop", "", "Stops the recording, the analysis, the copy or the playback", "stop", [this](const QStringList&) {
        const QString r = running();
        if (r == u("recording")) w_->measure_->record();
        else if (r == u("comparison")) w_->compare_->analyseButton_->click();
        else if (!r.isEmpty()) w_->cancel();
        else if (w_->playTimer_->isActive()) w_->setPlaying(false);
        else return no(u("Nothing runs."));
        return ok({{u("stopped"), r.isEmpty() ? u("playback") : r}});
    });
    add("results", "", "All values of the tables (units in the columns' names) and the messages", "results", [this](const QStringList&) {
        if (!w_->haveResult_) return no(u("No result."), {u("open FILE"), u("analyse"), u("wait")});
        return ok({{u("shape"), table(w_->table_)}, {u("soaking"), table(w_->soakTable_)}, {u("scale_px_per_mm"), w_->resultUnits_.pxPerMm},
                   {u("messages"), list({plain(w_->landing_->text()), plain(w_->checks_->text()), plain(w_->soakHint_->text())})}});
    });
    add("drop", "NUMBER on|off|show", "Counts a drop or not; show: selects it", "drop 2 off", [this](const QStringList& a) {
        QStringList n;
        for (int i = 0; i < w_->table_->topLevelItemCount(); ++i) {
            QTreeWidgetItem* it = w_->table_->topLevelItem(i);
            n << QString::number(it->data(0, Qt::UserRole).toInt());
            if (n.last() != a.value(0) || !QStringList{u("on"), u("off"), u("show")}.contains(a.value(1))) continue;
            if (a[1] == u("show")) w_->table_->setCurrentItem(it); else it->setCheckState(0, a[1] == u("on") ? Qt::Checked : Qt::Unchecked);
            return ok();
        }
        return no(u("Which drop, and on, off or show?"), n);
    });
    add("tab", "shape|soaking", "The table shown", "tab soaking", [this](const QStringList& a) {
        const int k = find({u("shape"), u("soaking")}, a.value(0));
        if (k < 0) return no(u("Which table?"), {u("shape"), u("soaking")});
        w_->tabs_->setCurrentIndex(k);
        return ok();
    });
    add("glassreference", "", "Takes this recording's volume loss as the evaporation rate of the liquid", "glassreference", [this](const QStringList&) {
        if (!w_->haveResult_ || w_->isImage_) return no(u("Analyse a recording first."), {u("open FILE")});
        w_->useAsGlassReference();
        return ok({{u("evaporation_uL_s"), w_->evaporation_->value()}});
    });
    add("frame", "NUMBER | at SECONDS", "Shows a frame", "frame at 1.5", [this](const QStringList& a) {
        double v = 0;
        const bool at = a.value(0) == u("at");
        if (w_->path_.isEmpty()) return no(u("No file is open."), {u("open FILE")});
        const double most = at ? w_->frameTime(w_->slider_->maximum()) : w_->slider_->maximum();
        if (!number(a.value(at), &v) || v < 0 || v > most || (!at && v != std::floor(v))) return no(u("%1: 0 to %2").arg(at ? u("Seconds") : u("Frame")).arg(most));
        w_->setPlaying(false), w_->slider_->setValue(at ? w_->frameAt(v) : int(v));
        return ok(state());
    });
    add("play", "[SPEED]", "Plays the recording; speed times real time", "play 0.25", [this](const QStringList& a) {
        if (!w_->playButton_->isEnabled()) return no(u("No recording is open."), {u("open FILE")});
        if (!a.isEmpty()) {
            double v = 0;
            const int k = number(a[0], &v) ? w_->speed_->findData(v) : -1;
            if (k < 0) return no(u("Speed: one of the choices"), texts(w_->speed_));
            w_->speed_->setCurrentIndex(k);
        }
        w_->setPlaying(true);
        return ok(state());
    });
    const auto file = [this](const char* n, const char* end, const char* help, bool video, std::function<void(QString)> write) {
        add(n, (u("FILE.") + u(end) + u(" [--replace]")).toUtf8().constData(), help, (u(n) + u(" result.") + u(end)).toUtf8().constData(), [this, n, end, video, write](const QStringList& a) {
            if (!w_->haveResult_ || (video && w_->isImage_)) return no(video ? u("Analyse a recording first.") : u("No result."), {u("open FILE"), u("wait")});
            QString f;
            if (const auto e = target(a, u(n), u(end), &f); !e.isEmpty()) return e;
            write(f);
            return ok({{u("file"), f}});
        });
    };
    file("export", "csv", "The table of all frames (CSV)", false, [this](const QString& f) { w_->exportTableTo(f); });
    file("plot", "png", "The plot as a picture", true, [this](const QString& f) { w_->exportPlotTo(f); });
    add("save", "FILE.mkv [quality=30-100] [rows=FIRST-LAST] [every=N] [--replace]", "A compact copy: the band around the drops, in grey", "save small.mkv quality=85", [this](QStringList a) {
        if (w_->path_.isEmpty() || w_->isImage_) return no(u("No recording is open."), {u("open FILE")});
        if (const QString r = running(); !r.isEmpty()) return no(u("Running: ") + r, {u("wait"), u("stop")});
        ld::CompactOptions co;
        co.quality = 85, co.y0 = 0, co.y1 = w_->info_.h - 1, co.step = 1;
        if (w_->haveResult_ && w_->result_.surface.found) ld::suggestCrop(w_->result_, &co.y0, &co.y1);
        for (const QString& x : QStringList(a)) {
            const QString k = x.section('=', 0, 0), v = x.section('=', 1);
            if (!x.contains('=') || !QStringList{u("quality"), u("rows"), u("every")}.contains(k)) continue;
            a.removeAll(x);
            if (k == u("quality")) co.quality = v.toInt(); else if (k == u("every")) co.step = v.toInt(); else {   // (a row that can't be read: refused below, never 0)
                bool g0 = false, g1 = false;
                co.y0 = v.section('-', 0, 0).toInt(&g0), co.y1 = v.section('-', 1).toInt(&g1);
                if (!g0 || !g1) co.y0 = co.y1 = -1;
            }
        }
        if (co.quality < 30 || co.quality > 100) return no(u("quality: 30 to 100"));
        if (co.step < 1 || co.step > 1000) return no(u("every: 1 to 1000"));
        if (co.y0 < 0 || co.y1 <= co.y0 || co.y1 >= w_->info_.h) return no(u("rows: FIRST-LAST, 0 to %1").arg(w_->info_.h - 1));
        QString f;
        if (const auto e = target(a, u("save"), u("mkv"), &f); !e.isEmpty()) return e;
        w_->saveCompactTo(f, co);
        return ok({{u("file"), f}, {u("running"), running()}});
    });
    add("picture", "FILE.png [--replace]", "A picture of the window in front: Measure, Compare or the main window", "picture window.png", [this](const QStringList& a) {
        QString f;
        if (const auto e = target(a, u("picture"), u("png"), &f); !e.isEmpty()) return e;
        QWidget* t = QApplication::activeModalWidget();
        if (!t) t = w_->compare_ && w_->compare_->isVisible() ? static_cast<QWidget*>(w_->compare_) : w_->measure_ && w_->measure_->isVisible() ? static_cast<QWidget*>(w_->measure_) : w_;
        return t->grab().save(f) ? ok({{u("file"), f}}) : no(u("Not saved: ") + f);
    });
    add("conditions", "", "Room temperature (°C) and relative humidity (%) from the USB thermometer", "conditions", [this](const QStringList&) {
        const auto& r = w_->room_;
        if (!std::isfinite(r.temperature)) return no(u("No reading: ") + w_->conditions_->text().trimmed());
        QJsonObject o{{u("temperature_C"), r.temperature}, {u("sensor"), r.name.isEmpty() ? r.model : r.name}};
        if (std::isfinite(r.humidity)) o[u("relative_humidity_percent")] = r.humidity;
        return ok(o);
    });
    add("quit", "[--yes]", "Closes the program; --yes: also while something runs", "quit", [this](const QStringList& a) {
        if (const QString r = running(); r == u("recording")) return no(u("A recording runs. Stop it first."), {u("stop")});
        else if (!r.isEmpty() && !a.contains(u("--yes"))) return no(u("Running: %1. Quit?").arg(r), {u("quit --yes")});
        // the answer first, then the window. Dropped when someone signed out or in meanwhile, or when what runs changed
        QTimer::singleShot(100, w_, [this, yes = a.contains(u("--yes")), sessions = w_->sessions_] {
            if (!w_->isVisible()) { QApplication::quit(); return; }   // still behind the splash: nothing runs yet, and the window must not open after
            if (w_->sessions_ != sessions || QApplication::activeModalWidget()) return;   // a sign-in or -out since, or a dialog opened
            if (const QString r = running(); r == u("recording") || (!r.isEmpty() && !yes)) return;
            w_->close();
        });
        return ok();
    });
    addProject();
    addRecords();
    addUsers();
    addMeasure();
}

void Remote::addProject() {
    add("project", "[new FOLDER | open FOLDER | add [--copy] FILE...]", "The project and its recordings; makes or opens one; adds recordings (--copy: into its folder)", "project open study", [this](QStringList a) {
        const QString what = a.isEmpty() ? QString() : a.takeFirst();
        const bool copy = a.removeAll(u("--copy"));
        const QString d = path(a.join(' '));
        if (what == u("new")) {
            if (a.isEmpty() || QFileInfo::exists(d)) return no(u("A folder name that does not exist yet"));
            ld::Project p;
            QString err;
            if (!ld::Project::create(d, QFileInfo(d).fileName(), &p, &err)) return no(err);
        }
        if (what == u("new") || what == u("open")) { if (a.isEmpty()) return no(u("Which folder?")); if (!w_->openProject(d)) return no(u("Not opened: ") + d); }
        else if (!what.isEmpty() && what != u("add")) return no(u("What?"), {u("project new FOLDER"), u("project open FOLDER"), u("project add FILE")});
        if (!w_->library_->hasProject()) return no(u("No project is open."), {u("project new FOLDER"), u("project open FOLDER")});
        if (what == u("add")) {
            QStringList f;
            for (const QString& p : a) if (f << path(p); !QFileInfo(f.last()).isFile()) return no(u("No such file: ") + f.last());
            if (f.isEmpty()) return no(u("Which files?"));
            w_->library_->addRecordings(f, copy);
        }
        const ld::Project& p = w_->library_->project();
        QJsonArray r;
        for (const auto& x : p.recordings) r << QJsonObject{{u("file"), p.absolute(x.file)}, {u("sample"), x.sample}, {u("liquid"), x.liquid}, {u("date"), x.date}};
        return ok({{u("name"), p.name}, {u("folder"), p.dir}, {u("recordings"), r}});
    });
    add("compare", "[FILE... | remove N | sample N NAME | drop N DROP on|off | analyse | export FILE.csv [--replace] | close]", "Compare samples: adds recordings, removes the N-th, sets its sample name, counts its drops or not; analyses; writes the table; without arguments: its tables", "compare a.mkv b.mkv", [this](const QStringList& a) {
        CompareDialog*& c = w_->compare_;
        const QString what = a.value(0);
        if (what == u("analyse") || what == u("export") || what == u("close")) {
            if (!c || !c->isVisible()) return no(u("Compare is not open."), {u("compare FILE...")});
            if (what == u("close")) return c->close(), ok();
            if (c->busy()) return no(u("Running: comparison"), {u("wait"), u("stop")});
            if (what == u("analyse")) { if (c->files_.empty()) return no(u("No recordings."), {u("compare FILE...")}); return c->analyseAll(), ok(state()); }
            QString f;
            if (const auto e = target(a.mid(1), u("compare export"), u("csv"), &f); !e.isEmpty()) return e;
            return c->exportCsvTo(f), ok({{u("file"), f}});
        }
        if (what == u("remove") || what == u("sample") || what == u("drop")) {
            if (!c || !c->isVisible()) return no(u("Compare is not open."), {u("compare FILE...")});
            if (c->busy()) return no(u("Running: comparison"), {u("wait"), u("stop")});
            const int k = a.value(1).toInt() - 1;
            QTreeWidgetItem* it = k >= 0 ? c->tree_->topLevelItem(k) : nullptr;
            if (!it) return no(u("Which recording? Its number, 1 to %1").arg(c->tree_->topLevelItemCount()));
            if (what == u("remove")) c->removeFile(k);
            else if (what == u("sample")) {
                const QString n = QStringList(a.mid(2)).join(' ').trimmed();
                if (n.isEmpty()) return no(u("Which sample name?"));
                it->setText(0, n);
            } else {
                QTreeWidgetItem* d = nullptr;
                QStringList ids;
                for (int j = 0; j < it->childCount(); ++j) if (ids << QString::number(it->child(j)->data(2, Qt::UserRole).toInt()); ids.last() == a.value(2)) d = it->child(j);
                if (!d || (a.value(3) != u("on") && a.value(3) != u("off"))) return no(u("Which drop, and on or off?"), ids);
                d->setCheckState(2, a[3] == u("on") ? Qt::Checked : Qt::Unchecked);
            }
            return ok({{u("recordings"), table(c->tree_)}, {u("samples"), table(c->summary_)}});
        }
        QStringList f;
        for (const QString& p : a) if (f << path(p); !QFileInfo(f.last()).isFile()) return no(u("No such file: ") + f.last());
        w_->openCompare(f);
        return ok({{u("recordings"), table(c->tree_)}, {u("samples"), table(c->summary_)}});
    });
    add("theme", "light|dark|system", "Appearance of the window", "theme light", [](const QStringList& a) {
        const QStringList n{u("light"), u("dark"), u("system")};
        const int k = find(n, a.value(0));
        if (k < 0) return no(u("Which?"), n);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        QGuiApplication::styleHints()->setColorScheme(k == 0 ? Qt::ColorScheme::Light : k == 1 ? Qt::ColorScheme::Dark : Qt::ColorScheme::Unknown);
        return ok({{u("theme"), n[k]}});
#else
        return k == 2 ? ok({{u("theme"), n[k]}}) : no(u("This build follows the desktop."), {u("system")});
#endif
    });
}

void Remote::addMeasure() {
    add("instrument", "[NAME]", "The cameras found and the simulator; chooses one", "instrument Simulator", [this](const QStringList& a) {
        QStringList n;
        for (int i = w_->instrument_->count() > 2; i < w_->instrument_->count(); ++i) n << w_->instrument_->itemText(i);
        if (!a.isEmpty()) {
            const int k = find(n, a.join(' '));
            if (k < 0) return no(u("Which camera?"), n);
            if (running() == u("recording")) return no(u("A recording runs. Stop it first."), {u("stop")});
            w_->instrument_->choose(w_->instrument_->itemData(w_->instrument_->findText(n[k])).toString());
        }
        return ok({{u("instrument"), w_->instrument_->currentText()}, {u("choices"), list(n)}});
    });
    add("measure", "[close]", "Opens the live picture of the camera; closes it", "measure", [this](const QStringList& a) {
        if (a.value(0) == u("close")) {
            if (running() == u("recording")) return no(u("A recording runs. Stop it first."), {u("stop")});
            if (w_->measure_) w_->measure_->close();
        } else if (!a.isEmpty()) return no(u("What?"), {u("measure"), u("measure close")});
        else if (w_->instrument_->filesOnly()) return no(u("No camera. Plug it in, or choose the simulator."), {u("instrument Simulator")});
        else w_->openMeasure();
        return ok(state());
    });
    add("camera", "[SETTING VALUE | driver]", "Settings of Measure: camera mode, exposure (ms), sample, volume (µL), folder ...; driver: opens the camera driver's own dialog, to be used by hand", "camera sample Glass", [this](const QStringList& a) {
        MeasureWindow* m = w_->measure_;
        if (!m || !m->isVisible()) return no(u("Measure is not open."), {u("measure")});
        if (m->isRecording() && !a.isEmpty()) return no(u("A recording runs. Stop it first."), {u("stop")});
        if (a.value(0) == u("driver")) {
            if (m->camSettings_->isHidden() || !m->camSettings_->isEnabled()) return no(m->camSettings_->isHidden() ? u("This camera has no dialog of its own.") : u("The dialog is open."));
            m->openCameraSettings();
            return ok({{u("opened"), u("The camera driver's dialog: only by hand. Close it to go on.")}});
        }
        if (a.value(0) == u("folder")) {
            if (a.size() < 2) return no(u("folder: which folder?"));
            m->chosenDir_ = path(QStringList(a.mid(1)).join(' ')), m->refreshSamples();
        }
        QJsonObject o = fields({{u("scenario"), m->camera_}, {u("mode"), m->mode_}, {u("exposure"), m->exposure_}, {u("finddrops"), m->live_}, {u("sample"), m->sample_}, {u("side"), m->side_}, {u("direction"), m->direction_},
                       {u("liquid"), m->liquid_}, {u("volume"), m->volume_}, {u("control"), m->control_}, {u("note"), m->note_}, {u("longest"), m->maxSeconds_}, {u("name"), m->name_}, {u("needle"), m->needle_}, {u("analyse"), m->analyse_}},
                      a.value(0) == u("folder") ? QStringList() : a);
        if (o[u("ok")].toBool()) o[u("folder")] = m->outputDir(), o[u("live")] = m->isLive(), o[u("readout")] = plain(m->readout_->text());
        return o;
    });
    add("record", "[NAME]", "Records from the camera until stop; the name without .mkv", "record drop1", [this](const QStringList& a) {
        MeasureWindow* m = w_->measure_;
        if (!m || !m->isVisible()) return no(u("Measure is not open."), {u("measure")});
        if (m->isRecording()) return no(u("A recording runs already."), {u("stop")});
        if (!m->isLive() || !m->record_->isEnabled()) return no(u("The camera gives no picture yet."), {u("state")});
        const QString n = a.join(' ');
        if (n.contains('/') || n.contains('\\')) return no(u("A name without a folder"), {u("camera folder FOLDER")});
        if (!n.isEmpty()) put(u("name"), m->name_, n);
        m->record();
        return ok(state());
    });
}

void Remote::addRecords() {
    const auto noProject = [this] { return w_->library_->hasProject() ? QJsonObject() : no(u("No project is open."), {u("project new FOLDER"), u("project open FOLDER")}); };
    add("liquids", "[set NAME FIELD=VALUE... | remove NAME]", "The project's liquids; adds or changes one: density (kg/m³), tension, dispersive, polar (mN/m), viscosity (mPa·s), temperature (°C), source, name", "liquids set water density=997 tension=72", [this, noProject](const QStringList& a) {
        if (const auto e = noProject(); !e.isEmpty()) return e;
        std::vector<ld::LiquidData>& all = w_->library_->project().liquids;
        QStringList names;
        for (const auto& l : all) names << l.name;
        const QString what = a.value(0), name = a.value(1).trimmed();
        const int k = int(names.indexOf(name));
        if (what == u("remove")) {
            if (a.size() != 2 || k < 0) return no(u("Which liquid?"), names);
            all.erase(all.begin() + k);
            w_->library_->save();
        } else if (what == u("set")) {
            QMap<QString, QString> m;
            if (name.isEmpty() || name.contains('=')) return no(u("Which liquid?"), names);
            if (const auto e = assign(a.mid(2), {u("name"), u("density"), u("tension"), u("viscosity"), u("dispersive"), u("polar"), u("temperature"), u("source")}, &m); !e.isEmpty()) return e;
            ld::LiquidData l = k < 0 ? ld::LiquidData() : all[std::size_t(k)];
            l.name = m.value(u("name"), name);
            if (l.name.isEmpty() || (l.name != name && names.contains(l.name))) return no(u("The name must be new and not empty."));
            for (const auto& e : {take(m, "density", 0, &l.density), take(m, "tension", 0, &l.tension), take(m, "viscosity", 0, &l.viscosity), take(m, "dispersive", 0, &l.dispersive),
                                  take(m, "polar", 0, &l.polar), take(m, "temperature", -273.15, &l.temperature)}) if (!e.isEmpty()) return e;
            if (!std::isfinite(l.temperature)) l.temperature = 25;   // as in the table of the window
            l.source = m.value(u("source"), l.source);
            if (k < 0) all.push_back(l); else all[std::size_t(k)] = l;
            w_->library_->save();
        } else if (!a.isEmpty()) return no(u("What?"), {u("liquids"), u("liquids set NAME FIELD=VALUE"), u("liquids remove NAME")});
        QJsonArray r;
        for (const auto& l : all) r << QJsonObject{{u("name"), l.name}, {u("density_kg_m3"), num(l.density)}, {u("tension_mN_m"), num(l.tension)}, {u("viscosity_mPa_s"), num(l.viscosity)}, {u("tension_dispersive_mN_m"), num(l.dispersive)},
                                                 {u("tension_polar_mN_m"), num(l.polar)}, {u("temperature_C"), num(l.temperature)}, {u("source"), l.source}};
        return ok({{u("liquids"), r}});
    });
    add("calibration", "[add scale | add needle MM | add FIELD=VALUE... | set NUMBER FIELD=VALUE... | remove NUMBER]", "The project's image scales, one per frame width (the newest counts); adds the scale in use, or from the needle in the frame shown; fields: width (px), scale (px/mm), needle (mm), date, method", "calibration add needle 0.5", [this, noProject](const QStringList& a) {
        if (const auto e = noProject(); !e.isEmpty()) return e;
        std::vector<ld::Calibration>& all = w_->library_->project().calibrations;
        const QString what = a.value(0), today = QDate::currentDate().toString(Qt::ISODate);
        const int k = a.value(1).toInt() - 1;
        const bool there = k >= 0 && k < int(all.size());
        const bool scale = a.value(1) == u("scale") && a.size() == 2, needle = a.value(1) == u("needle");
        if ((what == u("set") || what == u("remove")) && !there) return no(all.empty() ? u("There is no calibration.") : u("Which one? 1 to %1").arg(all.size()));
        if (what == u("remove")) all.erase(all.begin() + k);
        else if (what == u("add") && (scale || needle)) {
            if (w_->path_.isEmpty() || w_->info_.w <= 0) return no(u("No file is open."), {u("open FILE")});
            if (scale) {
                if (w_->scale_->value() <= 0) return no(u("No scale is set."), {u("scale PX_PER_MM")});
                all.push_back({w_->sensorW_, w_->scale_->value(), ld::kNaN, today, tr("scale as set")});
            } else {
                double mm = 0;
                if (!number(a.value(2), &mm) || mm < 0.05 || mm > 5) return no(u("The needle's outer diameter: 0.05 to 5 mm"), {u("calibration add needle MM")});
                const double px = w_->shownNeedlePx();
                if (!std::isfinite(px) || px <= 0) return no(u("The needle could not be measured. Go to a frame where the needle enters from the top edge and try again."), {u("frame NUMBER")});
                all.push_back({w_->sensorW_, px / mm, mm, today, tr("needle %1 px").arg(px, 0, 'f', 1)});
            }
        } else if (what == u("add") || what == u("set")) {
            QMap<QString, QString> m;
            if (const auto e = assign(a.mid(what == u("add") ? 1 : 2), {u("width"), u("scale"), u("needle"), u("date"), u("method")}, &m); !e.isEmpty()) return e;
            ld::Calibration c = what == u("set") ? all[std::size_t(k)] : ld::Calibration();
            if (what == u("add")) c.date = today;
            double w = c.frameWidth;
            for (const auto& e : {take(m, "width", 1, &w), take(m, "scale", 0, &c.pxPerMm), take(m, "needle", 0, &c.needleMm)}) if (!e.isEmpty()) return e;
            if (!(w >= 1 && w < 100000 && w == std::floor(w)) || !(c.pxPerMm > 0)) return no(u("A whole width in px and a scale above 0 are needed."), {u("calibration add width=1280 scale=94.2")});
            c.frameWidth = int(w), c.date = m.value(u("date"), c.date), c.method = m.value(u("method"), c.method);
            if (!c.date.isEmpty() && !QDate::fromString(c.date, Qt::ISODate).isValid()) return no(u("date: as 2026-01-31"));
            if (what == u("set")) all[std::size_t(k)] = c; else all.push_back(c);
        } else if (!a.isEmpty()) return no(u("What?"), {u("calibration"), u("calibration add scale"), u("calibration add needle MM"), u("calibration set NUMBER FIELD=VALUE"), u("calibration remove NUMBER")});
        if (!a.isEmpty() && w_->library_->save()) w_->applyProjectContext();
        QJsonArray r;
        for (const auto& c : all) r << QJsonObject{{u("number"), r.size() + 1}, {u("width_px"), c.frameWidth}, {u("scale_px_per_mm"), num(c.pxPerMm)}, {u("needle_mm"), num(c.needleMm)}, {u("date"), c.date}, {u("method"), c.method}};
        return ok({{u("calibrations"), r}});
    });
    add("sample", "[NAME [FIELD=VALUE...]]", "The project's samples; changes one: name, material, batch, side, direction, treatment, notes, control=on|off", "sample Glass treatment=washed control=on", [this, noProject](const QStringList& a) {
        if (const auto e = noProject(); !e.isEmpty()) return e;
        ld::Project& p = w_->library_->project();
        QStringList names;
        for (const auto& s : p.samples) names << s.name;
        ld::Sample* s = a.isEmpty() ? nullptr : p.sample(a[0]);
        if (!a.isEmpty() && !s) return no(u("No sample ") + a[0], names);
        if (a.size() > 1) {
            QMap<QString, QString> m;
            if (const auto e = assign(a.mid(1), {u("name"), u("material"), u("batch"), u("side"), u("direction"), u("treatment"), u("notes"), u("control")}, &m); !e.isEmpty()) return e;
            const QString old = s->name, nn = m.value(u("name"), old), c = m.value(u("control"), u("on"));
            if (nn.isEmpty() || (nn != old && p.sample(nn))) return no(u("The name must be new and not empty."));
            if (c != u("on") && c != u("off")) return no(u("control: on or off"));
            for (const auto& [key, v] : {std::pair{"material", &s->material}, {"batch", &s->batch}, {"side", &s->side}, {"direction", &s->direction}, {"treatment", &s->treatment}, {"notes", &s->notes}}) *v = m.value(u(key), *v);
            if (m.contains(u("control"))) s->control = c == u("on");
            s->name = nn;
            for (auto& r : p.recordings) if (r.sample == old) r.sample = nn;
            w_->library_->save();
        }
        QJsonArray r;
        for (const auto& x : p.samples) r << QJsonObject{{u("name"), x.name}, {u("material"), x.material}, {u("batch"), x.batch}, {u("side"), x.side}, {u("direction"), x.direction}, {u("treatment"), x.treatment}, {u("notes"), x.notes}, {u("control"), x.control}};
        return ok({{u("samples"), r}});
    });
    add("recording", "FILE [FIELD=VALUE...]", "A recording of the project; changes its sample (a new name: a new sample), liquid, date, volume (dispensed, µL), notes", "recording drop.mkv sample=Glass liquid=water volume=5", [this, noProject](const QStringList& a) {
        if (const auto e = noProject(); !e.isEmpty()) return e;
        ld::Project& p = w_->library_->project();
        QStringList names;
        ld::Recording* r = a.isEmpty() ? nullptr : w_->library_->recordingFor(path(a[0]));
        int same = 0;
        for (auto& x : p.recordings) names << x.file;
        if (!r && !a.isEmpty()) for (auto& x : p.recordings) if (x.file == a[0] || QFileInfo(x.file).fileName() == a[0]) r = &x, ++same;
        if (same > 1) return no(u("Several recordings have this name. Which file?"), names);
        if (!r) return no(u("Which recording of the project?"), names);
        if (a.size() > 1) {
            QMap<QString, QString> m;
            if (const auto e = assign(a.mid(1), {u("sample"), u("liquid"), u("date"), u("volume"), u("notes")}, &m); !e.isEmpty()) return e;
            double v = r->volumeUl;
            if (const auto e = take(m, "volume", 0, &v); !e.isEmpty()) return e;
            if (v > 100) return no(u("volume: 0 to 100 µL"));
            if (const QString d = m.value(u("date")); !d.isEmpty() && !QDate::fromString(d, Qt::ISODate).isValid()) return no(u("date: as 2026-01-31"));
            r->volumeUl = v > 0 ? v : ld::kNaN;
            for (const auto& [key, x] : {std::pair{"sample", &r->sample}, {"liquid", &r->liquid}, {"date", &r->date}, {"notes", &r->notes}}) *x = m.value(u(key), *x);
            if (!r->sample.isEmpty() && !p.sample(r->sample)) p.samples.push_back({r->sample});
            w_->library_->save();
        }
        return ok({{u("file"), p.absolute(r->file)}, {u("sample"), r->sample}, {u("liquid"), r->liquid}, {u("date"), r->date}, {u("dispensed_volume_uL"), num(r->volumeUl)}, {u("notes"), r->notes}, {u("glass_reference"), r->glassReference}});
    });
}

void Remote::addUsers() {
    const auto busy = [this] { const QString r = running(); return r.isEmpty() ? QJsonObject() : no(u("Running: ") + r, {u("wait"), u("stop")}); };
    add("user", "[NAME | new NAME [group=GROUP] [--different] | out | folder | problem TEXT | here]", "Who is measuring: the names; signs in, also a new user (--different: not one of the similar names); signs out; the user's folder; reports a problem; here: stays signed in", "user Guest", [this, busy](QStringList a) {
        if (!w_->signInOn()) return no(u("Ask who is measuring is off."), {u("ask on")});
        const QString root = MainWindow::dataRoot();
        ld::UserStore s(root);
        QString e;
        if (!s.load(&e)) return no(e);
        QStringList names;
        for (const auto& x : s.active()) names << x.name;
        const QString what = a.value(0);
        const auto in = [&] { return no(u("Nobody is signed in."), {u("user NAME")}); };
        if (what == u("out") && a.size() == 1) {
            if (!w_->signedIn_) return in();
            if (const auto b = busy(); !b.isEmpty()) return b;
            w_->signOut(u("signed out"));
            if (w_->signedIn_) return no(u("Not signed out."));
        } else if (what == u("folder") && a.size() == 1) {
            if (!w_->signedIn_) return in();
            const QString f = root + '/' + w_->user_.slug;
            QDir().mkpath(f);
            return ok({{u("folder"), f}});
        } else if (what == u("here") && a.size() == 1) {
            if (!w_->signedIn_) return in();
            w_->idleClock_.restart(), w_->warn_->hide();
        } else if (what == u("problem")) {
            const QString t = QStringList(a.mid(1)).join(' ').trimmed();
            if (!w_->signedIn_) return in();
            if (t.isEmpty()) return no(u("What went wrong?"), {u("user problem TEXT")});
            static_cast<ld::gui::UsageRecorder*>(w_->recorder_)->problem(t);
            return ok();
        } else if (!a.isEmpty()) {
            if (const auto b = busy(); !b.isEmpty()) return b;
            ld::User who;
            if (what == u("new")) {
                a.removeFirst();
                const bool different = a.removeAll(u("--different"));
                QString group;
                for (const QString& x : QStringList(a)) if (x.startsWith(u("group="))) group = x.mid(6).trimmed(), a.removeAll(x);
                const QString n = a.join(' ').simplified();
                if (n.isEmpty()) return no(u("First and last name?"), {u("user new NAME group=GROUP")});
                if (const ld::User* same = s.findByName(n); same && same->retired) {   // back after a while, as in the window
                    const QString slug = same->slug;
                    if (!s.setRetired(slug, false, &e)) return no(e);
                    who = *s.find(slug);
                } else if (same) return no(u("This name is already in the list as %1.").arg(same->name), {u("user ") + same->name});
                else {
                    QStringList like;
                    for (const auto& x : s.similar(n)) like << u(x.retired ? "user new " : "user ") + x.name;
                    if (!like.isEmpty() && !different) return no(u("Similar names are already in the list. Is one of them you?"), like << u("user new %1 --different").arg(n));
                    if (!s.add(n, group, &who, &e)) return no(e);
                }
            } else {
                const ld::User* x = s.findByName(a.join(' ').simplified());   // the whole name: nobody is signed in as another
                if (!x || x->retired) return no(u("No user ") + a.join(' '), names);
                who = *x;
            }
            if (!w_->signedIn_ || w_->user_.slug != who.slug) w_->signIn(who);
            if (!w_->signedIn_ || w_->user_.slug != who.slug) return no(u("Not signed in."));
        }
        names.clear();
        for (const auto& x : s.active()) names << x.name;
        return ok({{u("signed_in"), w_->signedIn_ ? w_->user_.name : QString()}, {u("group"), w_->user_.group}, {u("users"), list(names)},
                   {u("page"), w_->loginShown() ? plain(static_cast<ld::gui::LoginPage*>(w_->login_)->shownNotes()) : QString()}});
    });
    add("ask", "[on|off]", "Ask who is measuring: sign-in at the start, a folder per user and the usage log; off signs out", "ask on", [this, busy](const QStringList& a) {
        if (!a.isEmpty()) {
            if (a[0] != u("on") && a[0] != u("off")) return no(u("on or off?"), {u("ask on"), u("ask off")});
            if (const auto b = busy(); !b.isEmpty()) return b;
            w_->signInAction_->setChecked(a[0] == u("on"));
        }
        return ok({{u("ask"), w_->signInOn()}, {u("signed_in"), w_->signedIn_ ? w_->user_.name : QString()}});
    });
    add("idle", "[never|15|30|60|120]", "Sign out when idle: after so many minutes without input or command", "idle 30", [this](const QStringList& a) {
        if (!w_->signInOn()) return no(u("Ask who is measuring is off."), {u("ask on")});
        const QStringList n{u("never"), u("15"), u("30"), u("60"), u("120")};
        if (!a.isEmpty()) {
            if (!n.contains(a[0])) return no(u("After how many minutes?"), n);
            QSettings().setValue(u("users/auto_signout_min"), a[0].toInt());   // never: 0
        }
        return ok({{u("sign_out_after_min"), w_->autoSignOutMin() ? QJsonValue(w_->autoSignOutMin()) : QJsonValue(u("never"))}});
    });
    add("usage", "[USER_OR_GROUP | session LOG [all|warnings|errors] | export FILE.csv [--replace]]", "The usage log, newest first, with the total time; the entries of one session; all of it as CSV", "usage Guest", [this](const QStringList& a) {
        if (!w_->signInOn()) return no(u("Ask who is measuring is off."), {u("ask on")});
        const QString root = MainWindow::dataRoot();
        bool readable = true;
        QVector<ld::UsageRow> rows = ld::usage::read(root, &readable);
        if (!readable) return no(ld::usage::unreadableText(root));
        if (a.value(0) == u("export")) {
            QString f;
            if (const auto e = target(a.mid(1), u("usage export"), u("csv"), &f); !e.isEmpty()) return e;
            QFile out(f);
            const QByteArray b = ld::usage::toCsv(rows);
            return out.open(QIODevice::WriteOnly | QIODevice::Truncate) && out.write(b) == b.size() && out.flush() ? ok({{u("file"), f}}) : no(u("Not saved: ") + f);
        }
        std::reverse(rows.begin(), rows.end());
        if (a.value(0) == u("session")) {
            const int least = int(QStringList{u("all"), u("warnings"), u("errors")}.indexOf(a.value(2, u("all"))));
            QStringList logs;
            for (const auto& r : rows) {
                logs << r.log;
                if (r.log != a.value(1) || least < 0) continue;
                QStringList t;
                for (const QJsonObject& x : ld::usage::readSession(root, r)) if (ld::usage::level(x) >= least) t << ld::usage::describe(x);
                return ok({{u("entries"), list(t)}});
            }
            return least < 0 ? no(u("Which entries?"), {u("all"), u("warnings"), u("errors")}) : no(u("Which session?"), logs.mid(0, 20));
        }
        const QString f = a.join(' ').trimmed(), now = static_cast<ld::gui::UsageRecorder*>(w_->recorder_)->active() ? static_cast<ld::gui::UsageRecorder*>(w_->recorder_)->row().log : QString();
        int minutes = 0;
        QJsonArray o;
        for (const auto& r : rows) {
            if (!f.isEmpty() && !r.user.contains(f, Qt::CaseInsensitive) && !r.group.contains(f, Qt::CaseInsensitive)) continue;
            minutes += r.minutes();
            o << QJsonObject{{u("user"), r.user}, {u("group"), r.group}, {u("start"), r.start.toString(Qt::ISODate)}, {u("end"), r.end.toString(Qt::ISODate)}, {u("minutes"), r.minutes()}, {u("instrument"), r.instrument}, {u("recordings"), r.spectra},
                             {u("problems"), list(r.problems)}, {u("errors"), r.errors}, {u("warnings"), r.warnings}, {u("ended"), !now.isEmpty() && r.log == now ? u("signed in") : r.ended}, {u("log"), r.log}};
        }
        return ok({{u("sessions"), o}, {u("total_minutes"), minutes}});
    });
}

QJsonObject Remote::handle(const QJsonObject& q) {
    const QString n = q[u("cmd")].toString().toLower();
    QStringList a, names;
    for (const auto& v : q[u("args")].toArray()) a << v.toVariant().toString();
    const bool always = QStringList{u("state"), u("help"), u("picture"), u("stop")}.contains(n);
    if (QApplication::activeModalWidget() && !always) return no(u("A dialog is open. Close it first."));
    if (depth_ > int(waiting_) && !always) return no(u("Another command is carried out. Try again."));
    if (w_->loginShown() && !always && n != u("quit") && n != u("user")) return no(u("Nobody is signed in."), {u("user"), u("user NAME")});
    if (!always) w_->idleClock_.restart();   // a command is activity, as a key or the mouse
    for (const Command& c : commands_) {
        names << c.name;
        if (c.name != n) continue;
        const QString before = cwd_;
        cwd_ = q[u("cwd")].toString();
        QString said, *outer = ld::gui::said();
        ld::gui::said() = n == u("wait") ? outer : &said;   // while it waits, messages belong to the window
        const QPointer<Remote> self(this);
        ++depth_;
        QJsonObject o = c.run(a);
        ld::gui::said() = outer;
        if (self) --depth_, cwd_ = before;
        if (!said.isEmpty()) o[u("ok")] = false, o[u("error")] = plain(said);
        return o;
    }
    return no(n.isEmpty() ? u("Which command?") : u("No command ") + n, names);
}
static constexpr qint64 kLongest = 1 << 20;   // bytes of one command
Remote::~Remote() {
    if (server_) server_->close();   // the socket goes before the lock is let go
}
bool Remote::listen(QString *why) {
    if (server_ && server_->isListening()) return true;
    const QString another = u("Commands (LibreDropCLI --remote) go to the window opened first");
    const auto refuse = [&](const QString &e) {
        *why = e;
        lock_.reset();
        return false;
    };
    QString err;
    const QString name = dropSocketName(&err, true);
    if (name.isEmpty()) return refuse(u("No commands from outside: ") + err);
    // one window per user: the lock first, before anything at the socket is touched. It is held as long as the window
    // lives, so a busy window is not taken for a crashed one
    if (!lock_) {
        auto lock = std::make_unique<QLockFile>(remoteLockPath(name));
        lock->setStaleLockTime(0);   // stale only when its program is gone
        if (!lock->tryLock(0))
            return refuse(lock->error() == QLockFile::LockFailedError ? another : u("No commands from outside: cannot lock ") + remoteLockPath(name));
        lock_ = std::move(lock);
    }
#ifdef Q_OS_UNIX
    // something at the socket's place while we hold the lock: removed only when it is our own socket and nobody answers
    // (left by a crash); a live one (an older version without the lock) or anything else stays, and we refuse
    {
        const QByteArray at = QFile::encodeName(name);
        struct stat st;
        if (::lstat(at.constData(), &st) == 0) {
            if (!S_ISSOCK(st.st_mode) || st.st_uid != ::getuid()) return refuse(u("No commands from outside: %1 is in the way").arg(name));
            QLocalSocket other;
            other.connectToServer(name);
            if (other.waitForConnected(1000)) return refuse(another);
            if (other.error() != QLocalSocket::ConnectionRefusedError) return refuse(u("No commands from outside: %1: %2").arg(name, other.errorString()));
            QLocalServer::removeServer(name);
        }
    }
#else
    // whoever answers at the name already (an older version without the lock, another TEMP folder) keeps it: Windows
    // lets a second listener share a pipe name, so this is the check there
    {
        QLocalSocket other;
        other.connectToServer(name);
        if (other.waitForConnected(300)) return refuse(another);
        // busy or refused: something is there all the same
        if (other.error() != QLocalSocket::ServerNotFoundError) return refuse(u("No commands from outside: %1: %2").arg(name, other.errorString()));
    }
#endif
    if (!server_) {
        server_ = new QLocalServer(this);
        connect(server_, &QLocalServer::newConnection, this, [this] {
            while (QLocalSocket *s = server_->nextPendingConnection()) {
                s->setReadBufferSize(kLongest);
                connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
                connect(s, &QLocalSocket::readyRead, this, [this, s] { read(s); });
                read(s);
            }
        });
    }
#ifdef Q_OS_WIN
    server_->setSocketOptions(QLocalServer::UserAccessOption);   // the pipe: this user only
#else
    // the socket's folder is this user's alone (remotename.h); no options: Qt would put a new socket over an old one
    server_->setSocketOptions(QLocalServer::NoOptions);
#endif
    if (!server_->listen(name)) return refuse(u("No commands from outside: ") + server_->errorString());
    return true;
}
static void send(QLocalSocket *s, const QJsonObject &o) { s->write(QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n'), s->flush(); }
void Remote::read(QLocalSocket *s) {
    const QPointer<QLocalSocket> there = s;
    // too long: said once, the rest is read and dropped. Hanging up while the sender still writes loses the answer on macOS
    if (s->property("dropped").toBool()) { s->readAll(); return; }
    if (s->bytesAvailable() >= kLongest && !s->canReadLine()) { s->setProperty("dropped", true), s->readAll(), send(s, no(u("The command is too long."))); return; }
    while (there && s->canReadLine()) {
        QJsonParseError e;
        const auto d = QJsonDocument::fromJson(s->readLine(), &e);
        const QJsonObject o = d.isObject() ? handle(d.object()) : no(u("No JSON object: ") + e.errorString());
        if (there) send(s, o);
    }
}

void Remote::bind() {
    MainWindow& w = *w_;
    const std::pair<QObject*, const char*> own[] = {{w.instrument_, "instrument"}, {w.slider_, "frame"}, {w.playButton_, "play|stop"}, {w.speed_, "play"}, {w.scale_, "scale"}, {w.needle_, "scale"}, {w.liquid_, "liquid"},
        {w.density_, "liquid"}, {w.tension_, "liquid"}, {w.baseByHand_, "baseline"}, {w.step_, "settings"}, {w.soakTimes_, "settings"}, {w.evaporation_, "settings"}, {w.sinceContact_, "settings"}, {w.measureButton_, "measure"},
        {w.analyseButton_, "analyse|stop"}, {w.table_, "results|drop"}, {w.soakTable_, "results"}, {w.tabs_->tabBar(), "tab"}, {w.glassRef_, "glassreference"}, {w.plot_, "plot|frame"}, {w.view_, "baseline|drop"}};
    for (const auto& [o, c] : own) name(o, c);
    for (QWidget* x : w.library_->findChildren<QWidget*>()) {
        const auto* b = qobject_cast<QPushButton*>(x);
        name(x, !b || b->text().startsWith(u("Add")) ? "project" : b->text().startsWith(u("Compare")) ? "compare" : b->text().startsWith(u("Edit")) ? "sample|recording" : "");
    }
    if (MeasureWindow* m = w.measure_) {
        for (QWidget* x : std::initializer_list<QWidget*>{m->camera_, m->mode_, m->exposure_, m->live_, m->sample_, m->side_, m->direction_, m->liquid_, m->volume_, m->control_, m->note_, m->maxSeconds_, m->name_, m->needle_, m->analyse_, m->folderButton_, m->camSettings_, m->view_}) name(x, "camera");
        for (QPushButton* b : m->findChildren<QPushButton*>()) if (b->text() == u("Open")) name(b, "camera");   // the folder: its path
        name(m->record_, "record|stop");
    }
    if (w.compare_) {
        for (QPushButton* b : w.compare_->findChildren<QPushButton*>()) for (const char* t : {"Add rec", "Remove", "Analyse", "Stop", "Export", "Close"}) if (b->text().remove('&').startsWith(u(t))) name(b, "compare");
        name(w.compare_->tree_, "compare"), name(w.compare_->summary_, "compare");
    }
    for (QWidget* x : w.login_->findChildren<QWidget*>()) if (const auto* b = qobject_cast<QPushButton*>(x); b ? b->objectName() == u("start") || b->text().startsWith(u("New user")) : x->objectName().startsWith(u("user"))) name(x, "user");
    name(w.userChip_, "user");
    for (QPushButton* b : w.warn_->findChildren<QPushButton*>()) name(b, "user");
    const std::pair<const char*, const char*> entries[] = {{"Measure with", "measure"}, {"Open video", "open"}, {"Export table", "export"}, {"Export plot", "plot"}, {"Save compact", "save"}, {"Compare samples", "compare"},
        {"New project", "project"}, {"Open project", "project"}, {"Add recordings", "project"}, {"Quit", "quit"}, {"Manual", "help"}, {"Methods and", "help"}, {"Open example", "open"}, {"Measuring separators", "help"}, {"About", "help"}, {"Liquids", "liquids"}, {"Calibration", "calibration"}, {"Usage log", "usage"}, {"Ask who", "ask"}, {"Never", "idle"}, {"After ", "idle"},
        {"My folder", "user"}, {"Report a problem", "user"}, {"Sign out", "user"}};
    for (const QMenu* m : w.menuBar()->findChildren<QMenu*>() + QList<QMenu*>{w.userMenu_}) for (QAction* a : m->actions()) for (const auto& [t, c] : entries) if (a->text().remove('&').startsWith(u(t))) name(a, c);
}

QStringList Remote::uncovered() {
    bind();
    QStringList out, names;
    for (const Command& c : commands_) names << c.name;
    const auto look = [&](const QObject* o, const QString& what) {
        const QStringList mine = o->property("commands").toString().split('|', Qt::SkipEmptyParts);
        if (mine.isEmpty()) out << what + u(" has no command");
        for (const QString& m : mine) if (!names.contains(m)) out << what + u(": no command ") + m;
    };
    for (const QMenu* m : w_->menuBar()->findChildren<QMenu*>() + QList<QMenu*>{w_->userMenu_}) for (const QAction* a : m->actions()) if (!a->menu() && !a->isSeparator()) look(a, u("Menu ") + a->text().remove('&'));
    QList<QWidget*> all = w_->findChildren<QWidget*>();
    if (w_->measure_) all += w_->measure_->findChildren<QWidget*>();
    if (w_->compare_) all += w_->compare_->findChildren<QWidget*>();
    QSet<QWidget*> seen;
    for (QWidget* x : all) {
        if (seen.contains(x)) continue;
        seen << x;
        const auto* b = qobject_cast<QAbstractButton*>(x);
        if (!b && !qobject_cast<QComboBox*>(x) && !qobject_cast<QLineEdit*>(x) && !qobject_cast<QAbstractSpinBox*>(x) && !qobject_cast<QTabBar*>(x) && !qobject_cast<QAbstractItemView*>(x) && !qobject_cast<QSlider*>(x) && !qobject_cast<PlotWidget*>(x) && !qobject_cast<FrameView*>(x)) continue;
        bool inner = x->objectName().startsWith(u("qt_")) || qobject_cast<QHeaderView*>(x);   // the parts Qt makes itself
        for (const QObject* p = x->parent(); p; p = p->parent()) inner = inner || qobject_cast<const QComboBox*>(p) || qobject_cast<const QAbstractSpinBox*>(p) || (b && (qobject_cast<const QTabBar*>(p) || qobject_cast<const QToolBar*>(p) || qobject_cast<const QMenuBar*>(p)));
        if (!inner) look(x, u(x->metaObject()->className()) + ' ' + (b ? b->text() : x->objectName()) + ' ' + x->toolTip().left(40));
    }
    return out;
}

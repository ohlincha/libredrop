#include "usage.h"


#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStringDecoder>
#include <algorithm>
#include <cmath>
#include <functional>

namespace ld {

namespace usage {

QString logsDir(const QString& root) { return root + "/logs"; }
QString sessionsDir(const QString& root) { return root + "/logs/sessions"; }
QString csvFile(const QString& root) { return root + "/logs/usage.csv"; }

static const QStringList kColumns = {"start", "end", "user", "folder", "group", "camera", "recordings", "problems",
                                     "errors", "ended", "log", "duration_min", "warnings", "level"};

static QString field(QString s) {
    s.replace('\n', ' ').replace('\r', ' ');
    if (s.contains(',') || s.contains('"')) s = '"' + s.replace('"', "\"\"") + '"';
    return s;
}

// The separator of the header line: ',' as written; ';' or a tab when a spreadsheet saved the file again
static QChar separatorOf(const QString& text) {
    int n[3] = {0, 0, 0};
    bool quoted = false;
    for (const QChar c : text) {
        if (c == '\n') break;
        if (c == '"') quoted = !quoted;
        else if (!quoted) n[0] += c == ',', n[1] += c == ';', n[2] += c == '\t';
    }
    return n[1] > n[0] && n[1] >= n[2] ? QChar(';') : n[2] > n[0] ? QChar('\t') : QChar(',');
}

// A time as written (ISO) or as a spreadsheet writes it back ("2027-01-02 09:00"); invalid otherwise
static QDateTime timeOf(const QString& s) {
    QDateTime t = QDateTime::fromString(s.trimmed(), Qt::ISODate);
    if (!t.isValid()) t = QDateTime::fromString(QString(s.trimmed()).replace(' ', 'T'), Qt::ISODate);
    return t;
}

static QVector<QStringList> parseCsv(const QString& text, QChar sep = ',') {
    QVector<QStringList> rows;
    QStringList row;
    QString cur;
    bool quoted = false;
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (quoted) {
            if (c == '"' && i + 1 < text.size() && text[i + 1] == '"') cur += '"', ++i;
            else if (c == '"') quoted = false;
            else cur += c;
        } else if (c == '"') quoted = true;
        else if (c == sep) row << cur, cur.clear();
        else if (c == '\n') {
            row << cur;
            cur.clear();
            rows << row;
            row.clear();
        } else if (c != '\r') cur += c;
    }
    if (!cur.isEmpty() || !row.isEmpty()) rows << (row << cur);
    return rows;
}

QByteArray toCsv(const QVector<UsageRow>& rows) {
    QString out = kColumns.join(',') + "\n";
    for (const UsageRow& r : rows) {
        const QStringList f = {r.start.toString(Qt::ISODate), r.end.toString(Qt::ISODate), r.user, r.slug, r.group,
                               r.instrument, QString::number(r.spectra), r.problems.join(" | "), QString::number(r.errors),
                               r.ended, r.log, QString::number(r.minutes()), QString::number(r.warnings),
                               QString::number(r.level())};
        QStringList q;
        for (const QString& s : f) q << field(s);
        out += q.join(',') + "\n";
    }
    return out.toUtf8();
}

QVector<UsageRow> read(const QString& root, bool* readableOut) {
    QVector<UsageRow> v;
    bool dummy = true;
    bool* readable = readableOut ? readableOut : &dummy;
    *readable = true;
    QFile f(csvFile(root));
    if (!f.exists()) return v;
    if (!f.open(QIODevice::ReadOnly)) { *readable = false; return v; }   // there, but not readable: never overwritten
    const QByteArray raw = f.readAll();
    if (raw.size() != f.size() || f.error() != QFileDevice::NoError) { *readable = false; return v; }   // read in part
    QStringDecoder utf8(QStringDecoder::Utf8);
    QString text = utf8(raw);
    if (utf8.hasError()) text = QString::fromLatin1(raw);   // saved again as Windows-1252 by a spreadsheet
    const QVector<QStringList> rows = parseCsv(text, separatorOf(text));
    if (rows.isEmpty()) return v;
    QStringList head = rows[0];
    for (QString& h : head) h = h.trimmed();
    if (!head.contains("start") || !head.contains("log")) {   // not the usage log's columns: kept as it is
        *readable = rows.size() == 1 && head.join(QString()).isEmpty();
        return v;
    }
    for (int i = 1; i < rows.size(); ++i) {
        auto get = [&](const char* k) {
            const int c = head.indexOf(k);
            return c >= 0 && c < rows[i].size() ? rows[i][c] : QString();
        };
        UsageRow r;
        r.start = timeOf(get("start"));
        r.end = timeOf(get("end"));
        r.user = get("user");
        r.slug = get("folder");
        r.group = get("group");
        r.instrument = get("camera");
        r.spectra = get("recordings").toInt();
        if (!get("problems").isEmpty()) r.problems = get("problems").split(" | ");
        r.errors = get("errors").toInt();
        r.ended = get("ended");
        r.log = get("log");
        r.warnings = get("warnings").toInt();
        r.worst = get("level").toInt();
        if (r.start.isValid()) v << r;
        else if (!rows[i].join(QString()).trimmed().isEmpty()) *readable = false;   // a date rewritten ("02/01/2027 09:00"): keep the file
    }
    return v;
}

QString unreadableText(const QString& root) {
    return QDir::toNativeSeparators(csvFile(root)) +
           " could not be read (changed by another program?). It is kept as it is and this session is not added to it: "
           "save it again as CSV with its columns (start, ..., log), or move it away to start a new log.";
}

bool upsert(const QString& root, const UsageRow& row, QString* error) {
    bool readable = true;
    QVector<UsageRow> rows = read(root, &readable);
    if (!readable) {   // never replace a log that can't be read with the one new row
        if (error) *error = unreadableText(root);
        return false;
    }
    bool found = false;
    for (UsageRow& r : rows)
        if (!row.log.isEmpty() && r.log == row.log) {
            r = row;
            found = true;
        }
    if (!found) rows << row;
    QDir().mkpath(logsDir(root));
    QSaveFile f(csvFile(root));
    if (!f.open(QIODevice::WriteOnly) || f.write(toCsv(rows)) < 0 || !f.commit()) {
        if (error) *error = "can't write " + csvFile(root);
        return false;
    }
    return true;
}

static QString firstUpper(const QString& s) { return s.left(1).toUpper() + s.mid(1); }

QString describe(const QJsonObject& e) {
    const QString k = e["kind"].toString();
    if (k == "sign_in")
        return "Signed in: " + e["user"].toString() + (e["group"].toString().isEmpty() ? QString() : " (" + e["group"].toString() + ")");
    if (k == "sign_out") return firstUpper(e["how"].toString());
    if (k == "connect") return "Camera: " + e["instrument"].toString();
    if (k == "measurement") {
        QString s = "Recording " + e["name"].toString() + " saved: " + e["file"].toString();
        if (!e["settings"].toString().isEmpty()) s += " · " + e["settings"].toString();
        if (!e["note"].toString().isEmpty()) s += " · " + e["note"].toString();
        return s;
    }
    if (k == "error") return "Error: " + e["error"].toString();
    if (k == "warning") return "Warning: " + e["text"].toString();
    if (k == "stopped") return "Stopped";
    if (k == "problem") return "Problem reported: " + e["note"].toString();
    return k + " " + QString::fromUtf8(QJsonDocument(e).toJson(QJsonDocument::Compact));
}

int level(const QJsonObject& e) {
    const QString k = e["kind"].toString();
    if (k == "error") return 2;
    if (k == "problem" || k == "warning" || k == "stopped") return 1;
    if (k == "measurement") return e["warning"].toBool() ? 1 : 0;
    return 0;
}

int worstLevel(const QVector<QJsonObject>& events) {
    int w = 0;
    for (const QJsonObject& e : events) w = std::max(w, level(e));
    return w;
}

static void readJsonl(const QString& path, const std::function<void(const QJsonObject&)>& f) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return;
    while (!file.atEnd()) {
        const QJsonObject o = QJsonDocument::fromJson(file.readLine()).object();
        if (!o.isEmpty()) f(o);
    }
}

QVector<QJsonObject> readSession(const QString& root, const UsageRow& row) {
    QVector<QJsonObject> v;
    if (!row.log.isEmpty()) readJsonl(sessionsDir(root) + "/" + row.log, [&](const QJsonObject& o) { v << o; });
    std::stable_sort(v.begin(), v.end(), [](const QJsonObject& a, const QJsonObject& b) { return a["t"].toDouble() < b["t"].toDouble(); });
    return v;
}

}  // namespace usage

}  // namespace ld

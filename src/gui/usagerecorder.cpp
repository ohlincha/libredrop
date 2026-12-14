#include "gui/usagerecorder.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>

namespace ld::gui {

UsageRecorder::~UsageRecorder() {
    if (active()) signOut(QStringLiteral("program closed"));
}

bool UsageRecorder::signIn(const QString& dataRoot, const QString& name, const QString& slug, const QString& group,
                           QString* error) {
    if (active()) signOut(QStringLiteral("signed out"));
    m_root = dataRoot;
    if (!QDir().mkpath(usage::sessionsDir(m_root))) {
        if (error) *error = QStringLiteral("Cannot create ") + QDir::toNativeSeparators(usage::sessionsDir(m_root));
        return false;
    }
    m_row = UsageRow();
    m_row.start = m_row.end = QDateTime::currentDateTime();
    m_row.user = name;
    m_row.slug = slug;
    m_row.group = group;
    const QString base = m_row.start.toString(QStringLiteral("yyyy-MM-dd_HHmmss")) + QLatin1Char('-') + slug;
    m_row.log = base + QStringLiteral(".jsonl");
    for (int n = 2; QFile::exists(usage::sessionsDir(m_root) + QLatin1Char('/') + m_row.log); ++n)   // signed in again
        m_row.log = base + QStringLiteral("-%1.jsonl").arg(n);                                         // within a second
    write({{"kind", "sign_in"}, {"user", name}, {"folder", slug}, {"group", group}});
    QString e;
    if (!usage::upsert(m_root, m_row, &e)) {
        if (error) *error = e;
        m_row = UsageRow();
        return false;
    }
    return true;
}

void UsageRecorder::signOut(const QString& how) {
    if (!active()) return;
    m_row.ended = how;
    if (how == QLatin1String("signed out")) m_row.end = QDateTime::currentDateTime();
    write({{"kind", "sign_out"}, {"how", how}});
    m_row.worst = usage::worstLevel(usage::readSession(m_root, m_row));
    usage::upsert(m_root, m_row);
    m_row = UsageRow();
}

void UsageRecorder::problem(const QString& note) {
    if (!active() || note.trimmed().isEmpty()) return;
    m_row.problems << note.simplified();
    onEvent({{"kind", "problem"}, {"note", note.simplified()}});
}

void UsageRecorder::camera(const QString& name) {
    if (!active() || name.isEmpty()) return;
    QStringList v = m_row.instrument.isEmpty() ? QStringList() : m_row.instrument.split(QStringLiteral(", "));
    if (v.contains(name)) return;
    v << name;
    m_row.instrument = v.join(QStringLiteral(", "));
    onEvent({{"kind", "connect"}, {"instrument", name}});
}

void UsageRecorder::recorded(const QString& path, const QString& sample, int frames, double seconds, int dropped,
                             const QString& error) {
    if (!active()) return;
    if (!error.isEmpty()) {                // nothing saved, or a file that may be incomplete: an error, not a recording
        QString text = QStringLiteral("Recording failed: ") + error;
        if (frames > 0)
            text += QStringLiteral(" (%1, %2 frames; may be incomplete)").arg(QDir::toNativeSeparators(path)).arg(frames);
        onEvent({{"kind", "error"}, {"error", text}});
        return;
    }
    QJsonObject e{{"kind", "measurement"}, {"name", sample}, {"file", QDir::toNativeSeparators(path)}};
    e["settings"] = QStringLiteral("%1 s, %2 frames").arg(seconds, 0, 'f', 1).arg(frames);
    if (dropped > 0) {
        e["note"] = QStringLiteral("%1 frames dropped").arg(dropped);
        e["warning"] = true;
    }
    onEvent(e);
}

void UsageRecorder::write(QJsonObject e) {
    e["t"] = QDateTime::currentMSecsSinceEpoch() / 1000.0;
    e["time"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    QFile f(usage::sessionsDir(m_root) + QLatin1Char('/') + m_row.log);
    if (f.open(QIODevice::Append)) f.write(QJsonDocument(e).toJson(QJsonDocument::Compact) + "\n");
}

void UsageRecorder::onEvent(const QJsonObject& e) {
    if (!active()) return;
    write(e);
    const QString k = e["kind"].toString();
    if (k == QLatin1String("measurement")) ++m_row.spectra;
    else if (k == QLatin1String("error")) ++m_row.errors;
    if (usage::level(e) == 1 && k != QLatin1String("problem")) ++m_row.warnings;
    m_row.end = QDateTime::currentDateTime();
    usage::upsert(m_root, m_row);
}

}  // namespace ld::gui

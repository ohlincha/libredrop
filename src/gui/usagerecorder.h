#pragma once
// Writes the usage row and the session log (core/usage.h) while a user is signed in: the cameras used, every
// recording saved (file, length, dropped frames), recording errors and problem notes.
#include "core/usage.h"
#include <QObject>

namespace ld::gui {

class UsageRecorder : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    ~UsageRecorder() override;
    bool signIn(const QString& dataRoot, const QString& name, const QString& slug, const QString& group,
                QString* error = nullptr);
    void signOut(const QString& how);   // "signed out", "auto sign-out", "program closed"
    void problem(const QString& note);
    void camera(const QString& name);   // the camera used (once per name in the row)
    void recorded(const QString& path, const QString& sample, int frames, double seconds, int dropped,
                  const QString& error);
    void activity() { if (active()) m_row.end = QDateTime::currentDateTime(); }   // input in the window
    bool active() const { return !m_row.log.isEmpty(); }
    UsageRow row() const { return m_row; }
    QString root() const { return m_root; }

private:
    void onEvent(const QJsonObject& e);
    void write(QJsonObject e);
    UsageRow m_row;
    QString m_root;
};

}  // namespace ld::gui

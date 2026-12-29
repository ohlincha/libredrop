#pragma once
// The client of --remote, for LibreDropCLI --remote: one command to the open window, its answer as JSON.
// 0 done, 1 refused, 2 no window. Needs a QCoreApplication.
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <cstdio>

#include "gui/remotename.h"

// the full server name (remotename.h), the same for the window and its clients; empty (and why) if there is no private place
inline QString dropSocketName(QString *error = nullptr, bool create = false) {
    return remoteSocketName(QStringLiteral("LibreDrop"), error, create);
}
inline int dropRemote(const QStringList &args) {
    QString why;
    const QString name = dropSocketName(&why);
    if (name.isEmpty()) { std::fprintf(stderr, "No LibreDrop window is open (%s).\n", qPrintable(why)); return 2; }
    QLocalSocket s;
    s.connectToServer(name);
    if (!s.waitForConnected(3000)) { std::fprintf(stderr, "No LibreDrop window is open.\n"); return 2; }
    const QJsonObject q{{QStringLiteral("cmd"), args.value(0, QStringLiteral("help"))}, {QStringLiteral("args"), QJsonArray::fromStringList(args.mid(1))},
                        {QStringLiteral("cwd"), QDir::currentPath()}};
    s.write(QJsonDocument(q).toJson(QJsonDocument::Compact) + '\n');
    QElapsedTimer t;
    t.start();
    while (!s.canReadLine() && t.elapsed() < 300000 && s.state() == QLocalSocket::ConnectedState) s.waitForReadyRead(1000);
    const QJsonObject a = QJsonDocument::fromJson(s.readLine()).object();
    if (a.isEmpty()) { std::fprintf(stderr, "The window gave no answer.\n"); return 2; }
    std::fputs(QJsonDocument(a).toJson().constData(), stdout);
    return a[QStringLiteral("ok")].toBool() ? 0 : 1;
}

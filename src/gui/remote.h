#pragma once
// Driving the window from outside: LibreDropCLI --remote COMMAND [arguments], for people, scripts and AI agents. Local socket (same
// user, same computer; remotename.h): on Unix in a private folder of the user, on Windows the pipe libredrop-<user>;
// $LIBREDROP_REMOTE names it otherwise. One JSON object per line:
//   {"cmd":"frame","args":["12"],"cwd":"/data"}  ->  {"ok":true,...}   or {"ok":false,"error":"...","choices":["..."]}
// commands() is the one list of actions. bind() names the commands of every control (property "commands"); uncovered() lists the
// controls without one, and the window test fails when there are any.
#include <QJsonObject>
#include <QLockFile>
#include <QObject>
#include <QStringList>
#include <QVector>
#include <functional>
#include <memory>

class MainWindow;
class QLocalServer;
class QLocalSocket;

class Remote : public QObject {
    Q_OBJECT
public:
    using Run = std::function<QJsonObject(QStringList)>;
    struct Command { QString name, args, help, example; Run run; };
    explicit Remote(MainWindow* w);
    ~Remote() override;
    const QVector<Command>& commands() const { return commands_; }
    bool listen(QString* why);   // false: another window has the socket
    QJsonObject handle(const QJsonObject& request);
    QStringList uncovered();

private:
    void add(const char* name, const char* args, const char* help, const char* example, Run run);
    void addProject();
    void addMeasure();
    void addRecords();   // liquids, calibration, samples and recordings of the project
    void addUsers();
    void bind();
    void read(QLocalSocket* s);
    QString path(const QString& p) const;
    QString running() const;   // what runs; empty: nothing
    QJsonObject state() const;
    QJsonObject target(QStringList a, const QString& command, const QString& end, QString* file) const;   // FILE [--replace]
    MainWindow* w_;
    QVector<Command> commands_;
    QString cwd_;
    int depth_ = 0;
    bool waiting_ = false;
    std::unique_ptr<QLockFile> lock_;
    QLocalServer* server_ = nullptr;
};

#pragma once

#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QQueue>

struct Request {
    QString engine;
    QString label;
    QJsonObject parameters;
};

class Engine final : public QObject {
    Q_OBJECT

public:
    explicit Engine(QString dataPath, QObject *parent = nullptr);
    ~Engine() override;
    bool installed(const QString &engine) const;
    void install(const QString &engine, const QString &python);
    void generate(const QList<Request> &requests);
    void cancel();
    QString clipsPath() const;

signals:
    void busyChanged(bool busy);
    void statusChanged(const QString &status);
    void logReceived(const QString &text);
    void failed(const QString &message);
    void clipReady(const Request &request, const QJsonObject &metadata);

private:
    enum class Activity { Idle, Install, Generate };
    QString directory(const QString &engine) const;
    void next();
    void send();
    void readOutput();
    void exited(int exitCode, QProcess::ExitStatus exitStatus);
    void stopProcess();
    void finish();
    void startProcess(const QString &program, const QStringList &arguments,
                      const QString &workingDirectory);

    QString dataPath_;
    QProcess process_;
    Activity activity_ = Activity::Idle;
    QString runningEngine_;
    QQueue<Request> pending_;
    Request current_;
    QByteArray response_;
    bool waitingForExit_ = false;
    bool cancelling_ = false;
    int successes_ = 0;
    int failures_ = 0;
};

#include "engine.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QTimer>
#include <QUuid>
#include <signal.h>
#include <unistd.h>

namespace {
bool writeResource(const QString &name, const QString &directory)
{
    QFile resource(":/" + name);
    QSaveFile destination(directory + "/" + name);
    if (!resource.open(QIODevice::ReadOnly) || !destination.open(QIODevice::WriteOnly))
        return false;
    const auto bytes = resource.readAll();
    return destination.write(bytes) == bytes.size() && destination.commit();
}
}

Engine::Engine(QString dataPath, QObject *parent)
    : QObject(parent), dataPath_(std::move(dataPath))
{
    process_.setChildProcessModifier([] { ::setsid(); });
    connect(&process_, &QProcess::readyReadStandardOutput, this, &Engine::readOutput);
    connect(&process_, &QProcess::readyReadStandardError, this, [this] {
        emit logReceived(QString::fromUtf8(process_.readAllStandardError()));
    });
    connect(&process_, &QProcess::started, this, [this] {
        if (cancelling_)
            stopProcess();
        else if (activity_ == Activity::Generate)
            send();
    });
    connect(&process_, &QProcess::finished, this, &Engine::exited);
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        runningEngine_.clear();
        if (!cancelling_)
            emit failed(process_.errorString());
        finish();
    });
}

Engine::~Engine()
{
    process_.disconnect(this);
    stopProcess();
    process_.waitForFinished(2000);
}

QString Engine::directory(const QString &engine) const
{
    return dataPath_ + "/engines/" + engine;
}

QString Engine::clipsPath() const
{
    return dataPath_ + "/clips";
}

bool Engine::installed(const QString &engine) const
{
    QFile marker(directory(engine) + "/ready");
    return marker.open(QIODevice::ReadOnly) && marker.readAll() == "1\n"
        && QFileInfo(directory(engine) + "/venv/bin/python").isExecutable();
}

void Engine::startProcess(const QString &program, const QStringList &arguments,
                          const QString &workingDirectory)
{
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.remove("PYTHONHOME");
    environment.remove("PYTHONPATH");
    if (environment.contains("APPIMAGE"))
        environment.remove("LD_LIBRARY_PATH");
    environment.insert("PYTHONUTF8", "1");
    environment.insert("CUDA_VISIBLE_DEVICES", "");
    environment.insert("HF_HOME", dataPath_ + "/models");
    environment.insert("XDG_CACHE_HOME", dataPath_ + "/cache");
    environment.insert("PIP_CACHE_DIR", dataPath_ + "/cache/pip");
    process_.setProcessEnvironment(environment);
    process_.setWorkingDirectory(workingDirectory);
    process_.start(program, arguments);
}

void Engine::install(const QString &engine, const QString &python)
{
    if (activity_ != Activity::Idle)
        return;
    if (!QDir().mkpath(directory(engine)) || !writeResource("install.py", dataPath_)) {
        emit failed(tr("Cannot write the engine installer in %1.").arg(dataPath_));
        return;
    }
    activity_ = Activity::Install;
    current_ = {engine, {}, {}};
    current_.parameters.insert("python", python);
    emit busyChanged(true);
    emit statusChanged(tr("Installing %1… See Activity for download and setup details.").arg(engine));
    if (process_.state() != QProcess::NotRunning) {
        waitingForExit_ = true;
        stopProcess();
        return;
    }
    next();
}

void Engine::generate(const QList<Request> &requests)
{
    if (activity_ != Activity::Idle || requests.isEmpty())
        return;
    for (const auto &request : requests) {
        if (!installed(request.engine)) {
            emit failed(tr("Install %1 before generating speech.").arg(request.label));
            return;
        }
    }
    if (!QDir().mkpath(clipsPath()) || !writeResource("worker.py", dataPath_)) {
        emit failed(tr("Cannot write the inference worker or clips in %1.").arg(dataPath_));
        return;
    }
    for (const auto &request : requests)
        pending_.enqueue(request);
    successes_ = failures_ = 0;
    activity_ = Activity::Generate;
    emit busyChanged(true);
    next();
}

void Engine::next()
{
    if (activity_ == Activity::Install) {
        startProcess(current_.parameters.value("python").toString(),
                     {"-u", dataPath_ + "/install.py", current_.engine, directory(current_.engine)},
                     directory(current_.engine));
        return;
    }

    if (pending_.isEmpty()) {
        if (failures_)
            emit statusChanged(tr("%1 completed, %2 failed. See Activity for details.")
                               .arg(successes_).arg(failures_));
        else
            emit statusChanged(tr("Generated %n clip(s).", nullptr, successes_));
        finish();
        return;
    }

    const auto &request = pending_.head();
    if (process_.state() != QProcess::NotRunning && runningEngine_ != request.engine) {
        waitingForExit_ = true;
        stopProcess();
        return;
    }

    current_ = pending_.dequeue();
    const auto filename = QUuid::createUuid().toString(QUuid::WithoutBraces) + ".wav";
    current_.parameters.insert("output", clipsPath() + "/" + filename);
    emit statusChanged(tr("Generating with %1… First use may download model weights.").arg(current_.label));
    if (process_.state() == QProcess::Running) {
        send();
        return;
    }
    runningEngine_ = current_.engine;
    startProcess(directory(runningEngine_) + "/venv/bin/python",
                 {"-u", dataPath_ + "/worker.py", runningEngine_}, directory(runningEngine_));
}

void Engine::send()
{
    process_.write(QJsonDocument(current_.parameters).toJson(QJsonDocument::Compact) + '\n');
}

void Engine::readOutput()
{
    const auto bytes = process_.readAllStandardOutput();
    if (activity_ != Activity::Generate) {
        emit logReceived(QString::fromUtf8(bytes));
        return;
    }
    if (cancelling_ || waitingForExit_)
        return;
    response_.append(bytes);
    const auto newline = response_.indexOf('\n');
    if (newline < 0)
        return;

    const auto result = QJsonDocument::fromJson(response_.left(newline)).object();
    response_.clear();
    const auto output = current_.parameters.value("output").toString();
    if (result.value("ok").toBool() && QFileInfo(output).size() > 44) {
        ++successes_;
        emit clipReady(current_, result);
        current_.parameters.remove("output");
    } else {
        ++failures_;
        const auto error = result.value("error").toString(tr("The engine returned no usable WAV file."));
        emit failed(tr("%1: %2").arg(current_.label, error));
    }
    QTimer::singleShot(0, this, [this] {
        if (activity_ == Activity::Generate && !cancelling_)
            next();
    });
}

void Engine::exited(int exitCode, QProcess::ExitStatus exitStatus)
{
    runningEngine_.clear();
    response_.clear();
    if (cancelling_) {
        emit statusChanged(tr("Cancelled"));
        finish();
    } else if (waitingForExit_) {
        waitingForExit_ = false;
        next();
    } else if (activity_ == Activity::Install) {
        if (exitStatus == QProcess::NormalExit && exitCode == 0 && installed(current_.engine))
            emit statusChanged(tr("Engine installed. Generate a clip to download its weights."));
        else
            emit failed(tr("Engine setup failed. See Activity for details."));
        finish();
    } else if (activity_ == Activity::Generate) {
        emit failed(tr("%1 stopped unexpectedly. See Activity for details.").arg(current_.label));
        finish();
    }
}

void Engine::stopProcess()
{
    if (process_.processId() > 0) {
        ::kill(-static_cast<pid_t>(process_.processId()), SIGKILL);
        process_.kill();
    }
}

void Engine::cancel()
{
    if (activity_ == Activity::Idle)
        return;
    cancelling_ = true;
    if (process_.state() != QProcess::NotRunning) {
        stopProcess();
    } else {
        emit statusChanged(tr("Cancelled"));
        finish();
    }
}

void Engine::finish()
{
    const auto output = current_.parameters.value("output").toString();
    if (!output.isEmpty()) {
        QFile::remove(output.chopped(4) + ".part");
        if (cancelling_)
            QFile::remove(output);
    }
    pending_.clear();
    cancelling_ = waitingForExit_ = false;
    activity_ = Activity::Idle;
    emit busyChanged(false);
}

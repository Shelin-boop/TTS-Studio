#include "studio.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QLockFile>
#include <QMessageBox>
#include <QMediaPlayer>
#include <QStandardPaths>
#include <QTimer>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("TTS Studio");
    app.setApplicationVersion("0.1.0");
    app.setOrganizationName("TTS Studio");

    QCommandLineParser options;
    options.setApplicationDescription("Local text-to-speech comparison");
    options.addHelpOption();
    options.addVersionOption();
    options.addOption({"smoke-test", "Open the window and exit after initialization."});
    options.process(app);
    const auto dataPath = QDir::cleanPath(QDir(QStandardPaths::writableLocation(
        QStandardPaths::AppLocalDataLocation)).absolutePath());
    if (!QDir().mkpath(dataPath)) {
        QMessageBox::critical(nullptr, app.applicationName(),
                              QObject::tr("Cannot create the application data directory."));
        return 1;
    }
    QLockFile lock(dataPath + "/studio.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        QMessageBox::critical(nullptr, app.applicationName(),
                              QObject::tr("Another window is using this data directory."));
        return 1;
    }
    Studio studio(dataPath);
    studio.show();
    if (options.isSet("smoke-test")) {
        const auto *player = studio.findChild<QMediaPlayer *>();
        if (!player || !player->isAvailable())
            return 1;
        QTimer::singleShot(0, &app, &QCoreApplication::quit);
    }
    return app.exec();
}

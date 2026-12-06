#pragma once

#include "engine.h"

#include <QMainWindow>
#include <QSettings>
#include <functional>

class QAudioOutput;
class QCheckBox;
class QLabel;
class QMediaPlayer;
class QPlainTextEdit;
class QPushButton;
class QSlider;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;

class Studio final : public QMainWindow {
    Q_OBJECT

public:
    explicit Studio(const QString &dataPath);
    ~Studio() override;

private:
    struct Page {
        QString id;
        QString label;
        QWidget *options = nullptr;
        QCheckBox *include = nullptr;
        QLabel *state = nullptr;
        QPushButton *setup = nullptr;
        std::function<QJsonObject()> parameters;
    };

    QWidget *buildEditor();
    QWidget *buildLibrary();
    void addPages();
    void addPage(Page page, const QString &description);
    void updateActions();
    void generate(bool comparison);
    void addClip(const QJsonObject &clip, bool select);
    void playSelected();
    void saveSelected();
    void choosePython();
    void storeClips() const;
    void loadClips();

    Engine engine_;
    QSettings settings_;
    QString python_;
    QList<Page> pages_;
    QPlainTextEdit *editor_;
    QPlainTextEdit *activity_;
    QLabel *status_;
    QTabWidget *tabs_;
    QPushButton *generate_;
    QPushButton *compare_;
    QPushButton *cancel_;
    QTreeWidget *library_;
    QTabWidget *results_;
    QPushButton *play_;
    QPushButton *save_;
    QSlider *position_;
    QLabel *time_;
    QAudioOutput *audio_;
    QMediaPlayer *player_;
    bool busy_ = false;
};

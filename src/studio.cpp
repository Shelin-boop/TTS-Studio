#include "studio.h"

#include <QAudioOutput>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMediaPlayer>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextCursor>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
auto combo(QFormLayout *form, const QString &label, const QStringList &items)
{
    auto *box = new QComboBox;
    box->addItems(items);
    form->addRow(label, box);
    return box;
}

auto number(QFormLayout *form, const QString &label, double minimum, double maximum, double value)
{
    auto *box = new QDoubleSpinBox;
    box->setRange(minimum, maximum);
    box->setSingleStep(0.1);
    box->setValue(value);
    form->addRow(label, box);
    return box;
}

auto steps(QFormLayout *form, int initial)
{
    auto *box = new QSpinBox;
    box->setRange(1, 16);
    box->setValue(initial);
    form->addRow(QObject::tr("Sampling steps"), box);
    return box;
}

QString seconds(double value)
{
    return QString::number(value, 'f', 1) + QObject::tr(" s");
}

QJsonObject clipData(const QTreeWidgetItem *item)
{
    return item ? item->data(0, Qt::UserRole).toJsonObject() : QJsonObject{};
}
}

Studio::Studio(const QString &dataPath)
    : engine_(dataPath, this),
      python_(settings_.value("python", QStandardPaths::findExecutable("python3")).toString())
{
    setWindowTitle(tr("TTS Studio"));
    resize(1080, 750);
    setMinimumSize(720, 600);
    auto *split = new QSplitter(Qt::Horizontal);
    split->addWidget(buildEditor());
    split->addWidget(buildLibrary());
    split->setStretchFactor(0, 5);
    split->setStretchFactor(1, 4);
    split->setChildrenCollapsible(false);
    setCentralWidget(split);
    addPages();

    status_ = new QLabel(tr("Ready"));
    status_->setWordWrap(true);
    statusBar()->addWidget(status_, 1);
    auto *menu = menuBar()->addMenu(tr("&Settings"));
    menu->addAction(tr("Python interpreter…"), this, &Studio::choosePython);

    connect(&engine_, &Engine::busyChanged, this, [this](bool busy) {
        busy_ = busy;
        updateActions();
    });
    connect(&engine_, &Engine::statusChanged, status_, &QLabel::setText);
    connect(&engine_, &Engine::logReceived, this, [this](const QString &text) {
        activity_->moveCursor(QTextCursor::End);
        activity_->insertPlainText(text);
        activity_->ensureCursorVisible();
    });
    connect(&engine_, &Engine::failed, this, [this](const QString &error) {
        status_->setText(error);
        activity_->appendPlainText(error);
        results_->setCurrentWidget(activity_);
    });
    connect(&engine_, &Engine::clipReady, this, [this](const Request &request, QJsonObject clip) {
        clip.insert("engine", request.label);
        clip.insert("parameters", request.parameters);
        addClip(clip, true);
        storeClips();
    });

    restoreGeometry(settings_.value("geometry").toByteArray());
    split->restoreState(settings_.value("split").toByteArray());
    editor_->setPlainText(settings_.value("text",
        tr("How does the same sentence sound with a different voice?")).toString());
    tabs_->setCurrentIndex(qBound(0, settings_.value("tab").toInt(), tabs_->count() - 1));
    loadClips();
    updateActions();
}

Studio::~Studio()
{
    settings_.setValue("geometry", saveGeometry());
    settings_.setValue("split", static_cast<QSplitter *>(centralWidget())->saveState());
    settings_.setValue("text", editor_->toPlainText());
    settings_.setValue("tab", tabs_->currentIndex());
}

QWidget *Studio::buildEditor()
{
    auto *panel = new QWidget;
    auto *layout = new QVBoxLayout(panel);
    auto *textLabel = new QLabel(tr("&Text to synthesize"));
    editor_ = new QPlainTextEdit;
    textLabel->setBuddy(editor_);
    editor_->setPlaceholderText(tr("Enter the text you want to hear."));
    layout->addWidget(textLabel);
    layout->addWidget(editor_, 1);

    tabs_ = new QTabWidget;
    tabs_->setUsesScrollButtons(true);
    layout->addWidget(tabs_, 2);

    auto *actions = new QHBoxLayout;
    generate_ = new QPushButton(tr("&Generate clip"));
    generate_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return));
    compare_ = new QPushButton(tr("Compare selected"));
    cancel_ = new QPushButton(tr("Cancel"));
    actions->addWidget(generate_);
    actions->addWidget(compare_);
    actions->addStretch();
    actions->addWidget(cancel_);
    layout->addLayout(actions);
    connect(generate_, &QPushButton::clicked, this, [this] { generate(false); });
    connect(compare_, &QPushButton::clicked, this, [this] { generate(true); });
    connect(cancel_, &QPushButton::clicked, &engine_, &Engine::cancel);
    connect(editor_, &QPlainTextEdit::textChanged, this, &Studio::updateActions);
    connect(tabs_, &QTabWidget::currentChanged, this, &Studio::updateActions);
    return panel;
}

QWidget *Studio::buildLibrary()
{
    results_ = new QTabWidget;
    auto *panel = new QWidget;
    auto *layout = new QVBoxLayout(panel);
    library_ = new QTreeWidget;
    library_->setHeaderLabels({tr("Clip / engine"), tr("Audio"), tr("Time")});
    library_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    library_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    library_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    library_->setRootIsDecorated(false);
    library_->setAlternatingRowColors(true);
    library_->setUniformRowHeights(true);
    layout->addWidget(library_, 1);

    position_ = new QSlider(Qt::Horizontal);
    position_->setAccessibleName(tr("Playback position"));
    position_->setRange(0, 0);
    layout->addWidget(position_);

    auto *actions = new QHBoxLayout;
    play_ = new QPushButton(tr("Play"));
    save_ = new QPushButton(tr("Export WAV…"));
    time_ = new QLabel;
    actions->addWidget(play_);
    actions->addWidget(save_);
    actions->addStretch();
    actions->addWidget(time_);
    layout->addLayout(actions);

    audio_ = new QAudioOutput(this);
    player_ = new QMediaPlayer(this);
    player_->setAudioOutput(audio_);
    connect(player_, &QMediaPlayer::durationChanged, this, [this](qint64 duration) {
        position_->setMaximum(static_cast<int>(duration));
    });
    connect(player_, &QMediaPlayer::positionChanged, this, [this](qint64 value) {
        if (!position_->isSliderDown())
            position_->setValue(static_cast<int>(value));
        time_->setText(player_->source().isEmpty() ? QString{} :
            tr("%1 / %2").arg(seconds(value / 1000.0), seconds(player_->duration() / 1000.0)));
    });
    connect(player_, &QMediaPlayer::playbackStateChanged, this, [this](QMediaPlayer::PlaybackState state) {
        play_->setText(state == QMediaPlayer::PlayingState ? tr("Pause") : tr("Play"));
    });
    connect(player_, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString &error) {
        status_->setText(error);
    });
    connect(position_, &QSlider::sliderMoved, player_, &QMediaPlayer::setPosition);
    connect(library_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
        const auto parameters = clipData(item).value("parameters").toObject();
        const auto path = parameters.value("output").toString();
        player_->setSource(path.isEmpty() ? QUrl{} : QUrl::fromLocalFile(path));
        play_->setEnabled(!path.isEmpty());
        save_->setEnabled(!path.isEmpty());
    });
    connect(library_, &QTreeWidget::itemActivated, this, [this] { playSelected(); });
    connect(play_, &QPushButton::clicked, this, &Studio::playSelected);
    connect(save_, &QPushButton::clicked, this, &Studio::saveSelected);
    play_->setEnabled(false);
    save_->setEnabled(false);
    results_->addTab(panel, tr("Clips"));

    activity_ = new QPlainTextEdit;
    activity_->setReadOnly(true);
    activity_->setMaximumBlockCount(2000);
    activity_->setPlaceholderText(tr("Engine setup and inference messages appear here."));
    results_->addTab(activity_, tr("Activity"));
    return results_;
}

void Studio::addPage(Page page, const QString &description)
{
    auto *wrapper = new QWidget;
    auto *layout = new QVBoxLayout(wrapper);
    auto *intro = new QLabel(description);
    intro->setWordWrap(true);
    layout->addWidget(intro);
    layout->addWidget(page.options);
    layout->addStretch(1);
    auto *installRow = new QHBoxLayout;
    page.state = new QLabel;
    page.setup = new QPushButton;
    page.include = new QCheckBox(tr("Include in comparison"));
    page.include->setChecked(settings_.value("compare/" + page.id, true).toBool());
    installRow->addWidget(page.state);
    installRow->addWidget(page.setup);
    installRow->addStretch(1);
    installRow->addWidget(page.include);
    layout->addLayout(installRow);

    connect(page.setup, &QPushButton::clicked, this, [this, id = page.id] {
        if (python_.isEmpty() || !QFileInfo(python_).isExecutable()) {
            choosePython();
            if (python_.isEmpty() || !QFileInfo(python_).isExecutable())
                return;
        }
        activity_->clear();
        results_->setCurrentWidget(activity_);
        engine_.install(id, python_);
    });
    connect(page.include, &QCheckBox::toggled, this, [this, id = page.id](bool checked) {
        settings_.setValue("compare/" + id, checked);
        updateActions();
    });

    const auto label = page.label;
    pages_.append(std::move(page));
    tabs_->addTab(wrapper, label);
}

void Studio::addPages()
{
    auto *qwen = new QWidget;
    auto *form = new QFormLayout(qwen);
    auto *language = combo(form, tr("Language"),
        {"English", "German", "French", "Italian", "Spanish", "Portuguese", "Russian",
         "Chinese", "Japanese", "Korean", "Auto"});
    auto *voice = combo(form, tr("Voice"),
        {"Ryan", "Aiden", "Vivian", "Serena", "Uncle_Fu", "Dylan", "Eric", "Ono_Anna", "Sohee"});
    auto *temp = number(form, tr("Temperature"), 0.1, 2.0, 0.9);
    addPage({"qwen", "Qwen3-TTS", qwen, nullptr, nullptr, nullptr, [=] {
        return QJsonObject{{"language", language->currentText()}, {"voice", voice->currentText()},
                           {"temperature", temp->value()}};
    }}, tr("0.6B CustomVoice with nine preset speakers and multilingual synthesis."));

    auto *pocket = new QWidget;
    form = new QFormLayout(pocket);
    auto *pocketLanguage = combo(form, tr("Language"),
        {"English", "German", "French", "Italian", "Spanish", "Portuguese", "Dutch"});
    auto *pocketVoice = combo(form, tr("Voice"), {});
    auto setPocketVoices = [=] {
        const QString selected = pocketLanguage->currentText();
        const QHash<QString, QStringList> voices = {
            {"English", {"alba", "anna", "cosette", "fantine", "marius", "jean", "javert", "eponine"}},
            {"German", {"juergen"}}, {"French", {"estelle"}}, {"Italian", {"giovanni"}},
            {"Spanish", {"lola"}}, {"Portuguese", {"rafael"}}, {"Dutch", {"daan"}},
        };
        pocketVoice->clear();
        pocketVoice->addItem(tr("Language default"), QString());
        for (const auto &name : voices.value(selected))
            pocketVoice->addItem(name, name);
    };
    connect(pocketLanguage, &QComboBox::currentTextChanged, this, setPocketVoices);
    setPocketVoices();
    auto *pocketTemp = number(form, tr("Temperature"), 0.0, 2.0, 0.3);
    auto *pocketSteps = steps(form, 1);
    addPage({"pocket", "Pocket TTS", pocket, nullptr, nullptr, nullptr, [=] {
        return QJsonObject{{"language", pocketLanguage->currentText()},
                           {"voice", pocketVoice->currentData().toString()},
                           {"temperature", pocketTemp->value()}, {"steps", pocketSteps->value()}};
    }}, tr("Lightweight synthesis with a separate model and default voice for each language."));

    auto *lux = new QWidget;
    form = new QFormLayout(lux);
    auto *voiceField = new QWidget;
    auto *voiceLayout = new QHBoxLayout(voiceField);
    voiceLayout->setContentsMargins(0, 0, 0, 0);
    auto *reference = new QLineEdit;
    reference->setPlaceholderText(tr("Default voice (Anna)"));
    auto *browse = new QPushButton(tr("Browse…"));
    voiceLayout->addWidget(reference, 1);
    voiceLayout->addWidget(browse);
    form->addRow(tr("Reference audio"), voiceField);
    connect(browse, &QPushButton::clicked, this, [this, reference] {
        const auto file = QFileDialog::getOpenFileName(this, tr("Choose a voice reference"), {},
            tr("Audio files (*.wav *.mp3 *.flac *.ogg);;All files (*)"));
        if (!file.isEmpty())
            reference->setText(file);
    });
    auto *luxSteps = steps(form, 4);
    auto *shift = number(form, tr("Time shift"), 0.1, 1.0, 0.9);
    auto *speed = number(form, tr("Speech speed"), 0.5, 2.0, 1.0);
    addPage({"lux", "LuxTTS", lux, nullptr, nullptr, nullptr, [=] {
        return QJsonObject{{"language", "English"}, {"voice", reference->text().trimmed()},
                           {"steps", luxSteps->value()}, {"shift", shift->value()}, {"speed", speed->value()}};
    }}, tr("English synthesis at 48 kHz. Use the default reference or select a local recording."));

    auto *velvet = new QWidget;
    form = new QFormLayout(velvet);
    auto *bundle = combo(form, tr("Model"), {"mini", "small"});
    auto *character = combo(form, tr("Character"),
        {"anna", "alba", "azelma", "bill_boerst", "caro_davy", "charles", "cosette",
         "daan", "eponine", "estelle", "eve", "fantine", "george", "giovanni", "jane",
         "javert", "jean", "juergen", "lola", "marius", "mary", "michael", "paul",
         "peter_yearsley", "rafael", "stuart_bell", "vera"});
    auto *gain = number(form, tr("Flow gain"), 0.5, 2.0, 1.1);
    addPage({"velvet", "VelvetVoice", velvet, nullptr, nullptr, nullptr, [=] {
        return QJsonObject{{"language", "English"}, {"bundle", bundle->currentText()},
                           {"voice", character->currentText()}, {"flow_gain", gain->value()}};
    }}, tr("English speech with preset characters and two model sizes."));
}

void Studio::updateActions()
{
    int selected = 0;
    for (const auto &page : pages_) {
        const bool installed = engine_.installed(page.id);
        page.state->setText(installed ? tr("Installed") : tr("Setup required"));
        page.setup->setText(installed ? tr("Repair") : tr("Install"));
        page.setup->setEnabled(!busy_);
        page.include->setEnabled(!busy_ && installed);
        page.options->setEnabled(!busy_);
        if (page.include->isEnabled() && page.include->isChecked())
            ++selected;
    }
    const bool ready = !busy_ && !editor_->toPlainText().trimmed().isEmpty();
    const auto index = tabs_->currentIndex();
    generate_->setEnabled(ready && index >= 0 && engine_.installed(pages_.at(index).id));
    compare_->setEnabled(ready && selected >= 2);
    cancel_->setEnabled(busy_);
}

void Studio::generate(bool comparison)
{
    // Match the request to the controls as they were when generation began.
    const auto text = editor_->toPlainText().trimmed();
    if (text.isEmpty())
        return;
    QList<Request> requests;
    for (int i = 0; i < pages_.size(); ++i) {
        const auto &page = pages_.at(i);
        const bool use = comparison ? page.include->isEnabled() && page.include->isChecked()
                                    : i == tabs_->currentIndex();
        if (!use)
            continue;
        auto parameters = page.parameters();
        if (page.id == "lux" && !parameters.value("voice").toString().isEmpty()) {
            const QFileInfo reference(parameters.value("voice").toString());
            if (!reference.isFile() || !reference.isReadable()) {
                status_->setText(tr("Choose a readable LuxTTS reference audio file."));
                return;
            }
            parameters.insert("voice", reference.absoluteFilePath());
        }
        parameters.insert("text", text);
        requests.append({page.id, page.label, parameters});
    }
    engine_.generate(requests);
}

void Studio::addClip(const QJsonObject &clip, bool select)
{
    const auto parameters = clip.value("parameters").toObject();
    const auto path = parameters.value("output").toString();
    if (!QFileInfo(path).isFile())
        return;
    auto *item = new QTreeWidgetItem({
        tr("%1 · %2").arg(clip.value("engine").toString(),
                         parameters.value("voice").toString().isEmpty() ? tr("Default") :
                         parameters.value("voice").toString()),
        seconds(clip.value("duration").toDouble()),
        seconds(clip.value("elapsed").toDouble()),
    });
    item->setData(0, Qt::UserRole, clip);
    auto details = tr("%1\n\n%2").arg(parameters.value("text").toString(),
        QString::fromUtf8(QJsonDocument(parameters).toJson(QJsonDocument::Compact)));
    if (clip.contains("effective_speed"))
        details += tr("\nLuxTTS retried at %1× speed.").arg(clip.value("effective_speed").toDouble());
    item->setToolTip(0, details);
    library_->addTopLevelItem(item);
    if (select) {
        // Keep the clip being auditioned selected when a comparison continues.
        if (player_->playbackState() != QMediaPlayer::PlayingState)
            library_->setCurrentItem(item);
        library_->scrollToItem(item);
        results_->setCurrentIndex(0);
    }
}

void Studio::storeClips() const
{
    QJsonArray history;
    for (int i = 0; i < library_->topLevelItemCount(); ++i)
        history.append(clipData(library_->topLevelItem(i)));
    QSaveFile file(engine_.clipsPath() + "/history.json");
    if (file.open(QIODevice::WriteOnly)) {
        const auto data = QJsonDocument(history).toJson();
        if (file.write(data) == data.size())
            file.commit();
    }
}

void Studio::loadClips()
{
    QFile file(engine_.clipsPath() + "/history.json");
    if (!file.open(QIODevice::ReadOnly))
        return;
    const auto history = QJsonDocument::fromJson(file.readAll()).array();
    for (const auto &clip : history)
        addClip(clip.toObject(), false);
    if (library_->topLevelItemCount())
        library_->setCurrentItem(library_->topLevelItem(library_->topLevelItemCount() - 1));
}

void Studio::playSelected()
{
    if (player_->source().isEmpty())
        return;
    if (player_->playbackState() == QMediaPlayer::PlayingState)
        player_->pause();
    else
        player_->play();
}

void Studio::saveSelected()
{
    const auto clip = clipData(library_->currentItem());
    const auto source = clip.value("parameters").toObject().value("output").toString();
    if (source.isEmpty())
        return;
    QFileDialog dialog(this, tr("Export clip"), QStandardPaths::writableLocation(
        QStandardPaths::DocumentsLocation), tr("WAV audio (*.wav)"));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setDefaultSuffix("wav");
    dialog.selectFile(clip.value("engine").toString() + ".wav");
    if (!dialog.exec())
        return;
    const auto destination = dialog.selectedFiles().first();
    QFile from(source);
    if (QFileInfo(destination) == QFileInfo(source))
        return;
    QSaveFile to(destination);
    bool ok = from.open(QIODevice::ReadOnly) && to.open(QIODevice::WriteOnly);
    while (ok && !from.atEnd()) {
        const auto block = from.read(65536);
        ok = !block.isEmpty() && to.write(block) == block.size();
    }
    if (!ok || !to.commit())
        QMessageBox::warning(this, tr("Export failed"), tr("Could not save the selected WAV file."));
}

void Studio::choosePython()
{
    const auto path = QFileDialog::getOpenFileName(this, tr("Choose a Python interpreter"),
        python_.isEmpty() ? "/usr/bin" : QFileInfo(python_).absolutePath());
    if (path.isEmpty())
        return;
    if (!QFileInfo(path).isExecutable()) {
        QMessageBox::warning(this, tr("Python interpreter"), tr("Choose an executable Python interpreter."));
        return;
    }
    python_ = path;
    settings_.setValue("python", path);
}

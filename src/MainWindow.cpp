#include "MainWindow.h"
#include "PanelStyle.h"

#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSlider>
#include <QStatusBar>
#include <QStyle>
#include <QTimeEdit>
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr int progressSteps = 1000;
constexpr int listRowHeight = 38;

QLabel* heading(const QString& text)
{
    auto* label = new QLabel(text);
    label->setObjectName(QStringLiteral("sectionTitle"));
    return label;
}

QLabel* mutedLabel(const QString& text = {})
{
    auto* label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setProperty("muted", true);
    return label;
}

QWidget* makePanel(QVBoxLayout*& layout)
{
    auto* panel = new QWidget;
    panel->setObjectName(QStringLiteral("panel"));
    layout = new QVBoxLayout(panel);
    layout->setContentsMargins(16, 13, 16, 14);
    layout->setSpacing(9);
    return panel;
}

QListWidget* makeList(const QString& accessibleName)
{
    auto* list = new QListWidget;
    list->setAccessibleName(accessibleName);
    list->setAlternatingRowColors(true);
    list->setUniformItemSizes(true);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideRight);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setMinimumHeight(88);
    return list;
}

QListWidgetItem* listRow(const QString& text, const QString& tooltip = {})
{
    auto* item = new QListWidgetItem(text);
    item->setToolTip(QStringLiteral("<p>%1</p>").arg(tooltip.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"))));
    item->setSizeHint(QSize(0, listRowHeight));
    return item;
}

QString formatPosition(qint64 milliseconds)
{
    const qint64 seconds = milliseconds / 1000;
    const qint64 hours = seconds / 3600;
    const qint64 minutes = seconds / 60 % 60;
    const auto minutesAndSeconds = QStringLiteral("%1:%2")
                                       .arg(minutes, 2, 10, QLatin1Char('0'))
                                       .arg(seconds % 60, 2, 10, QLatin1Char('0'));
    if (hours == 0)
        return minutesAndSeconds;
    return QStringLiteral("%1:%2").arg(hours).arg(minutesAndSeconds);
}

QString audioTooltip(const AlarmSound& sound)
{
    return sound.name + QLatin1Char('\n') + QDir::toNativeSeparators(sound.path);
}

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
{
    setWindowTitle(tr("工业设备语音告警"));
    resize(1180, 790);
    setMinimumSize(860, 630);
    setStyleSheet(QString::fromLatin1(panelStyle));

    auto* dashboard = new QWidget;
    dashboard->setObjectName(QStringLiteral("dashboard"));
    setCentralWidget(dashboard);

    auto* layout = new QVBoxLayout(dashboard);
    layout->setContentsMargins(20, 16, 20, 12);
    layout->setSpacing(12);

    auto* header = new QHBoxLayout;
    header->setSpacing(12);
    auto* title = new QLabel(tr("工业设备语音告警"));
    title->setObjectName(QStringLiteral("title"));
    header->addWidget(title);
    header->addStretch();
    header->addWidget(mutedLabel(tr("事件来源  /  本地模拟")));
    playbackStatus_ = new QLabel;
    playbackStatus_->setObjectName(QStringLiteral("statusPill"));
    playbackStatus_->setMinimumWidth(96);
    playbackStatus_->setAlignment(Qt::AlignCenter);
    header->addWidget(playbackStatus_);
    layout->addLayout(header);
    layout->addWidget(createPlaybackPanel());

    auto* columns = new QHBoxLayout;
    columns->setSpacing(12);
    auto* leftColumn = new QVBoxLayout;
    leftColumn->setSpacing(12);
    leftColumn->addWidget(createLibraryPanel(), 1);
    leftColumn->addWidget(createSettingsPanel());
    auto* rightColumn = new QVBoxLayout;
    rightColumn->setSpacing(12);
    rightColumn->addWidget(createQueuePanel(), 2);
    rightColumn->addWidget(createLogPanel(), 3);
    columns->addLayout(leftColumn, 11);
    columns->addLayout(rightColumn, 9);
    layout->addLayout(columns, 1);

    statusBar()->setSizeGripEnabled(false);
    setSounds({});
    setSettings(AppSettings{});
    setQueue({});
    setPlaybackState(tr("空闲"), {}, false, false);
    setProgress(0, 0);
    showNotice(tr("就绪"));
}

QWidget* MainWindow::createPlaybackPanel()
{
    QVBoxLayout* layout = nullptr;
    auto* panel = makePanel(layout);

    auto* header = new QHBoxLayout;
    auto* titleAndTrack = new QVBoxLayout;
    titleAndTrack->setSpacing(3);
    titleAndTrack->addWidget(heading(tr("播报控制")));
    currentAlarm_ = new QLabel;
    currentAlarm_->setObjectName(QStringLiteral("currentAlarm"));
    currentAlarm_->setTextFormat(Qt::PlainText);
    currentAlarm_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    titleAndTrack->addWidget(currentAlarm_);
    header->addLayout(titleAndTrack, 1);

    pauseButton_ = new QPushButton(tr("暂停"));
    pauseButton_->setMinimumWidth(90);
    stopButton_ = new QPushButton(tr("停止"));
    stopButton_->setMinimumWidth(90);
    header->addWidget(pauseButton_);
    header->addWidget(stopButton_);
    layout->addLayout(header);

    auto* progressRow = new QHBoxLayout;
    elapsedTime_ = mutedLabel();
    elapsedTime_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    elapsedTime_->setMinimumWidth(44);
    totalTime_ = mutedLabel();
    totalTime_->setMinimumWidth(44);
    progressSlider_ = new QSlider(Qt::Horizontal);
    progressSlider_->setAccessibleName(tr("播放进度"));
    progressSlider_->setRange(0, progressSteps);
    progressSlider_->setMinimumHeight(25);
    progressRow->addWidget(elapsedTime_);
    progressRow->addWidget(progressSlider_, 1);
    progressRow->addWidget(totalTime_);
    layout->addLayout(progressRow);

    auto* settingsRow = new QHBoxLayout;
    settingsRow->setSpacing(10);
    settingsRow->addWidget(mutedLabel(tr("播报模式")));
    modeBox_ = new QComboBox;
    modeBox_->setAccessibleName(tr("播报模式"));
    modeBox_->setMinimumWidth(135);
    for (auto mode : {PlaybackMode::Fifo, PlaybackMode::Priority, PlaybackMode::Repeat})
        modeBox_->addItem(modeLabel(mode), static_cast<int>(mode));
    settingsRow->addWidget(modeBox_);
    settingsRow->addStretch();
    settingsRow->addWidget(mutedLabel(tr("音量")));
    volumeSlider_ = new QSlider(Qt::Horizontal);
    volumeSlider_->setAccessibleName(tr("音量"));
    volumeSlider_->setRange(0, 100);
    volumeSlider_->setTracking(false);
    volumeSlider_->setMinimumSize(130, 25);
    volumeSlider_->setMaximumWidth(185);
    settingsRow->addWidget(volumeSlider_);
    volumeValue_ = mutedLabel();
    volumeValue_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    volumeValue_->setMinimumWidth(38);
    settingsRow->addWidget(volumeValue_);
    layout->addLayout(settingsRow);

    connect(pauseButton_, &QPushButton::clicked, this, &MainWindow::togglePauseRequested);
    connect(stopButton_, &QPushButton::clicked, this, &MainWindow::stopRequested);
    connect(modeBox_, &QComboBox::currentIndexChanged, this, &MainWindow::sendSettings);
    connect(volumeSlider_, &QSlider::sliderMoved, this, [this](int volume) {
        volumeValue_->setText(QStringLiteral("%1%").arg(volume));
    });
    connect(volumeSlider_, &QSlider::valueChanged, this, [this](int volume) {
        volumeValue_->setText(QStringLiteral("%1%").arg(volume));
        sendSettings();
    });

    // 拖动过程中只更新界面，松手后才在媒体线程中跳转。
    connect(progressSlider_, &QSlider::sliderMoved, this, [this](int value) {
        updatePositionText(qRound64(static_cast<double>(duration_) * value / progressSteps));
    });
    connect(progressSlider_, &QSlider::sliderReleased, this, [this] {
        if (duration_ > 0)
            emit seekRequested(qRound64(static_cast<double>(duration_)
                                        * progressSlider_->sliderPosition() / progressSteps));
    });
    // 键盘与滑块槽的翻页操作不会发出 sliderReleased。
    connect(progressSlider_, &QSlider::actionTriggered, this, [this](int action) {
        if (duration_ > 0 && action != QAbstractSlider::SliderMove && !progressSlider_->isSliderDown())
            emit seekRequested(qRound64(static_cast<double>(duration_)
                                        * progressSlider_->sliderPosition() / progressSteps));
    });
    return panel;
}

QWidget* MainWindow::createLibraryPanel()
{
    QVBoxLayout* layout = nullptr;
    auto* panel = makePanel(layout);

    auto* header = new QHBoxLayout;
    header->addWidget(heading(tr("告警音库")));
    header->addStretch();
    libraryCount_ = mutedLabel();
    header->addWidget(libraryCount_);
    layout->addLayout(header);

    libraryList_ = makeList(tr("告警音列表"));
    libraryList_->setObjectName(QStringLiteral("libraryList"));
    libraryList_->setContextMenuPolicy(Qt::CustomContextMenu);
    layout->addWidget(libraryList_, 1);

    auto* actions = new QHBoxLayout;
    auto* importButton = new QPushButton(tr("批量导入"));
    importButton->setProperty("accent", true);
    previewButton_ = new QPushButton(tr("试听"));
    editButton_ = new QPushButton(tr("名称 / 等级"));
    deleteButton_ = new QPushButton(tr("删除"));
    actions->addWidget(importButton);
    actions->addStretch();
    actions->addWidget(previewButton_);
    actions->addWidget(editButton_);
    actions->addWidget(deleteButton_);
    layout->addLayout(actions);

    connect(importButton, &QPushButton::clicked, this, &MainWindow::importSounds);
    connect(previewButton_, &QPushButton::clicked, this, &MainWindow::previewSound);
    connect(editButton_, &QPushButton::clicked, this, &MainWindow::editSound);
    connect(deleteButton_, &QPushButton::clicked, this, &MainWindow::deleteSound);
    connect(libraryList_, &QListWidget::currentItemChanged, this, &MainWindow::updateLibraryActions);
    connect(libraryList_, &QListWidget::itemActivated, this, &MainWindow::previewSound);
    connect(libraryList_, &QListWidget::customContextMenuRequested, this, [this](const QPoint& point) {
        auto* item = libraryList_->itemAt(point);
        if (!item)
            return;

        libraryList_->setCurrentItem(item);
        QMenu menu(this);
        menu.addAction(tr("试听"), this, &MainWindow::previewSound);
        menu.addAction(tr("编辑名称 / 等级"), this, &MainWindow::editSound);
        menu.addSeparator();
        menu.addAction(tr("删除条目"), this, &MainWindow::deleteSound);
        menu.exec(libraryList_->viewport()->mapToGlobal(point));
    });
    return panel;
}

QWidget* MainWindow::createSettingsPanel()
{
    QVBoxLayout* layout = nullptr;
    auto* panel = makePanel(layout);

    auto* header = new QHBoxLayout;
    header->addWidget(heading(tr("模拟设备事件")));
    header->addStretch();
    lastTrigger_ = mutedLabel(tr("等待触发"));
    header->addWidget(lastTrigger_);
    layout->addLayout(header);

    auto* triggers = new QHBoxLayout;
    for (auto level : {AlarmLevel::Info, AlarmLevel::Warning, AlarmLevel::Critical}) {
        auto* button = new QPushButton(tr("触发%1").arg(levelLabel(level)));
        triggers->addWidget(button, 1);
        connect(button, &QPushButton::clicked, this, [this, level] {
            lastTrigger_->setText(tr("最近触发  %1").arg(levelLabel(level)));
            emit triggerRequested(level);
        });
    }
    layout->addLayout(triggers);

    auto* quietRow = new QHBoxLayout;
    quietRow->setSpacing(9);
    quietCheck_ = new QCheckBox(tr("静默时段"));
    quietStart_ = new QTimeEdit;
    quietEnd_ = new QTimeEdit;
    quietStart_->setAccessibleName(tr("静默开始时间"));
    quietEnd_->setAccessibleName(tr("静默结束时间"));
    for (auto* editor : {quietStart_, quietEnd_}) {
        editor->setDisplayFormat(QStringLiteral("HH:mm"));
        editor->setMinimumWidth(86);
        editor->setKeyboardTracking(false);
    }
    quietRow->addWidget(quietCheck_);
    quietRow->addWidget(quietStart_);
    quietRow->addWidget(mutedLabel(tr("至")));
    quietRow->addWidget(quietEnd_);
    quietRow->addStretch();
    layout->addLayout(quietRow);

    connect(quietCheck_, &QCheckBox::toggled, this, [this](bool enabled) {
        setQuietEditorsEnabled(enabled);
        sendSettings();
    });
    connect(quietStart_, &QTimeEdit::timeChanged, this, &MainWindow::sendSettings);
    connect(quietEnd_, &QTimeEdit::timeChanged, this, &MainWindow::sendSettings);
    return panel;
}

QWidget* MainWindow::createQueuePanel()
{
    QVBoxLayout* layout = nullptr;
    auto* panel = makePanel(layout);

    auto* header = new QHBoxLayout;
    header->addWidget(heading(tr("自动播报队列")));
    header->addStretch();
    queueCount_ = mutedLabel();
    header->addWidget(queueCount_);
    layout->addLayout(header);

    queueList_ = makeList(tr("自动播报队列"));
    queueList_->setObjectName(QStringLiteral("queueList"));
    queueList_->setSelectionMode(QAbstractItemView::NoSelection);
    layout->addWidget(queueList_, 1);
    return panel;
}

QWidget* MainWindow::createLogPanel()
{
    QVBoxLayout* layout = nullptr;
    auto* panel = makePanel(layout);

    auto* header = new QHBoxLayout;
    header->addWidget(heading(tr("播报日志")));
    header->addStretch();
    header->addWidget(mutedLabel(tr("最新优先")));
    layout->addLayout(header);

    logList_ = makeList(tr("播报日志列表"));
    logList_->setObjectName(QStringLiteral("logList"));
    layout->addWidget(logList_, 1);
    return panel;
}

void MainWindow::setSounds(const QList<AlarmSound>& sounds)
{
    const int oldRow = libraryList_->currentRow();
    const qint64 selectedId = oldRow >= 0 ? libraryList_->currentItem()->data(Qt::UserRole).toLongLong() : 0;
    sounds_ = sounds;

    const QSignalBlocker blocker(libraryList_);
    libraryList_->clear();
    int selectedRow = -1;
    for (const auto& sound : sounds_) {
        auto* item = listRow(tr("[%1]  %2").arg(levelLabel(sound.level), sound.name), audioTooltip(sound));
        item->setData(Qt::UserRole, sound.id);
        if (sound.level == AlarmLevel::Critical)
            item->setForeground(QColor(QStringLiteral("#ffc99d")));
        libraryList_->addItem(item);
        if (sound.id == selectedId)
            selectedRow = libraryList_->count() - 1;
    }
    if (!sounds_.isEmpty()) {
        if (selectedRow < 0)
            selectedRow = qBound(0, oldRow, libraryList_->count() - 1);
        libraryList_->setCurrentRow(selectedRow);
    }
    libraryCount_->setText(tr("%1 条").arg(sounds_.size()));
    updateLibraryActions();
}

void MainWindow::setSettings(const AppSettings& settings)
{
    const QSignalBlocker blockVolume(volumeSlider_);
    const QSignalBlocker blockMode(modeBox_);
    const QSignalBlocker blockQuiet(quietCheck_);
    const QSignalBlocker blockQuietStart(quietStart_);
    const QSignalBlocker blockQuietEnd(quietEnd_);

    volumeSlider_->setValue(settings.volume);
    volumeValue_->setText(QStringLiteral("%1%").arg(volumeSlider_->value()));
    modeBox_->setCurrentIndex(modeBox_->findData(static_cast<int>(settings.mode)));
    quietCheck_->setChecked(settings.quietEnabled);
    quietStart_->setTime(settings.quietStart);
    quietEnd_->setTime(settings.quietEnd);
    setQuietEditorsEnabled(settings.quietEnabled);
}

void MainWindow::setQueue(const QList<PlaybackItem>& queue)
{
    const int scrollPosition = queueList_->verticalScrollBar()->value();
    queueList_->clear();
    for (qsizetype index = 0; index < queue.size(); ++index) {
        const auto& entry = queue.at(index);
        auto* item = listRow(tr("%1. [%2]  %3").arg(index + 1).arg(levelLabel(entry.sound.level), entry.sound.name),
                             entry.eventName + QLatin1Char('\n') + audioTooltip(entry.sound));
        queueList_->addItem(item);
    }
    queueList_->verticalScrollBar()->setValue(scrollPosition);
    queueCount_->setText(queue.isEmpty() ? tr("暂无待播") : tr("%1 条未完成").arg(queue.size()));
}

void MainWindow::setLogs(const QList<LogEntry>& logs)
{
    logList_->clear();
    for (auto iterator = logs.crbegin(); iterator != logs.crend(); ++iterator)
        addLog(*iterator);
}

void MainWindow::addLog(const LogEntry& entry)
{
    const QString subject = entry.soundName.isEmpty() ? entry.eventName : entry.soundName;
    const QString detail = tr("%1  [%2]\n事件：%3\n音频：%4\n结果：%5")
                               .arg(entry.time.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                                    levelLabel(entry.level), entry.eventName,
                                    entry.soundName.isEmpty() ? tr("无") : entry.soundName, entry.result);
    auto* item = listRow(tr("%1  ·  %2  ·  %3").arg(entry.time.toLocalTime().toString(QStringLiteral("MM-dd HH:mm:ss")),
                                                  subject, entry.result), detail);
    logList_->insertItem(0, item);
}

void MainWindow::setPlaybackState(const QString& status, const QString& currentName, bool playing, bool paused)
{
    playbackStatus_->setText(status);
    const auto state = paused ? QStringLiteral("warning") : playing ? QStringLiteral("active") : QString();
    if (playbackStatus_->property("state").toString() != state) {
        playbackStatus_->setProperty("state", state);
        playbackStatus_->style()->unpolish(playbackStatus_);
        playbackStatus_->style()->polish(playbackStatus_);
    }
    currentAlarm_->setText(currentName.isEmpty() ? tr("等待设备告警或手动试听") : currentName);
    currentAlarm_->setToolTip(currentName.isEmpty() ? QString() : QStringLiteral("<p>%1</p>").arg(currentName.toHtmlEscaped()));
    pauseButton_->setText(paused ? tr("继续") : tr("暂停"));
    pauseButton_->setEnabled(playing || paused);
    stopButton_->setEnabled(playing || paused || !currentName.isEmpty());
}

void MainWindow::setProgress(qint64 position, qint64 duration)
{
    duration_ = qMax<qint64>(0, duration);
    progressSlider_->setEnabled(duration_ > 0);
    totalTime_->setText(formatPosition(duration_));
    if (!progressSlider_->isSliderDown()) {
        position = qBound<qint64>(0, position, duration_);
        progressSlider_->setValue(duration_ > 0
                                      ? qRound(static_cast<double>(position) * progressSteps / duration_)
                                      : 0);
        updatePositionText(position);
    }
}

void MainWindow::showNotice(const QString& message)
{
    statusBar()->showMessage(message);
}

const AlarmSound* MainWindow::selectedSound() const
{
    const auto* item = libraryList_->currentItem();
    if (!item)
        return nullptr;

    // UserRole 保存稳定的数据库 ID，排序或删除不会让操作指向别的告警音。
    const qint64 id = item->data(Qt::UserRole).toLongLong();
    const auto sound = std::find_if(sounds_.cbegin(), sounds_.cend(), [id](const AlarmSound& value) {
        return value.id == id;
    });
    return sound == sounds_.cend() ? nullptr : &*sound;
}

void MainWindow::importSounds()
{
    const auto paths = QFileDialog::getOpenFileNames(this, tr("导入告警音"), {},
                                                      tr("音频文件 (*.wav *.mp3 *.flac *.ogg *.m4a *.aac *.wma);;所有文件 (*)"));
    if (!paths.isEmpty())
        emit importRequested(paths);
}

void MainWindow::previewSound()
{
    if (const auto* sound = selectedSound())
        emit previewRequested(*sound);
}

void MainWindow::editSound()
{
    const auto* selected = selectedSound();
    if (!selected)
        return;
    auto updated = *selected;

    QDialog dialog(this);
    dialog.setWindowTitle(tr("编辑告警音"));
    dialog.setMinimumWidth(340);
    auto* layout = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout;
    auto* name = new QLineEdit(updated.name);
    name->setMaxLength(160);
    auto* level = new QComboBox;
    for (auto value : {AlarmLevel::Info, AlarmLevel::Warning, AlarmLevel::Critical})
        level->addItem(levelLabel(value), static_cast<int>(value));
    level->setCurrentIndex(level->findData(static_cast<int>(updated.level)));
    auto* filename = mutedLabel(QFileInfo(updated.path).fileName());
    filename->setWordWrap(true);
    filename->setToolTip(QDir::toNativeSeparators(updated.path));
    form->addRow(tr("名称"), name);
    form->addRow(tr("告警等级"), level);
    form->addRow(tr("音频文件"), filename);
    layout->addLayout(form);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* save = buttons->button(QDialogButtonBox::Ok);
    save->setText(tr("保存"));
    save->setProperty("accent", true);
    save->setEnabled(!name->text().trimmed().isEmpty());
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    layout->addWidget(buttons);
    connect(name, &QLineEdit::textChanged, &dialog, [save](const QString& value) {
        save->setEnabled(!value.trimmed().isEmpty());
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted) {
        updated.name = name->text().trimmed();
        updated.level = static_cast<AlarmLevel>(level->currentData().toInt());
        emit editRequested(updated);
    }
}

void MainWindow::deleteSound()
{
    const auto* selected = selectedSound();
    if (!selected)
        return;
    const auto sound = *selected;

    QMessageBox dialog(QMessageBox::Question, tr("删除告警音"),
                       tr("确定从音库删除“%1”？").arg(sound.name), QMessageBox::NoButton, this);
    dialog.setTextFormat(Qt::PlainText);
    auto* confirm = dialog.addButton(tr("删除"), QMessageBox::AcceptRole);
    auto* cancel = dialog.addButton(tr("取消"), QMessageBox::RejectRole);
    dialog.setDefaultButton(cancel);
    dialog.exec();
    if (dialog.clickedButton() == confirm)
        emit deleteRequested(sound.id);
}

void MainWindow::sendSettings()
{
    AppSettings settings;
    settings.volume = volumeSlider_->value();
    settings.mode = static_cast<PlaybackMode>(modeBox_->currentData().toInt());
    settings.quietEnabled = quietCheck_->isChecked();
    settings.quietStart = quietStart_->time();
    settings.quietEnd = quietEnd_->time();
    emit settingsChanged(settings);
}

void MainWindow::updateLibraryActions()
{
    const bool selected = selectedSound() != nullptr;
    previewButton_->setEnabled(selected);
    editButton_->setEnabled(selected);
    deleteButton_->setEnabled(selected);
}

void MainWindow::setQuietEditorsEnabled(bool enabled)
{
    quietStart_->setEnabled(enabled);
    quietEnd_->setEnabled(enabled);
}

void MainWindow::updatePositionText(qint64 position)
{
    elapsedTime_->setText(formatPosition(position));
}

#include "AlarmController.h"

#include "MainWindow.h"
#include "PlaybackWorker.h"

#include <QCoreApplication>
#include <QEvent>
#include <QFileInfo>
#include <QSet>

AlarmController::AlarmController(MainWindow &window)
    : window_(window)
{
}

AlarmController::~AlarmController()
{
    if (!worker_) {
        return;
    }

    QMetaObject::invokeMethod(worker_, &PlaybackWorker::shutdown, Qt::BlockingQueuedConnection);
    playbackThread_.quit();
    playbackThread_.wait();

    // 退出主事件循环之后，处理播报线程最后送回的队列快照和日志。
    QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
}

bool AlarmController::start(const QString &databasePath)
{
    QList<PlaybackItem> savedQueue;
    QList<LogEntry> logs;
    if (!database_.open(databasePath) || !database_.readSounds(sounds_)
        || !database_.readSettings(settings_) || !database_.readQueue(savedQueue)
        || !database_.readLogs(logs)) {
        return false;
    }

    window_.setSounds(sounds_);
    window_.setSettings(settings_);
    window_.setQueue(savedQueue);
    window_.setLogs(logs);

    qRegisterMetaType<AlarmSound>();
    qRegisterMetaType<PlaybackItem>();
    qRegisterMetaType<QList<PlaybackItem>>();
    qRegisterMetaType<AppSettings>();
    qRegisterMetaType<LogEntry>();

    worker_ = new PlaybackWorker;
    worker_->moveToThread(&playbackThread_);
    connect(&playbackThread_, &QThread::finished, worker_, &QObject::deleteLater);
    connect(&playbackThread_, &QThread::started, worker_,
            [worker = worker_, settings = settings_, savedQueue] {
                worker->initialize();
                worker->applySettings(settings);
                worker->restoreQueue(savedQueue);
            });

    // Widgets 和 SQLite 都留在主线程，播报线程只通过信号传回数据。
    connect(worker_, &PlaybackWorker::queueChanged, this, [this](QList<PlaybackItem> queue) {
        QSet<qint64> soundIds;
        for (const auto &sound : sounds_) {
            soundIds.insert(sound.id);
        }
        // 删除条目后，工作线程先前发送的快照可能还在主线程的事件队列里。
        queue.removeIf([&soundIds](const PlaybackItem &item) { return !soundIds.contains(item.sound.id); });
        window_.setQueue(queue);
        if (!database_.saveQueue(queue)) {
            showDatabaseError(QStringLiteral("保存待播队列"));
        }
    }, Qt::QueuedConnection);
    connect(worker_, &PlaybackWorker::logAdded, this, &AlarmController::recordLog, Qt::QueuedConnection);
    connect(worker_, &PlaybackWorker::stateChanged, &window_, &MainWindow::setPlaybackState,
            Qt::QueuedConnection);
    connect(worker_, &PlaybackWorker::progressChanged, &window_, &MainWindow::setProgress,
            Qt::QueuedConnection);

    connect(&window_, &MainWindow::importRequested, this, &AlarmController::importSounds);
    connect(&window_, &MainWindow::editRequested, this, &AlarmController::editSound);
    connect(&window_, &MainWindow::deleteRequested, this, &AlarmController::deleteSound);
    connect(&window_, &MainWindow::settingsChanged, this, &AlarmController::changeSettings);
    connect(&window_, &MainWindow::triggerRequested, this, &AlarmController::handleDeviceAlarm);

    connect(&window_, &MainWindow::previewRequested, worker_, &PlaybackWorker::preview, Qt::QueuedConnection);
    connect(&window_, &MainWindow::togglePauseRequested, worker_, &PlaybackWorker::togglePause, Qt::QueuedConnection);
    connect(&window_, &MainWindow::stopRequested, worker_, &PlaybackWorker::stopCurrent, Qt::QueuedConnection);
    connect(&window_, &MainWindow::seekRequested, worker_, &PlaybackWorker::seek, Qt::QueuedConnection);

    playbackThread_.setObjectName(QStringLiteral("AlarmPlayback"));
    playbackThread_.start();
    return true;
}

QString AlarmController::lastError() const
{
    return database_.lastError();
}

void AlarmController::importSounds(const QStringList &paths)
{
    QSet<QString> knownPaths;
    for (const AlarmSound &sound : sounds_) {
        knownPaths.insert(sound.path.toCaseFolded());
    }

    QList<AlarmSound> imported;
    for (const QString &path : paths) {
        const QFileInfo file(path);
        const QString absolutePath = file.canonicalFilePath();
        const QString key = absolutePath.toCaseFolded();
        if (!file.isFile() || !file.isReadable() || absolutePath.isEmpty() || knownPaths.contains(key)) {
            continue;
        }
        imported.append(AlarmSound{0, file.completeBaseName(), absolutePath, AlarmLevel::Info});
        knownPaths.insert(key);
    }

    if (!imported.isEmpty() && !database_.insertSounds(imported)) {
        showDatabaseError(QStringLiteral("导入告警音"));
        return;
    }
    if (!imported.isEmpty()) {
        refreshSounds();
    }
    window_.showNotice(QStringLiteral("已导入 %1 条，跳过 %2 条重复或无法读取的文件。")
                           .arg(imported.size()).arg(paths.size() - imported.size()));
}

void AlarmController::editSound(const AlarmSound &sound)
{
    if (!database_.updateSound(sound)) {
        showDatabaseError(QStringLiteral("更新告警音"));
        return;
    }
    refreshSounds();
    QMetaObject::invokeMethod(worker_, [worker = worker_, sound] { worker->updateSound(sound); });
    window_.showNotice(QStringLiteral("已保存「%1」的配置。").arg(sound.name));
}

void AlarmController::deleteSound(qint64 id)
{
    if (!database_.deleteSound(id)) {
        showDatabaseError(QStringLiteral("删除告警音"));
        return;
    }
    refreshSounds();
    QMetaObject::invokeMethod(worker_, [worker = worker_, id] { worker->removeSound(id); });
    window_.showNotice(QStringLiteral("已删除告警音条目。"));
}

void AlarmController::changeSettings(const AppSettings &settings)
{
    if (!database_.saveSettings(settings)) {
        window_.setSettings(settings_);
        showDatabaseError(QStringLiteral("保存设置"));
        return;
    }
    settings_ = settings;
    QMetaObject::invokeMethod(worker_, [worker = worker_, settings] { worker->applySettings(settings); });
}

void AlarmController::handleDeviceAlarm(AlarmLevel level)
{
    QString eventName;
    switch (level) {
    case AlarmLevel::Info: eventName = QStringLiteral("传感器状态变化"); break;
    case AlarmLevel::Warning: eventName = QStringLiteral("电机温度偏高"); break;
    case AlarmLevel::Critical: eventName = QStringLiteral("安全联锁触发"); break;
    }

    // 同一等级有多个音频时，选择 ID 最大的一条，便于导入后验证自定义告警音。
    const AlarmSound *selected = nullptr;
    for (const AlarmSound &sound : sounds_) {
        if (sound.level == level && (!selected || sound.id > selected->id)) {
            selected = &sound;
        }
    }
    if (!selected) {
        recordLog({QDateTime::currentDateTime(), eventName, QStringLiteral("未配置"),
                   level, QStringLiteral("未播报：没有此等级的告警音")});
        window_.showNotice(QStringLiteral("请给「%1」等级配置告警音。").arg(levelLabel(level)));
        return;
    }

    const PlaybackItem item{*selected, eventName};
    QMetaObject::invokeMethod(worker_, [worker = worker_, item] { worker->enqueue(item); });
}

void AlarmController::refreshSounds()
{
    if (!database_.readSounds(sounds_)) {
        showDatabaseError(QStringLiteral("读取告警音"));
        return;
    }
    window_.setSounds(sounds_);
}

void AlarmController::recordLog(const LogEntry &entry)
{
    window_.addLog(entry);
    if (!database_.appendLog(entry)) {
        showDatabaseError(QStringLiteral("保存播报日志"));
    }
}

void AlarmController::showDatabaseError(const QString &action)
{
    window_.showNotice(QStringLiteral("%1失败：%2").arg(action, database_.lastError()));
}

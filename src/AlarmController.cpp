// =============================================================================
// AlarmController.cpp —— 控制层实现
//
// 阅读顺序建议：
//   构造函数 -> start()（最重要，负责把所有信号槽接起来）
//   -> handleDeviceAlarm()（一次告警如何选音并入队）
//   -> 其余 CRUD 处理函数
// =============================================================================
#include "AlarmController.h"

#include "MainWindow.h"
#include "PlaybackWorker.h"

#include <QCoreApplication>
#include <QEvent>
#include <QFileInfo>
#include <QSet>

AlarmController::AlarmController(MainWindow &window)
    : window_(window)  // 只保存引用，窗口的生命周期由 main() 控制
{
}

AlarmController::~AlarmController()
{
    if (!worker_) {
        return;  // start() 没成功创建 worker，无需清理
    }

    // 让播放线程里的 worker 先停掉播放器和定时器。
    // BlockingQueuedConnection 表示：把 shutdown() 投递到播放线程执行，
    // 并在这里阻塞等待它执行完，保证线程退出前资源已释放。
    QMetaObject::invokeMethod(worker_, &PlaybackWorker::shutdown, Qt::BlockingQueuedConnection);
    playbackThread_.quit();  // 请求事件循环退出
    playbackThread_.wait();  // 等待线程真正结束（worker 会由 deleteLater 销毁）

    // 线程退出后，可能还有最后一批“队列快照/日志”信号排在主线程事件队列里。
    // 这里主动处理一次 MetaCall 事件，避免丢失最后一次状态。
    // 退出主事件循环之后，处理播报线程最后送回的队列快照和日志。
    QCoreApplication::sendPostedEvents(this, QEvent::MetaCall);
}

bool AlarmController::start(const QString &databasePath)
{
    // ---- 第一步：从数据库恢复上次的状态 ----
    QList<PlaybackItem> savedQueue;
    QList<LogEntry> logs;
    if (!database_.open(databasePath) || !database_.readSounds(sounds_)
        || !database_.readSettings(settings_) || !database_.readQueue(savedQueue)
        || !database_.readLogs(logs)) {
        return false;
    }

    // 先把数据灌进界面，用户一打开就能看到音库、设置、队列和历史日志。
    window_.setSounds(sounds_);
    window_.setSettings(settings_);
    window_.setQueue(savedQueue);
    window_.setLogs(logs);

    // ---- 第二步：注册跨线程要用的自定义类型 ----
    // 队列连接会把参数复制进事件队列，Qt 需要知道如何构造/复制这些类型。
    qRegisterMetaType<AlarmSound>();
    qRegisterMetaType<PlaybackItem>();
    qRegisterMetaType<QList<PlaybackItem>>();
    qRegisterMetaType<AppSettings>();
    qRegisterMetaType<LogEntry>();

    // ---- 第三步：创建播放线程和 worker ----
    worker_ = new PlaybackWorker;
    worker_->moveToThread(&playbackThread_);  // 此后 worker 的槽都在播放线程执行

    // 线程结束时让 worker 自己 deleteLater，避免在错误的线程 delete QObject。
    connect(&playbackThread_, &QThread::finished, worker_, &QObject::deleteLater);

    // 线程启动后，在播放线程里完成初始化。
    // 注意：QMediaPlayer/QAudioOutput/QTimer 必须在这里创建，才能归属播放线程。
    connect(&playbackThread_, &QThread::started, worker_,
            [worker = worker_, settings = settings_, savedQueue] {
                worker->initialize();
                worker->applySettings(settings);
                worker->restoreQueue(savedQueue);
            });

    // ---- 第四步：连接“播放线程 -> 主线程”的信号 ----
    // Widgets 和 SQLite 都留在主线程，播报线程只通过信号传回数据。
    // 显式写 Qt::QueuedConnection：即使跨线程，也强制走事件队列，保证在接收者线程执行。
    connect(worker_, &PlaybackWorker::queueChanged, this, [this](QList<PlaybackItem> queue) {
        // 工作线程发来的快照可能携带“已经删除的音库条目”的旧数据，
        // 因为删除操作和队列更新是并行的。这里用当前音库 id 集合过滤一次。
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

    // ---- 第五步：连接“界面 -> 控制器”的信号 ----
    connect(&window_, &MainWindow::importRequested, this, &AlarmController::importSounds);
    connect(&window_, &MainWindow::editRequested, this, &AlarmController::editSound);
    connect(&window_, &MainWindow::deleteRequested, this, &AlarmController::deleteSound);
    connect(&window_, &MainWindow::settingsChanged, this, &AlarmController::changeSettings);
    connect(&window_, &MainWindow::triggerRequested, this, &AlarmController::handleDeviceAlarm);

    // ---- 第六步：连接“界面 -> 播放线程”的信号 ----
    // 这些操作不需要控制器加工，直接投递给 worker 的槽即可。
    connect(&window_, &MainWindow::previewRequested, worker_, &PlaybackWorker::preview, Qt::QueuedConnection);
    connect(&window_, &MainWindow::togglePauseRequested, worker_, &PlaybackWorker::togglePause, Qt::QueuedConnection);
    connect(&window_, &MainWindow::stopRequested, worker_, &PlaybackWorker::stopCurrent, Qt::QueuedConnection);
    connect(&window_, &MainWindow::seekRequested, worker_, &PlaybackWorker::seek, Qt::QueuedConnection);

    // 给线程起个名字，调试时在 VS 的“线程”窗口里容易辨认。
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
    // 用“规范化后的绝对路径”判重：同一个文件即使以不同大小写/相对路径选中，
    // 也只导入一次。Windows 路径大小写不敏感，所以用 toCaseFolded()。
    QSet<QString> knownPaths;
    for (const AlarmSound &sound : sounds_) {
        knownPaths.insert(sound.path.toCaseFolded());
    }

    QList<AlarmSound> imported;
    for (const QString &path : paths) {
        const QFileInfo file(path);
        const QString absolutePath = file.canonicalFilePath();
        const QString key = absolutePath.toCaseFolded();
        // 跳过：不是文件、不可读、路径解析失败、已经在音库里。
        if (!file.isFile() || !file.isReadable() || absolutePath.isEmpty() || knownPaths.contains(key)) {
            continue;
        }
        // 新导入的音频默认是“提示”级，id=0 交给数据库自增分配。
        imported.append(AlarmSound{0, file.completeBaseName(), absolutePath, AlarmLevel::Info});
        knownPaths.insert(key);
    }

    if (!imported.isEmpty() && !database_.insertSounds(imported)) {
        showDatabaseError(QStringLiteral("导入告警音"));
        return;
    }
    if (!imported.isEmpty()) {
        refreshSounds();  // 重新读库，拿到数据库分配的真实 id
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
    // 通知播放线程：如果队列里已有这条音频，把它的名称/等级也同步更新。
    // 用 invokeMethod + lambda 把调用投递到 worker 所在线程执行。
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
    // 播放线程会从待播队列移除它；如果正在播，会立即取消播放。
    QMetaObject::invokeMethod(worker_, [worker = worker_, id] { worker->removeSound(id); });
    window_.showNotice(QStringLiteral("已删除告警音条目。"));
}

void AlarmController::changeSettings(const AppSettings &settings)
{
    if (!database_.saveSettings(settings)) {
        // 保存失败时，把界面恢复成上一次成功保存的设置，避免界面和数据库不一致。
        window_.setSettings(settings_);
        showDatabaseError(QStringLiteral("保存设置"));
        return;
    }
    settings_ = settings;
    QMetaObject::invokeMethod(worker_, [worker = worker_, settings] { worker->applySettings(settings); });
}

void AlarmController::handleDeviceAlarm(AlarmLevel level)
{
    // 真实项目里，这里会由 PLC/传感器/网络事件触发；演示程序用三个按钮模拟。
    // 事件名只是写进日志和队列显示的文案。
    QString eventName;
    switch (level) {
    case AlarmLevel::Info: eventName = QStringLiteral("传感器状态变化"); break;
    case AlarmLevel::Warning: eventName = QStringLiteral("电机温度偏高"); break;
    case AlarmLevel::Critical: eventName = QStringLiteral("安全联锁触发"); break;
    }

    // 选音规则：同一等级有多个音频时，选择 id 最大（最晚入库）的一条。
    // 这样用户刚导入的自定义告警音会优先生效，便于验证。
    const AlarmSound *selected = nullptr;
    for (const AlarmSound &sound : sounds_) {
        if (sound.level == level && (!selected || sound.id > selected->id)) {
            selected = &sound;
        }
    }
    if (!selected) {
        // 这个等级没有配置音频：只记一条日志，不进入播放队列。
        recordLog({QDateTime::currentDateTime(), eventName, QStringLiteral("未配置"),
                   level, QStringLiteral("未播报：没有此等级的告警音")});
        window_.showNotice(QStringLiteral("请给「%1」等级配置告警音。").arg(levelLabel(level)));
        return;
    }

    const PlaybackItem item{*selected, eventName};
    // enqueue() 是 worker 的槽，必须在播放线程执行，所以用 invokeMethod 投递。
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
    // 日志有两条去向：界面列表（立即显示）和数据库（重启后可恢复）。
    window_.addLog(entry);
    if (!database_.appendLog(entry)) {
        showDatabaseError(QStringLiteral("保存播报日志"));
    }
}

void AlarmController::showDatabaseError(const QString &action)
{
    window_.showNotice(QStringLiteral("%1失败：%2").arg(action, database_.lastError()));
}

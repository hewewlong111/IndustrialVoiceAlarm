// =============================================================================
// PlaybackWorker.cpp —— 播放线程的核心实现
//
// 这个文件是整个项目最值得反复读的部分。建议按以下顺序理解：
//   initialize()      媒体对象在哪个线程创建
//   enqueue()         新告警如何进入队列 / 静默如何处理
//   dispatch()        核心状态机：现在该播谁？要不要抢占？要不要等静默结束？
//   nextIndex()       优先级模式如何选下一条
//   startItem()       本地文件与 qrc 资源路径如何区分
//   deferFinished()   为什么播放结束要“延迟一步”再处理
//   suspend/finish    被打断和正常结束分别怎么回到队列
// =============================================================================
#include "PlaybackWorker.h"

#include <QAudioOutput>
#include <QDateTime>
#include <QFileInfo>
#include <QMediaPlayer>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <utility>

namespace {
// 把告警等级转成可比较的优先级数字（1 提示 < 2 预警 < 3 严重）。
int priorityOf(const PlaybackItem &item)
{
    return static_cast<int>(item.sound.level);
}
}

void PlaybackWorker::initialize()
{
    // 断言当前确实在 worker 所属的播放线程，防止误在主线程创建媒体对象。
    Q_ASSERT(QThread::currentThread() == thread());
    if (m_player)
        return;  // 已经初始化过

    // 媒体对象在工作线程创建，因此它们的信号也会在播放线程触发。
    // parent 设为 this，worker 被 deleteLater 时它们会一起释放。
    // 媒体对象在工作线程启动后创建，定时器与媒体播放器都由该线程驱动。
    m_audio = new QAudioOutput(this);
    m_player = new QMediaPlayer(this);
    m_player->setAudioOutput(m_audio);
    m_audio->setVolume(m_settings.volume / 100.0f);  // QAudioOutput 音量是 0.0~1.0

    // ---- 监听播放器状态，转换成界面需要的信号 ----
    connect(m_player, &QMediaPlayer::playbackStateChanged, this,
            [this](QMediaPlayer::PlaybackState state) {
        if (!m_current)
            return;
        // 从“加载中”进入“真正播放”时只记一次“开始播报/开始试听”，避免重复日志。
        if (state == QMediaPlayer::PlayingState && !m_started) {
            m_started = true;
            writeLog(*m_current, m_preview ? QStringLiteral("开始试听") : QStringLiteral("开始播报"));
        }
        publishState();
    });
    connect(m_player, &QMediaPlayer::positionChanged, this, [this](qint64 position) {
        if (m_current)
            emit progressChanged(position, m_player->duration());
    });
    connect(m_player, &QMediaPlayer::durationChanged, this, [this](qint64 duration) {
        if (m_current)
            emit progressChanged(m_player->position(), duration);
    });
    connect(m_player, &QMediaPlayer::mediaStatusChanged, this,
            [this](QMediaPlayer::MediaStatus status) {
        // EndOfMedia 表示自然播放结束；交给 deferFinished 统一处理。
        if (status == QMediaPlayer::EndOfMedia)
            deferFinished(m_preview ? QStringLiteral("试听完成") : QStringLiteral("播报完成"), true);
    });
    connect(m_player, &QMediaPlayer::errorOccurred, this,
            [this](QMediaPlayer::Error, const QString &message) {
        deferFinished(QStringLiteral("播放失败：%1").arg(message));
    });

    // 静默时段可能在不操作界面的情况下自行开始/结束，所以每秒检查一次。
    m_quietTimer = new QTimer(this);
    m_quietTimer->setInterval(1000);
    connect(m_quietTimer, &QTimer::timeout, this, [this] {
        const bool quiet = isQuietNow(m_settings);
        if (quiet == m_wasQuiet)
            return;  // 状态没变化，不做事
        m_wasQuiet = quiet;
        dispatch();       // 进入静默 -> 暂停；离开静默 -> 继续播
        publishQueue();
    });
    m_quietTimer->start();
    publishState();
}

void PlaybackWorker::applySettings(AppSettings settings)
{
    // 只有“模式变化”或“静默状态变化”才需要重新调度；
    // 单纯改音量不需要打断当前播放。
    const bool quiet = isQuietNow(settings);
    const bool scheduleChanged = m_settings.mode != settings.mode || m_wasQuiet != quiet;
    m_settings = std::move(settings);
    m_wasQuiet = quiet;
    if (!m_player)
        return;  // initialize() 还没跑

    m_audio->setVolume(std::clamp(m_settings.volume, 0, 100) / 100.0f);
    if (!scheduleChanged)
        return;

    const bool hadAlarms = !m_pending.isEmpty() || (m_current && !m_preview);
    dispatch();
    if (hadAlarms)
        publishQueue();
}

void PlaybackWorker::restoreQueue(QList<PlaybackItem> queue)
{
    // 应用重启后，把上次保存的待播队列恢复出来并立即尝试继续播放。
    m_pending = std::move(queue);
    dispatch();
    publishQueue();
}

void PlaybackWorker::enqueue(PlaybackItem item)
{
    // 静默时段内到达的新告警不播放，只记日志。
    // 注意：已经排队的旧告警不会丢，静默结束后会继续处理。
    if (isQuietNow(m_settings)) {
        writeLog(item, QStringLiteral("静默时段，未播报"));
        return;
    }

    m_pending.append(std::move(item));
    dispatch();
    publishQueue();
}

void PlaybackWorker::preview(AlarmSound sound)
{
    if (!m_player || m_shuttingDown)
        return;

    PlaybackItem item{std::move(sound), QStringLiteral("手动试听")};
    // 自动告警优先于手动试听：如果正在播自动告警，拒绝试听。
    if (m_current && !m_preview) {
        writeLog(item, QStringLiteral("告警正在播报，未试听"));
        return;
    }

    // 正在试听另一条时，直接换成本次试听。
    resetCurrent();
    startItem(std::move(item), true);
}

void PlaybackWorker::togglePause()
{
    if (!m_current)
        return;

    // 只在“播放中/已暂停”之间切换；Stopped 状态不处理。
    switch (m_player->playbackState()) {
    case QMediaPlayer::PlayingState:
        m_player->pause();
        break;
    case QMediaPlayer::PausedState:
        m_player->play();
        break;
    case QMediaPlayer::StoppedState:
        break;
    }
}

void PlaybackWorker::stopCurrent()
{
    finishCurrent(m_preview ? QStringLiteral("已停止试听") : QStringLiteral("已停止播报"));
}

void PlaybackWorker::seek(qint64 position)
{
    // 只有媒体支持跳转时才允许 seek（部分流媒体不支持）。
    if (m_current && m_player->isSeekable())
        m_player->setPosition(std::clamp(position, qint64{0}, m_player->duration()));
}

void PlaybackWorker::updateSound(AlarmSound sound)
{
    // 音库里的条目被编辑后，同步更新待播队列里所有引用它的条目。
    for (auto &item : m_pending) {
        if (item.sound.id == sound.id)
            item.sound = sound;
    }
    dispatch();
    publishQueue();
}

void PlaybackWorker::removeSound(qint64 id)
{
    // 先清理等待队列。
    m_pending.removeIf([id](const PlaybackItem &item) { return item.sound.id == id; });
    // 如果正在播的就是被删除的音频，立即取消。
    if (m_current && m_current->sound.id == id) {
        finishCurrent(QStringLiteral("告警音已删除，播放取消"));
        return;
    }
    dispatch();
    publishQueue();
}

void PlaybackWorker::shutdown()
{
    // 析构前由 AlarmController 以 BlockingQueuedConnection 调用，确保在本线程执行。
    m_shuttingDown = true;
    if (m_quietTimer)
        m_quietTimer->stop();
    resetCurrent();
}

void PlaybackWorker::dispatch()
{
    if (!m_player || m_shuttingDown)
        return;

    // ---- 情况 1：静默时段 ----
    if (isQuietNow(m_settings)) {
        // 正在播自动告警 -> 暂停并放回队首，等静默结束从头重播。
        // 手动试听不受静默限制。
        if (m_current && !m_preview)
            suspendCurrent(QStringLiteral("进入静默时段，等待重播"));
        if (!m_current)
            publishState();
        return;
    }

    // ---- 情况 2：没有待播任务 ----
    if (m_pending.isEmpty()) {
        if (!m_current)
            publishState();
        return;
    }

    // ---- 情况 3：已有正在播的条目 ----
    if (m_current) {
        if (m_preview) {
            // 自动告警到达时，立即结束试听，把播放机会让给告警。
            writeLog(*m_current, QStringLiteral("自动告警到达，试听结束"));
            resetCurrent();
        } else if (m_settings.mode == PlaybackMode::Priority
                   && priorityOf(m_pending.at(nextIndex())) > priorityOf(*m_current)) {
            // 优先级模式：待播里有更高等级 -> 打断当前，放回队首稍后重播。
            suspendCurrent(QStringLiteral("被更高等级告警打断，等待重播"));
        } else {
            // 当前还在播，且不需要抢占，就等它播完。
            return;
        }
    }

    // ---- 情况 4：可以开始下一条 ----
    startItem(m_pending.takeAt(nextIndex()), false);
}

qsizetype PlaybackWorker::nextIndex() const
{
    // 顺序/循环模式：永远取队首。
    if (m_settings.mode != PlaybackMode::Priority)
        return 0;

    // 优先级模式：找出等级最高的一条。
    // 待播列表保留入队顺序，同级告警始终取先到的那一条。
    qsizetype next = 0;
    for (qsizetype index = 1; index < m_pending.size(); ++index) {
        if (priorityOf(m_pending.at(index)) > priorityOf(m_pending.at(next)))
            next = index;
    }
    return next;
}

void PlaybackWorker::startItem(PlaybackItem item, bool preview)
{
    ++m_attempt;  // 新一次播放，让之前未处理的媒体回调失效
    m_current = std::move(item);
    m_preview = preview;
    m_started = false;
    publishState();

    const QString &path = m_current->sound.path;
    // 文件可能被别人移走/删除，先检查，避免播放器报更难懂的错。
    if (path.isEmpty() || !QFileInfo(path).isFile()) {
        deferFinished(QStringLiteral("播放失败：找不到音频文件"));
        return;
    }

    // 两种路径来源：
    //   ":/audio/xxx.wav" -> 编译进 exe 的 Qt 资源，URL 前缀是 qrc
    //   其他               -> 本地磁盘文件，用绝对路径转成 file:// URL
    const QUrl source = path.startsWith(QStringLiteral(":/"))
        ? QUrl(QStringLiteral("qrc") + path)
        : QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath());

    m_player->setSource(source);
    m_player->play();
}

void PlaybackWorker::deferFinished(const QString &result, bool reachedEnd)
{
    if (!m_current)
        return;

    // 为什么用 QTimer::singleShot(0) 延迟到下一轮事件循环？
    // 因为 mediaStatusChanged / errorOccurred 可能是在 setSource() 或 stop() 内部
    // 同步发出的。如果此时立刻切换音频，会在媒体对象的回调里再次操作它，容易出问题。
    // 延迟一步可以让当前回调安全退出，再执行切换。
    const quint64 attempt = m_attempt;
    QTimer::singleShot(0, this, [this, attempt, result, reachedEnd] {
        // 期间如果已经开始了别的播放（attempt 变了），这个旧回调就作废。
        if (attempt != m_attempt)
            return;

        // 单条循环模式：自然播放结束后，从头再播同一条。
        // 每次播完都重新检查静默状态，切模式时也能及时接上。
        if (reachedEnd && !m_preview && m_settings.mode == PlaybackMode::Repeat) {
            if (isQuietNow(m_settings)) {
                dispatch();
                publishQueue();
            } else {
                m_player->setPosition(0);
                m_player->play();
            }
            return;
        }

        finishCurrent(result);
    });
}

void PlaybackWorker::finishCurrent(const QString &result)
{
    if (!m_current)
        return;
    writeLog(*m_current, result);
    resetCurrent();
    dispatch();       // 继续播下一条
    publishQueue();
}

void PlaybackWorker::suspendCurrent(const QString &reason)
{
    writeLog(*m_current, reason);
    // 插队或静默结束后从头播报，确保之前被打断的提示完整播放。
    // 放回队首而不是原来的位置：被打断的条目优先级更高，应尽快补播。
    m_pending.prepend(*m_current);
    resetCurrent();
}

void PlaybackWorker::resetCurrent()
{
    if (!m_current)
        return;
    m_current.reset();
    m_preview = false;
    ++m_attempt;  // 让还在路上的旧媒体回调失效
    m_player->stop();
    m_player->setSource(QUrl());  // 释放对文件的占用
    emit progressChanged(0, 0);
}

void PlaybackWorker::publishQueue()
{
    // 对界面/数据库来说，“当前正在播的”也算队列的第一条，
    // 这样重启后能把没播完的告警重新排上。手动试听不算。
    QList<PlaybackItem> queue = m_pending;
    if (m_current && !m_preview)
        queue.prepend(*m_current);
    emit queueChanged(queue);
}

void PlaybackWorker::publishState()
{
    if (!m_current) {
        // 没有当前条目时，状态只有“静默时段”或“等待告警”。
        const QString message = isQuietNow(m_settings)
            ? QStringLiteral("静默时段")
            : QStringLiteral("等待告警");
        emit stateChanged(message, QString(), false, false);
        return;
    }

    const bool playing = m_player->playbackState() == QMediaPlayer::PlayingState;
    const bool paused = m_player->playbackState() == QMediaPlayer::PausedState;
    QString message = QStringLiteral("正在加载音频");
    if (paused)
        message = QStringLiteral("已暂停");
    else if (playing)
        message = m_preview ? QStringLiteral("正在试听") : QStringLiteral("正在播报");

    emit stateChanged(message, m_current->sound.name, playing, paused);
}

void PlaybackWorker::writeLog(const PlaybackItem &item, const QString &result)
{
    // 不直接碰数据库，只发信号；主线程的 AlarmController 负责落库。
    emit logAdded(LogEntry{
        QDateTime::currentDateTime(),
        item.eventName,
        item.sound.name,
        item.sound.level,
        result,
    });
}

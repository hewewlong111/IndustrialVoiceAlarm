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
int priorityOf(const PlaybackItem &item)
{
    return static_cast<int>(item.sound.level);
}
}

void PlaybackWorker::initialize()
{
    Q_ASSERT(QThread::currentThread() == thread());
    if (m_player)
        return;

    // 媒体对象在工作线程启动后创建，定时器与媒体播放器都由该线程驱动。
    m_audio = new QAudioOutput(this);
    m_player = new QMediaPlayer(this);
    m_player->setAudioOutput(m_audio);
    m_audio->setVolume(m_settings.volume / 100.0f);

    connect(m_player, &QMediaPlayer::playbackStateChanged, this,
            [this](QMediaPlayer::PlaybackState state) {
        if (!m_current)
            return;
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
        if (status == QMediaPlayer::EndOfMedia)
            deferFinished(m_preview ? QStringLiteral("试听完成") : QStringLiteral("播报完成"), true);
    });
    connect(m_player, &QMediaPlayer::errorOccurred, this,
            [this](QMediaPlayer::Error, const QString &message) {
        deferFinished(QStringLiteral("播放失败：%1").arg(message));
    });

    m_quietTimer = new QTimer(this);
    m_quietTimer->setInterval(1000);
    connect(m_quietTimer, &QTimer::timeout, this, [this] {
        const bool quiet = isQuietNow(m_settings);
        if (quiet == m_wasQuiet)
            return;
        m_wasQuiet = quiet;
        dispatch();
        publishQueue();
    });
    m_quietTimer->start();
    publishState();
}

void PlaybackWorker::applySettings(AppSettings settings)
{
    const bool quiet = isQuietNow(settings);
    const bool scheduleChanged = m_settings.mode != settings.mode || m_wasQuiet != quiet;
    m_settings = std::move(settings);
    m_wasQuiet = quiet;
    if (!m_player)
        return;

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
    m_pending = std::move(queue);
    dispatch();
    publishQueue();
}

void PlaybackWorker::enqueue(PlaybackItem item)
{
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
    if (m_current && !m_preview) {
        writeLog(item, QStringLiteral("告警正在播报，未试听"));
        return;
    }

    resetCurrent();
    startItem(std::move(item), true);
}

void PlaybackWorker::togglePause()
{
    if (!m_current)
        return;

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
    if (m_current && m_player->isSeekable())
        m_player->setPosition(std::clamp(position, qint64{0}, m_player->duration()));
}

void PlaybackWorker::updateSound(AlarmSound sound)
{
    for (auto &item : m_pending) {
        if (item.sound.id == sound.id)
            item.sound = sound;
    }
    dispatch();
    publishQueue();
}

void PlaybackWorker::removeSound(qint64 id)
{
    m_pending.removeIf([id](const PlaybackItem &item) { return item.sound.id == id; });
    if (m_current && m_current->sound.id == id) {
        finishCurrent(QStringLiteral("告警音已删除，播放取消"));
        return;
    }
    dispatch();
    publishQueue();
}

void PlaybackWorker::shutdown()
{
    m_shuttingDown = true;
    if (m_quietTimer)
        m_quietTimer->stop();
    resetCurrent();
}

void PlaybackWorker::dispatch()
{
    if (!m_player || m_shuttingDown)
        return;

    if (isQuietNow(m_settings)) {
        if (m_current && !m_preview)
            suspendCurrent(QStringLiteral("进入静默时段，等待重播"));
        if (!m_current)
            publishState();
        return;
    }

    if (m_pending.isEmpty()) {
        if (!m_current)
            publishState();
        return;
    }

    if (m_current) {
        if (m_preview) {
            writeLog(*m_current, QStringLiteral("自动告警到达，试听结束"));
            resetCurrent();
        } else if (m_settings.mode == PlaybackMode::Priority
                   && priorityOf(m_pending.at(nextIndex())) > priorityOf(*m_current)) {
            suspendCurrent(QStringLiteral("被更高等级告警打断，等待重播"));
        } else {
            return;
        }
    }

    startItem(m_pending.takeAt(nextIndex()), false);
}

qsizetype PlaybackWorker::nextIndex() const
{
    if (m_settings.mode != PlaybackMode::Priority)
        return 0;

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
    ++m_attempt;
    m_current = std::move(item);
    m_preview = preview;
    m_started = false;
    publishState();

    const QString &path = m_current->sound.path;
    if (path.isEmpty() || !QFileInfo(path).isFile()) {
        deferFinished(QStringLiteral("播放失败：找不到音频文件"));
        return;
    }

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

    // 媒体信号可能在 setSource 或 stop 内部发出，退出回调后再切换音频。
    const quint64 attempt = m_attempt;
    QTimer::singleShot(0, this, [this, attempt, result, reachedEnd] {
        if (attempt != m_attempt)
            return;

        // 每次播完后再判断当前模式，切换模式时可以让下一条告警及时接上。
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
    dispatch();
    publishQueue();
}

void PlaybackWorker::suspendCurrent(const QString &reason)
{
    writeLog(*m_current, reason);
    // 插队或静默结束后从头播报，确保之前被打断的提示完整播放。
    m_pending.prepend(*m_current);
    resetCurrent();
}

void PlaybackWorker::resetCurrent()
{
    if (!m_current)
        return;
    m_current.reset();
    m_preview = false;
    ++m_attempt;
    m_player->stop();
    m_player->setSource(QUrl());
    emit progressChanged(0, 0);
}

void PlaybackWorker::publishQueue()
{
    QList<PlaybackItem> queue = m_pending;
    if (m_current && !m_preview)
        queue.prepend(*m_current);
    emit queueChanged(queue);
}

void PlaybackWorker::publishState()
{
    if (!m_current) {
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
    emit logAdded(LogEntry{
        QDateTime::currentDateTime(),
        item.eventName,
        item.sound.name,
        item.sound.level,
        result,
    });
}

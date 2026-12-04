#pragma once

#include "Models.h"

#include <QList>
#include <QObject>

#include <optional>

class QAudioOutput;
class QMediaPlayer;
class QTimer;

class PlaybackWorker : public QObject
{
    Q_OBJECT

public slots:
    void initialize();
    void applySettings(AppSettings settings);
    void restoreQueue(QList<PlaybackItem> queue);
    void enqueue(PlaybackItem item);
    void preview(AlarmSound sound);
    void togglePause();
    void stopCurrent();
    void seek(qint64 position);
    void updateSound(AlarmSound sound);
    void removeSound(qint64 id);
    void shutdown();

signals:
    void queueChanged(QList<PlaybackItem> recoveryQueue);
    void stateChanged(QString message, QString currentName, bool playing, bool paused);
    void progressChanged(qint64 position, qint64 duration);
    void logAdded(LogEntry entry);

private:
    void dispatch();
    qsizetype nextIndex() const;
    void startItem(PlaybackItem item, bool preview);
    void deferFinished(const QString &result, bool reachedEnd = false);
    void finishCurrent(const QString &result);
    void suspendCurrent(const QString &reason);
    void resetCurrent();
    void publishQueue();
    void publishState();
    void writeLog(const PlaybackItem &item, const QString &result);

    QMediaPlayer *m_player = nullptr;
    QAudioOutput *m_audio = nullptr;
    QTimer *m_quietTimer = nullptr;
    AppSettings m_settings;
    QList<PlaybackItem> m_pending;
    std::optional<PlaybackItem> m_current;
    quint64 m_attempt = 0;
    bool m_preview = false;
    bool m_started = false;
    bool m_wasQuiet = false;
    bool m_shuttingDown = false;
};

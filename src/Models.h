#pragma once

#include <QDateTime>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QTime>

enum class AlarmLevel : int { Info = 1, Warning = 2, Critical = 3 };
enum class PlaybackMode : int { Fifo = 0, Priority = 1, Repeat = 2 };

struct AlarmSound {
    qint64 id = 0;
    QString name;
    QString path;
    AlarmLevel level = AlarmLevel::Info;
};

struct PlaybackItem {
    AlarmSound sound;
    QString eventName;
};

struct AppSettings {
    int volume = 70;
    PlaybackMode mode = PlaybackMode::Priority;
    bool quietEnabled = false;
    QTime quietStart{22, 0};
    QTime quietEnd{7, 0};
};

struct LogEntry {
    QDateTime time;
    QString eventName;
    QString soundName;
    AlarmLevel level = AlarmLevel::Info;
    QString result;
};

inline QString levelLabel(AlarmLevel level)
{
    switch (level) {
    case AlarmLevel::Info: return QStringLiteral("提示");
    case AlarmLevel::Warning: return QStringLiteral("预警");
    case AlarmLevel::Critical: return QStringLiteral("严重");
    }
    return {};
}

inline QString modeLabel(PlaybackMode mode)
{
    switch (mode) {
    case PlaybackMode::Fifo: return QStringLiteral("顺序播报");
    case PlaybackMode::Priority: return QStringLiteral("优先级播报");
    case PlaybackMode::Repeat: return QStringLiteral("单条循环");
    }
    return {};
}

inline bool isQuietNow(const AppSettings &settings, QTime now = QTime::currentTime())
{
    if (!settings.quietEnabled || settings.quietStart == settings.quietEnd) {
        return false;
    }
    // 同一天用交集，跨午夜用并集。结束时刻可以立即播报。
    if (settings.quietStart < settings.quietEnd) {
        return now >= settings.quietStart && now < settings.quietEnd;
    }
    return now >= settings.quietStart || now < settings.quietEnd;
}

Q_DECLARE_METATYPE(AlarmLevel)
Q_DECLARE_METATYPE(PlaybackMode)
Q_DECLARE_METATYPE(AlarmSound)
Q_DECLARE_METATYPE(PlaybackItem)
Q_DECLARE_METATYPE(AppSettings)
Q_DECLARE_METATYPE(LogEntry)

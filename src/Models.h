// =============================================================================
// Models.h —— 全项目共用的数据模型
//
// 这个文件不包含任何界面或播放逻辑，只定义“数据长什么样”：
//   - 告警等级、播放模式两个枚举
//   - 音库条目、待播任务、应用设置、日志四条数据结构
//   - 两个把枚举转成中文的辅助函数
//   - 判断当前是否处于静默时段的辅助函数
//
// 界面层、控制层、播放线程、数据库层都包含这个头文件，
// 因此它是理解整个项目的数据基础。
// =============================================================================
#pragma once

#include <QDateTime>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QTime>

// 告警等级。数值 1/2/3 会原样存进 SQLite 的 level 列，所以不要随意改数字。
// enum class 是“强类型枚举”：必须写 AlarmLevel::Info，不能隐式当整数用，
// 需要转整数时要显式 static_cast<int>()。
enum class AlarmLevel : int { Info = 1, Warning = 2, Critical = 3 };

// 播放模式。0/1/2 同样会存进数据库的 mode 列，顺序有含义。
//   Fifo     = 顺序播报：严格按到达顺序
//   Priority = 优先级播报：高等级先播，同级按到达顺序
//   Repeat   = 单条循环：当前这条播完从头再播，直到用户停止
enum class PlaybackMode : int { Fifo = 0, Priority = 1, Repeat = 2 };

// 音库中的一条告警音。
// id 是数据库主键；0 表示“还没入库”的临时对象。
struct AlarmSound {
    qint64 id = 0;
    QString name;
    QString path;  // 绝对文件路径，或 Qt 资源路径（如 :/audio/info.wav）
    AlarmLevel level = AlarmLevel::Info;
};

// 一次待播任务 = “哪首音频” + “由什么事件触发”。
// 同一首音频可以被不同事件重复使用，所以 sound 和 eventName 要分开存。
struct PlaybackItem {
    AlarmSound sound;
    QString eventName;
};

// 应用设置。它作为一个整体值，在界面、数据库、播放线程之间传递。
// 这样线程之间只需要传一个对象，不用分别传音量、模式、静默时间。
struct AppSettings {
    int volume = 70;            // 音量 0~100
    PlaybackMode mode = PlaybackMode::Priority;
    bool quietEnabled = false;  // 是否启用静默时段
    QTime quietStart{22, 0};    // 默认静默 22:00 到次日 07:00
    QTime quietEnd{7, 0};
};

// 一条播报日志。
// time 在界面显示时用本地时间，写数据库时统一转成 UTC，避免时区问题。
struct LogEntry {
    QDateTime time;
    QString eventName;
    QString soundName;
    AlarmLevel level = AlarmLevel::Info;
    QString result;  // 开始播报 / 播报完成 / 被更高等级打断 / 静默未播 ……
};

// 把枚举翻译成界面上的中文。
// inline 表示每个包含本头文件的 .cpp 都能直接使用这份实现，
// 不需要再额外链接一个 Models.cpp。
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

// 判断“现在”是否处于静默时段。
// 规则：
//   1. 未启用静默，或开始时间 == 结束时间 —— 视为不静默（直接返回 false）。
//   2. 开始 < 结束（例如 09:00~17:00）—— 同一天内取区间 [start, end)。
//   3. 开始 > 结束（例如 22:00~07:00）—— 跨午夜，取两段并集：
//      now >= 22:00 或 now < 07:00。
// 注意结束时刻是“不包含”的，所以 07:00 整点已经可以正常播报。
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

// Q_DECLARE_METATYPE 让这些自定义类型可以装进 QVariant。
// 这是跨线程“队列连接”（Qt::QueuedConnection）的前提：
// 工作线程 emit 信号时，参数会被复制进事件队列，主线程稍后再取出来。
// 光声明还不够，AlarmController::start() 里还会用 qRegisterMetaType() 注册，
// 这样运行时才能按名字创建这些类型。
Q_DECLARE_METATYPE(AlarmLevel)
Q_DECLARE_METATYPE(PlaybackMode)
Q_DECLARE_METATYPE(AlarmSound)
Q_DECLARE_METATYPE(PlaybackItem)
Q_DECLARE_METATYPE(AppSettings)
Q_DECLARE_METATYPE(LogEntry)

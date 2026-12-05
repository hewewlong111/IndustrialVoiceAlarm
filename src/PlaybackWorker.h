// =============================================================================
// PlaybackWorker.h —— 播放工作线程（业务核心）
//
// 这个对象被 AlarmController 用 moveToThread() 放到独立的播放线程里。
// 因此：
//   - 它的成员函数（槽）都在播放线程执行，不能直接操作界面控件。
//   - QMediaPlayer / QAudioOutput / QTimer 都在 initialize() 里创建，
//     也就是“在线程启动之后”创建，保证它们归属播放线程。
//   - 播放状态、进度、队列快照、日志都通过 signals 发回主线程，
//     由 AlarmController 用队列连接接收。
//
// 核心状态机由三个成员表示：
//   m_current : 当前正在播放的条目（可能为空）
//   m_pending : 等待播放的队列（按入队顺序保存）
//   m_preview : 当前播放的是“手动试听”还是“自动告警”
//
// 一次播放的典型流程：
//   enqueue() -> dispatch() 选出一条 -> startItem() -> 播放结束
//   -> finishCurrent() -> dispatch() 继续下一条
// =============================================================================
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
    // 这些槽由主线程通过信号/排队调用触发，但函数体在播放线程执行。
    void initialize();                              // 创建媒体对象和静默检查定时器
    void applySettings(AppSettings settings);       // 应用音量/模式/静默时间变化
    void restoreQueue(QList<PlaybackItem> queue);   // 恢复上次未播完的队列
    void enqueue(PlaybackItem item);                // 新告警入队
    void preview(AlarmSound sound);                 // 手动试听
    void togglePause();                             // 暂停/继续
    void stopCurrent();                             // 停止当前播放
    void seek(qint64 position);                     // 跳转到指定毫秒位置
    void updateSound(AlarmSound sound);             // 音库条目被编辑后同步队列
    void removeSound(qint64 id);                    // 音库条目被删除后清理队列
    void shutdown();                                // 退出前停止播放器、停掉定时器

signals:
    // 发回主线程的信号（跨越线程边界）。
    // recoveryQueue 是“当前 + 待播”的完整快照，用于持久化和界面显示。
    void queueChanged(QList<PlaybackItem> recoveryQueue);
    void stateChanged(QString message, QString currentName, bool playing, bool paused);
    void progressChanged(qint64 position, qint64 duration);
    void logAdded(LogEntry entry);

private:
    // ---- 内部状态机 ----
    void dispatch();                          // 决定下一步播什么（核心函数）
    qsizetype nextIndex() const;              // 按当前模式选出下一条在 m_pending 中的下标
    void startItem(PlaybackItem item, bool preview);  // 真正开始播放一条
    void deferFinished(const QString &result, bool reachedEnd = false);
    void finishCurrent(const QString &result); // 正常结束当前条目并继续下一条
    void suspendCurrent(const QString &reason); // 被打断/进入静默：放回队首，稍后重播
    void resetCurrent();                       // 清空当前条目并停止播放器
    void publishQueue();                       // emit queueChanged
    void publishState();                       // emit stateChanged
    void writeLog(const PlaybackItem &item, const QString &result); // emit logAdded

    // ---- 媒体对象：initialize() 在播放线程里创建，parent 是本对象 ----
    QMediaPlayer *m_player = nullptr;
    QAudioOutput *m_audio = nullptr;
    QTimer *m_quietTimer = nullptr;  // 每秒检查一次是否进入/离开静默时段

    // ---- 业务状态 ----
    AppSettings m_settings;
    QList<PlaybackItem> m_pending;             // 待播队列（不含正在播的那条）
    std::optional<PlaybackItem> m_current;     // 当前条目；用 optional 表示“可能没有”
    quint64 m_attempt = 0;                     // 播放代次，用来忽略过期的媒体回调
    bool m_preview = false;                    // 当前是否为手动试听
    bool m_started = false;                    // 是否已经真正进入 Playing 状态（用于只记一次日志）
    bool m_wasQuiet = false;                   // 上一秒是否处于静默，用于检测边界
    bool m_shuttingDown = false;               // 正在退出，忽略新的播放请求
};

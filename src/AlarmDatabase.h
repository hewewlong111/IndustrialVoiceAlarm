// =============================================================================
// AlarmDatabase.h —— 持久化层（SQLite）
//
// 负责 4 类数据的读写：
//   alarm_sounds   音库（名称、路径、等级）
//   settings       音量、播放模式、静默设置（永远只有 id=1 这一行）
//   playback_queue 待播队列快照（应用重启后恢复）
//   playback_logs  播报日志
//
// 重要约束：
//   - 这个对象和它内部的 QSqlDatabase 连接只能在 GUI 主线程使用。
//     SQLite 连接不是线程安全的；播放线程只通过信号把数据交回主线程再落库。
//   - 每个 AlarmDatabase 实例使用独立的连接名，避免多个实例互相干扰。
//   - 所有写操作尽量使用 prepared statement（? 占位符 + bindValue），
//     既安全（防 SQL 注入）又高效。
// =============================================================================
#pragma once

#include "Models.h"

#include <QList>
#include <QSqlDatabase>
#include <QString>

#include <functional>

class QSqlError;

// Keep this object and its SQLite connection on the GUI thread.
class AlarmDatabase
{
public:
    AlarmDatabase();
    ~AlarmDatabase();

    // 禁止拷贝：QSqlDatabase 连接是“有身份”的资源，复制会导致关闭/移除混乱。
    AlarmDatabase(const AlarmDatabase &) = delete;
    AlarmDatabase &operator=(const AlarmDatabase &) = delete;

    // 打开数据库文件，并确保表结构存在（必要时建表 + 写入内置数据）。
    bool open(const QString &filePath);
    QString lastError() const;

    // ---- 读 ----
    bool readSounds(QList<AlarmSound> &sounds);   // 按 id 升序读取音库
    bool readSettings(AppSettings &settings);     // 读取唯一一行设置
    bool readQueue(QList<PlaybackItem> &items);   // 关联音库读取队列
    bool readLogs(QList<LogEntry> &logs);         // 按时间倒序读取日志

    // ---- 写 ----
    bool insertSounds(const QList<AlarmSound> &sounds);  // 批量插入（事务）
    bool updateSound(const AlarmSound &sound);           // 修改单条
    bool deleteSound(qint64 soundId);                    // 删除单条（队列会级联删除）
    bool saveSettings(const AppSettings &settings);      // 更新唯一一行设置
    bool saveQueue(const QList<PlaybackItem> &items);    // 覆盖保存整个队列快照（事务）
    bool appendLog(const LogEntry &log);                 // 追加一条日志

private:
    bool initializeSchema();  // 建表、写内置音频/默认设置、打版本号
    bool execSql(const QString &statement);  // 执行不需要参数的 SQL
    // 把一组写操作包进事务：全部成功才 commit，否则 rollback。
    bool inTransaction(const std::function<bool()> &write);
    bool fail(const QSqlError &error);  // 记录错误信息并返回 false

    QString connectionName_;  // 本实例独有的 Qt SQL 连接名
    QSqlDatabase database_;
    QString lastError_;
};

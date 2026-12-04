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

    AlarmDatabase(const AlarmDatabase &) = delete;
    AlarmDatabase &operator=(const AlarmDatabase &) = delete;

    bool open(const QString &filePath);
    QString lastError() const;

    bool readSounds(QList<AlarmSound> &sounds);
    bool readSettings(AppSettings &settings);
    bool readQueue(QList<PlaybackItem> &items);
    bool readLogs(QList<LogEntry> &logs);

    bool insertSounds(const QList<AlarmSound> &sounds);
    bool updateSound(const AlarmSound &sound);
    bool deleteSound(qint64 soundId);
    bool saveSettings(const AppSettings &settings);
    bool saveQueue(const QList<PlaybackItem> &items);
    bool appendLog(const LogEntry &log);

private:
    bool initializeSchema();
    bool execSql(const QString &statement);
    bool inTransaction(const std::function<bool()> &write);
    bool fail(const QSqlError &error);

    QString connectionName_;
    QSqlDatabase database_;
    QString lastError_;
};

#include "AlarmDatabase.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>

namespace {

AlarmSound readSound(const QSqlQuery &query)
{
    return {query.value(0).toLongLong(),
            query.value(1).toString(),
            query.value(2).toString(),
            static_cast<AlarmLevel>(query.value(3).toInt())};
}

} // namespace

AlarmDatabase::AlarmDatabase()
    : connectionName_(QStringLiteral("industrial-alarms-")
                      + QUuid::createUuid().toString(QUuid::WithoutBraces))
{
}

AlarmDatabase::~AlarmDatabase()
{
    if (database_.isValid()) {
        database_.close();
        // Release our handle before removing the connection from Qt's registry.
        database_ = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName_);
    }
}

bool AlarmDatabase::open(const QString &filePath)
{
    if (!QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"))) {
        lastError_ = QStringLiteral("无法加载 Qt 的 QSQLITE 驱动。");
        return false;
    }

    if (!database_.isValid()) {
        database_ = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName_);
        database_.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=3000"));
    }
    database_.close();
    database_.setDatabaseName(filePath);

    if (!database_.open()) {
        return fail(database_.lastError());
    }

    // SQLite enables foreign-key enforcement per connection.
    return execSql(QStringLiteral("PRAGMA foreign_keys = ON")) && initializeSchema();
}

QString AlarmDatabase::lastError() const
{
    return lastError_;
}

bool AlarmDatabase::initializeSchema()
{
    // A version marker keeps deleted sample sounds from reappearing on restart.
    int version = 0;
    {
        QSqlQuery query(database_);
        if (!query.exec(QStringLiteral("PRAGMA user_version")) || !query.next()) {
            return fail(query.lastError());
        }
        version = query.value(0).toInt();
    }

    if (version == 1) {
        return true;
    }
    if (version != 0) {
        lastError_ = QStringLiteral("数据库版本 %1 无法打开。").arg(version);
        return false;
    }

    return inTransaction([this] {
        const QString statements[] = {
            QStringLiteral(R"(
                CREATE TABLE alarm_sounds (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    name TEXT NOT NULL,
                    path TEXT NOT NULL,
                    level INTEGER NOT NULL CHECK (level BETWEEN 1 AND 3)
                )
            )"),
            QStringLiteral(R"(
                CREATE TABLE settings (
                    id INTEGER PRIMARY KEY CHECK (id = 1),
                    volume INTEGER NOT NULL CHECK (volume BETWEEN 0 AND 100),
                    mode INTEGER NOT NULL CHECK (mode BETWEEN 0 AND 2),
                    quiet_enabled INTEGER NOT NULL CHECK (quiet_enabled IN (0, 1)),
                    quiet_start TEXT NOT NULL,
                    quiet_end TEXT NOT NULL
                )
            )"),
            QStringLiteral(R"(
                CREATE TABLE playback_queue (
                    position INTEGER PRIMARY KEY,
                    sound_id INTEGER NOT NULL REFERENCES alarm_sounds(id) ON DELETE CASCADE,
                    event_name TEXT NOT NULL
                )
            )"),
            QStringLiteral(R"(
                CREATE TABLE playback_logs (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    recorded_at TEXT NOT NULL,
                    event_name TEXT NOT NULL,
                    sound_name TEXT NOT NULL,
                    level INTEGER NOT NULL CHECK (level BETWEEN 1 AND 3),
                    result TEXT NOT NULL
                )
            )"),
            QStringLiteral(R"(
                INSERT INTO alarm_sounds (name, path, level) VALUES
                    ('设备状态提示', ':/audio/info.wav', 1),
                    ('设备运行预警', ':/audio/warning.wav', 2),
                    ('设备严重告警', ':/audio/critical.wav', 3)
            )"),
            QStringLiteral("INSERT INTO settings VALUES (1, 70, 1, 0, '22:00', '07:00')"),
            QStringLiteral("PRAGMA user_version = 1")
        };

        for (const auto &statement : statements) {
            if (!execSql(statement)) {
                return false;
            }
        }
        return true;
    });
}

bool AlarmDatabase::readSounds(QList<AlarmSound> &sounds)
{
    QSqlQuery query(database_);
    if (!query.exec(QStringLiteral("SELECT id, name, path, level FROM alarm_sounds ORDER BY id"))) {
        return fail(query.lastError());
    }

    QList<AlarmSound> rows;
    while (query.next()) {
        rows.append(readSound(query));
    }
    if (query.lastError().isValid()) {
        return fail(query.lastError());
    }

    sounds = rows;
    return true;
}

bool AlarmDatabase::readSettings(AppSettings &settings)
{
    QSqlQuery query(database_);
    if (!query.exec(QStringLiteral(
            "SELECT volume, mode, quiet_enabled, quiet_start, quiet_end FROM settings WHERE id = 1"))) {
        return fail(query.lastError());
    }
    if (!query.next()) {
        if (query.lastError().isValid()) {
            return fail(query.lastError());
        }
        lastError_ = QStringLiteral("数据库缺少系统设置。");
        return false;
    }

    settings.volume = query.value(0).toInt();
    settings.mode = static_cast<PlaybackMode>(query.value(1).toInt());
    settings.quietEnabled = query.value(2).toBool();
    settings.quietStart = QTime::fromString(query.value(3).toString(), QStringLiteral("HH:mm"));
    settings.quietEnd = QTime::fromString(query.value(4).toString(), QStringLiteral("HH:mm"));
    return true;
}

bool AlarmDatabase::readQueue(QList<PlaybackItem> &items)
{
    QSqlQuery query(database_);
    if (!query.exec(QStringLiteral(R"(
        SELECT sound.id, sound.name, sound.path, sound.level, queue.event_name
        FROM playback_queue AS queue
        JOIN alarm_sounds AS sound ON sound.id = queue.sound_id
        ORDER BY queue.position
    )"))) {
        return fail(query.lastError());
    }

    QList<PlaybackItem> rows;
    while (query.next()) {
        rows.append(PlaybackItem{readSound(query), query.value(4).toString()});
    }
    if (query.lastError().isValid()) {
        return fail(query.lastError());
    }

    items = rows;
    return true;
}

bool AlarmDatabase::readLogs(QList<LogEntry> &logs)
{
    QSqlQuery query(database_);
    if (!query.exec(QStringLiteral(R"(
        SELECT recorded_at, event_name, sound_name, level, result
        FROM playback_logs
        ORDER BY id DESC
    )"))) {
        return fail(query.lastError());
    }

    QList<LogEntry> rows;
    while (query.next()) {
        rows.append(LogEntry{QDateTime::fromString(query.value(0).toString(), Qt::ISODateWithMs).toLocalTime(),
                             query.value(1).toString(),
                             query.value(2).toString(),
                             static_cast<AlarmLevel>(query.value(3).toInt()),
                             query.value(4).toString()});
    }
    if (query.lastError().isValid()) {
        return fail(query.lastError());
    }

    logs = rows;
    return true;
}

bool AlarmDatabase::insertSounds(const QList<AlarmSound> &sounds)
{
    if (sounds.isEmpty()) {
        return true;
    }

    return inTransaction([this, &sounds] {
        QSqlQuery query(database_);
        if (!query.prepare(QStringLiteral("INSERT INTO alarm_sounds (name, path, level) VALUES (?, ?, ?)"))) {
            return fail(query.lastError());
        }

        for (const auto &sound : sounds) {
            query.bindValue(0, sound.name);
            query.bindValue(1, sound.path);
            query.bindValue(2, static_cast<int>(sound.level));
            if (!query.exec()) {
                return fail(query.lastError());
            }
        }
        return true;
    });
}

bool AlarmDatabase::updateSound(const AlarmSound &sound)
{
    QSqlQuery query(database_);
    if (!query.prepare(QStringLiteral("UPDATE alarm_sounds SET name = ?, path = ?, level = ? WHERE id = ?"))) {
        return fail(query.lastError());
    }
    query.addBindValue(sound.name);
    query.addBindValue(sound.path);
    query.addBindValue(static_cast<int>(sound.level));
    query.addBindValue(sound.id);
    return query.exec() || fail(query.lastError());
}

bool AlarmDatabase::deleteSound(qint64 soundId)
{
    QSqlQuery query(database_);
    if (!query.prepare(QStringLiteral("DELETE FROM alarm_sounds WHERE id = ?"))) {
        return fail(query.lastError());
    }
    query.addBindValue(soundId);
    return query.exec() || fail(query.lastError());
}

bool AlarmDatabase::saveSettings(const AppSettings &settings)
{
    QSqlQuery query(database_);
    if (!query.prepare(QStringLiteral(R"(
        UPDATE settings
        SET volume = ?, mode = ?, quiet_enabled = ?, quiet_start = ?, quiet_end = ?
        WHERE id = 1
    )"))) {
        return fail(query.lastError());
    }
    query.addBindValue(settings.volume);
    query.addBindValue(static_cast<int>(settings.mode));
    query.addBindValue(static_cast<int>(settings.quietEnabled));
    query.addBindValue(settings.quietStart.toString(QStringLiteral("HH:mm")));
    query.addBindValue(settings.quietEnd.toString(QStringLiteral("HH:mm")));
    return query.exec() || fail(query.lastError());
}

bool AlarmDatabase::saveQueue(const QList<PlaybackItem> &items)
{
    return inTransaction([this, &items] {
        if (!execSql(QStringLiteral("DELETE FROM playback_queue"))) {
            return false;
        }

        QSqlQuery query(database_);
        if (!query.prepare(QStringLiteral(
                "INSERT INTO playback_queue (position, sound_id, event_name) VALUES (?, ?, COALESCE(?, ''))"))) {
            return fail(query.lastError());
        }
        for (qsizetype index = 0; index < items.size(); ++index) {
            const auto &item = items.at(index);
            query.bindValue(0, static_cast<qint64>(index));
            query.bindValue(1, item.sound.id);
            query.bindValue(2, item.eventName);
            if (!query.exec()) {
                return fail(query.lastError());
            }
        }
        return true;
    });
}

bool AlarmDatabase::appendLog(const LogEntry &log)
{
    QSqlQuery query(database_);
    if (!query.prepare(QStringLiteral(R"(
        INSERT INTO playback_logs (recorded_at, event_name, sound_name, level, result)
        VALUES (?, COALESCE(?, ''), COALESCE(?, ''), ?, COALESCE(?, ''))
    )"))) {
        return fail(query.lastError());
    }
    query.addBindValue(log.time.toUTC().toString(Qt::ISODateWithMs));
    query.addBindValue(log.eventName);
    query.addBindValue(log.soundName);
    query.addBindValue(static_cast<int>(log.level));
    query.addBindValue(log.result);
    return query.exec() || fail(query.lastError());
}

bool AlarmDatabase::execSql(const QString &statement)
{
    QSqlQuery query(database_);
    return query.exec(statement) || fail(query.lastError());
}

bool AlarmDatabase::inTransaction(const std::function<bool()> &write)
{
    if (!database_.transaction()) {
        return fail(database_.lastError());
    }

    if (write()) {
        if (database_.commit()) {
            return true;
        }
        fail(database_.lastError());
    }

    database_.rollback();
    return false;
}

bool AlarmDatabase::fail(const QSqlError &error)
{
    lastError_ = error.text();
    return false;
}

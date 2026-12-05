// =============================================================================
// AlarmDatabase.cpp —— SQLite 持久化实现
//
// 数据库文件默认在 %LOCALAPPDATA%\IndustrialVoiceAlarm\alarm.sqlite3。
// 表结构在 initializeSchema() 里创建，用 PRAGMA user_version 做版本标记，
// 以后要升级表结构时，可以按版本号逐级迁移，而不是每次重建。
// =============================================================================
#include "AlarmDatabase.h"

#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>

namespace {

// 把查询结果的前 5 列按固定顺序读成 AlarmSound。
// 调用方必须保证 SELECT 的列顺序是：id, name, path, level。
AlarmSound readSound(const QSqlQuery &query)
{
    return {query.value(0).toLongLong(),
            query.value(1).toString(),
            query.value(2).toString(),
            static_cast<AlarmLevel>(query.value(3).toInt())};
}

} // namespace

AlarmDatabase::AlarmDatabase()
    // 每个实例用 UUID 生成唯一连接名。Qt 的 SQL 模块用连接名区分不同数据库连接；
    // 固定名字会让多个实例（例如测试里）互相抢同一个连接。
    : connectionName_(QStringLiteral("industrial-alarms-")
                      + QUuid::createUuid().toString(QUuid::WithoutBraces))
{
}

AlarmDatabase::~AlarmDatabase()
{
    if (database_.isValid()) {
        database_.close();
        // 必须先让 database_ 变成无效对象，再 removeDatabase。
        // 否则 Qt 会警告“connection is still in use”。
        // Release our handle before removing the connection from Qt's registry.
        database_ = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName_);
    }
}

bool AlarmDatabase::open(const QString &filePath)
{
    // 先确认 Qt 的 SQLite 驱动插件存在。部署时漏拷 sqldrivers/qsqlite.dll
    // 就会在这里失败，而不是等到第一条 SQL 才报错。
    if (!QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE"))) {
        lastError_ = QStringLiteral("无法加载 Qt 的 QSQLITE 驱动。");
        return false;
    }

    if (!database_.isValid()) {
        // addDatabase 只是注册连接；setDatabaseName 才决定打开哪个文件。
        database_ = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName_);
        // 数据库被其他进程短暂占用时，最多等待 3 秒再报“database is locked”。
        database_.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=3000"));
    }
    database_.close();
    database_.setDatabaseName(filePath);

    if (!database_.open()) {
        return fail(database_.lastError());
    }

    // SQLite 默认不强制外键；每个连接都要单独打开。
    // 打开后，删除 alarm_sounds 里的条目会自动级联删除 playback_queue 里的引用。
    // SQLite enables foreign-key enforcement per connection.
    return execSql(QStringLiteral("PRAGMA foreign_keys = ON")) && initializeSchema();
}

QString AlarmDatabase::lastError() const
{
    return lastError_;
}

bool AlarmDatabase::initializeSchema()
{
    // user_version 是 SQLite 内置的整数标记，用来记录“表结构版本”。
    // 有了它，用户删掉内置示例音频后，重启不会又被重新插入一遍。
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
        return true;  // 已经是当前版本，直接使用
    }
    if (version != 0) {
        // 0 表示全新数据库；其他未知版本说明文件来自更新的程序，拒绝打开以免损坏数据。
        lastError_ = QStringLiteral("数据库版本 %1 无法打开。").arg(version);
        return false;
    }

    // 首次建库：所有建表/插入放在一个事务里，要么全部成功，要么全部回滚。
    return inTransaction([this] {
        const QString statements[] = {
            // 音库：id 自增主键；level 限制在 1~3。
            QStringLiteral(R"(
                CREATE TABLE alarm_sounds (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    name TEXT NOT NULL,
                    path TEXT NOT NULL,
                    level INTEGER NOT NULL CHECK (level BETWEEN 1 AND 3)
                )
            )"),
            // 设置表永远只有一行（id=1），用 CHECK 约束保证这一点。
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
            // 待播队列：position 决定顺序；sound_id 外键指向音库，删除时级联清理。
            QStringLiteral(R"(
                CREATE TABLE playback_queue (
                    position INTEGER PRIMARY KEY,
                    sound_id INTEGER NOT NULL REFERENCES alarm_sounds(id) ON DELETE CASCADE,
                    event_name TEXT NOT NULL
                )
            )"),
            // 播报日志：只追加，不修改；recorded_at 存 UTC ISO 时间。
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
            // 内置三条中文告警音，路径指向编译进 exe 的 qrc 资源。
            QStringLiteral(R"(
                INSERT INTO alarm_sounds (name, path, level) VALUES
                    ('设备状态提示', ':/audio/info.wav', 1),
                    ('设备运行预警', ':/audio/warning.wav', 2),
                    ('设备严重告警', ':/audio/critical.wav', 3)
            )"),
            // 默认设置：音量 70、优先级模式(1)、静默关闭、22:00~07:00。
            QStringLiteral("INSERT INTO settings VALUES (1, 70, 1, 0, '22:00', '07:00')"),
            // 最后再打版本号；如果前面任何一步失败，事务回滚，版本号也不会写成 1。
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

    // 先读到临时列表，全部成功后再替换输出参数，
    // 避免中途失败时把调用方已有的数据破坏掉。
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
    // JOIN 音库表，得到每条队列项对应的完整音频信息（名称/路径/等级）。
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
    // 最新日志在前，界面加载时就不需要再排序。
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

    // 批量导入放在一个事务里：要么全部成功，要么一条都不写。
    return inTransaction([this, &sounds] {
        QSqlQuery query(database_);
        // prepared statement：SQL 只解析一次，循环里只换参数，效率更高也更安全。
        if (!query.prepare(QStringLiteral("INSERT INTO alarm_sounds (name, path, level) VALUES (?, ?, ?)"))) {
            return fail(query.lastError());
        }

        for (const auto &sound : sounds) {
            // 注意这里不绑定 id，交给 SQLite 的 AUTOINCREMENT 生成。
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
    // 因为建库时打开了外键，并给 playback_queue.sound_id 配了 ON DELETE CASCADE，
    // 所以删除音库条目时，队列里引用它的行会自动一起删除。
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
    // SQLite 没有 bool，用 0/1 表示。
    query.addBindValue(static_cast<int>(settings.quietEnabled));
    query.addBindValue(settings.quietStart.toString(QStringLiteral("HH:mm")));
    query.addBindValue(settings.quietEnd.toString(QStringLiteral("HH:mm")));
    return query.exec() || fail(query.lastError());
}

bool AlarmDatabase::saveQueue(const QList<PlaybackItem> &items)
{
    // 队列采用“整表覆盖”策略：先 DELETE，再按当前顺序逐条 INSERT。
    // 因为队列通常很短，这样比逐条比对增删改简单可靠；事务保证不会出现“删了但没插”的中间态。
    return inTransaction([this, &items] {
        if (!execSql(QStringLiteral("DELETE FROM playback_queue"))) {
            return false;
        }

        QSqlQuery query(database_);
        // COALESCE(?, '') 把空事件名转成空字符串，避免 NULL 违反 NOT NULL 约束。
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
    // 统一存 UTC，读取时再转本地时间；跨时区/夏令时也不会错。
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

    // 任何一步失败都回滚，保证数据不会只写了一半。
    database_.rollback();
    return false;
}

bool AlarmDatabase::fail(const QSqlError &error)
{
    lastError_ = error.text();
    return false;
}

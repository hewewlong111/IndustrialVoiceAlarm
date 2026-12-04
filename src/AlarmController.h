#pragma once

#include "AlarmDatabase.h"

#include <QObject>
#include <QThread>

class MainWindow;
class PlaybackWorker;

class AlarmController : public QObject
{
public:
    explicit AlarmController(MainWindow &window);
    ~AlarmController() override;

    bool start(const QString &databasePath);
    QString lastError() const;

private:
    void importSounds(const QStringList &paths);
    void editSound(const AlarmSound &sound);
    void deleteSound(qint64 id);
    void changeSettings(const AppSettings &settings);
    void handleDeviceAlarm(AlarmLevel level);
    void refreshSounds();
    void recordLog(const LogEntry &entry);
    void showDatabaseError(const QString &action);

    MainWindow &window_;
    AlarmDatabase database_;
    QList<AlarmSound> sounds_;
    AppSettings settings_;
    QThread playbackThread_;
    PlaybackWorker *worker_ = nullptr;
};

#pragma once

#include "Models.h"

#include <QList>
#include <QMainWindow>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSlider;
class QTimeEdit;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);

    void setSounds(const QList<AlarmSound>& sounds);
    void setSettings(const AppSettings& settings);
    void setQueue(const QList<PlaybackItem>& queue);
    void setLogs(const QList<LogEntry>& logs);
    void addLog(const LogEntry& entry);
    void setPlaybackState(const QString& status, const QString& currentName,
                          bool playing, bool paused);
    void setProgress(qint64 position, qint64 duration);
    void showNotice(const QString& message);

signals:
    void importRequested(QStringList paths);
    void editRequested(AlarmSound updated);
    void deleteRequested(qint64 id);
    void previewRequested(AlarmSound sound);
    void settingsChanged(AppSettings settings);
    void triggerRequested(AlarmLevel level);
    void togglePauseRequested();
    void stopRequested();
    void seekRequested(qint64 position);

private:
    QWidget* createPlaybackPanel();
    QWidget* createLibraryPanel();
    QWidget* createSettingsPanel();
    QWidget* createQueuePanel();
    QWidget* createLogPanel();

    const AlarmSound* selectedSound() const;
    void importSounds();
    void previewSound();
    void editSound();
    void deleteSound();
    void sendSettings();
    void updateLibraryActions();
    void setQuietEditorsEnabled(bool enabled);
    void updatePositionText(qint64 position);

    QList<AlarmSound> sounds_;
    qint64 duration_ = 0;

    QLabel* playbackStatus_ = nullptr;
    QLabel* currentAlarm_ = nullptr;
    QLabel* elapsedTime_ = nullptr;
    QLabel* totalTime_ = nullptr;
    QLabel* volumeValue_ = nullptr;
    QLabel* libraryCount_ = nullptr;
    QLabel* queueCount_ = nullptr;
    QLabel* lastTrigger_ = nullptr;
    QPushButton* pauseButton_ = nullptr;
    QPushButton* stopButton_ = nullptr;
    QPushButton* previewButton_ = nullptr;
    QPushButton* editButton_ = nullptr;
    QPushButton* deleteButton_ = nullptr;
    QSlider* progressSlider_ = nullptr;
    QSlider* volumeSlider_ = nullptr;
    QComboBox* modeBox_ = nullptr;
    QListWidget* libraryList_ = nullptr;
    QListWidget* queueList_ = nullptr;
    QListWidget* logList_ = nullptr;
    QCheckBox* quietCheck_ = nullptr;
    QTimeEdit* quietStart_ = nullptr;
    QTimeEdit* quietEnd_ = nullptr;
};

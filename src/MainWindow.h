// =============================================================================
// MainWindow.h —— 界面层（View）
//
// 职责边界（学习重点）：
//   - 只负责“显示”和“收集用户操作”，不直接碰数据库，也不直接播放音频。
//   - 用户操作通过 signals（importRequested、triggerRequested…）交给
//     AlarmController 处理。
//   - 控制器处理完后，再调用 setSounds()/setSettings()/setQueue()/addLog()
//     这些 public 方法刷新界面。
//
// 这就是典型的 Model-View-Controller 分层：
//   MainWindow（View） <-> AlarmController（Controller）
//                              ├─ AlarmDatabase（Model：持久化）
//                              └─ PlaybackWorker（Model：播放业务）
//
// 为什么成员变量大量是指针？
//   控件由 new 创建、由 Qt 的父子对象树负责析构（parent 析构时自动 delete 子对象），
//   所以这里不需要也不应该手动 delete。
// =============================================================================
#pragma once

#include "Models.h"

#include <QList>
#include <QMainWindow>
#include <QStringList>

// 前置声明：头文件里只用到这些控件的指针，没必要把它们的完整头文件都包含进来，
// 这样可以减少编译依赖。真正的 #include 放在 MainWindow.cpp 里。
class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QSlider;
class QTimeEdit;

class MainWindow : public QMainWindow
{
    Q_OBJECT  // 启用 Qt 元对象系统：没有它，自定义信号槽、tr() 上下文等都无法工作

public:
    explicit MainWindow(QWidget* parent = nullptr);

    // ---- 控制器 -> 界面：刷新显示 ----
    void setSounds(const QList<AlarmSound>& sounds);   // 重建音库列表
    void setSettings(const AppSettings& settings);     // 把设置写回控件
    void setQueue(const QList<PlaybackItem>& queue);   // 重建待播队列
    void setLogs(const QList<LogEntry>& logs);         // 载入历史日志
    void addLog(const LogEntry& entry);                // 追加一条新日志
    void setPlaybackState(const QString& status, const QString& currentName,
                          bool playing, bool paused);  // 更新播放状态区
    void setProgress(qint64 position, qint64 duration); // 更新进度条与时间
    void showNotice(const QString& message);           // 状态栏提示

signals:
    // ---- 界面 -> 控制器：用户意图 ----
    // 信号只负责“报告发生了什么”，具体处理由控制器决定。
    void importRequested(QStringList paths);   // 用户选择了要导入的音频
    void editRequested(AlarmSound updated);    // 用户修改了名称/等级
    void deleteRequested(qint64 id);           // 用户确认删除某条目
    void previewRequested(AlarmSound sound);   // 用户点击试听
    void settingsChanged(AppSettings settings); // 音量/模式/静默设置变化
    void triggerRequested(AlarmLevel level);   // 模拟设备告警
    void togglePauseRequested();               // 暂停/继续
    void stopRequested();                      // 停止当前播放
    void seekRequested(qint64 position);       // 拖动进度条后跳转

private:
    // ---- 界面搭建 ----
    QWidget* createPlaybackPanel();  // 顶部：播报控制 + 进度 + 模式/音量
    QWidget* createLibraryPanel();   // 左下：告警音库
    QWidget* createSettingsPanel();  // 左下：模拟事件 + 静默设置
    QWidget* createQueuePanel();     // 右上：自动播报队列
    QWidget* createLogPanel();       // 右下：播报日志

    // ---- 内部辅助 ----
    const AlarmSound* selectedSound() const;    // 按列表当前项找到对应音库对象
    void importSounds();                        // 弹出文件选择框
    void previewSound();                        // 发出试听信号
    void editSound();                           // 弹出编辑对话框
    void deleteSound();                         // 弹出删除确认框
    void sendSettings();                        // 收集控件值并发出 settingsChanged
    void updateLibraryActions();                // 根据是否有选中项启用/禁用按钮
    void setQuietEditorsEnabled(bool enabled);  // 静默开关关闭时禁用时间编辑框
    void updatePositionText(qint64 position);   // 更新已播放时间文字

    QList<AlarmSound> sounds_;  // 音库的“内存副本”，列表项只存 id，通过它查完整数据
    qint64 duration_ = 0;       // 当前音频总时长（毫秒），进度条换算要用

    // ---- 控件指针：由 Qt 父子对象树负责释放 ----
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

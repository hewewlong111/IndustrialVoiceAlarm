// =============================================================================
// AlarmController.h —— 控制层（Controller）
//
// 它是整个程序的“总调度”：
//   界面事件（MainWindow 的信号）      ──> AlarmController ──> 播放线程 / 数据库
//   播放线程回传的状态/日志           <── AlarmController <── 主线程刷新界面
//
// 线程模型（学习的重点）：
//   - MainWindow、AlarmDatabase 都归主线程（GUI 线程）所有。
//   - PlaybackWorker 被 moveToThread() 移到 playbackThread_ 里运行。
//   - 两边通过信号槽通信，跨线程时自动使用队列连接，参数必须能放进 QVariant
//     （所以 Models.h 里有 Q_DECLARE_METATYPE）。
//
// 为什么要多一个 Controller，而不是把逻辑全写进 MainWindow？
//   这样界面只关心“显示”，播放/排队/存储逻辑集中在 Controller 和工作线程，
//   职责清晰，也方便单独测试和阅读。
// =============================================================================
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
    ~AlarmController() override;  // 析构时安全地停掉播放线程

    // 打开数据库、读取初始数据、创建并启动播放线程。
    // 返回 false 时，lastError() 给出原因。
    bool start(const QString &databasePath);
    QString lastError() const;

private:
    // ---- 界面请求对应的处理函数 ----
    void importSounds(const QStringList &paths);       // 导入音频到音库
    void editSound(const AlarmSound &sound);           // 修改名称/等级
    void deleteSound(qint64 id);                       // 删除音库条目
    void changeSettings(const AppSettings &settings);  // 保存音量/模式/静默设置
    void handleDeviceAlarm(AlarmLevel level);          // 模拟一次设备告警
    void refreshSounds();                              // 从数据库重新读取音库并刷新界面
    void recordLog(const LogEntry &entry);             // 日志同时写界面和数据库
    void showDatabaseError(const QString &action);     // 统一在状态栏显示数据库错误

    // ---- 成员 ----
    MainWindow &window_;       // 引用：控制器不拥有窗口，窗口生命周期由 main() 管理
    AlarmDatabase database_;   // SQLite 持久化，只在主线程使用
    QList<AlarmSound> sounds_; // 音库内存副本，用来按等级选音
    AppSettings settings_;     // 当前设置的副本，保存失败时用于回滚界面
    QThread playbackThread_;   // 专门跑播放逻辑的线程
    PlaybackWorker *worker_ = nullptr;  // 在播放线程里创建/销毁
};

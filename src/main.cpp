// =============================================================================
// main.cpp —— 程序入口
//
// 启动顺序（很重要，顺序错了会崩溃或行为异常）：
//   1. 创建 QApplication（必须先于任何 QWidget）
//   2. 设置应用名、显示名、界面样式，安装中文翻译
//   3. 解析命令行参数，确定数据目录
//   4. 用 QLockFile 防止同一个数据目录被两个进程同时打开
//   5. 创建 MainWindow（界面）和 AlarmController（控制器）
//   6. controller.start() 打开数据库并启动播放线程
//   7. window.show()，最后 app.exec() 进入事件循环，程序开始响应操作
// =============================================================================
#include "AlarmController.h"
#include "MainWindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QLibraryInfo>
#include <QLockFile>
#include <QMessageBox>
#include <QStandardPaths>
#include <QTranslator>

int main(int argc, char *argv[])
{
    // QApplication 负责初始化 GUI 环境并管理事件循环。
    // 它必须在创建任何窗口/控件之前构造，并且整个进程只能有一个。
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("IndustrialVoiceAlarm"));
    QApplication::setApplicationDisplayName(QStringLiteral("工业设备语音告警"));
    // Fusion 是 Qt 自带的跨平台样式，配合 PanelStyle.h 的 QSS 能得到一致的暗色外观。
    QApplication::setStyle(QStringLiteral("Fusion"));

    // 加载 Qt 自带控件的中文翻译（例如标准对话框里的“确定/取消”）。
    // 先找 exe 同目录的 translations，找不到再退回 Qt 安装目录。
    QTranslator translator;
    const auto translation = QStringLiteral("qtbase_zh_CN");
    if (translator.load(translation, app.applicationDirPath() + QStringLiteral("/translations"))
        || translator.load(translation, QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
        app.installTranslator(&translator);
    }

    // 解析 --data-dir 参数。不传时使用系统推荐的应用数据目录，
    // 在 Windows 上通常是 %LOCALAPPDATA%\IndustrialVoiceAlarm。
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("工业设备语音告警演示"));
    parser.addHelpOption();
    const QCommandLineOption dataOption(QStringLiteral("data-dir"),
                                        QStringLiteral("使用指定数据目录"),
                                        QStringLiteral("directory"));
    parser.addOption(dataOption);
    parser.process(app);

    const QString dataPath = parser.isSet(dataOption)
        ? QDir(parser.value(dataOption)).absolutePath()
        : QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (dataPath.isEmpty() || !QDir().mkpath(dataPath)) {
        QMessageBox::critical(nullptr, QApplication::applicationDisplayName(),
                              QStringLiteral("无法创建数据目录：%1").arg(dataPath));
        return 1;
    }

    // QLockFile 在数据目录里放一个 alarm.lock。
    // 如果锁已被别的进程持有，说明程序已经开着，直接提示并退出，
    // 避免两个进程同时写同一个 SQLite 文件。
    const QDir dataDir(dataPath);
    QLockFile instanceLock(dataDir.filePath(QStringLiteral("alarm.lock")));
    instanceLock.setStaleLockTime(0);
    if (!instanceLock.tryLock()) {
        QMessageBox::warning(nullptr, QApplication::applicationDisplayName(),
                             QStringLiteral("无法锁定数据目录。请检查程序是否已运行或目录是否可写。"));
        return 1;
    }

    // 先建界面，再建控制器；控制器需要拿到窗口的引用来连接信号槽。
    MainWindow window;
    AlarmController controller(window);
    if (!controller.start(dataDir.filePath(QStringLiteral("alarm.sqlite3")))) {
        QMessageBox::critical(nullptr, QApplication::applicationDisplayName(),
                              QStringLiteral("无法初始化数据库：%1").arg(controller.lastError()));
        return 1;
    }

    window.show();
    // exec() 阻塞在这里，直到最后一个窗口关闭。
    // 期间所有鼠标、键盘、定时器、跨线程信号都由 Qt 事件循环分发。
    return app.exec();
}

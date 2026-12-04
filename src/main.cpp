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
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("IndustrialVoiceAlarm"));
    QApplication::setApplicationDisplayName(QStringLiteral("工业设备语音告警"));
    QApplication::setStyle(QStringLiteral("Fusion"));

    QTranslator translator;
    const auto translation = QStringLiteral("qtbase_zh_CN");
    if (translator.load(translation, app.applicationDirPath() + QStringLiteral("/translations"))
        || translator.load(translation, QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
        app.installTranslator(&translator);
    }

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

    const QDir dataDir(dataPath);
    QLockFile instanceLock(dataDir.filePath(QStringLiteral("alarm.lock")));
    instanceLock.setStaleLockTime(0);
    if (!instanceLock.tryLock()) {
        QMessageBox::warning(nullptr, QApplication::applicationDisplayName(),
                             QStringLiteral("无法锁定数据目录。请检查程序是否已运行或目录是否可写。"));
        return 1;
    }

    MainWindow window;
    AlarmController controller(window);
    if (!controller.start(dataDir.filePath(QStringLiteral("alarm.sqlite3")))) {
        QMessageBox::critical(nullptr, QApplication::applicationDisplayName(),
                              QStringLiteral("无法初始化数据库：%1").arg(controller.lastError()));
        return 1;
    }

    window.show();
    return app.exec();
}

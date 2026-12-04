# 工业设备语音告警与播报

这是一个可以用 Visual Studio 单步调试的 Windows 桌面示例。项目使用 C++17、Qt Widgets、Qt Multimedia 和 SQLite。界面的三个模拟按钮代替现场设备事件，触发后的选音、播报和落库走同一条代码路径。

## 运行和调试

1. 双击项目根目录的 `RunDemo.cmd`，启动已经构建好的程序。
2. 在 Visual Studio 2026 中打开 `D:\Document\IndustrialVoiceAlarm\build\vs2026\IndustrialVoiceAlarm.slnx`，选择 **Debug / x64**。
3. 在解决方案资源管理器中展开 `IndustrialVoiceAlarm`。按 **F5** 启动调试，按 **F10** 逐过程，按 **F11** 逐语句。

本机编译使用 `C:\Qt\6.11.1\msvc2022_64`，无需额外安装 Qt VS Tools。要从 CMake 重新生成解决方案，在项目根目录的 PowerShell 中运行：

```powershell
$cmake = 'D:\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
& $cmake --preset vs2026-x64
& $cmake --build --preset debug --parallel 4
```

换电脑或 Qt 安装目录后，将 `CMakePresets.json` 里的 `Qt6_ROOT` 改为对应的 Qt 6 MSVC x64 套件，并在新构建目录重新配置。构建成功后，`windeployqt` 会把 Qt DLL、SQLite 驱动和多媒体插件复制到 exe 同目录。本工程的 Debug 版本使用本机 Visual Studio 自带的 MSVC 调试运行库。

## 把功能跑一遍

- 点击 **触发提示**，再在播报结束前点击 **触发严重**。默认的优先级模式会先播严重告警，播完后从头播报刚才被打断的提示。同等级按照到达顺序处理。
- 切换到 **顺序播报** 后连续触发多个事件，观察它们按到达顺序播放。在 **单条循环** 模式中，当前告警会重复播放，点 **停止** 后处理下一条待播告警。
- 选择音库中的条目，点 **试听** 或双击条目。调整音量、拖动进度，或者暂停后继续。自动告警优先于手动试听。
- 用 **批量导入** 选择本地音频，右键条目或点 **名称 / 等级** 修改配置。新导入的文件默认为提示级。同等级有多条时，模拟事件选择入库时间最新的一条。项目记录音频原路径，移动原文件后需要重新导入。删除条目只清理数据库记录。
- 勾选 **静默时段** 并设置起止时间。默认静默区间跨午夜，从 22:00 到次日 07:00。静默期间，新事件只记日志，已有待播告警在静默结束后继续处理，手动试听仍可使用。开始和结束相同时，静默时段不生效。
- 播报过程中关闭再打开应用。SQLite 会恢复音库、音量、模式、静默配置和未完成的自动告警。正在播放的告警从头播报。日志也会重新载入。

数据库默认位于 `%LOCALAPPDATA%\IndustrialVoiceAlarm\alarm.sqlite3`。第一次建库时会添加三条内置中文语音。若要建立独立的练习数据，可从项目根目录运行：

```powershell
.\build\vs2026\Debug\IndustrialVoiceAlarm.exe --data-dir .\build\practice-data
```

## 建议的源码阅读顺序

| 文件 | 可以观察的地方 |
| --- | --- |
| `src/main.cpp` | 创建窗口、确定数据目录并启动控制器。 |
| `src/MainWindow.cpp` | 用信号报告点击、编辑和设置变化。音库的 `QListWidgetItem` 在 `Qt::UserRole` 保存数据库 ID。 |
| `src/AlarmController.cpp` | 在 `handleDeviceAlarm()` 打断点，观察如何匹配告警音，再用队列调用把告警交给工作线程。 |
| `src/PlaybackWorker.cpp` | 在 `enqueue()`、`dispatch()` 和 `nextIndex()` 打断点，查看排队、静默与优先级抢占。播放器和定时器由工作线程持有。 |
| `src/AlarmDatabase.cpp` | 阅读 `initializeSchema()` 和 `saveQueue()`。音库、配置、队列和日志分别存表，队列快照在一个事务内保存。 |
| `src/Models.h`、`src/PanelStyle.h` | 查看线程间传递的数据、跨午夜判断和暗色 QSS 样式。 |

断点练习可以从一次 **触发严重** 开始。先看 `handleDeviceAlarm()` 中选中的音频 ID，再按 F5 在 `PlaybackWorker::enqueue()` 停住，就能在 VS 的线程窗口观察这两个方法在哪个线程运行。SQLite 连接和 Qt 界面由主线程使用，工作线程通过信号回传播放状态、队列和日志。

参考 [Qt QMediaPlayer 文档](https://doc.qt.io/qt-6/qmediaplayer.html)、[Qt Windows 部署文档](https://doc.qt.io/qt-6/windows-deployment.html)和 [Visual Studio CMake 文档](https://learn.microsoft.com/zh-cn/cpp/build/cmake-projects-in-visual-studio?view=msvc-180)。

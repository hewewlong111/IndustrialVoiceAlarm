// =============================================================================
// MainWindow.cpp —— 界面层（View）实现
//
// 这个文件只做三件事：
//   1. 在构造函数里搭出整页布局（播放控制 / 音库 / 设置 / 队列 / 日志）
//   2. 把控件事件转换成 signals，交给 AlarmController
//   3. 提供 setXxx()/addLog() 等方法，让控制器把最新数据刷回界面
//
// 它不包含任何数据库 SQL，也不直接创建 QMediaPlayer。
// 记住这个边界，就能理解为什么要分 MainWindow 和 AlarmController。
// =============================================================================
#include "MainWindow.h"
#include "PanelStyle.h"

#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSlider>
#include <QStatusBar>
#include <QStyle>
#include <QTimeEdit>
#include <QVBoxLayout>

#include <algorithm>

namespace {

// 进度条内部不用毫秒，而是映射到 0~1000 的“刻度”，避免超大整数范围。
constexpr int progressSteps = 1000;
// 音库/队列列表每行的固定高度，让界面更整齐。
constexpr int listRowHeight = 38;

// 创建一个小节标题（样式由 PanelStyle.h 里 QLabel#sectionTitle 决定）。
QLabel* heading(const QString& text)
{
    auto* label = new QLabel(text);
    label->setObjectName(QStringLiteral("sectionTitle"));
    return label;
}

// 创建次要文字标签，并设置动态属性 muted=true，QSS 会把它显示成灰色。
QLabel* mutedLabel(const QString& text = {})
{
    auto* label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setProperty("muted", true);
    return label;
}

// 创建一个圆角面板，并把它的垂直布局通过引用参数返回。
// 这样各个 createXxxPanel() 可以继续往这个 layout 里加控件。
QWidget* makePanel(QVBoxLayout*& layout)
{
    auto* panel = new QWidget;
    panel->setObjectName(QStringLiteral("panel"));
    layout = new QVBoxLayout(panel);
    layout->setContentsMargins(16, 13, 16, 14);
    layout->setSpacing(9);
    return panel;
}

// 创建统一样式的列表控件。
QListWidget* makeList(const QString& accessibleName)
{
    auto* list = new QListWidget;
    list->setAccessibleName(accessibleName);  // 读屏软件/自动化测试用的名称
    list->setAlternatingRowColors(true);
    list->setUniformItemSizes(true);          // 所有行同高，滚动更流畅
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideRight);   // 文字过长时右侧显示省略号
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setMinimumHeight(88);
    return list;
}

// 创建一行列表项，并把换行转成 HTML 的 <br>，让 tooltip 支持多行。
QListWidgetItem* listRow(const QString& text, const QString& tooltip = {})
{
    auto* item = new QListWidgetItem(text);
    item->setToolTip(QStringLiteral("<p>%1</p>").arg(tooltip.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"))));
    item->setSizeHint(QSize(0, listRowHeight));
    return item;
}

// 把毫秒格式化成 "mm:ss"，超过一小时则显示 "h:mm:ss"。
QString formatPosition(qint64 milliseconds)
{
    const qint64 seconds = milliseconds / 1000;
    const qint64 hours = seconds / 3600;
    const qint64 minutes = seconds / 60 % 60;
    const auto minutesAndSeconds = QStringLiteral("%1:%2")
                                       .arg(minutes, 2, 10, QLatin1Char('0'))
                                       .arg(seconds % 60, 2, 10, QLatin1Char('0'));
    if (hours == 0)
        return minutesAndSeconds;
    return QStringLiteral("%1:%2").arg(hours).arg(minutesAndSeconds);
}

// 列表项的提示文字：名称 + 音频路径（Windows 风格分隔符）。
QString audioTooltip(const AlarmSound& sound)
{
    return sound.name + QLatin1Char('\n') + QDir::toNativeSeparators(sound.path);
}

} // namespace

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
{
    setWindowTitle(tr("工业设备语音告警"));
    resize(1180, 790);
    setMinimumSize(860, 630);
    // 一次性把整个 QSS 应用到主窗口，所有子控件都会继承这些样式规则。
    setStyleSheet(QString::fromLatin1(panelStyle));

    // 中央容器：所有内容都放在它里面，方便统一设置背景色（objectName=dashboard）。
    auto* dashboard = new QWidget;
    dashboard->setObjectName(QStringLiteral("dashboard"));
    setCentralWidget(dashboard);

    auto* layout = new QVBoxLayout(dashboard);
    layout->setContentsMargins(20, 16, 20, 12);
    layout->setSpacing(12);

    // ---- 顶部标题栏：标题 + 来源说明 + 播放状态胶囊 ----
    auto* header = new QHBoxLayout;
    header->setSpacing(12);
    auto* title = new QLabel(tr("工业设备语音告警"));
    title->setObjectName(QStringLiteral("title"));
    header->addWidget(title);
    header->addStretch();
    header->addWidget(mutedLabel(tr("事件来源  /  本地模拟")));
    playbackStatus_ = new QLabel;
    playbackStatus_->setObjectName(QStringLiteral("statusPill"));
    playbackStatus_->setMinimumWidth(96);
    playbackStatus_->setAlignment(Qt::AlignCenter);
    header->addWidget(playbackStatus_);
    layout->addLayout(header);
    layout->addWidget(createPlaybackPanel());

    // ---- 主体：左右两栏 ----
    // 左栏：音库（占满剩余空间）+ 模拟事件/静默设置
    // 右栏：待播队列 + 播报日志
    auto* columns = new QHBoxLayout;
    columns->setSpacing(12);
    auto* leftColumn = new QVBoxLayout;
    leftColumn->setSpacing(12);
    leftColumn->addWidget(createLibraryPanel(), 1);
    leftColumn->addWidget(createSettingsPanel());
    auto* rightColumn = new QVBoxLayout;
    rightColumn->setSpacing(12);
    rightColumn->addWidget(createQueuePanel(), 2);
    rightColumn->addWidget(createLogPanel(), 3);
    columns->addLayout(leftColumn, 11);   // 左右宽度约 11 : 9
    columns->addLayout(rightColumn, 9);
    layout->addLayout(columns, 1);

    statusBar()->setSizeGripEnabled(false);

    // 先用空数据初始化一遍，保证所有控件都处于一致状态；
    // 真正的数据随后由 AlarmController::start() 灌入。
    setSounds({});
    setSettings(AppSettings{});
    setQueue({});
    setPlaybackState(tr("空闲"), {}, false, false);
    setProgress(0, 0);
    showNotice(tr("就绪"));
}

QWidget* MainWindow::createPlaybackPanel()
{
    QVBoxLayout* layout = nullptr;
    auto* panel = makePanel(layout);

    // ---- 第一行：标题、当前告警名、暂停/停止按钮 ----
    auto* header = new QHBoxLayout;
    auto* titleAndTrack = new QVBoxLayout;
    titleAndTrack->setSpacing(3);
    titleAndTrack->addWidget(heading(tr("播报控制")));
    currentAlarm_ = new QLabel;
    currentAlarm_->setObjectName(QStringLiteral("currentAlarm"));
    currentAlarm_->setTextFormat(Qt::PlainText);
    currentAlarm_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    titleAndTrack->addWidget(currentAlarm_);
    header->addLayout(titleAndTrack, 1);

    pauseButton_ = new QPushButton(tr("暂停"));
    pauseButton_->setMinimumWidth(90);
    stopButton_ = new QPushButton(tr("停止"));
    stopButton_->setMinimumWidth(90);
    header->addWidget(pauseButton_);
    header->addWidget(stopButton_);
    layout->addLayout(header);

    // ---- 第二行：已播放时间 + 进度条 + 总时长 ----
    auto* progressRow = new QHBoxLayout;
    elapsedTime_ = mutedLabel();
    elapsedTime_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    elapsedTime_->setMinimumWidth(44);
    totalTime_ = mutedLabel();
    totalTime_->setMinimumWidth(44);
    progressSlider_ = new QSlider(Qt::Horizontal);
    progressSlider_->setAccessibleName(tr("播放进度"));
    progressSlider_->setRange(0, progressSteps);
    progressSlider_->setMinimumHeight(25);
    progressRow->addWidget(elapsedTime_);
    progressRow->addWidget(progressSlider_, 1);
    progressRow->addWidget(totalTime_);
    layout->addLayout(progressRow);

    // ---- 第三行：播报模式 + 音量 ----
    auto* settingsRow = new QHBoxLayout;
    settingsRow->setSpacing(10);
    settingsRow->addWidget(mutedLabel(tr("播报模式")));
    modeBox_ = new QComboBox;
    modeBox_->setAccessibleName(tr("播报模式"));
    modeBox_->setMinimumWidth(135);
    // 下拉项的“显示文字”和“实际值”分开存：显示中文，data 存枚举整数。
    // 这样即使以后改文案，也不影响业务逻辑。
    for (auto mode : {PlaybackMode::Fifo, PlaybackMode::Priority, PlaybackMode::Repeat})
        modeBox_->addItem(modeLabel(mode), static_cast<int>(mode));
    settingsRow->addWidget(modeBox_);
    settingsRow->addStretch();
    settingsRow->addWidget(mutedLabel(tr("音量")));
    volumeSlider_ = new QSlider(Qt::Horizontal);
    volumeSlider_->setAccessibleName(tr("音量"));
    volumeSlider_->setRange(0, 100);
    volumeSlider_->setTracking(false);  // 拖动过程中不连续发 valueChanged，松手才发
    volumeSlider_->setMinimumSize(130, 25);
    volumeSlider_->setMaximumWidth(185);
    settingsRow->addWidget(volumeSlider_);
    volumeValue_ = mutedLabel();
    volumeValue_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    volumeValue_->setMinimumWidth(38);
    settingsRow->addWidget(volumeValue_);
    layout->addLayout(settingsRow);

    // ---- 事件 -> 信号 ----
    connect(pauseButton_, &QPushButton::clicked, this, &MainWindow::togglePauseRequested);
    connect(stopButton_, &QPushButton::clicked, this, &MainWindow::stopRequested);
    connect(modeBox_, &QComboBox::currentIndexChanged, this, &MainWindow::sendSettings);
    // sliderMoved 在拖动过程中持续触发，只更新百分比文字，不写数据库。
    connect(volumeSlider_, &QSlider::sliderMoved, this, [this](int volume) {
        volumeValue_->setText(QStringLiteral("%1%").arg(volume));
    });
    // valueChanged 在值真正改变时触发；因为上面 setTracking(false)，
    // 拖动时不会连续触发，避免每一像素都写一次数据库。
    connect(volumeSlider_, &QSlider::valueChanged, this, [this](int volume) {
        volumeValue_->setText(QStringLiteral("%1%").arg(volume));
        sendSettings();
    });

    // 进度条也有“拖动中”和“松手/跳转”两个阶段：
    // 拖动时只更新文字，松手后才真正通知播放线程 seek，避免频繁跳转卡顿。
    // 拖动过程中只更新界面，松手后才在媒体线程中跳转。
    connect(progressSlider_, &QSlider::sliderMoved, this, [this](int value) {
        updatePositionText(qRound64(static_cast<double>(duration_) * value / progressSteps));
    });
    connect(progressSlider_, &QSlider::sliderReleased, this, [this] {
        if (duration_ > 0)
            emit seekRequested(qRound64(static_cast<double>(duration_)
                                        * progressSlider_->sliderPosition() / progressSteps));
    });
    // 用键盘方向键/PageUp 等操作滑块时不会发出 sliderReleased，
    // 所以再用 actionTriggered 兜底，保证这些操作也能跳转。
    // 键盘与滑块槽的翻页操作不会发出 sliderReleased。
    connect(progressSlider_, &QSlider::actionTriggered, this, [this](int action) {
        if (duration_ > 0 && action != QAbstractSlider::SliderMove && !progressSlider_->isSliderDown())
            emit seekRequested(qRound64(static_cast<double>(duration_)
                                        * progressSlider_->sliderPosition() / progressSteps));
    });
    return panel;
}

QWidget* MainWindow::createLibraryPanel()
{
    QVBoxLayout* layout = nullptr;
    auto* panel = makePanel(layout);

    auto* header = new QHBoxLayout;
    header->addWidget(heading(tr("告警音库")));
    header->addStretch();
    libraryCount_ = mutedLabel();
    header->addWidget(libraryCount_);
    layout->addLayout(header);

    libraryList_ = makeList(tr("告警音列表"));
    libraryList_->setObjectName(QStringLiteral("libraryList"));
    // 允许我们自己弹出右键菜单（默认菜单是空的）。
    libraryList_->setContextMenuPolicy(Qt::CustomContextMenu);
    layout->addWidget(libraryList_, 1);

    auto* actions = new QHBoxLayout;
    auto* importButton = new QPushButton(tr("批量导入"));
    importButton->setProperty("accent", true);  // accent=true 让 QSS 显示成主按钮
    previewButton_ = new QPushButton(tr("试听"));
    editButton_ = new QPushButton(tr("名称 / 等级"));
    deleteButton_ = new QPushButton(tr("删除"));
    actions->addWidget(importButton);
    actions->addStretch();
    actions->addWidget(previewButton_);
    actions->addWidget(editButton_);
    actions->addWidget(deleteButton_);
    layout->addLayout(actions);

    connect(importButton, &QPushButton::clicked, this, &MainWindow::importSounds);
    connect(previewButton_, &QPushButton::clicked, this, &MainWindow::previewSound);
    connect(editButton_, &QPushButton::clicked, this, &MainWindow::editSound);
    connect(deleteButton_, &QPushButton::clicked, this, &MainWindow::deleteSound);
    // 选中项变化时，根据“有没有选中”启用/禁用右侧按钮。
    connect(libraryList_, &QListWidget::currentItemChanged, this, &MainWindow::updateLibraryActions);
    // 双击（或回车激活）列表项时直接试听。
    connect(libraryList_, &QListWidget::itemActivated, this, &MainWindow::previewSound);

    // 右键菜单：先选中鼠标下的条目，再弹出“试听/编辑/删除”。
    connect(libraryList_, &QListWidget::customContextMenuRequested, this, [this](const QPoint& point) {
        auto* item = libraryList_->itemAt(point);
        if (!item)
            return;

        libraryList_->setCurrentItem(item);
        QMenu menu(this);
        menu.addAction(tr("试听"), this, &MainWindow::previewSound);
        menu.addAction(tr("编辑名称 / 等级"), this, &MainWindow::editSound);
        menu.addSeparator();
        menu.addAction(tr("删除条目"), this, &MainWindow::deleteSound);
        // 把列表坐标转换成屏幕坐标，菜单才能出现在鼠标位置。
        menu.exec(libraryList_->viewport()->mapToGlobal(point));
    });
    return panel;
}

QWidget* MainWindow::createSettingsPanel()
{
    QVBoxLayout* layout = nullptr;
    auto* panel = makePanel(layout);

    auto* header = new QHBoxLayout;
    header->addWidget(heading(tr("模拟设备事件")));
    header->addStretch();
    lastTrigger_ = mutedLabel(tr("等待触发"));
    header->addWidget(lastTrigger_);
    layout->addLayout(header);

    // 三个按钮模拟三种设备事件；真实项目里这些事件来自 PLC/传感器/网络。
    auto* triggers = new QHBoxLayout;
    for (auto level : {AlarmLevel::Info, AlarmLevel::Warning, AlarmLevel::Critical}) {
        auto* button = new QPushButton(tr("触发%1").arg(levelLabel(level)));
        triggers->addWidget(button, 1);
        // lambda 捕获 level 的值（不是引用），每个按钮各自记住自己的等级。
        connect(button, &QPushButton::clicked, this, [this, level] {
            lastTrigger_->setText(tr("最近触发  %1").arg(levelLabel(level)));
            emit triggerRequested(level);
        });
    }
    layout->addLayout(triggers);

    // 静默时段：复选框 + 开始/结束时间。
    auto* quietRow = new QHBoxLayout;
    quietRow->setSpacing(9);
    quietCheck_ = new QCheckBox(tr("静默时段"));
    quietStart_ = new QTimeEdit;
    quietEnd_ = new QTimeEdit;
    quietStart_->setAccessibleName(tr("静默开始时间"));
    quietEnd_->setAccessibleName(tr("静默结束时间"));
    for (auto* editor : {quietStart_, quietEnd_}) {
        editor->setDisplayFormat(QStringLiteral("HH:mm"));
        editor->setMinimumWidth(86);
        editor->setKeyboardTracking(false);  // 输入完整时间后才触发 timeChanged
    }
    quietRow->addWidget(quietCheck_);
    quietRow->addWidget(quietStart_);
    quietRow->addWidget(mutedLabel(tr("至")));
    quietRow->addWidget(quietEnd_);
    quietRow->addStretch();
    layout->addLayout(quietRow);

    // 勾选/取消时，同时切换时间编辑框可用状态并保存设置。
    connect(quietCheck_, &QCheckBox::toggled, this, [this](bool enabled) {
        setQuietEditorsEnabled(enabled);
        sendSettings();
    });
    connect(quietStart_, &QTimeEdit::timeChanged, this, &MainWindow::sendSettings);
    connect(quietEnd_, &QTimeEdit::timeChanged, this, &MainWindow::sendSettings);
    return panel;
}

QWidget* MainWindow::createQueuePanel()
{
    QVBoxLayout* layout = nullptr;
    auto* panel = makePanel(layout);

    auto* header = new QHBoxLayout;
    header->addWidget(heading(tr("自动播报队列")));
    header->addStretch();
    queueCount_ = mutedLabel();
    header->addWidget(queueCount_);
    layout->addLayout(header);

    queueList_ = makeList(tr("自动播报队列"));
    queueList_->setObjectName(QStringLiteral("queueList"));
    // 队列只用于查看，不允许用户选中/编辑。
    queueList_->setSelectionMode(QAbstractItemView::NoSelection);
    layout->addWidget(queueList_, 1);
    return panel;
}

QWidget* MainWindow::createLogPanel()
{
    QVBoxLayout* layout = nullptr;
    auto* panel = makePanel(layout);

    auto* header = new QHBoxLayout;
    header->addWidget(heading(tr("播报日志")));
    header->addStretch();
    header->addWidget(mutedLabel(tr("最新优先")));
    layout->addLayout(header);

    logList_ = makeList(tr("播报日志列表"));
    logList_->setObjectName(QStringLiteral("logList"));
    layout->addWidget(logList_, 1);
    return panel;
}

void MainWindow::setSounds(const QList<AlarmSound>& sounds)
{
    // 重建列表前，先记住当前选中的是哪个数据库 id，
    // 这样刷新后还能选中同一条，而不是跳回第一行。
    const int oldRow = libraryList_->currentRow();
    const qint64 selectedId = oldRow >= 0 ? libraryList_->currentItem()->data(Qt::UserRole).toLongLong() : 0;
    sounds_ = sounds;

    // QSignalBlocker 在作用域内临时屏蔽 currentItemChanged 等信号。
    // clear()/addItem() 会触发选中变化，如果不屏蔽，可能提前触发按钮状态更新，
    // 甚至产生“界面 -> 控制器”的反馈循环。
    const QSignalBlocker blocker(libraryList_);
    libraryList_->clear();
    int selectedRow = -1;
    for (const auto& sound : sounds_) {
        auto* item = listRow(tr("[%1]  %2").arg(levelLabel(sound.level), sound.name), audioTooltip(sound));
        // 关键：列表项只保存数据库 id，不复制整个对象。
        // 之后通过 id 到 sounds_ 里查最新数据，删除/排序都不会指错。
        item->setData(Qt::UserRole, sound.id);
        if (sound.level == AlarmLevel::Critical)
            item->setForeground(QColor(QStringLiteral("#ffc99d")));  // 严重级别用橙色突出
        libraryList_->addItem(item);
        if (sound.id == selectedId)
            selectedRow = libraryList_->count() - 1;
    }
    if (!sounds_.isEmpty()) {
        if (selectedRow < 0)
            selectedRow = qBound(0, oldRow, libraryList_->count() - 1);
        libraryList_->setCurrentRow(selectedRow);
    }
    libraryCount_->setText(tr("%1 条").arg(sounds_.size()));
    updateLibraryActions();
}

void MainWindow::setSettings(const AppSettings& settings)
{
    // 把设置写回控件时，必须屏蔽这些控件的信号。
    // 否则 setValue()/setChecked() 会触发 valueChanged/toggled，
    // 又调用 sendSettings() 把设置再发回控制器，形成回环。
    const QSignalBlocker blockVolume(volumeSlider_);
    const QSignalBlocker blockMode(modeBox_);
    const QSignalBlocker blockQuiet(quietCheck_);
    const QSignalBlocker blockQuietStart(quietStart_);
    const QSignalBlocker blockQuietEnd(quietEnd_);

    volumeSlider_->setValue(settings.volume);
    volumeValue_->setText(QStringLiteral("%1%").arg(volumeSlider_->value()));
    // findData 按“实际值”找下标，而不是假设枚举顺序和下拉顺序一致。
    modeBox_->setCurrentIndex(modeBox_->findData(static_cast<int>(settings.mode)));
    quietCheck_->setChecked(settings.quietEnabled);
    quietStart_->setTime(settings.quietStart);
    quietEnd_->setTime(settings.quietEnd);
    setQuietEditorsEnabled(settings.quietEnabled);
}

void MainWindow::setQueue(const QList<PlaybackItem>& queue)
{
    // 重建列表会重置滚动位置，先记住再恢复，避免用户正在看的位置跳走。
    const int scrollPosition = queueList_->verticalScrollBar()->value();
    queueList_->clear();
    for (qsizetype index = 0; index < queue.size(); ++index) {
        const auto& entry = queue.at(index);
        auto* item = listRow(tr("%1. [%2]  %3").arg(index + 1).arg(levelLabel(entry.sound.level), entry.sound.name),
                             entry.eventName + QLatin1Char('\n') + audioTooltip(entry.sound));
        queueList_->addItem(item);
    }
    queueList_->verticalScrollBar()->setValue(scrollPosition);
    queueCount_->setText(queue.isEmpty() ? tr("暂无待播") : tr("%1 条未完成").arg(queue.size()));
}

void MainWindow::setLogs(const QList<LogEntry>& logs)
{
    // 数据库按“最新在前”读出；这里倒序插入到列表顶部，保持同样的视觉顺序。
    logList_->clear();
    for (auto iterator = logs.crbegin(); iterator != logs.crend(); ++iterator)
        addLog(*iterator);
}

void MainWindow::addLog(const LogEntry& entry)
{
    // 主标题优先显示音频名；没有音频名（如“未配置”）时退而显示事件名。
    const QString subject = entry.soundName.isEmpty() ? entry.eventName : entry.soundName;
    // 详细内容放进 tooltip，支持多行。
    const QString detail = tr("%1  [%2]\n事件：%3\n音频：%4\n结果：%5")
                               .arg(entry.time.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                                    levelLabel(entry.level), entry.eventName,
                                    entry.soundName.isEmpty() ? tr("无") : entry.soundName, entry.result);
    auto* item = listRow(tr("%1  ·  %2  ·  %3").arg(entry.time.toLocalTime().toString(QStringLiteral("MM-dd HH:mm:ss")),
                                                  subject, entry.result), detail);
    // 新日志插到最上面，实现“最新优先”。
    logList_->insertItem(0, item);
}

void MainWindow::setPlaybackState(const QString& status, const QString& currentName, bool playing, bool paused)
{
    playbackStatus_->setText(status);
    // 状态胶囊的颜色由动态属性 state 控制：
    //   warning -> 橙色（已暂停），active -> 绿色（播放中），空 -> 默认灰色。
    const auto state = paused ? QStringLiteral("warning") : playing ? QStringLiteral("active") : QString();
    if (playbackStatus_->property("state").toString() != state) {
        playbackStatus_->setProperty("state", state);
        // 动态属性改变后 QSS 不会自动重算，必须 unpolish + polish 重新应用样式。
        playbackStatus_->style()->unpolish(playbackStatus_);
        playbackStatus_->style()->polish(playbackStatus_);
    }
    currentAlarm_->setText(currentName.isEmpty() ? tr("等待设备告警或手动试听") : currentName);
    currentAlarm_->setToolTip(currentName.isEmpty() ? QString() : QStringLiteral("<p>%1</p>").arg(currentName.toHtmlEscaped()));
    // 根据状态更新按钮文字和可用性。
    pauseButton_->setText(paused ? tr("继续") : tr("暂停"));
    pauseButton_->setEnabled(playing || paused);
    stopButton_->setEnabled(playing || paused || !currentName.isEmpty());
}

void MainWindow::setProgress(qint64 position, qint64 duration)
{
    duration_ = qMax<qint64>(0, duration);
    progressSlider_->setEnabled(duration_ > 0);
    totalTime_->setText(formatPosition(duration_));
    // 用户正在拖动进度条时，不要用播放器回报的位置覆盖手柄，
    // 否则手柄会被“抢回去”，手感很差。
    if (!progressSlider_->isSliderDown()) {
        position = qBound<qint64>(0, position, duration_);
        // 毫秒 -> 0~1000 刻度；duration 为 0 时避免除零。
        progressSlider_->setValue(duration_ > 0
                                      ? qRound(static_cast<double>(position) * progressSteps / duration_)
                                      : 0);
        updatePositionText(position);
    }
}

void MainWindow::showNotice(const QString& message)
{
    statusBar()->showMessage(message);
}

const AlarmSound* MainWindow::selectedSound() const
{
    const auto* item = libraryList_->currentItem();
    if (!item)
        return nullptr;

    // 用 UserRole 里的数据库 id 到内存副本里查完整对象。
    // 比“按行号取 sounds_[row]”可靠：排序、删除后行号会变，id 不会。
    // UserRole 保存稳定的数据库 ID，排序或删除不会让操作指向别的告警音。
    const qint64 id = item->data(Qt::UserRole).toLongLong();
    const auto sound = std::find_if(sounds_.cbegin(), sounds_.cend(), [id](const AlarmSound& value) {
        return value.id == id;
    });
    return sound == sounds_.cend() ? nullptr : &*sound;
}

void MainWindow::importSounds()
{
    // 只负责“选文件”，真正的导入（判重、写库）交给控制器。
    const auto paths = QFileDialog::getOpenFileNames(this, tr("导入告警音"), {},
                                                      tr("音频文件 (*.wav *.mp3 *.flac *.ogg *.m4a *.aac *.wma);;所有文件 (*)"));
    if (!paths.isEmpty())
        emit importRequested(paths);
}

void MainWindow::previewSound()
{
    if (const auto* sound = selectedSound())
        emit previewRequested(*sound);
}

void MainWindow::editSound()
{
    const auto* selected = selectedSound();
    if (!selected)
        return;
    // 复制一份再改，用户点“取消”时不会影响原对象。
    auto updated = *selected;

    QDialog dialog(this);
    dialog.setWindowTitle(tr("编辑告警音"));
    dialog.setMinimumWidth(340);
    auto* layout = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout;
    auto* name = new QLineEdit(updated.name);
    name->setMaxLength(160);
    auto* level = new QComboBox;
    for (auto value : {AlarmLevel::Info, AlarmLevel::Warning, AlarmLevel::Critical})
        level->addItem(levelLabel(value), static_cast<int>(value));
    level->setCurrentIndex(level->findData(static_cast<int>(updated.level)));
    auto* filename = mutedLabel(QFileInfo(updated.path).fileName());
    filename->setWordWrap(true);
    filename->setToolTip(QDir::toNativeSeparators(updated.path));
    form->addRow(tr("名称"), name);
    form->addRow(tr("告警等级"), level);
    form->addRow(tr("音频文件"), filename);
    layout->addLayout(form);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    auto* save = buttons->button(QDialogButtonBox::Ok);
    save->setText(tr("保存"));
    save->setProperty("accent", true);
    save->setEnabled(!name->text().trimmed().isEmpty());
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    layout->addWidget(buttons);
    // 名称为空时禁用“保存”，避免存入没有名字的条目。
    connect(name, &QLineEdit::textChanged, &dialog, [save](const QString& value) {
        save->setEnabled(!value.trimmed().isEmpty());
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() == QDialog::Accepted) {
        updated.name = name->text().trimmed();
        updated.level = static_cast<AlarmLevel>(level->currentData().toInt());
        emit editRequested(updated);
    }
}

void MainWindow::deleteSound()
{
    const auto* selected = selectedSound();
    if (!selected)
        return;
    const auto sound = *selected;  // 复制一份，后面弹窗期间原数据可能变化

    // 自定义确认框：默认按钮设为“取消”，防止误按回车删掉数据。
    QMessageBox dialog(QMessageBox::Question, tr("删除告警音"),
                       tr("确定从音库删除“%1”？").arg(sound.name), QMessageBox::NoButton, this);
    dialog.setTextFormat(Qt::PlainText);
    auto* confirm = dialog.addButton(tr("删除"), QMessageBox::AcceptRole);
    auto* cancel = dialog.addButton(tr("取消"), QMessageBox::RejectRole);
    dialog.setDefaultButton(cancel);
    dialog.exec();
    if (dialog.clickedButton() == confirm)
        emit deleteRequested(sound.id);
}

void MainWindow::sendSettings()
{
    // 把所有设置控件当前的值收集成一个 AppSettings，一次性发出去。
    // 控制器负责保存到数据库并同步给播放线程。
    AppSettings settings;
    settings.volume = volumeSlider_->value();
    settings.mode = static_cast<PlaybackMode>(modeBox_->currentData().toInt());
    settings.quietEnabled = quietCheck_->isChecked();
    settings.quietStart = quietStart_->time();
    settings.quietEnd = quietEnd_->time();
    emit settingsChanged(settings);
}

void MainWindow::updateLibraryActions()
{
    // 没有选中项时禁用“试听/编辑/删除”，避免对空指针操作。
    const bool selected = selectedSound() != nullptr;
    previewButton_->setEnabled(selected);
    editButton_->setEnabled(selected);
    deleteButton_->setEnabled(selected);
}

void MainWindow::setQuietEditorsEnabled(bool enabled)
{
    // 静默未启用时，时间编辑框变灰不可编辑。
    quietStart_->setEnabled(enabled);
    quietEnd_->setEnabled(enabled);
}

void MainWindow::updatePositionText(qint64 position)
{
    elapsedTime_->setText(formatPosition(position));
}

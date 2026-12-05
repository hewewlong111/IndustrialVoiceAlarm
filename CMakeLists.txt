# =============================================================================
# CMakeLists.txt —— 构建脚本
#
# CMake 不直接编译代码，而是先生成 Visual Studio 工程（.slnx/.vcxproj），
# 再由 MSBuild 调用 MSVC 编译。理解这个文件就能理解“项目由哪些部分组成”。
# =============================================================================
cmake_minimum_required(VERSION 3.24)
project(IndustrialVoiceAlarm VERSION 1.0 LANGUAGES CXX)

# 使用 C++17，并要求编译器必须支持（否则配置阶段直接报错）。
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 查找 Qt6，至少 6.8；实际版本由 CMakeCache.txt 里的 Qt6_DIR 决定。
# 只引入用到的模块：Widgets(界面)、Multimedia(播放)、Sql(SQLite)。
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Multimedia Sql)

# Qt 官方推荐的工程初始化：开启 AUTOMOC/AUTORCC/AUTOUIC 等。
# 其中 AUTOMOC 会为带 Q_OBJECT 的头文件自动生成 moc_*.cpp（见前面的讨论）。
qt_standard_project_setup()

# 定义可执行程序。WIN32 表示这是 GUI 程序（不弹出控制台窗口）。
# 这里列出的文件会出现在 Visual Studio 解决方案资源管理器里。
qt_add_executable(IndustrialVoiceAlarm WIN32
    src/main.cpp
    src/Models.h
    src/AlarmController.h
    src/AlarmController.cpp
    src/MainWindow.h
    src/MainWindow.cpp
    src/PanelStyle.h
    src/PlaybackWorker.h
    src/PlaybackWorker.cpp
    src/AlarmDatabase.h
    src/AlarmDatabase.cpp
)

# 把 assets 目录下的三个 wav 编译进 exe 内部资源。
# 运行时可以用 ":/audio/info.wav" 这样的路径访问，不依赖外部文件。
qt_add_resources(IndustrialVoiceAlarm "demo_audio"
    PREFIX "/audio"
    BASE "assets"
    FILES assets/info.wav assets/warning.wav assets/critical.wav
)

# 链接 Qt 模块。头文件里的 #include 只是声明，真正实现来自这些库。
target_link_libraries(IndustrialVoiceAlarm PRIVATE Qt6::Widgets Qt6::Multimedia Qt6::Sql)

if(MSVC)
    # /utf-8：源码按 UTF-8 解析（本项目有大量中文）
    # /W4  ：开启较严格的警告级别
    target_compile_options(IndustrialVoiceAlarm PRIVATE /utf-8 /W4)
endif()

if(WIN32)
    # 构建完成后自动运行 windeployqt，把 Qt DLL、平台插件、多媒体后端、
    # SQLite 驱动复制到 exe 同目录，这样双击 exe 就能独立运行。
    find_program(WINDEPLOYQT_EXECUTABLE NAMES windeployqt
        HINTS "${Qt6_DIR}/../../../bin" NO_DEFAULT_PATH REQUIRED)
    add_custom_command(TARGET IndustrialVoiceAlarm POST_BUILD
        COMMAND "${WINDEPLOYQT_EXECUTABLE}"
            --no-compiler-runtime --no-translations
            "$<TARGET_FILE:IndustrialVoiceAlarm>"
        # 额外复制 Qt 自带的中文翻译，供 main.cpp 里的 QTranslator 加载。
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:IndustrialVoiceAlarm>/translations"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${Qt6_DIR}/../../../translations/qtbase_zh_CN.qm"
            "$<TARGET_FILE_DIR:IndustrialVoiceAlarm>/translations/qtbase_zh_CN.qm"
        COMMENT "Deploying Qt libraries, audio backend and SQLite driver"
        VERBATIM
    )
    # 在 Visual Studio 里把本项目设为默认启动项目（按 F5 直接运行它）。
    set_property(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" PROPERTY VS_STARTUP_PROJECT IndustrialVoiceAlarm)
endif()

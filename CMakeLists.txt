cmake_minimum_required(VERSION 3.24)
project(IndustrialVoiceAlarm VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Multimedia Sql)
qt_standard_project_setup()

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
qt_add_resources(IndustrialVoiceAlarm "demo_audio"
    PREFIX "/audio"
    BASE "assets"
    FILES assets/info.wav assets/warning.wav assets/critical.wav
)
target_link_libraries(IndustrialVoiceAlarm PRIVATE Qt6::Widgets Qt6::Multimedia Qt6::Sql)

if(MSVC)
    target_compile_options(IndustrialVoiceAlarm PRIVATE /utf-8 /W4)
endif()

if(WIN32)
    find_program(WINDEPLOYQT_EXECUTABLE NAMES windeployqt
        HINTS "${Qt6_DIR}/../../../bin" NO_DEFAULT_PATH REQUIRED)
    add_custom_command(TARGET IndustrialVoiceAlarm POST_BUILD
        COMMAND "${WINDEPLOYQT_EXECUTABLE}"
            --no-compiler-runtime --no-translations
            "$<TARGET_FILE:IndustrialVoiceAlarm>"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:IndustrialVoiceAlarm>/translations"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${Qt6_DIR}/../../../translations/qtbase_zh_CN.qm"
            "$<TARGET_FILE_DIR:IndustrialVoiceAlarm>/translations/qtbase_zh_CN.qm"
        COMMENT "Deploying Qt libraries, audio backend and SQLite driver"
        VERBATIM
    )
    set_property(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" PROPERTY VS_STARTUP_PROJECT IndustrialVoiceAlarm)
endif()

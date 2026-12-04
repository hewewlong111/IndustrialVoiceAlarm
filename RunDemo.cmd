@echo off
setlocal
set "ALARM_EXE=%~dp0build\vs2026\Debug\IndustrialVoiceAlarm.exe"
if not exist "%ALARM_EXE%" (
    echo The Debug build is missing. Open README.md for build instructions.
    pause
    exit /b 1
)
start "" "%ALARM_EXE%"

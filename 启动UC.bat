@echo off
setlocal
chcp 65001 >nul

set "ROOT=%~dp0"
set "QT=G:\dev\Qt\6.5.3\msvc2019_64"
set "FF=G:\dev\ffmpeg_tool\ffmpeg-master-latest-win64-gpl-shared"
set "VCPKG=G:\dev\vcpkg\installed\x64-windows"
set "EXE=%ROOT%build\release\RoboMasterClient2025.exe"

if not exist "%EXE%" (
    echo [ERROR] Not found: %EXE%
    pause
    exit /b 1
)

set "PATH=%QT%\bin;%FF%\bin;%VCPKG%\bin;%PATH%"
set "QT_PLUGIN_PATH=%QT%\plugins"
set "QML2_IMPORT_PATH=%QT%\qml"

cd /d "%ROOT%build\release"
echo Starting UC client...
start "" "%EXE%" %*
exit /b 0

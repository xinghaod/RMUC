@echo off
setlocal
set "QT_BIN=G:\dev\Qt\6.5.3\msvc2019_64\bin"
set "VCPKG_BIN=G:\dev\vcpkg\installed\x64-windows\bin"
set "FFMPEG_BIN=G:\dev\ffmpeg_tool\ffmpeg-master-latest-win64-gpl-shared\bin"
set "APP_DIR=%~dp0build\release"
set "PATH=%QT_BIN%;%VCPKG_BIN%;%FFMPEG_BIN%;%PATH%"
set "QT_PLUGIN_PATH=G:\dev\Qt\6.5.3\msvc2019_64\plugins"
set "QML2_IMPORT_PATH=G:\dev\Qt\6.5.3\msvc2019_64\qml"
if not exist "%APP_DIR%\RoboMasterClient2025.exe" goto noexe
cd /d "%APP_DIR%"
start "" "RoboMasterClient2025.exe"
exit /b 0
:noexe
echo [ERROR] exe not found: %APP_DIR%\RoboMasterClient2025.exe
pause
exit /b 1

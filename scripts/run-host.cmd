@echo off
setlocal
cd /d "%~dp0.."
set "APP=dist\LyricsScreen-native-win-x64\bin\LyricsBridge.exe"
if not exist "%APP%" call scripts\build-host.cmd
if not exist "%APP%" exit /b 1
"%APP%" %*

@echo off
setlocal
cd /d "%~dp0.."
call scripts\resolve-host.cmd || exit /b 1
set "APP=%HOST_DIR%\LyricsScreen.exe"
if not exist "%APP%" exit /b 1
start "" "%APP%" %*

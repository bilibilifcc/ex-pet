@echo off
chcp 65001 >nul
setlocal
if "%~1"=="" (
    set /p "YUESHEFEI_DEVICE=Device IP: "
) else (
    set "YUESHEFEI_DEVICE=%~1"
)
if not defined YUESHEFEI_DEVICE exit /b 1
call "%~dp0run-gui.cmd"

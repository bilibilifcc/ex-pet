@echo off
setlocal
set "TASK_PORT=%~1"
if not defined TASK_PORT set "TASK_PORT=COM7"
call D:\Environments\ESP32P4Env\activate.bat
if errorlevel 1 exit /b 1
idf.py -C "%~dp0." -p "%TASK_PORT%" flash
if errorlevel 1 pause

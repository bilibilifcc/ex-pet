@echo off
setlocal
for %%I in ("%~dp0..") do set "TASK_ROOT=%%~fI"
set "TASK_PORT=%~1"
if not defined TASK_PORT set "TASK_PORT=COM7"
call D:\Environments\ESP32P4Env\activate.bat
if errorlevel 1 exit /b 1
idf.py -C "%TASK_ROOT%\." -p "%TASK_PORT%" flash
if errorlevel 1 pause

@echo off
setlocal
for %%I in ("%~dp0..") do set "TASK_ROOT=%%~fI"
call D:\Environments\ESP32P4Env\activate.bat
if errorlevel 1 exit /b 1
idf.py -C "%TASK_ROOT%\." build

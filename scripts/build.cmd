@echo off
setlocal
for %%I in ("%~dp0..") do set "TASK_ROOT=%%~fI"
call "%~dp0idf-env.cmd"
if errorlevel 1 exit /b 1
idf.py -C "%TASK_ROOT%\." build

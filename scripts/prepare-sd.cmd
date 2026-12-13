@echo off
setlocal
for %%I in ("%~dp0..") do set "TASK_ROOT=%%~fI"
chcp 65001 >nul
set "PYTHONIOENCODING=utf-8"
if "%~1"=="" (
  echo Usage: prepare-sd.cmd G:\
  exit /b 1
)
where py >nul 2>nul && (set "PY=py -3") || (set "PY=python")
%PY% "%TASK_ROOT%\tools\copy_assets.py" "%~f1\."
if errorlevel 1 pause

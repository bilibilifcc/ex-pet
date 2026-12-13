@echo off
setlocal
for %%I in ("%~dp0..") do set "TASK_ROOT=%%~fI"
chcp 65001 >nul
set "PYTHONIOENCODING=utf-8"
if "%~1"=="" (
  echo Usage: prepare-sd.cmd G:\
  exit /b 1
)
where python >nul 2>nul && (set "PY=python") || (set "PY=py -3")
%PY% "%TASK_ROOT%\tools\copy_assets.py" "%~f1\."
if errorlevel 1 pause

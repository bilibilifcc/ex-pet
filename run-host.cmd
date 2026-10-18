@echo off
setlocal
chcp 65001 >nul
set "PYTHONIOENCODING=utf-8"
set "TASK_PYTHON=%~dp0.venv\Scripts\python.exe"
if not exist "%TASK_PYTHON%" (
  "D:\Environments\ESP32P4Env\tools\tools\idf-python\3.11.2\python.exe" -m venv "%~dp0.venv"
  if errorlevel 1 exit /b 1
)
"%TASK_PYTHON%" -c "import serial; import winrt.windows.media.control" >nul 2>&1
if errorlevel 1 (
  "%TASK_PYTHON%" -m pip install -r "%~dp0tools\requirements.txt"
  if errorlevel 1 exit /b 1
)
"%TASK_PYTHON%" "%~dp0tools\run_host.py" %*
if errorlevel 1 pause

@echo off
setlocal
for %%I in ("%~dp0..") do set "TASK_ROOT=%%~fI"
chcp 65001 >nul
set "PYTHONIOENCODING=utf-8"
set "TASK_PYTHON=%TASK_ROOT%\.venv\Scripts\python.exe"
if not exist "%TASK_PYTHON%" (
  "D:\Environments\ESP32P4Env\tools\tools\idf-python\3.11.2\python.exe" -m venv "%TASK_ROOT%\.venv"
  if errorlevel 1 exit /b 1
)
"%TASK_PYTHON%" -c "from importlib.util import find_spec; import websocket, httpx, keyring; import winrt.windows.media.control; from PySide6 import QtWidgets, QtNetwork; assert find_spec('scipy') and find_spec('PySide6.QtMultimedia')" >nul 2>&1
if errorlevel 1 (
  "%TASK_PYTHON%" -m pip install -r "%TASK_ROOT%\tools\requirements.txt"
  if errorlevel 1 (
    pause
    exit /b 1
  )
)
start "" "%TASK_ROOT%\.venv\Scripts\pythonw.exe" "%TASK_ROOT%\tools\gui.py" %*

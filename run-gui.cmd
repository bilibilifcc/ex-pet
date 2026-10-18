@echo off
setlocal
chcp 65001 >nul
set "PYTHONIOENCODING=utf-8"
set "TASK_PYTHON=%~dp0.venv\Scripts\python.exe"
if not exist "%TASK_PYTHON%" (
  "D:\Environments\ESP32P4Env\tools\tools\idf-python\3.11.2\python.exe" -m venv "%~dp0.venv"
  if errorlevel 1 exit /b 1
)
"%TASK_PYTHON%" -c "import serial; import winrt.windows.media.control; from PySide6 import QtWidgets, QtNetwork" >nul 2>&1
if errorlevel 1 (
  "%TASK_PYTHON%" -m pip install -r "%~dp0tools\requirements.txt"
  if errorlevel 1 (
    pause
    exit /b 1
  )
)
start "" "%~dp0.venv\Scripts\pythonw.exe" "%~dp0tools\gui.py" %*

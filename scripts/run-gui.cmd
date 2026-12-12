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
"%TASK_PYTHON%" -c "import websocket, httpx, keyring, PIL; import winrt.windows.media.control" >nul 2>&1
if errorlevel 1 (
  "%TASK_PYTHON%" -m pip install -r "%TASK_ROOT%\tools\requirements.txt"
  if errorlevel 1 (
    pause
    exit /b 1
  )
)
if not defined QT_ROOT set "QT_ROOT=D:\anaconda\Library"
if not exist "%TASK_ROOT%\build-host\LyricsScreen.exe" (
  call "%~dp0build-host.cmd"
  if errorlevel 1 (
    pause
    exit /b 1
  )
)
set "PATH=%QT_ROOT%\bin;%PATH%"
set "QT_PLUGIN_PATH=%QT_ROOT%\plugins"
set "QT_QPA_PLATFORM=windows:fontengine=gdi"
start "" "%TASK_ROOT%\build-host\LyricsScreen.exe" %*

@echo off
setlocal
for %%I in ("%~dp0..") do set "TASK_ROOT=%%~fI"
chcp 65001 >nul
call D:\Programs\VS2026\VC\Auxiliary\Build\vcvars64.bat
if errorlevel 1 exit /b 1
cmake -S "%TASK_ROOT%\simulator" -B "%TASK_ROOT%\simulator\build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM=D:/Environments/ESP32P4Env/tools/tools/ninja/1.12.1/ninja.exe
if errorlevel 1 exit /b 1
cmake --build "%TASK_ROOT%\simulator\build" -j 6
if errorlevel 1 exit /b 1
if not exist "%TASK_ROOT%\.venv\Scripts\python.exe" (
  "D:\Environments\ESP32P4Env\tools\tools\idf-python\3.11.2\python.exe" -m venv "%TASK_ROOT%\.venv"
  if errorlevel 1 exit /b 1
)
"%TASK_ROOT%\.venv\Scripts\python.exe" -c "import winrt.windows.media.control" >nul 2>&1
if errorlevel 1 (
  "%TASK_ROOT%\.venv\Scripts\python.exe" -m pip install -r "%TASK_ROOT%\tools\lyrics_host\requirements.txt"
  if errorlevel 1 exit /b 1
)
"%TASK_ROOT%\.venv\Scripts\python.exe" "%TASK_ROOT%\tools\run_preview.py" %*

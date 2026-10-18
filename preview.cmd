@echo off
setlocal
chcp 65001 >nul
call D:\Programs\VS2026\VC\Auxiliary\Build\vcvars64.bat
if errorlevel 1 exit /b 1
cmake -S "%~dp0simulator" -B "%~dp0simulator\build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM=D:/Environments/ESP32P4Env/tools/tools/ninja/1.12.1/ninja.exe
if errorlevel 1 exit /b 1
cmake --build "%~dp0simulator\build" -j 6
if errorlevel 1 exit /b 1
if not exist "%~dp0.venv\Scripts\python.exe" (
  "D:\Environments\ESP32P4Env\tools\tools\idf-python\3.11.2\python.exe" -m venv "%~dp0.venv"
  if errorlevel 1 exit /b 1
)
"%~dp0.venv\Scripts\python.exe" -c "import winrt.windows.media.control" >nul 2>&1
if errorlevel 1 (
  "%~dp0.venv\Scripts\python.exe" -m pip install -r "%~dp0tools\lyrics_host\requirements.txt"
  if errorlevel 1 exit /b 1
)
"%~dp0.venv\Scripts\python.exe" "%~dp0tools\run_preview.py" %*

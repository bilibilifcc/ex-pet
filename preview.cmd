@echo off
setlocal
chcp 65001 >nul
call D:\Programs\VS2026\VC\Auxiliary\Build\vcvars64.bat
if errorlevel 1 exit /b 1
cmake -S "%~dp0simulator" -B "%~dp0simulator\build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM=D:/Environments/ESP32P4Env/tools/tools/ninja/1.12.1/ninja.exe
if errorlevel 1 exit /b 1
cmake --build "%~dp0simulator\build" -j 6
if errorlevel 1 exit /b 1
"%~dp0simulator\build\LyricsP4Preview.exe" %*

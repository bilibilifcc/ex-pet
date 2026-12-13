@echo off
setlocal
cd /d "%~dp0.."
cmake --preset desktop || exit /b 1
cmake --build --preset desktop-release --parallel 6 || exit /b 1
ctest --preset desktop || exit /b 1
cmake --install build-host/cmake --config Release
exit /b %errorlevel%

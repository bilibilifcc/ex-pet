@echo off
setlocal
cd /d "%~dp0.."
call scripts\cmake-env.cmd || exit /b 1
cmake --preset simulator || exit /b 1
cmake --build --preset simulator --parallel 6 || exit /b 1
call scripts\run-host.cmd --preview "%CD%\build-host\preview\simulator\Release\LyricsP4Preview.exe" %*

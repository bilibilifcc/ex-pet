@echo off
setlocal
cd /d "%~dp0.."
call scripts\cmake-env.cmd || exit /b 1
rem CMake 3.30 may crash in find_program when the working directory contains non-ASCII.
set "SOURCE=%CD%"
cd /d "%SystemRoot%" || exit /b 1
cmake -S "%SOURCE%" --preset simulator || exit /b 1
cd /d "%SOURCE%" || exit /b 1
cmake --build --preset simulator --parallel 6 || exit /b 1
call scripts\run-host.cmd --preview "%CD%\build-host\preview\simulator\Release\LyricsP4Preview.exe" %*

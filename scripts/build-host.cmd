@echo off
setlocal
cd /d "%~dp0.."
call scripts\cmake-env.cmd || exit /b 1
rem CMake 3.30 may crash in find_program when the working directory contains non-ASCII.
set "SOURCE=%CD%"
cd /d "%SystemRoot%" || exit /b 1
cmake -S "%SOURCE%" --preset desktop %* || exit /b 1
cd /d "%SOURCE%" || exit /b 1
cmake --build --preset desktop-release --parallel 6 || exit /b 1
ctest --preset desktop || exit /b 1
set /p EDITION=<build-host\desktop\edition.txt
cmake --install build-host/desktop --config Release --prefix "dist/LyricsScreen-%EDITION%-win-x64" || exit /b 1
copy /y build-host\desktop\edition.txt build-host\installed.txt >nul || exit /b 1
echo Ready: dist\LyricsScreen-%EDITION%-win-x64\LyricsScreen.exe

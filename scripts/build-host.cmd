@echo off
setlocal
cd /d "%~dp0.."
call scripts\cmake-env.cmd || exit /b 1
cmake --preset desktop %* || exit /b 1
cmake --build --preset desktop-release --parallel 6 || exit /b 1
ctest --preset desktop || exit /b 1
set /p EDITION=<build-host\desktop\edition.txt
cmake --install build-host/desktop --config Release --prefix "dist/LyricsScreen-%EDITION%-win-x64" || exit /b 1
copy /y build-host\desktop\edition.txt build-host\installed.txt >nul || exit /b 1
echo Ready: dist\LyricsScreen-%EDITION%-win-x64\LyricsScreen.exe

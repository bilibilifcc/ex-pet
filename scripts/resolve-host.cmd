@echo off
if not exist build-host\installed.txt call scripts\build-host.cmd
if not exist build-host\installed.txt exit /b 1
set /p EDITION=<build-host\installed.txt
set "HOST_DIR=dist\LyricsScreen-%EDITION%-win-x64"
if not exist "%HOST_DIR%\LyricsScreen.exe" (
  call scripts\build-host.cmd || exit /b 1
  set /p EDITION=<build-host\installed.txt
)
set "HOST_DIR=dist\LyricsScreen-%EDITION%-win-x64"
exit /b 0

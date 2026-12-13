@echo off
if not exist build-host\installed.txt call scripts\build-host.cmd
if not exist build-host\installed.txt exit /b 1
set /p EDITION=<build-host\installed.txt
set "HOST_DIR=dist\ex-pet-%EDITION%-win-x64"
if not exist "%HOST_DIR%\ex-pet.exe" (
  call scripts\build-host.cmd || exit /b 1
  set /p EDITION=<build-host\installed.txt
)
set "HOST_DIR=dist\ex-pet-%EDITION%-win-x64"
exit /b 0

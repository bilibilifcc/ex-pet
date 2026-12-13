@echo off
setlocal
call "%~dp0scripts\build-host.cmd" %*
if errorlevel 1 (
  echo Build failed. See README.md for prerequisites.
  if not defined CI pause
  exit /b 1
)
exit /b 0

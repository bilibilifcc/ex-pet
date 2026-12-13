@echo off
if exist "%~dp0local-env.cmd" call "%~dp0local-env.cmd"
if defined LYRICS_IDF_ACTIVATE (
  call "%LYRICS_IDF_ACTIVATE%"
  if errorlevel 1 exit /b 1
)
if not defined IDF_PATH goto missing
where idf.py >nul 2>nul && exit /b 0
if not exist "%IDF_PATH%\export.bat" goto missing
call "%IDF_PATH%\export.bat"
exit /b %errorlevel%
:missing
echo Open an ESP-IDF 5.5.4 terminal or set IDF_PATH or LYRICS_IDF_ACTIVATE.
exit /b 1

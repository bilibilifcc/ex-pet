@echo off
setlocal
call D:\Environments\ESP32P4Env\activate.bat
if errorlevel 1 exit /b 1
idf.py -C "%~dp0." build

@echo off
setlocal
cd /d "%~dp0.."
if not defined QT_ROOT set "QT_ROOT=D:\anaconda\Library"
if not defined VSCMD_VER call "%ProgramFiles(x86)%\Microsoft Visual Studio\2019\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1
if not exist build-host mkdir build-host
cl /nologo /utf-8 /std:c++17 /EHsc /O2 /MD /DQT_NO_DEBUG /DNOMINMAX /I"%QT_ROOT%\include\qt" /I"%QT_ROOT%\include\qt\QtCore" /I"%QT_ROOT%\include\qt\QtWidgets" /I"%QT_ROOT%\include\qt\QtGui" /I"%QT_ROOT%\include\qt\QtNetwork" /I"%QT_ROOT%\include\qt\QtMultimedia" tools\native\main.cpp /Fobuild-host\main.obj /Febuild-host\LyricsScreen.exe /link /SUBSYSTEM:WINDOWS /LIBPATH:"%QT_ROOT%\lib" Qt5Core_conda.lib Qt5Network_conda.lib Qt5Gui_conda.lib Qt5Widgets_conda.lib Qt5Multimedia_conda.lib user32.lib
exit /b %errorlevel%

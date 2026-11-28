@echo off
rem Builds SETUP9X.EXE with Open Watcom 2.0 (default C:\WATCOM, override with WATCOM=...).
rem Needs Python 3 to convert the artwork (make_art.py).
setlocal
if "%WATCOM%"=="" set WATCOM=C:\WATCOM
set PATH=%WATCOM%\binnt64;%WATCOM%\binnt;%PATH%
set INCLUDE=%WATCOM%\h;%WATCOM%\h\nt
cd /d "%~dp0"

python make_art.py || exit /b 1
wrc -q -r -bt=nt -fo=setup9x.res setup9x.rc || exit /b 1
wcl386 -q -bt=nt -l=nt_win -os -fe=SETUP9X.EXE setup9x.cpp wizard.cpp install.cpp setup9x.res ^
    comctl32.lib shell32.lib winmm.lib || exit /b 1
del /q *.obj *.res 2>nul
echo Built %~dp0SETUP9X.EXE

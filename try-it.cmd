@echo off
rem Try the screen on this PC.
rem   try-it.cmd                  a pretend printer with an 8-gate MMU
rem   try-it.cmd --extruders 4    a pretend printer with 4 extruders (2 to 8) and no MMU
rem   try-it.cmd 192.168.1.50     your real printer (buttons really move it!)
rem   add --size 480x320 (or your screen's size) to either
setlocal
cd /d "%~dp0"
set "FIRST=%~1"
set SIM=
if "%FIRST%"=="--extruders" (
  set "SIM=--no-mmu --extruders %~2"
  shift
  shift
  goto demo
)
if "%FIRST%"=="" goto demo
if "%FIRST:~0,2%"=="--" goto demo
set "ADDR=%~1"
dist\ssk-screen.exe -c ssk-screen.conf -m %ADDR% %2 %3
goto :eof

:demo
if not exist .venv\Scripts\python.exe (
  echo Setting up the pretend printer, once...
  python -m venv .venv || goto nopython
)
.venv\Scripts\python -c "import aiohttp" 2>nul || .venv\Scripts\python -m pip install -q aiohttp || goto nopython
start "Pretend printer - type: print, jam, runout, upload, shutdown, quit" /d tools ..\.venv\Scripts\python -m sim --port 7199 --speed 2 %SIM%
rem Pretend Wi-Fi too: this PC's own network is never touched
del /q "%TEMP%\ssk-screen-nmcli.json" 2>nul
dist\ssk-screen.exe -c ssk-screen.conf -m 127.0.0.1:7199 --nmcli ".venv\Scripts\python.exe|tools\sim\nmcli.py" %1 %2 %3 %4
goto :eof

:nopython
echo The pretend printer needs Python 3.10 or newer and an internet connection the first time.
pause

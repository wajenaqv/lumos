@echo off
rem Builds the cube's firmware with ESP-IDF 5.5.1 (the version proven on this clock).
rem Output: build\clocktty.bin (the firmware's own name; rename it SDC2_... to install it, see README)
rem ESP-IDF is looked for in IDF_PATH, else in %USERPROFILE%\esp\esp-idf-v5.5.1.
if "%IDF_PATH%"=="" set IDF_PATH=%USERPROFILE%\esp\esp-idf-v5.5.1
call "%IDF_PATH%\export.bat" >nul 2>&1
cd /d %~dp0
idf.py build > build.log 2>&1

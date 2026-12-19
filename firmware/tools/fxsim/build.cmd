@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d %~dp0
cl /nologo /std:c11 /O2 /W3 /DFX_WITH_ECLIPSE=1 /Fe:sim.exe sim.c ..\..\main\fx.c ..\..\main\fx_tables.c
cl /nologo /std:c11 /O2 /W3 /D_CRT_SECURE_NO_WARNINGS /Fe:standby_sim.exe standby_sim.c ..\..\main\standby.c ..\..\main\standby_font.c

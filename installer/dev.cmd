@echo off
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
if not exist build mkdir build
rc /nologo /fo build\dev.res dev.rc || exit /b 1
cl /nologo /O2 /EHsc /std:c++17 /utf-8 /W3 /DUNICODE /D_UNICODE /MT /DAURIXON_DEVROOT ^
   /Fo:build\ /Fdbuild\dev.pdb /Fe:build\dev_setup.exe setup.cpp build\dev.res ^
   /link /SUBSYSTEM:WINDOWS /MANIFEST:NO /INCREMENTAL:NO || exit /b 1
echo DEVOK

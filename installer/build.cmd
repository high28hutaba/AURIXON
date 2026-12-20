@echo off
setlocal enabledelayedexpansion
set "ROOT=%~dp0"
cd /d "%ROOT%"
call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
  echo vcvars failed
  exit /b 1
)
if not exist build mkdir build

set "SIGNTOOL=C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\signtool.exe"
set "THUMB=17FEE742AE144E700E25E166C5A09E024164E05D"
set "REL=%ROOT%..\plugin\builds\vs17\x64\Release"
set "APP=%REL%\Standalone Plugin\AURIXON.exe"
set "VST=%REL%\VST3\AURIXON.vst3"

echo [1/6] uninstaller
rc /nologo /fo build\uninst.res uninstaller.rc || exit /b 1
cl /nologo /O2 /EHsc /std:c++17 /utf-8 /W3 /DUNICODE /D_UNICODE /MT /DAURIXON_UNINSTALLER ^
   /Fo:build\ /Fdbuild\uninst.pdb /Fe:"build\AURIXON Uninstall.exe" setup.cpp build\uninst.res ^
   /link /SUBSYSTEM:WINDOWS /MANIFEST:NO /INCREMENTAL:NO || exit /b 1

echo [2/6] sign uninstaller, app and plugin
if not defined AURIXON_SKIP_SIGNING "%SIGNTOOL%" sign /fd sha256 /sha1 %THUMB% /q "build\AURIXON Uninstall.exe" || exit /b 1
if not defined AURIXON_SKIP_SIGNING "%SIGNTOOL%" sign /fd sha256 /sha1 %THUMB% /q "%APP%" || exit /b 1
if not defined AURIXON_SKIP_SIGNING "%SIGNTOOL%" sign /fd sha256 /sha1 %THUMB% /q "%VST%" || exit /b 1

echo [3/6] setup
rc /nologo /fo build\setup.res installer.rc || exit /b 1
cl /nologo /O2 /EHsc /std:c++17 /utf-8 /W3 /DUNICODE /D_UNICODE /MT ^
   /Fo:build\ /Fdbuild\setup.pdb /Fe:build\setup.exe setup.cpp build\setup.res ^
   /link /SUBSYSTEM:WINDOWS /MANIFEST:NO /INCREMENTAL:NO || exit /b 1

echo [4/6] payload
del /q build\*.obj 2>nul
python pack.py || exit /b 1

echo [5/6] sign setup
if not defined AURIXON_SKIP_SIGNING "%SIGNTOOL%" sign /fd sha256 /sha1 %THUMB% /q "build\AURIXON Setup 3.4.0.exe" || exit /b 1

echo [6/6] deliver
echo build\AURIXON Setup 3.4.0.exe
echo ok

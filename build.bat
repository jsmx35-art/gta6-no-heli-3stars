@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 1

cd /d "%~dp0"
if not exist build mkdir build

echo [1/3] Assembling xinput_proxy.asm...
ml64 /nologo /c /Fo"build\xinput_proxy.obj" xinput_proxy.asm
if errorlevel 1 exit /b 1

echo [2/3] Compiling no_heli_3stars.cpp...
cl /nologo /O2 /MT /W4 /EHa /c /Fo"build\no_heli_3stars.obj" no_heli_3stars.cpp
if errorlevel 1 exit /b 1

echo [3/3] Linking build\xinput1_4.dll...
link /nologo /DLL /DEF:xinput1_4.def /OUT:"build\xinput1_4.dll" "build\no_heli_3stars.obj" "build\xinput_proxy.obj" kernel32.lib psapi.lib
if errorlevel 1 exit /b 1

echo BUILD OK: %~dp0build\xinput1_4.dll
endlocal

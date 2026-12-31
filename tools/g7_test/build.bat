@echo off
rem Interactive owner's tool. Build only. Never start it from this script.
setlocal
cd /d "%~dp0..\.."
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul 2>&1 || (echo no compiler & exit /b 1)
if not exist "build\obj_e2" mkdir "build\obj_e2" || exit /b 1
cl /nologo /c /std:c++20 /O2 /Oi /MT /EHsc /W4 /WX- /wd4100 /wd4201 /arch:SSE2 /Zi /MP /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /Isrc\input /Isrc /Ibuild /Fobuild\obj_e2\ /Fdbuild\obj_e2\vc.pdb tools\g7_test\g7_test.cpp || exit /b 1
link /nologo /MACHINE:X86 /OUT:build\obj_e2\g7_test.exe build\obj_e2\g7_test.obj user32.lib || exit /b 1

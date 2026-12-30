@echo off
rem Builds the hand tests build\pad_test.exe and build\pad_test_wireless.exe (for the owner, never shipped).
setlocal
cd /d "%~dp0..\.."
set "OUT=%~1"
if "%OUT%"=="" set "OUT=build"
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul 2>&1 || (echo no compiler & exit /b 1)
if not exist "%OUT%" mkdir "%OUT%"
cl /nologo /std:c++20 /O2 /EHsc /MT /W4 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /Isrc /Fo"%OUT%\pad_test.obj" /Fe"%OUT%\pad_test.exe" tools\pad_test\pad_test.cpp /link user32.lib ole32.lib avrt.lib runtimeobject.lib || exit /b 1
if not exist "%OUT%\pad" mkdir "%OUT%\pad"
call third_party\opus\build.bat "%OUT%\pad" || exit /b 1
cl /nologo /std:c++20 /O2 /EHsc /MT /W4 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS /Isrc /Fo"%OUT%\pad\\" /Fe"%OUT%\pad_test_wireless.exe" tools\pad_test\pad_wireless.cpp src\input\pad_opus.cpp /link "%OUT%\pad\opus.lib" user32.lib winmm.lib ole32.lib
exit /b %errorlevel%

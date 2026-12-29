@echo off
rem Builds build\panel\panel.dll, see panel.cpp.
cd /d "%~dp0..\.."
for /f "usebackq delims=" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath`) do set "VS=%%i"
call "%VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul 2>&1
if not exist build\panel mkdir build\panel
cl /nologo /std:c++20 /O2 /MT /LD /EHsc /W4 /wd4100 /wd4505 /arch:SSE2 /D_CRT_SECURE_NO_WARNINGS tools\panel\panel.cpp /Fobuild\panel\ /Febuild\panel\panel.dll user32.lib || exit /b 1
echo built build\panel\panel.dll
